#include "target_codegen.h"
#include "symtable.h"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {

const char* vmopcode_to_string(vmopcode op) {
  switch (op) {
    case vmopcode::assign_v: return "assign";
    case vmopcode::add_v: return "add";
    case vmopcode::sub_v: return "sub";
    case vmopcode::mul_v: return "mul";
    case vmopcode::div_v: return "div";
    case vmopcode::mod_v: return "mod";
    case vmopcode::jeq_v: return "jeq";
    case vmopcode::jne_v: return "jne";
    case vmopcode::jle_v: return "jle";
    case vmopcode::jge_v: return "jge";
    case vmopcode::jlt_v: return "jlt";
    case vmopcode::jgt_v: return "jgt";
    case vmopcode::call_v: return "call";
    case vmopcode::pusharg_v: return "pusharg";
    case vmopcode::funcenter_v: return "funcenter";
    case vmopcode::funcexit_v: return "funcexit";
    case vmopcode::newtable_v: return "newtable";
    case vmopcode::tablegetelem_v: return "tablegetelem";
    case vmopcode::tablesetelem_v: return "tablesetelem";
    case vmopcode::jump_v: return "jump";
    case vmopcode::nop_v: return "nop";
  }
  return "unknown";
}

const char* vmarg_to_string(vmarg_t type) {
  switch (type) {
    case vmarg_t::label_a: return "label";
    case vmarg_t::global_a: return "global";
    case vmarg_t::formal_a: return "formal";
    case vmarg_t::local_a: return "local";
    case vmarg_t::number_a: return "number";
    case vmarg_t::string_a: return "string";
    case vmarg_t::bool_a: return "bool";
    case vmarg_t::nil_a: return "nil";
    case vmarg_t::userfunc_a: return "userfunc";
    case vmarg_t::libfunc_a: return "libfunc";
    case vmarg_t::retval_a: return "retval";
    case vmarg_t::noarg_a: return "noarg";
  }
  return "unknown";
}

std::string operand_to_string(const vmarg& arg) {
  if (arg.type == vmarg_t::noarg_a) return "()";
  std::ostringstream out;
  out << '(' << vmarg_to_string(arg.type) << ',' << arg.val << ')';
  return out.str();
}

std::string normalize_string_constant(const std::string& s) {
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
    return s.substr(1, s.size() - 2);
  return s;
}

void write_u32(std::ofstream& out, std::uint32_t x) {
  out.write(reinterpret_cast<const char*>(&x), sizeof(x));
}

void write_double(std::ofstream& out, double x) {
  out.write(reinterpret_cast<const char*>(&x), sizeof(x));
}

void write_string(std::ofstream& out, const std::string& s) {
  write_u32(out, static_cast<std::uint32_t>(s.size()));
  out.write(s.data(), static_cast<std::streamsize>(s.size()));
}

void write_vmarg(std::ofstream& out, const vmarg& a) {
  write_u32(out, static_cast<std::uint32_t>(a.type));
  write_u32(out, static_cast<std::uint32_t>(a.val));
}

} // namespace

unsigned TargetCodeGenerator::nextinstructionlabel() const {
  return static_cast<unsigned>(instructions.size());
}

void TargetCodeGenerator::emit_instruction(const instruction& t) {
  instructions.push_back(t);
}

void TargetCodeGenerator::reset_operand(vmarg* arg) const {
  if (!arg) return;
  arg->type = vmarg_t::noarg_a;
  arg->val = 0;
}

void TargetCodeGenerator::make_numberoperand(vmarg* arg, double val) {
  if (!arg) return;
  arg->type = vmarg_t::number_a;
  arg->val = consts_newnumber(val);
}

void TargetCodeGenerator::make_booloperand(vmarg* arg, bool val) const {
  if (!arg) return;
  arg->type = vmarg_t::bool_a;
  arg->val = val ? 1u : 0u;
}

void TargetCodeGenerator::make_retvaloperand(vmarg* arg) const {
  if (!arg) return;
  arg->type = vmarg_t::retval_a;
  arg->val = 0;
}

