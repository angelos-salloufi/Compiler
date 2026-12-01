#include "symtable.h"
#include "include/backpatch.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

std::vector<quad> g_quads;
unsigned g_tempCounter = 0;
SymTable_T* gSymTable = nullptr;
int* gCurrentScope = nullptr;
int* gCurrentLine = nullptr;

unsigned gProgramVarOffset = 0;
unsigned gFunctionLocalOffset = 0;
unsigned gFormalArgOffset = 0;
unsigned gScopeSpaceCounter = 1;

std::vector<unsigned> gSavedProgramVarOffsets;
std::vector<unsigned> gSavedFunctionLocalOffsets;
std::vector<unsigned> gSavedFormalArgOffsets;
std::vector<unsigned> gSavedScopeSpaceCounters;

// Per-function stack of pending return-jump quads (patched to funcend).
std::vector<LabelList> gReturnJumpStack;

static void push_return_jump(QuadNo q) {
  if (!gReturnJumpStack.empty())
    gReturnJumpStack.back().push_back(q);
}

unsigned current_line_or(unsigned fallback = 0) {
  return gCurrentLine ? static_cast<unsigned>(*gCurrentLine) : fallback;
}

TYPE type_for_scopespace(scopespace_t space) {
  switch (space) {
    case scopespace_t::program_var: return GLOBAL_VAR;
    case scopespace_t::function_local: return LOCAL_VAR;
    case scopespace_t::formal_arg: return FORMAL;
  }
  return GLOBAL_VAR;
}

// Convert any expr to a deferred boolexpr (truelist/falselist).
// If e is already a deferred boolexpr, return it unchanged.
// Otherwise emit: if_eq e 'true' ??? (truelist) + jump ??? (falselist).
ExprPtr bool_from_expr(ExprPtr e, unsigned line) {
  if (!e) {
    // null β always false: emit jump to falselist
    ExprPtr r = newexpr(expr_t::boolexpr_e);
    QuadNo fq = nextquad();
    emit(iopcode::jump, nullptr, nullptr, nullptr, std::nullopt, line);
    r->falselist = makelist(fq);
    return r;
  }
  // Already deferred?
  if (e->type == expr_t::boolexpr_e &&
      (!e->truelist.empty() || !e->falselist.empty())) {
    return e;
  }
  // Concrete value: emit test
  ExprPtr v = emit_iftableitem(e);
  QuadNo tq = nextquad();
  emit(iopcode::if_eq, v, newexpr_constbool(true), nullptr, std::nullopt, line);
  QuadNo fq = nextquad();
  emit(iopcode::jump, nullptr, nullptr, nullptr, std::nullopt, line);
  ExprPtr r = newexpr(expr_t::boolexpr_e);
  r->truelist  = makelist(tq);
  r->falselist = makelist(fq);
  return r;
}

// Materialize a deferred boolexpr into a concrete temp:
//   patch truelist  β assign ^N 'true'
//   patch falselist β assign ^N 'false'
ExprPtr materialize_bool(ExprPtr e, unsigned line) {
  if (!e || e->type != expr_t::boolexpr_e ||
      (e->truelist.empty() && e->falselist.empty())) {
    return e;
  }
  ExprPtr out = newtemp_expr(expr_t::boolexpr_e);

  // true branch
  QuadNo true_branch = nextquad();
  backpatch(e->truelist, true_branch);
  emit(iopcode::assign, newexpr_constbool(true), nullptr, out, std::nullopt, line);
  QuadNo skip = nextquad();
  emit(iopcode::jump, nullptr, nullptr, nullptr, std::nullopt, line);

  // false branch
  QuadNo false_branch = nextquad();
  backpatch(e->falselist, false_branch);
  emit(iopcode::assign, newexpr_constbool(false), nullptr, out, std::nullopt, line);

  QuadNo after = nextquad();
  patchlabel(skip, after);
  return out;
}

// Normalize to a concrete rvalue.
// Deferred boolexprs are materialized; tableitems are loaded.
ExprPtr normalized_rvalue(ExprPtr e) {
  if (e && e->type == expr_t::boolexpr_e &&
      (!e->truelist.empty() || !e->falselist.empty())) {
    return materialize_bool(e, current_line_or());
  }
  return emit_iftableitem(e);
}

