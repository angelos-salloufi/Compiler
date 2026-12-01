#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

typedef struct Bindings Binding;
typedef struct SymTable SymTable_T;

using QuadNo = unsigned;
using LabelList = std::vector<QuadNo>;

// Scope spaces (program vars / function locals / formal args).
enum class scopespace_t {
  program_var,
  function_local,
  formal_arg
};

// i-code operations.
enum class iopcode : std::uint8_t {
  assign,
  add,
  sub,
  mul,
  div_,
  mod,
  uminus,

  and_,
  or_,
  not_,

  if_eq,
  if_noteq,
  if_lesseq,
  if_greatereq,
  if_less,
  if_greater,

  jump,

  call,
  param,
  ret,
  getretval,

  funcstart,
  funcend,

  tablecreate,
  tablegetelem,
  tablesetelem
};

// Expression kinds.
enum class expr_t : std::uint8_t {
  var_e,
  tableitem_e,

  programfunc_e,
  libraryfunc_e,

  arithexpr_e,
  boolexpr_e,
  assignexpr_e,
  newtable_e,

  constnum_e,
  constbool_e,
  conststring_e,
  nil_e
};

struct expr;
using ExprPtr = expr*;

struct expr {
  expr_t type { expr_t::nil_e };

  Binding* sym { nullptr };
  std::string name;

  double numConst { 0.0 };
  bool boolConst { false };
  std::string strConst;

  ExprPtr table { nullptr };
  ExprPtr index { nullptr };

  LabelList truelist;
  LabelList falselist;
};

struct quad {
  iopcode op;
  ExprPtr result { nullptr };
  ExprPtr arg1 { nullptr };
  ExprPtr arg2 { nullptr };
  std::optional<QuadNo> label;
  unsigned line { 0 };
  unsigned taddress { 0 };
};

struct stmt_t {
  LabelList breaklist;
  LabelList continuelist;
};

using ExprList = std::vector<ExprPtr>;

struct IndexedElemInfo {
  ExprPtr key { nullptr };
  ExprPtr value { nullptr };
};

using IndexedList = std::vector<IndexedElemInfo*>;

struct CallSuffixInfo {
  int isMethod { 0 };
  const char* methodName { nullptr };
  ExprList* args { nullptr };
};

// -------------------- Core IR API --------------------
QuadNo nextquad();
const std::vector<quad>& get_quads();

void emit(iopcode op,
          ExprPtr arg1,
          ExprPtr arg2,
          ExprPtr result,
          std::optional<QuadNo> label = std::nullopt,
          unsigned line = 0);

void patchlabel(QuadNo q, QuadNo target);

ExprPtr newexpr(expr_t t);
ExprPtr newexpr_var(const std::string& name, Binding* sym = nullptr);
ExprPtr newexpr_constnum(double v);
ExprPtr newexpr_constbool(bool v);
ExprPtr newexpr_conststring(const std::string& v);
ExprPtr newexpr_nil();
ExprPtr lvalue_expr(Binding* sym);

Binding* newtemp();
ExprPtr newtemp_expr(expr_t t = expr_t::var_e);

bool is_tableitem(ExprPtr e);
ExprPtr emit_iftableitem(ExprPtr e);

scopespace_t currscopespace();
unsigned currscopeoffset();
void incurrscopeoffset();
unsigned programvarsoffset();
unsigned functionlocalsoffset();

void enter_function();
void enter_function_locals();
void exit_function();
void patch_return_jumps(QuadNo target);

void ir_bind_context(SymTable_T* st, int* currentLine = nullptr);
void ir_bind_context(SymTable_T* st, int* currentScope, int* currentLine = nullptr);

std::string opcode_to_string(iopcode op);
std::string expr_to_string(const ExprPtr& e);
void print_quads(const std::string& path);
void reset_ir();

// -------------------- Parser-facing helpers --------------------
bool check_arith(ExprPtr e);
ExprPtr make_arith_expr(iopcode op, ExprPtr lhs, ExprPtr rhs, unsigned line);
ExprPtr make_relop_expr(iopcode relop, ExprPtr lhs, ExprPtr rhs, unsigned line);
// Short-circuit boolean evaluation via truelist/falselist backpatching.
// Split into two phases for Bison mid-rule actions so the short-circuit
// jump is emitted BEFORE the RHS quads.
ExprPtr emit_and_shortcircuit(ExprPtr lhs, unsigned line);
ExprPtr finish_and_expr(ExprPtr lhs_bool, ExprPtr rhs, unsigned line);
ExprPtr emit_or_shortcircuit(ExprPtr lhs, unsigned line);
ExprPtr finish_or_expr(ExprPtr lhs_bool, ExprPtr rhs, unsigned line);
ExprPtr coerce_to_bool(ExprPtr e, unsigned line);
ExprPtr ir_materialize_bool(ExprPtr e, unsigned line);
ExprPtr make_uminus_expr(ExprPtr e, unsigned line);
ExprPtr make_not_expr(ExprPtr e, unsigned line);
ExprPtr make_preinc_expr(ExprPtr lvalue, unsigned line);
ExprPtr make_postinc_expr(ExprPtr lvalue, unsigned line);
ExprPtr make_predec_expr(ExprPtr lvalue, unsigned line);
ExprPtr make_postdec_expr(ExprPtr lvalue, unsigned line);
ExprPtr make_assignexpr(ExprPtr lvalue, ExprPtr value, unsigned line);

ExprList* make_expr_list();
void exprlist_append(ExprList* list, ExprPtr expr);
void exprlist_extend(ExprList* dst, ExprList* src);

IndexedElemInfo* make_indexed_elem(ExprPtr key, ExprPtr value);
IndexedList* make_indexed_list();
void indexedlist_append(IndexedList* list, IndexedElemInfo* elem);
void indexedlist_extend(IndexedList* dst, IndexedList* src);

CallSuffixInfo* make_normcall(ExprList* args);
CallSuffixInfo* make_methodcall(const char* name, ExprList* args);
ExprPtr make_call_expr(ExprPtr callable,
                       ExprList* args,
                       int isMethod = 0,
                       const char* methodName = nullptr,
                       unsigned line = 0);
ExprPtr apply_callsuffix(ExprPtr lvalue, CallSuffixInfo* suffix, unsigned line);

ExprPtr make_objectdef_list(ExprList* elems, unsigned line);
ExprPtr make_objectdef_indexed(IndexedList* elems, unsigned line);

void emit_return_stmt(ExprPtr value, unsigned line);