unsigned TargetCodeGenerator::consts_newnumber(double n) {
  for (unsigned i = 0; i < numConsts.size(); ++i) {
    if (numConsts[i] == n) return i;
  }
  numConsts.push_back(n);
  return static_cast<unsigned>(numConsts.size() - 1);
}

unsigned TargetCodeGenerator::consts_newstring(const std::string& s) {
  const std::string value = normalize_string_constant(s);
  for (unsigned i = 0; i < stringConsts.size(); ++i) {
    if (stringConsts[i] == value) return i;
  }
  stringConsts.push_back(value);
  return static_cast<unsigned>(stringConsts.size() - 1);
}

unsigned TargetCodeGenerator::libfuncs_newused(const std::string& name) {
  for (unsigned i = 0; i < libFuncs.size(); ++i) {
    if (libFuncs[i] == name) return i;
  }
  libFuncs.push_back(name);
  return static_cast<unsigned>(libFuncs.size() - 1);
}

unsigned TargetCodeGenerator::userfuncs_newfunc(Binding* sym) {
  if (!sym)
    throw std::runtime_error("null user function symbol");

  auto it = userFuncIndexBySymbol.find(sym);
  if (it != userFuncIndexBySymbol.end()) {
    userfunc& f = userFuncs[it->second];
    f.address = sym->taddress;
    f.localSize = sym->totalLocals;
    f.id = sym->name ? sym->name : "";
    return it->second;
  }

  userfunc f;
  f.address = sym->taddress;
  f.localSize = sym->totalLocals;
  f.id = sym->name ? sym->name : "";

  const unsigned index = static_cast<unsigned>(userFuncs.size());
  userFuncs.push_back(f);
  userFuncIndexBySymbol.emplace(sym, index);
  return index;
}

void TargetCodeGenerator::make_operand(ExprPtr e, vmarg* arg) {
  if (!arg) return;
  if (!e) {
    reset_operand(arg);
    return;
  }

  switch (e->type) {
    case expr_t::var_e:
    case expr_t::tableitem_e:
    case expr_t::arithexpr_e:
    case expr_t::boolexpr_e:
    case expr_t::assignexpr_e:
    case expr_t::newtable_e:
      if (!e->sym)
        throw std::runtime_error("storage expression without symbol in make_operand");
      if (e->sym->space == static_cast<unsigned>(scopespace_t::program_var))
        arg->type = vmarg_t::global_a;
      else if (e->sym->space == static_cast<unsigned>(scopespace_t::formal_arg))
        arg->type = vmarg_t::formal_a;
      else
        arg->type = vmarg_t::local_a;
      arg->val = e->sym->offset;
      return;

    case expr_t::constnum_e:
      make_numberoperand(arg, e->numConst);
      return;
    case expr_t::conststring_e:
      arg->type = vmarg_t::string_a;
      arg->val = consts_newstring(e->strConst);
      return;
    case expr_t::constbool_e:
      make_booloperand(arg, e->boolConst);
      return;
    case expr_t::nil_e:
      arg->type = vmarg_t::nil_a;
      arg->val = 0;
      return;
    case expr_t::programfunc_e:
      if (!e->sym)
        throw std::runtime_error("program function without symbol in make_operand");
      arg->type = vmarg_t::userfunc_a;
      arg->val = userfuncs_newfunc(e->sym);
      return;
    case expr_t::libraryfunc_e: {
      std::string name;
      if (e->sym && e->sym->name) name = e->sym->name;
      else name = e->name;
      if (name.empty())
        throw std::runtime_error("library function with empty name in make_operand");
      arg->type = vmarg_t::libfunc_a;
      arg->val = libfuncs_newused(name);
      return;
    }
  }

  throw std::runtime_error("unsupported expression type in make_operand");
}