[[maybe_unused]] void emit_store_to_lvalue(ExprPtr lvalue, ExprPtr value, unsigned line) {
  if (!lvalue) return;

  ExprPtr rhs = normalized_rvalue(value);
  if (is_tableitem(lvalue)) {
    ExprPtr table = normalized_rvalue(lvalue->table);
    emit(iopcode::tablesetelem, lvalue->index, rhs, table, std::nullopt, line);
  } else {
    emit(iopcode::assign, rhs, nullptr, lvalue, std::nullopt, line);
  }
}

ExprPtr make_num_const_one() {
  return newexpr_constnum(1.0);
}

[[maybe_unused]] ExprPtr snapshot_expr(ExprPtr src, expr_t type, unsigned line) {
  ExprPtr value = normalized_rvalue(src);
  ExprPtr out = newtemp_expr(type);
  emit(iopcode::assign, value, nullptr, out, std::nullopt, line);
  return out;
}

ExprPtr make_incdec_common(ExprPtr lvalue, bool increment, bool prefix, unsigned line) {
  if (!lvalue) return nullptr;
  if (lvalue->type == expr_t::programfunc_e || lvalue->type == expr_t::libraryfunc_e ||
      (lvalue->sym && (lvalue->sym->type == USERFUNC || lvalue->sym->type == LIBFUNC))) {
    return nullptr;
  }
  if (!check_arith(lvalue)) return nullptr;

  ExprPtr delta = make_num_const_one();
  iopcode op = increment ? iopcode::add : iopcode::sub;

  if (is_tableitem(lvalue)) {
    // Load current value from table into a temp.
    ExprPtr table = normalized_rvalue(lvalue->table);
    ExprPtr tmp = newtemp_expr(expr_t::arithexpr_e);
    emit(iopcode::tablegetelem, table, lvalue->index, tmp, std::nullopt, line);

    if (!prefix) {
      // Post: snapshot old value first, then update tmp in-place, then store back.
      ExprPtr old_val = newtemp_expr(expr_t::arithexpr_e);
      emit(iopcode::assign, tmp, nullptr, old_val, std::nullopt, line);
      emit(op, tmp, delta, tmp, std::nullopt, line);
      emit(iopcode::tablesetelem, lvalue->index, tmp, table, std::nullopt, line);
      return old_val;
    } else {
      // Pre: update tmp in-place, store back, return updated value directly.
      emit(op, tmp, delta, tmp, std::nullopt, line);
      emit(iopcode::tablesetelem, lvalue->index, tmp, table, std::nullopt, line);
      return tmp;
    }
  } else {
    // Simple variable: update lvalue in-place (no intermediate temp).
    ExprPtr out = newtemp_expr(expr_t::arithexpr_e);

    if (!prefix) {
      // Post: snapshot old value first, then update lvalue in-place.
      emit(iopcode::assign, lvalue, nullptr, out, std::nullopt, line);
      emit(op, lvalue, delta, lvalue, std::nullopt, line);
    } else {
      // Pre: update lvalue in-place first, then snapshot new value.
      emit(op, lvalue, delta, lvalue, std::nullopt, line);
      emit(iopcode::assign, lvalue, nullptr, out, std::nullopt, line);
    }
    return out;
  }
}

} // namespace

void reset_ir() {
  g_quads.clear();
  g_tempCounter = 0;
  gProgramVarOffset = 0;
  gFunctionLocalOffset = 0;
  gFormalArgOffset = 0;
  gScopeSpaceCounter = 1;
  gSavedProgramVarOffsets.clear();
  gSavedFunctionLocalOffsets.clear();
  gSavedFormalArgOffsets.clear();
  gSavedScopeSpaceCounters.clear();
  gReturnJumpStack.clear();
}

QuadNo nextquad() {
  return static_cast<QuadNo>(g_quads.size());
}

const std::vector<quad>& get_quads() {
  return g_quads;
}

void emit(iopcode op,
          ExprPtr arg1,
          ExprPtr arg2,
          ExprPtr result,
          std::optional<QuadNo> label,
          unsigned line) {
  quad q;
  q.op = op;
  q.arg1 = arg1;
  q.arg2 = arg2;
  q.result = result;
  q.label = label;
  q.line = line;
  g_quads.push_back(q);
}

void patchlabel(QuadNo q, QuadNo target) {
  if (q >= g_quads.size()) {
    throw std::out_of_range("patchlabel quad index out of range");
  }
  g_quads[q].label = target;
}

void backpatch(const LabelList& lst, QuadNo target) {
  for (QuadNo q : lst) {
    patchlabel(q, target);
  }
}

ExprPtr newexpr(expr_t t) {
  expr* e = new expr();
  e->type = t;
  return e;
}

ExprPtr newexpr_var(const std::string& name, Binding* sym) {
  ExprPtr e = newexpr(expr_t::var_e);
  e->sym = sym;
  e->name = name;
  return e;
}

ExprPtr newexpr_constnum(double v) {
  ExprPtr e = newexpr(expr_t::constnum_e);
  e->numConst = v;
  return e;
}

ExprPtr newexpr_constbool(bool v) {
  ExprPtr e = newexpr(expr_t::constbool_e);
  e->boolConst = v;
  return e;
}

ExprPtr newexpr_conststring(const std::string& v) {
  ExprPtr e = newexpr(expr_t::conststring_e);
  e->strConst = v;
  return e;
}

ExprPtr newexpr_nil() {
  return newexpr(expr_t::nil_e);
}

ExprPtr lvalue_expr(Binding* sym) {
  if (!sym) return nullptr;

  expr_t t = expr_t::var_e;
  if (sym->type == USERFUNC) {
    t = expr_t::programfunc_e;
  } else if (sym->type == LIBFUNC) {
    t = expr_t::libraryfunc_e;
  }

  ExprPtr e = newexpr(t);
  e->sym = sym;
  e->name = sym->name ? sym->name : "";
  return e;
}

scopespace_t currscopespace() {
  if (gScopeSpaceCounter == 1) return scopespace_t::program_var;
  if ((gScopeSpaceCounter % 2u) == 0u) return scopespace_t::formal_arg;
  return scopespace_t::function_local;
}

unsigned currscopeoffset() {
  switch (currscopespace()) {
    case scopespace_t::program_var: return gProgramVarOffset;
    case scopespace_t::function_local: return gFunctionLocalOffset;
    case scopespace_t::formal_arg: return gFormalArgOffset;
  }
  return 0;
}

unsigned programvarsoffset() {
  return gProgramVarOffset;
}

void incurrscopeoffset() {
  switch (currscopespace()) {
    case scopespace_t::program_var: ++gProgramVarOffset; break;
    case scopespace_t::function_local: ++gFunctionLocalOffset; break;
    case scopespace_t::formal_arg: ++gFormalArgOffset; break;
  }
}

unsigned functionlocalsoffset() {
  return gFunctionLocalOffset;
}

void enter_function() {
  gSavedProgramVarOffsets.push_back(gProgramVarOffset);
  gSavedFunctionLocalOffsets.push_back(gFunctionLocalOffset);
  gSavedFormalArgOffsets.push_back(gFormalArgOffset);
  gSavedScopeSpaceCounters.push_back(gScopeSpaceCounter);
  gReturnJumpStack.push_back(LabelList{});

  ++gScopeSpaceCounter;
  gFormalArgOffset = 0;
}

void enter_function_locals() {
  ++gScopeSpaceCounter;
  gFunctionLocalOffset = 0;
}

void exit_function() {
  if (gSavedScopeSpaceCounters.empty()) return;

  gProgramVarOffset = gSavedProgramVarOffsets.back();
  gSavedProgramVarOffsets.pop_back();

  gFunctionLocalOffset = gSavedFunctionLocalOffsets.back();
  gSavedFunctionLocalOffsets.pop_back();

  gFormalArgOffset = gSavedFormalArgOffsets.back();
  gSavedFormalArgOffsets.pop_back();

  gScopeSpaceCounter = gSavedScopeSpaceCounters.back();
  gSavedScopeSpaceCounters.pop_back();

  if (!gReturnJumpStack.empty())
    gReturnJumpStack.pop_back();
}