void TargetCodeGenerator::generate_simple(vmopcode op, quad& q) {
  instruction t;
  t.opcode = op;
  t.srcLine = q.line;
  make_operand(q.arg1, &t.arg1);
  make_operand(q.arg2, &t.arg2);
  make_operand(q.result, &t.result);
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_uminus(quad& q) {
  instruction t;
  t.opcode = vmopcode::mul_v;
  t.srcLine = q.line;
  make_operand(q.arg1, &t.arg1);
  make_numberoperand(&t.arg2, -1.0);
  make_operand(q.result, &t.result);
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_relational(vmopcode op, quad& q) {
  instruction t;
  t.opcode = op;
  t.srcLine = q.line;
  make_operand(q.arg1, &t.arg1);
  make_operand(q.arg2, &t.arg2);
  t.result.type = vmarg_t::label_a;

  q.taddress = nextinstructionlabel();
  const unsigned target = q.label.value_or(static_cast<unsigned>(sourceQuads.size()));
  if (target < currProcessedQuad) {
    t.result.val = sourceQuads[target].taddress;
  } else {
    incompleteJumps.push_back({nextinstructionlabel(), target});
  }
  emit_instruction(t);
}

void TargetCodeGenerator::generate_jump(quad& q) {
  instruction t;
  t.opcode = vmopcode::jump_v;
  t.srcLine = q.line;
  reset_operand(&t.arg1);
  reset_operand(&t.arg2);
  t.result.type = vmarg_t::label_a;

  q.taddress = nextinstructionlabel();
  const unsigned target = q.label.value_or(static_cast<unsigned>(sourceQuads.size()));
  if (target < currProcessedQuad) {
    t.result.val = sourceQuads[target].taddress;
  } else {
    incompleteJumps.push_back({nextinstructionlabel(), target});
  }
  emit_instruction(t);
}

void TargetCodeGenerator::generate_param(quad& q) {
  instruction t;
  t.opcode = vmopcode::pusharg_v;
  t.srcLine = q.line;
  make_operand(q.arg1, &t.arg1);
  reset_operand(&t.arg2);
  reset_operand(&t.result);
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_call(quad& q) {
  instruction t;
  t.opcode = vmopcode::call_v;
  t.srcLine = q.line;
  make_operand(q.arg1, &t.arg1);
  reset_operand(&t.arg2);
  reset_operand(&t.result);
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_getretval(quad& q) {
  instruction t;
  t.opcode = vmopcode::assign_v;
  t.srcLine = q.line;
  make_operand(q.result, &t.result);
  make_retvaloperand(&t.arg1);
  reset_operand(&t.arg2);
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_funcstart(quad& q) {
  Binding* f = q.result ? q.result->sym : nullptr;

  instruction skip;
  skip.opcode = vmopcode::jump_v;
  skip.srcLine = q.line;
  skip.result.type = vmarg_t::label_a;
  reset_operand(&skip.arg1);
  reset_operand(&skip.arg2);
  const unsigned skipInstrNo = nextinstructionlabel();
  emit_instruction(skip);
  funcSkipJumpStack.push_back(skipInstrNo);

  if (!f)
    throw std::runtime_error("funcstart quad without function symbol");

  f->taddress = nextinstructionlabel();
  userfuncs_newfunc(f);

  instruction t;
  t.opcode = vmopcode::funcenter_v;
  t.srcLine = 0;
  make_operand(q.result, &t.result);
  reset_operand(&t.arg1);
  reset_operand(&t.arg2);

  q.taddress = f ? f->taddress : nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::generate_return(quad& q) {
  instruction assign;
  assign.opcode = vmopcode::assign_v;
  assign.srcLine = q.line;
  make_retvaloperand(&assign.result);
  make_operand(q.arg1, &assign.arg1);
  reset_operand(&assign.arg2);

  q.taddress = nextinstructionlabel();
  emit_instruction(assign);
}

void TargetCodeGenerator::generate_funcend(quad& q) {
  const unsigned funcExitAddress = nextinstructionlabel();

  instruction t;
  t.opcode = vmopcode::funcexit_v;
  t.srcLine = q.line;
  make_operand(q.result, &t.result);
  reset_operand(&t.arg1);
  reset_operand(&t.arg2);

  q.taddress = funcExitAddress;
  emit_instruction(t);

  if (!funcSkipJumpStack.empty()) {
    const unsigned skipInstrNo = funcSkipJumpStack.back();
    funcSkipJumpStack.pop_back();
    instructions[skipInstrNo].result.type = vmarg_t::label_a;
    instructions[skipInstrNo].result.val = nextinstructionlabel();
  }
}

void TargetCodeGenerator::generate_not(quad& q) {
  (void)q;
  throw std::runtime_error("unexpected NOT quad in target generation");
}

void TargetCodeGenerator::generate_and(quad& q) {
  (void)q;
  throw std::runtime_error("unexpected AND quad in target generation");
}

void TargetCodeGenerator::generate_or(quad& q) {
  (void)q;
  throw std::runtime_error("unexpected OR quad in target generation");
}

void TargetCodeGenerator::generate_nop(quad& q) {
  instruction t;
  t.opcode = vmopcode::nop_v;
  t.srcLine = q.line;
  q.taddress = nextinstructionlabel();
  emit_instruction(t);
}

void TargetCodeGenerator::patch_incomplete_jumps() {
  for (const incomplete_jump& ij : incompleteJumps) {
    if (ij.instrNo >= instructions.size())
      throw std::out_of_range("incomplete jump instruction out of range");
    if (ij.iaddress > sourceQuads.size())
      throw std::out_of_range("incomplete jump target out of range");

    const vmopcode op = instructions[ij.instrNo].opcode;
    if (op != vmopcode::jump_v &&
        op != vmopcode::jeq_v &&
        op != vmopcode::jne_v &&
        op != vmopcode::jle_v &&
        op != vmopcode::jge_v &&
        op != vmopcode::jlt_v &&
        op != vmopcode::jgt_v) {
      throw std::runtime_error("incomplete jump recorded for non-jump instruction");
    }

    instructions[ij.instrNo].result.type = vmarg_t::label_a;
    if (ij.iaddress == sourceQuads.size()) {
      instructions[ij.instrNo].result.val = instructions.size();
    } else {
      instructions[ij.instrNo].result.val = sourceQuads[ij.iaddress].taddress;
    }
  }
}

void TargetCodeGenerator::generate_all(const std::vector<quad>& quads,
                                       unsigned globals) {
  sourceQuads = quads;
  instructions.clear();
  numConsts.clear();
  stringConsts.clear();
  userFuncs.clear();
  libFuncs.clear();
  userFuncIndexBySymbol.clear();
  incompleteJumps.clear();
  funcReturnStack.clear();
  funcSkipJumpStack.clear();
  currProcessedQuad = 0;
  totalGlobals = globals;

  for (currProcessedQuad = 0; currProcessedQuad < sourceQuads.size();
       ++currProcessedQuad) {
    quad& q = sourceQuads[currProcessedQuad];
    switch (q.op) {
      case iopcode::assign: generate_simple(vmopcode::assign_v, q); break;
      case iopcode::add: generate_simple(vmopcode::add_v, q); break;
      case iopcode::sub: generate_simple(vmopcode::sub_v, q); break;
      case iopcode::mul: generate_simple(vmopcode::mul_v, q); break;
      case iopcode::div_: generate_simple(vmopcode::div_v, q); break;
      case iopcode::mod: generate_simple(vmopcode::mod_v, q); break;
      case iopcode::uminus: generate_uminus(q); break;
      case iopcode::and_: generate_and(q); break;
      case iopcode::or_: generate_or(q); break;
      case iopcode::not_: generate_not(q); break;
      case iopcode::if_eq: generate_relational(vmopcode::jeq_v, q); break;
      case iopcode::if_noteq: generate_relational(vmopcode::jne_v, q); break;
      case iopcode::if_lesseq: generate_relational(vmopcode::jle_v, q); break;
      case iopcode::if_greatereq: generate_relational(vmopcode::jge_v, q); break;
      case iopcode::if_less: generate_relational(vmopcode::jlt_v, q); break;
      case iopcode::if_greater: generate_relational(vmopcode::jgt_v, q); break;
      case iopcode::jump: generate_jump(q); break;
      case iopcode::call: generate_call(q); break;
      case iopcode::param: generate_param(q); break;
      case iopcode::ret: generate_return(q); break;
      case iopcode::getretval: generate_getretval(q); break;
      case iopcode::funcstart: generate_funcstart(q); break;
      case iopcode::funcend: generate_funcend(q); break;
      case iopcode::tablecreate: generate_simple(vmopcode::newtable_v, q); break;
      case iopcode::tablegetelem: generate_simple(vmopcode::tablegetelem_v, q); break;
      case iopcode::tablesetelem: generate_simple(vmopcode::tablesetelem_v, q); break;
      default:
        throw std::runtime_error("unsupported quad opcode in target generation");
    }
  }

  patch_incomplete_jumps();
}

void TargetCodeGenerator::write_text(const std::string& path) const {
  std::ofstream out(path);
  if (!out)
    throw std::runtime_error("cannot open target text output: " + path);

  out << "# Alpha target code text\n";
  out << "magic " << AVM_BINARY_MAGIC << '\n';
  out << "total_globals " << totalGlobals << "\n\n";

  out << "strings " << stringConsts.size() << '\n';
  for (unsigned i = 0; i < stringConsts.size(); ++i)
    out << i << ' ' << std::quoted(stringConsts[i]) << '\n';

  out << "\nnumbers " << numConsts.size() << '\n';
  for (unsigned i = 0; i < numConsts.size(); ++i)
    out << i << ' ' << numConsts[i] << '\n';

  out << "\nuserfuncs " << userFuncs.size() << '\n';
  for (unsigned i = 0; i < userFuncs.size(); ++i)
    out << i << " address=" << userFuncs[i].address
        << " locals=" << userFuncs[i].localSize
        << " id=" << userFuncs[i].id << '\n';

  out << "\nlibfuncs " << libFuncs.size() << '\n';
  for (unsigned i = 0; i < libFuncs.size(); ++i)
    out << i << ' ' << libFuncs[i] << '\n';

  out << "\ninstructions " << instructions.size() << '\n';
  for (unsigned i = 0; i < instructions.size(); ++i) {
    const instruction& t = instructions[i];
    out << i << ": " << vmopcode_to_string(t.opcode)
        << " result=" << operand_to_string(t.result)
        << " arg1=" << operand_to_string(t.arg1)
        << " arg2=" << operand_to_string(t.arg2)
        << " line=" << t.srcLine << '\n';
  }
}

void TargetCodeGenerator::write_binary(const std::string& path) const {
  std::ofstream out(path, std::ios::binary);
  if (!out)
    throw std::runtime_error("cannot open target binary output: " + path);

  write_u32(out, AVM_BINARY_MAGIC);
  write_u32(out, totalGlobals);

  write_u32(out, static_cast<std::uint32_t>(stringConsts.size()));
  for (const std::string& s : stringConsts)
    write_string(out, s);

  write_u32(out, static_cast<std::uint32_t>(numConsts.size()));
  for (double n : numConsts)
    write_double(out, n);

  write_u32(out, static_cast<std::uint32_t>(userFuncs.size()));
  for (const userfunc& f : userFuncs) {
    write_u32(out, f.address);
    write_u32(out, f.localSize);
    write_string(out, f.id);
  }

  write_u32(out, static_cast<std::uint32_t>(libFuncs.size()));
  for (const std::string& s : libFuncs)
    write_string(out, s);

  write_u32(out, static_cast<std::uint32_t>(instructions.size()));
  for (const instruction& t : instructions) {
    write_u32(out, static_cast<std::uint32_t>(t.opcode));
    write_vmarg(out, t.result);
    write_vmarg(out, t.arg1);
    write_vmarg(out, t.arg2);
    write_u32(out, t.srcLine);
  }
}