void ir_bind_context(SymTable_T* st, int* currentLine) {
  ir_bind_context(st, nullptr, currentLine);
}

void ir_bind_context(SymTable_T* st, int* currentScope, int* currentLine) {
  gSymTable = st;
  gCurrentScope = currentScope;
  gCurrentLine = currentLine;
}

Binding* newtemp() {
  if (!gSymTable) return nullptr;

  const int scope = gCurrentScope ? *gCurrentScope : 0;
  const unsigned line = current_line_or(0);
  const std::string tempName = "_t" + std::to_string(g_tempCounter++);

  Binding* b = SymTable_lookup_in_scope(gSymTable, tempName.c_str(), scope, 1);
  if (!b) {
    b = SymTable_insert(gSymTable,
                        tempName.c_str(),
                        type_for_scopespace(currscopespace()),
                        line,
                        scope,
                        1);
  }

  if (b) {
    b->space = static_cast<unsigned>(currscopespace());
    b->offset = currscopeoffset();
    b->isTemp = 1;
    incurrscopeoffset();
  }

  return b;
}

ExprPtr newtemp_expr(expr_t t) {
  Binding* sym = newtemp();
  ExprPtr e = newexpr(t);
  e->sym = sym;
  e->name = (sym && sym->name) ? sym->name : "";
  return e;
}

bool is_tableitem(ExprPtr e) {
  return e && e->type == expr_t::tableitem_e;
}

ExprPtr emit_iftableitem(ExprPtr e) {
  if (!e || !is_tableitem(e)) return e;

  ExprPtr result = newtemp_expr(expr_t::var_e);
  emit(iopcode::tablegetelem,
       e->table,
       e->index,
       result,
       std::nullopt,
       current_line_or());
  return result;
}

bool check_arith(ExprPtr e) {
  if (!e) return false;
  switch (e->type) {
    case expr_t::programfunc_e:
    case expr_t::libraryfunc_e:
    case expr_t::boolexpr_e:
    case expr_t::newtable_e:
    case expr_t::constbool_e:
    case expr_t::conststring_e:
    case expr_t::nil_e:
      return false;
    default:
      return true;
  }
}

ExprPtr make_arith_expr(iopcode op, ExprPtr lhs, ExprPtr rhs, unsigned line) {
  if (!check_arith(lhs) || !check_arith(rhs)) return nullptr;
  ExprPtr l = normalized_rvalue(lhs);
  ExprPtr r = normalized_rvalue(rhs);
  ExprPtr out = newtemp_expr(expr_t::arithexpr_e);
  emit(op, l, r, out, std::nullopt, line);
  return out;
}

ExprPtr make_relop_expr(iopcode relop, ExprPtr lhs, ExprPtr rhs, unsigned line) {
  ExprPtr l = normalized_rvalue(lhs);
  ExprPtr r = normalized_rvalue(rhs);

  // Emit the relop: if condition holds β truelist, else β falselist (jump)
  QuadNo tq = nextquad();
  emit(relop, l, r, nullptr, std::nullopt, line);
  QuadNo fq = nextquad();
  emit(iopcode::jump, nullptr, nullptr, nullptr, std::nullopt, line);

  ExprPtr out = newexpr(expr_t::boolexpr_e);
  out->truelist  = makelist(tq);
  out->falselist = makelist(fq);
  return out;
}

// ---------- Short-circuit boolean evaluation (truelist/falselist) ----------
// Each function is one half of a Bison mid-rule pair so the short-circuit
// jump is emitted BEFORE the RHS quads β i.e. RHS is never evaluated at
// runtime when the short-circuit fires.

// AND β phase 1 (mid-rule, BEFORE rhs is parsed):
//   Convert lhs to deferred bool, patch its truelist to the first RHS quad,
//   return lhs with falselist intact for merging later.
ExprPtr emit_and_shortcircuit(ExprPtr lhs, unsigned line) {
  ExprPtr b = bool_from_expr(emit_iftableitem(lhs), line);
  // truelist quads jump to RHS start (nextquad after we return)
  backpatch(b->truelist, nextquad());
  b->truelist.clear();
  return b;   // b->falselist carries the "lhs was false" jumps
}

// AND β phase 2 (AFTER rhs has been parsed):
//   Return a DEFERRED boolexpr β do NOT materialize yet.
//   truelist  = rhs truelist  (lhs was true via phase-1 patching, rhs also true)
//   falselist = merge(lhs falselist, rhs falselist)  (either side was false)
//   Materialization happens later in normalized_rvalue / normalize_condition_expr.
ExprPtr finish_and_expr(ExprPtr lhs_bool, ExprPtr rhs, unsigned line) {
  ExprPtr rhs_b = bool_from_expr(rhs, line);
  ExprPtr out   = newexpr(expr_t::boolexpr_e);
  out->truelist  = rhs_b->truelist;
  out->falselist = merge(lhs_bool->falselist, rhs_b->falselist);
  return out;
}

// OR β phase 1 (mid-rule, BEFORE rhs is parsed):
//   Patch lhs falselist to RHS start, return lhs with truelist intact.
ExprPtr emit_or_shortcircuit(ExprPtr lhs, unsigned line) {
  ExprPtr b = bool_from_expr(emit_iftableitem(lhs), line);
  // falselist quads jump to RHS start
  backpatch(b->falselist, nextquad());
  b->falselist.clear();
  return b;   // b->truelist carries the "lhs was true" jumps
}

// OR β phase 2 (AFTER rhs has been parsed):
//   Return a DEFERRED boolexpr β do NOT materialize yet.
//   truelist  = merge(lhs truelist, rhs truelist)  (either side was true)
//   falselist = rhs falselist  (lhs was false via phase-1 patching, rhs also false)
//   Materialization happens later in normalized_rvalue / normalize_condition_expr.
ExprPtr finish_or_expr(ExprPtr lhs_bool, ExprPtr rhs, unsigned line) {
  ExprPtr rhs_b = bool_from_expr(rhs, line);
  ExprPtr out   = newexpr(expr_t::boolexpr_e);
  out->truelist  = merge(lhs_bool->truelist, rhs_b->truelist);
  out->falselist = rhs_b->falselist;
  return out;
}

// Expose materialization for parser.y (e.g. normalize_condition_expr)
ExprPtr ir_materialize_bool(ExprPtr e, unsigned line) {
  return materialize_bool(e, line);
}

ExprPtr coerce_to_bool(ExprPtr e, unsigned line) {
  return bool_from_expr(e, line);
}

ExprPtr make_uminus_expr(ExprPtr e, unsigned line) {
  if (!check_arith(e)) return nullptr;
  ExprPtr v = normalized_rvalue(e);
  ExprPtr out = newtemp_expr(expr_t::arithexpr_e);
  emit(iopcode::uminus, v, nullptr, out, std::nullopt, line);
  return out;
}

ExprPtr make_not_expr(ExprPtr e, unsigned line) {
  // Convert operand to deferred bool, then swap truelist/falselist.
  // Works for non-boolean operands too (e.g. "not 5").
  ExprPtr b = bool_from_expr(emit_iftableitem(e), line);
  ExprPtr out = newexpr(expr_t::boolexpr_e);
  out->truelist  = b->falselist;   // if operand was false β NOT is true
  out->falselist = b->truelist;    // if operand was true  β NOT is false
  return out;
}

ExprPtr make_preinc_expr(ExprPtr lvalue, unsigned line) {
  return make_incdec_common(lvalue, true, true, line);
}

ExprPtr make_postinc_expr(ExprPtr lvalue, unsigned line) {
  return make_incdec_common(lvalue, true, false, line);
}

ExprPtr make_predec_expr(ExprPtr lvalue, unsigned line) {
  return make_incdec_common(lvalue, false, true, line);
}

ExprPtr make_postdec_expr(ExprPtr lvalue, unsigned line) {
  return make_incdec_common(lvalue, false, false, line);
}

ExprPtr make_assignexpr(ExprPtr lvalue, ExprPtr value, unsigned line) {
  if (!lvalue) return nullptr;

  if (lvalue->type == expr_t::programfunc_e || lvalue->type == expr_t::libraryfunc_e ||
      (lvalue->sym && (lvalue->sym->type == USERFUNC || lvalue->sym->type == LIBFUNC))) {
    return nullptr;
  }

  ExprPtr out = newtemp_expr(expr_t::assignexpr_e);

  if (is_tableitem(lvalue)) {
    // Evaluate lvalue's table FIRST, then rhs.
    // Use tablegetelem for the result β no extra assign needed.
    ExprPtr table = normalized_rvalue(lvalue->table);
    ExprPtr rhs   = normalized_rvalue(value);
    emit(iopcode::tablesetelem, lvalue->index, rhs, table, std::nullopt, line);
    emit(iopcode::tablegetelem, table, lvalue->index, out, std::nullopt, line);
  } else {
    ExprPtr rhs = normalized_rvalue(value);
    emit(iopcode::assign, rhs, nullptr, lvalue, std::nullopt, line);
    emit(iopcode::assign, lvalue, nullptr, out, std::nullopt, line);
  }

  return out;
}

ExprList* make_expr_list() {
  return new ExprList();
}

void exprlist_append(ExprList* list, ExprPtr expr) {
  if (!list) return;
  list->push_back(expr);
}

void exprlist_extend(ExprList* dst, ExprList* src) {
  if (!dst || !src) return;
  dst->insert(dst->end(), src->begin(), src->end());
}

IndexedElemInfo* make_indexed_elem(ExprPtr key, ExprPtr value) {
  auto* elem = new IndexedElemInfo();
  elem->key = key;
  elem->value = value;
  return elem;
}

IndexedList* make_indexed_list() {
  return new IndexedList();
}

void indexedlist_append(IndexedList* list, IndexedElemInfo* elem) {
  if (!list || !elem) return;
  list->push_back(elem);
}

void indexedlist_extend(IndexedList* dst, IndexedList* src) {
  if (!dst || !src) return;
  dst->insert(dst->end(), src->begin(), src->end());
}

CallSuffixInfo* make_normcall(ExprList* args) {
  auto* info = new CallSuffixInfo();
  info->isMethod = 0;
  info->methodName = nullptr;
  info->args = args;
  return info;
}

CallSuffixInfo* make_methodcall(const char* name, ExprList* args) {
  auto* info = new CallSuffixInfo();
  info->isMethod = 1;
  info->methodName = name;
  info->args = args;
  return info;
}

ExprPtr make_call_expr(ExprPtr callable,
                       ExprList* args,
                       int isMethod,
                       const char* methodName,
                       unsigned line) {
  if (isMethod && callable) {
    auto* suffix = make_methodcall(methodName, args);
    return apply_callsuffix(callable, suffix, line);
  }

  ExprPtr func = normalized_rvalue(callable);
  if (args) {
    for (auto it = args->rbegin(); it != args->rend(); ++it) {
      emit(iopcode::param, normalized_rvalue(*it), nullptr, nullptr, std::nullopt, line);
    }
  }
  emit(iopcode::call, func, nullptr, nullptr, std::nullopt, line);

  ExprPtr out = newtemp_expr(expr_t::var_e);
  emit(iopcode::getretval, nullptr, nullptr, out, std::nullopt, line);
  return out;
}

ExprPtr apply_callsuffix(ExprPtr lvalue, CallSuffixInfo* suffix, unsigned line) {
  if (!suffix) {
    return make_call_expr(lvalue, nullptr, 0, nullptr, line);
  }

  if (!suffix->isMethod) {
    return make_call_expr(lvalue, suffix->args, 0, nullptr, line);
  }

  ExprPtr base = normalized_rvalue(lvalue);
  ExprPtr member = newexpr(expr_t::tableitem_e);
  member->table = base;
  member->index = newexpr_conststring(suffix->methodName ? suffix->methodName : "");

  ExprList* actuals = make_expr_list();
  exprlist_append(actuals, base);
  exprlist_extend(actuals, suffix->args);
  return make_call_expr(member, actuals, 0, nullptr, line);
}

ExprPtr make_objectdef_list(ExprList* elems, unsigned line) {
  ExprPtr table = newtemp_expr(expr_t::newtable_e);
  emit(iopcode::tablecreate, nullptr, nullptr, table, std::nullopt, line);

  if (elems) {
    for (std::size_t i = 0; i < elems->size(); ++i) {
      emit(iopcode::tablesetelem,
           newexpr_constnum(static_cast<double>(i)),
           normalized_rvalue((*elems)[i]),
           table,
           std::nullopt,
           line);
    }
  }
  return table;
}

ExprPtr make_objectdef_indexed(IndexedList* elems, unsigned line) {
  ExprPtr table = newtemp_expr(expr_t::newtable_e);
  emit(iopcode::tablecreate, nullptr, nullptr, table, std::nullopt, line);

  if (elems) {
    for (IndexedElemInfo* elem : *elems) {
      if (!elem) continue;
      emit(iopcode::tablesetelem,
           normalized_rvalue(elem->key),
           normalized_rvalue(elem->value),
           table,
           std::nullopt,
           line);
    }
  }
  return table;
}

void emit_return_stmt(ExprPtr value, unsigned line) {
  emit(iopcode::ret, normalized_rvalue(value), nullptr, nullptr, std::nullopt, line);
  // Emit a pending jump to funcend (patched when funcend is processed).
  QuadNo jmp_q = nextquad();
  emit(iopcode::jump, nullptr, nullptr, nullptr, std::nullopt, line);
  push_return_jump(jmp_q);
}

void patch_return_jumps(QuadNo target) {
  if (!gReturnJumpStack.empty()) {
    for (QuadNo q : gReturnJumpStack.back())
      patchlabel(q, target);
    gReturnJumpStack.back().clear();
  }
}

std::string opcode_to_string(iopcode op) {
  switch (op) {
    case iopcode::assign: return "assign";
    case iopcode::add: return "add";
    case iopcode::sub: return "sub";
    case iopcode::mul: return "mul";
    case iopcode::div_: return "div";
    case iopcode::mod: return "mod";
    case iopcode::uminus: return "uminus";
    case iopcode::and_: return "and";
    case iopcode::or_: return "or";
    case iopcode::not_: return "not";
    case iopcode::if_eq: return "if_eq";
    case iopcode::if_noteq: return "if_noteq";
    case iopcode::if_lesseq: return "if_lesseq";
    case iopcode::if_greatereq: return "if_greatereq";
    case iopcode::if_less: return "if_less";
    case iopcode::if_greater: return "if_greater";
    case iopcode::jump: return "jump";
    case iopcode::call: return "call";
    case iopcode::param: return "param";
    case iopcode::ret: return "ret";
    case iopcode::getretval: return "getretval";
    case iopcode::funcstart: return "funcstart";
    case iopcode::funcend: return "funcend";
    case iopcode::tablecreate: return "tablecreate";
    case iopcode::tablegetelem: return "tablegetelem";
    case iopcode::tablesetelem: return "tablesetelem";
  }
  return "unknown";
}

std::string expr_to_string(const ExprPtr& e) {
  if (!e) return "_";

  switch (e->type) {
    case expr_t::constnum_e: {
      std::ostringstream oss;
      oss << e->numConst;
      return oss.str();
    }
    case expr_t::constbool_e:
      return e->boolConst ? "true" : "false";
    case expr_t::conststring_e:
      // strConst from the scanner already includes surrounding quotes (e.g. "a").
      // For internal strings (e.g. member names) there are no quotes yet.
      if (!e->strConst.empty() && e->strConst.front() == '"' && e->strConst.back() == '"')
        return e->strConst;
      return std::string{"\""} + e->strConst + "\"";
    case expr_t::nil_e:
      return "nil";
    case expr_t::tableitem_e:
      return expr_to_string(e->table) + "[" + expr_to_string(e->index) + "]";
    default:
      if (e->sym && e->sym->name) return e->sym->name;
      if (!e->name.empty()) return e->name;
      return "_";
  }
}

void print_quads(const std::string& path) {
  std::ofstream out(path);
  for (std::size_t i = 0; i < g_quads.size(); ++i) {
    const quad& q = g_quads[i];
    out << i << ": "
        << opcode_to_string(q.op) << ", "
        << expr_to_string(q.arg1) << ", "
        << expr_to_string(q.arg2) << ", "
        << expr_to_string(q.result) << ", ";
    if (q.label.has_value()) out << *q.label;
    else out << "_";
    out << '\n';
  }
}
