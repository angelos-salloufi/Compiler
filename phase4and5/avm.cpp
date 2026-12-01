#include "avm.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

static constexpr double PI = 3.141592653589793238462643383279502884;

bool valid_opcode(std::uint32_t x) {
  return x <= static_cast<std::uint32_t>(vmopcode::nop_v);
}

bool valid_vmarg_type(std::uint32_t x) {
  return x <= static_cast<std::uint32_t>(vmarg_t::noarg_a);
}

std::uint32_t read_u32(std::ifstream& in) {
  std::uint32_t value = 0;
  in.read(reinterpret_cast<char*>(&value), sizeof(value));
  if (!in) throw std::runtime_error("truncated binary while reading uint32");
  return value;
}

double read_double(std::ifstream& in) {
  double value = 0.0;
  in.read(reinterpret_cast<char*>(&value), sizeof(value));
  if (!in) throw std::runtime_error("truncated binary while reading double");
  return value;
}

std::string read_string(std::ifstream& in) {
  const std::uint32_t size = read_u32(in);
  std::string value(size, '\0');
  if (size != 0) {
    in.read(&value[0], static_cast<std::streamsize>(size));
    if (!in) throw std::runtime_error("truncated binary while reading string");
  }
  return value;
}

vmarg read_vmarg(std::ifstream& in) {
  const std::uint32_t rawType = read_u32(in);
  const std::uint32_t rawVal = read_u32(in);
  if (!valid_vmarg_type(rawType))
    throw std::runtime_error("bad bytecode operand type");

  vmarg arg;
  arg.type = static_cast<vmarg_t>(rawType);
  arg.val = rawVal;
  return arg;
}

std::string trim_copy(const std::string& s) {
  const std::size_t begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return "";
  const std::size_t end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}

double degrees_to_radians(double deg) {
  return deg * PI / 180.0;
}

} // namespace

AlphaVM::AlphaVM() {
  avm_registerlibfunc("print", &AlphaVM::lib_print);
  avm_registerlibfunc("input", &AlphaVM::lib_input);
  avm_registerlibfunc("objectmemberkeys", &AlphaVM::lib_objectmemberkeys);
  avm_registerlibfunc("objecttotalmembers", &AlphaVM::lib_objecttotalmembers);
  avm_registerlibfunc("objectcopy", &AlphaVM::lib_objectcopy);
  avm_registerlibfunc("totalarguments", &AlphaVM::lib_totalarguments);
  avm_registerlibfunc("argument", &AlphaVM::lib_argument);
  avm_registerlibfunc("typeof", &AlphaVM::lib_typeof);
  avm_registerlibfunc("strtonum", &AlphaVM::lib_strtonum);
  avm_registerlibfunc("sqrt", &AlphaVM::lib_sqrt);
  avm_registerlibfunc("cos", &AlphaVM::lib_cos);
  avm_registerlibfunc("sin", &AlphaVM::lib_sin);
  reset_runtime();
}

AlphaVM::~AlphaVM() {
  clear_runtime_cells();
}

void AlphaVM::load_binary(const std::string& path) {
  clear_runtime_cells();

  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open bytecode file: " + path);

  const std::uint32_t magic = read_u32(in);
  if (magic != AVM_BINARY_MAGIC)
    throw std::runtime_error("bad bytecode magic number");

  totalGlobals = read_u32(in);
  if (totalGlobals >= AVM_STACKSIZE)
    throw std::runtime_error("too many globals for AVM stack");

  stringConsts.clear();
  const std::uint32_t strings = read_u32(in);
  for (std::uint32_t i = 0; i < strings; ++i)
    stringConsts.push_back(read_string(in));

  numConsts.clear();
  const std::uint32_t numbers = read_u32(in);
  for (std::uint32_t i = 0; i < numbers; ++i)
    numConsts.push_back(read_double(in));

  userFuncs.clear();
  const std::uint32_t users = read_u32(in);
  for (std::uint32_t i = 0; i < users; ++i) {
    userfunc f;
    f.address = read_u32(in);
    f.localSize = read_u32(in);
    f.id = read_string(in);
    userFuncs.push_back(f);
  }

  libFuncs.clear();
  const std::uint32_t libs = read_u32(in);
  for (std::uint32_t i = 0; i < libs; ++i)
    libFuncs.push_back(read_string(in));

  code.clear();
  const std::uint32_t instructions = read_u32(in);
  for (std::uint32_t i = 0; i < instructions; ++i) {
    instruction instr;
    const std::uint32_t rawOpcode = read_u32(in);
    if (!valid_opcode(rawOpcode))
      throw std::runtime_error("bad bytecode opcode");
    instr.opcode = static_cast<vmopcode>(rawOpcode);
    instr.result = read_vmarg(in);
    instr.arg1 = read_vmarg(in);
    instr.arg2 = read_vmarg(in);
    instr.srcLine = read_u32(in);
    code.push_back(instr);
  }
  codeSize = static_cast<unsigned>(code.size());

  validate_loaded_program();
  reset_runtime();
}

void AlphaVM::reset_runtime() {
  for (avm_memcell& cell : stack)
    avm_memcellclear(&cell);
  avm_memcellclear(&retval);
  avm_memcellclear(&ax);
  avm_memcellclear(&bx);
  avm_memcellclear(&cx);

  pc = 0;
  currLine = 0;
  totalActuals = 0;
  executionFinished = false;
  top = AVM_STACKSIZE - 1 - totalGlobals;
  topsp = top;
  stackBaseTop = top;
}

void AlphaVM::clear_runtime_cells() {
  for (avm_memcell& cell : stack)
    avm_memcellclear(&cell);
  avm_memcellclear(&retval);
  avm_memcellclear(&ax);
  avm_memcellclear(&bx);
  avm_memcellclear(&cx);
}

void AlphaVM::validate_loaded_program() const {
  auto validate_arg = [&](const vmarg& arg) {
    switch (arg.type) {
      case vmarg_t::number_a:
        if (arg.val >= numConsts.size())
          throw std::runtime_error("number constant operand out of range");
        break;
      case vmarg_t::string_a:
        if (arg.val >= stringConsts.size())
          throw std::runtime_error("string constant operand out of range");
        break;
      case vmarg_t::userfunc_a:
        if (arg.val >= userFuncs.size())
          throw std::runtime_error("user function operand out of range");
        break;
      case vmarg_t::libfunc_a:
        if (arg.val >= libFuncs.size())
          throw std::runtime_error("library function operand out of range");
        break;
      case vmarg_t::label_a:
        if (arg.val > codeSize)
          throw std::runtime_error("label operand out of range");
        break;
      case vmarg_t::global_a:
        if (arg.val >= totalGlobals)
          throw std::runtime_error("global operand out of range");
        break;
      case vmarg_t::formal_a:
      case vmarg_t::local_a:
      case vmarg_t::bool_a:
      case vmarg_t::nil_a:
      case vmarg_t::retval_a:
      case vmarg_t::noarg_a:
        break;
    }
  };

  for (const userfunc& f : userFuncs) {
    if (f.address >= codeSize)
      throw std::runtime_error("user function address out of range");
  }

  for (const instruction& instr : code) {
    validate_arg(instr.result);
    validate_arg(instr.arg1);
    validate_arg(instr.arg2);
  }
}

void AlphaVM::run() {
  while (!executionFinished)
    execute_cycle();
}

void AlphaVM::execute_cycle() {
  if (executionFinished) return;
  if (pc == codeSize) {
    executionFinished = true;
    return;
  }
  if (pc > codeSize)
    avm_error("program counter out of range");

  const unsigned oldPC = pc;
  const instruction& instr = code[pc];
  if (instr.srcLine != 0) currLine = instr.srcLine;

  switch (instr.opcode) {
    case vmopcode::assign_v: execute_assign(instr); break;
    case vmopcode::add_v:
    case vmopcode::sub_v:
    case vmopcode::mul_v:
    case vmopcode::div_v:
    case vmopcode::mod_v: execute_arithmetic(instr); break;
    case vmopcode::jump_v: execute_jump(instr); break;
    case vmopcode::jeq_v:
    case vmopcode::jne_v:
    case vmopcode::jle_v:
    case vmopcode::jge_v:
    case vmopcode::jlt_v:
    case vmopcode::jgt_v: execute_relational(instr); break;
    case vmopcode::call_v: execute_call(instr); break;
    case vmopcode::pusharg_v: execute_pusharg(instr); break;
    case vmopcode::funcenter_v: execute_funcenter(instr); break;
    case vmopcode::funcexit_v: execute_funcexit(instr); break;
    case vmopcode::newtable_v: execute_newtable(instr); break;
    case vmopcode::tablegetelem_v: execute_tablegetelem(instr); break;
    case vmopcode::tablesetelem_v: execute_tablesetelem(instr); break;
    case vmopcode::nop_v: execute_nop(instr); break;
  }

  if (!executionFinished && pc == oldPC)
    ++pc;
}

AlphaVM::avm_memcell* AlphaVM::avm_translate_operand(const vmarg& arg,
                                                     avm_memcell* reg) {
  switch (arg.type) {
    case vmarg_t::global_a: {
      if (arg.val >= totalGlobals)
        avm_error("global operand out of range at offset " + std::to_string(arg.val));
      return &stack[AVM_STACKSIZE - 1 - arg.val];
    }
    case vmarg_t::local_a: {
      if (arg.val > topsp)
        avm_error("local operand underflows activation record");
      const unsigned index = topsp - arg.val;
      if (index <= top || index >= AVM_STACKSIZE)
        avm_error("local operand out of active local range at offset " +
                  std::to_string(arg.val));
      return &stack[index];
    }
    case vmarg_t::formal_a: {
      const unsigned actuals = avm_get_envvalue(topsp + AVM_NUMACTUALS_OFFSET);
      if (arg.val >= actuals)
        avm_error("formal operand out of range; function called with too few arguments");
      const unsigned index = topsp + AVM_STACKENV_SIZE + 1 + arg.val;
      if (index >= AVM_STACKSIZE)
        avm_error("formal operand stack index out of range");
      return &stack[index];
    }
    case vmarg_t::retval_a:
      return &retval;
    case vmarg_t::number_a:
      if (!reg) avm_error("missing register for number operand");
      if (arg.val >= numConsts.size()) avm_error("number constant out of range");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::number_m;
      reg->numVal = numConsts[arg.val];
      return reg;
    case vmarg_t::string_a:
      if (!reg) avm_error("missing register for string operand");
      if (arg.val >= stringConsts.size()) avm_error("string constant out of range");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::string_m;
      reg->strVal = stringConsts[arg.val];
      return reg;
    case vmarg_t::bool_a:
      if (!reg) avm_error("missing register for bool operand");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::bool_m;
      reg->boolVal = arg.val != 0;
      return reg;
    case vmarg_t::nil_a:
      if (!reg) avm_error("missing register for nil operand");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::nil_m;
      return reg;
    case vmarg_t::userfunc_a:
      if (!reg) avm_error("missing register for user function operand");
      if (arg.val >= userFuncs.size()) avm_error("user function out of range");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::userfunc_m;
      reg->funcVal = arg.val;
      return reg;
    case vmarg_t::libfunc_a:
      if (!reg) avm_error("missing register for library function operand");
      if (arg.val >= libFuncs.size()) avm_error("library function out of range");
      avm_memcellclear(reg);
      reg->type = avm_memcell_t::libfunc_m;
      reg->libfuncVal = libFuncs[arg.val];
      return reg;
    case vmarg_t::label_a:
    case vmarg_t::noarg_a:
      avm_error("invalid operand translation for type " +
                std::to_string(static_cast<unsigned>(arg.type)) +
                " value " + std::to_string(arg.val));
  }

  avm_error("unknown operand type");
}

AlphaVM::avm_memcell* AlphaVM::translate_lvalue(const vmarg& arg) {
  switch (arg.type) {
    case vmarg_t::global_a:
    case vmarg_t::local_a:
    case vmarg_t::formal_a:
    case vmarg_t::retval_a:
      return avm_translate_operand(arg, &ax);
    default:
      avm_error("expected assignable operand");
  }
}

AlphaVM::avm_memcell AlphaVM::value_from_operand(const vmarg& arg,
                                                 avm_memcell* reg) {
  avm_memcell* cell = avm_translate_operand(arg, reg);
  return cell ? *cell : avm_memcell{};
}

void AlphaVM::avm_memcellclear(avm_memcell* cell) {
  if (!cell) return;
  if (cell->type == avm_memcell_t::table_m && cell->tableVal)
    avm_tabledecrefcounter(cell->tableVal);

  cell->type = avm_memcell_t::undef_m;
  cell->numVal = 0.0;
  cell->boolVal = false;
  cell->funcVal = 0;
  cell->strVal.clear();
  cell->libfuncVal.clear();
  cell->tableVal = nullptr;
}

void AlphaVM::avm_assign(avm_memcell* lv, const avm_memcell* rv) {
  if (!lv || !rv) return;
  if (lv == rv) return;

  if (rv->type == avm_memcell_t::table_m && rv->tableVal)
    avm_tableincrefcounter(rv->tableVal);

  avm_memcellclear(lv);
  lv->type = rv->type;
  lv->numVal = rv->numVal;
  lv->boolVal = rv->boolVal;
  lv->funcVal = rv->funcVal;
  lv->strVal = rv->strVal;
  lv->libfuncVal = rv->libfuncVal;
  lv->tableVal = rv->tableVal;
}

void AlphaVM::execute_assign(const instruction& instr) {
  avm_memcell* lhs = translate_lvalue(instr.result);
  avm_memcell* rhs = avm_translate_operand(instr.arg1, &bx);
  avm_assign(lhs, rhs);
}

void AlphaVM::execute_arithmetic(const instruction& instr) {
  avm_memcell* lhs = translate_lvalue(instr.result);
  avm_memcell* left = avm_translate_operand(instr.arg1, &ax);
  avm_memcell* right = avm_translate_operand(instr.arg2, &bx);

  if (left->type != avm_memcell_t::number_m ||
      right->type != avm_memcell_t::number_m)
    avm_error("arithmetic operands must be numbers");

  double result = 0.0;
  switch (instr.opcode) {
    case vmopcode::add_v: result = left->numVal + right->numVal; break;
    case vmopcode::sub_v: result = left->numVal - right->numVal; break;
    case vmopcode::mul_v: result = left->numVal * right->numVal; break;
    case vmopcode::div_v:
      if (right->numVal == 0.0) avm_error("division by zero");
      result = left->numVal / right->numVal;
      break;
    case vmopcode::mod_v:
      if (right->numVal == 0.0) avm_error("modulo by zero");
      result = std::fmod(left->numVal, right->numVal);
      break;
    default:
      avm_error("non-arithmetic opcode in arithmetic executor");
  }

  avm_memcell out;
  out.type = avm_memcell_t::number_m;
  out.numVal = result;
  avm_assign(lhs, &out);
}

void AlphaVM::execute_jump(const instruction& instr) {
  if (instr.result.type != vmarg_t::label_a)
    avm_error("jump without label result");
  set_pc_to_label(instr.result.val);
}

void AlphaVM::execute_relational(const instruction& instr) {
  if (instr.result.type != vmarg_t::label_a)
    avm_error("relational instruction without label result");

  avm_memcell* left = avm_translate_operand(instr.arg1, &ax);
  avm_memcell* right = avm_translate_operand(instr.arg2, &bx);

  bool result = false;
  switch (instr.opcode) {
    case vmopcode::jeq_v:
      result = equality_result(*left, *right);
      break;
    case vmopcode::jne_v:
      result = !equality_result(*left, *right);
      break;
    case vmopcode::jle_v:
    case vmopcode::jge_v:
    case vmopcode::jlt_v:
    case vmopcode::jgt_v:
      if (left->type != avm_memcell_t::number_m ||
          right->type != avm_memcell_t::number_m)
        avm_error("ordering comparison operands must be numbers");
      if (instr.opcode == vmopcode::jle_v) result = left->numVal <= right->numVal;
      if (instr.opcode == vmopcode::jge_v) result = left->numVal >= right->numVal;
      if (instr.opcode == vmopcode::jlt_v) result = left->numVal < right->numVal;
      if (instr.opcode == vmopcode::jgt_v) result = left->numVal > right->numVal;
      break;
    default:
      avm_error("non-relational opcode in relational executor");
  }

  if (result)
    set_pc_to_label(instr.result.val);
}

void AlphaVM::execute_pusharg(const instruction& instr) {
  avm_memcell* arg = avm_translate_operand(instr.arg1, &ax);
  stack_overflow_check();
  avm_assign(&stack[top], arg);
  ++totalActuals;
  --top;
}

void AlphaVM::execute_call(const instruction& instr) {
  avm_memcell callee = value_from_operand(instr.arg1, &ax);
  if (callee.type != avm_memcell_t::userfunc_m &&
      callee.type != avm_memcell_t::libfunc_m)
    avm_error("attempt to call non-function value");

  avm_callsaveenvironment();

  if (callee.type == avm_memcell_t::userfunc_m) {
    if (callee.funcVal >= userFuncs.size())
      avm_error("user function index out of range");
    if (userFuncs[callee.funcVal].address >= codeSize)
      avm_error("user function address out of range");
    set_pc_to_label(userFuncs[callee.funcVal].address);
    return;
  }

  avm_calllibfunc(callee.libfuncVal);
}

void AlphaVM::execute_funcenter(const instruction& instr) {
  avm_memcell* func = avm_translate_operand(instr.result, &ax);
  if (func->type != avm_memcell_t::userfunc_m)
    avm_error("funcenter without user function");
  if (func->funcVal >= userFuncs.size())
    avm_error("funcenter function out of range");

  const userfunc& uf = userFuncs[func->funcVal];
  if (uf.address != pc)
    avm_error("funcenter address mismatch");

  totalActuals = 0;
  topsp = top;
  if (uf.localSize > top + 1)
    avm_error("stack overflow while allocating function locals");

  for (unsigned i = 0; i < uf.localSize; ++i)
    avm_memcellclear(&stack[topsp - i]);
  top -= uf.localSize;
}

void AlphaVM::execute_funcexit(const instruction&) {
  const unsigned oldTop = top;
  const unsigned restoredTop = avm_get_envvalue(topsp + AVM_SAVEDTOP_OFFSET);
  const unsigned restoredPc = avm_get_envvalue(topsp + AVM_SAVEDPC_OFFSET);
  const unsigned restoredTopsp = avm_get_envvalue(topsp + AVM_SAVEDTOPSP_OFFSET);

  top = restoredTop;
  pc = restoredPc;
  topsp = restoredTopsp;

  for (unsigned i = oldTop + 1; i <= top && i < AVM_STACKSIZE; ++i)
    avm_memcellclear(&stack[i]);
}

void AlphaVM::execute_newtable(const instruction& instr) {
  avm_memcell* lhs = translate_lvalue(instr.result);
  avm_memcell tableCell;
  tableCell.type = avm_memcell_t::table_m;
  tableCell.tableVal = avm_tablenew();
  avm_assign(lhs, &tableCell);
}

void AlphaVM::execute_tablegetelem(const instruction& instr) {
  avm_memcell* lhs = translate_lvalue(instr.result);
  avm_memcell* table = avm_translate_operand(instr.arg1, &ax);
  avm_memcell* index = avm_translate_operand(instr.arg2, &bx);

  if (table->type != avm_memcell_t::table_m || !table->tableVal)
    avm_error("tablegetelem on non-table value");

  avm_memcell* value = avm_tablegetelem(table->tableVal, index);
  if (!value) {
    avm_memcell nilCell;
    nilCell.type = avm_memcell_t::nil_m;
    avm_assign(lhs, &nilCell);
  } else {
    avm_memcell tmp;
    avm_assign(&tmp, value);
    avm_assign(lhs, &tmp);
    avm_memcellclear(&tmp);
  }
}

void AlphaVM::execute_tablesetelem(const instruction& instr) {
  avm_memcell* table = avm_translate_operand(instr.result, &ax);
  avm_memcell* index = avm_translate_operand(instr.arg1, &bx);
  avm_memcell* value = avm_translate_operand(instr.arg2, &cx);

  if (table->type != avm_memcell_t::table_m || !table->tableVal)
    avm_error("tablesetelem on non-table value");

  avm_tablesetelem(table->tableVal, index, value);
}

void AlphaVM::execute_nop(const instruction&) {}

void AlphaVM::avm_push_envvalue(unsigned val) {
  stack_overflow_check();
  avm_memcell env;
  env.type = avm_memcell_t::number_m;
  env.numVal = static_cast<double>(val);
  avm_assign(&stack[top], &env);
  --top;
}

void AlphaVM::avm_callsaveenvironment() {
  avm_push_envvalue(totalActuals);
  avm_push_envvalue(pc + 1);
  avm_push_envvalue(top + totalActuals + 2);
  avm_push_envvalue(topsp);
}

unsigned AlphaVM::avm_get_envvalue(unsigned i) {
  if (i >= AVM_STACKSIZE)
    avm_error("activation record access out of range");
  if (stack[i].type != avm_memcell_t::number_m)
    avm_error("corrupted activation record environment value");
  if (stack[i].numVal < 0.0)
    avm_error("negative activation record environment value");
  return static_cast<unsigned>(stack[i].numVal);
}

void AlphaVM::set_pc_to_label(unsigned label) {
  if (label > codeSize)
    avm_error("jump target out of range");
  pc = label;
}

void AlphaVM::stack_overflow_check() {
  if (top == 0)
    avm_error("AVM stack overflow");
}

bool AlphaVM::avm_tobool(const avm_memcell& cell) {
  switch (cell.type) {
    case avm_memcell_t::number_m: return cell.numVal != 0.0;
    case avm_memcell_t::string_m: return !cell.strVal.empty();
    case avm_memcell_t::bool_m: return cell.boolVal;
    case avm_memcell_t::table_m:
    case avm_memcell_t::userfunc_m:
    case avm_memcell_t::libfunc_m: return true;
    case avm_memcell_t::nil_m: return false;
    case avm_memcell_t::undef_m:
      avm_error("undefined value used as boolean");
  }
  return false;
}

bool AlphaVM::equality_result(const avm_memcell& lhs, const avm_memcell& rhs) {
  if (lhs.type == avm_memcell_t::undef_m || rhs.type == avm_memcell_t::undef_m)
    avm_error("comparison with undefined value");
  if (lhs.type == avm_memcell_t::nil_m || rhs.type == avm_memcell_t::nil_m)
    return lhs.type == avm_memcell_t::nil_m && rhs.type == avm_memcell_t::nil_m;
  if (lhs.type == avm_memcell_t::bool_m || rhs.type == avm_memcell_t::bool_m)
    return avm_tobool(lhs) == avm_tobool(rhs);
  if (lhs.type != rhs.type)
    avm_error("illegal equality comparison between " +
              type_to_string(lhs.type) + " and " + type_to_string(rhs.type));

  switch (lhs.type) {
    case avm_memcell_t::number_m: return lhs.numVal == rhs.numVal;
    case avm_memcell_t::string_m: return lhs.strVal == rhs.strVal;
    case avm_memcell_t::table_m: return lhs.tableVal == rhs.tableVal;
    case avm_memcell_t::userfunc_m: return lhs.funcVal == rhs.funcVal;
    case avm_memcell_t::libfunc_m: return lhs.libfuncVal == rhs.libfuncVal;
    case avm_memcell_t::bool_m: return lhs.boolVal == rhs.boolVal;
    case avm_memcell_t::nil_m: return true;
    case avm_memcell_t::undef_m: break;
  }
  return false;
}

std::string AlphaVM::type_to_string(avm_memcell_t type) const {
  switch (type) {
    case avm_memcell_t::number_m: return "number";
    case avm_memcell_t::string_m: return "string";
    case avm_memcell_t::bool_m: return "boolean";
    case avm_memcell_t::table_m: return "table";
    case avm_memcell_t::userfunc_m: return "userfunction";
    case avm_memcell_t::libfunc_m: return "libraryfunction";
    case avm_memcell_t::nil_m: return "nil";
    case avm_memcell_t::undef_m: return "undefined";
  }
  return "unknown";
}

std::string AlphaVM::avm_tostring(const avm_memcell& cell) const {
  std::unordered_set<const avm_table*> visiting;
  return cell_to_string_recursive(cell, visiting);
}

std::string AlphaVM::print_number(double value) const {
  if (std::fabs(value) < 0.0005)
    value = 0.0;
  std::ostringstream out;
  out << std::fixed << std::setprecision(3) << value;
  return out.str();
}

std::string AlphaVM::cell_to_string_recursive(
    const avm_memcell& cell,
    std::unordered_set<const avm_table*>& visiting) const {
  switch (cell.type) {
    case avm_memcell_t::number_m: return print_number(cell.numVal);
    case avm_memcell_t::string_m: return cell.strVal;
    case avm_memcell_t::bool_m: return cell.boolVal ? "true" : "false";
    case avm_memcell_t::nil_m: return "nil";
    case avm_memcell_t::undef_m: return "undefined";
    case avm_memcell_t::userfunc_m:
      if (cell.funcVal < userFuncs.size())
        return "user function " + std::to_string(userFuncs[cell.funcVal].address);
      return "user function " + std::to_string(cell.funcVal);
    case avm_memcell_t::libfunc_m:
      return "library function " + cell.libfuncVal;
    case avm_memcell_t::table_m:
      return table_to_string(cell.tableVal, visiting);
  }
  return "unknown";
}

std::string AlphaVM::table_to_string(
    const avm_table* table,
    std::unordered_set<const avm_table*>& visiting) const {
  if (!table) return "[]";
  if (visiting.count(table)) return "<cycle>";
  visiting.insert(table);

  std::vector<std::pair<avm_memcell, avm_memcell>> entries;
  entries.reserve(table->total);
  auto collect = [&entries](const auto& buckets) {
    for (const avm_table_bucket* head : buckets) {
      for (const avm_table_bucket* it = head; it; it = it->next)
        entries.push_back({it->key, it->value});
    }
  };
  collect(table->numIndexed);
  collect(table->strIndexed);

  std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
    if (a.first.type != b.first.type)
      return static_cast<int>(a.first.type) < static_cast<int>(b.first.type);
    if (a.first.type == avm_memcell_t::number_m)
      return a.first.numVal < b.first.numVal;
    return a.first.strVal < b.first.strVal;
  });

  const bool arrayLike = is_array_like(table);
  std::ostringstream out;
  out << "[ ";
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (i) out << ", ";
    if (arrayLike) {
      out << cell_to_string_recursive(entries[i].second, visiting);
    } else {
      out << "{ " << table_key_display(entries[i].first) << " : "
          << cell_to_string_recursive(entries[i].second, visiting) << " }";
    }
  }
  out << " ]";
  visiting.erase(table);
  return out.str();
}

void AlphaVM::avm_error(const std::string& message) {
  executionFinished = true;
  std::ostringstream out;
  out << "line " << currLine << ", pc " << pc << ": " << message;
  throw std::runtime_error(out.str());
}

void AlphaVM::avm_warning(const std::string& message) const {
#ifdef AVM_DEBUG
  std::cerr << "AVM warning";
  if (currLine != 0) std::cerr << " line " << currLine;
  std::cerr << ": " << message << '\n';
#else
  (void)message;
#endif
}

AlphaVM::avm_table* AlphaVM::avm_tablenew() {
  return new avm_table();
}

void AlphaVM::avm_tableincrefcounter(avm_table* table) {
  if (table) ++table->refCounter;
}

void AlphaVM::avm_tabledecrefcounter(avm_table* table) {
  if (!table) return;
  if (table->refCounter == 0) return;
  --table->refCounter;
  if (table->refCounter == 0)
    avm_tabledestroy(table);
}

void AlphaVM::avm_tabledestroy(avm_table* table) {
  if (!table) return;
  auto destroyBuckets = [this](auto& buckets) {
    for (avm_table_bucket*& head : buckets) {
      avm_table_bucket* it = head;
      while (it) {
        avm_table_bucket* next = it->next;
        avm_memcellclear(&it->key);
        avm_memcellclear(&it->value);
        delete it;
        it = next;
      }
      head = nullptr;
    }
  };
  destroyBuckets(table->strIndexed);
  destroyBuckets(table->numIndexed);
  delete table;
}

unsigned AlphaVM::table_bucket_index(const avm_memcell* key) const {
  if (!key) return 0;
  if (key->type == avm_memcell_t::number_m)
    return static_cast<unsigned>(std::hash<double>{}(key->numVal) % AVM_TABLE_HASHSIZE);
  return static_cast<unsigned>(std::hash<std::string>{}(key->strVal) % AVM_TABLE_HASHSIZE);
}

AlphaVM::avm_table_bucket** AlphaVM::table_bucket_array(avm_table* table,
                                                        const avm_memcell* key) {
  if (key->type == avm_memcell_t::number_m)
    return table->numIndexed.data();
  return table->strIndexed.data();
}

const AlphaVM::avm_table_bucket* AlphaVM::table_bucket_array_const(
    const avm_table* table,
    const avm_memcell* key) const {
  const unsigned index = table_bucket_index(key);
  if (key->type == avm_memcell_t::number_m)
    return table->numIndexed[index];
  return table->strIndexed[index];
}

bool AlphaVM::table_keys_equal(const avm_memcell& lhs, const avm_memcell& rhs) const {
  if (lhs.type != rhs.type) return false;
  if (lhs.type == avm_memcell_t::number_m) return lhs.numVal == rhs.numVal;
  if (lhs.type == avm_memcell_t::string_m) return lhs.strVal == rhs.strVal;
  return false;
}

void AlphaVM::validate_table_key(const avm_memcell* key) {
  if (!key) avm_error("null table index");
  if (key->type == avm_memcell_t::undef_m)
    avm_error("undefined value used as table index");
  if (key->type == avm_memcell_t::nil_m)
    avm_error("nil value used as table index");
  if (key->type != avm_memcell_t::number_m &&
      key->type != avm_memcell_t::string_m)
    avm_error("unsupported table index type: " + type_to_string(key->type));
}

AlphaVM::avm_memcell* AlphaVM::avm_tablegetelem(avm_table* table,
                                                const avm_memcell* key) {
  if (!table) return nullptr;
  validate_table_key(key);
  for (avm_table_bucket* it =
           const_cast<avm_table_bucket*>(table_bucket_array_const(table, key));
       it; it = it->next) {
    if (table_keys_equal(it->key, *key))
      return &it->value;
  }
  return nullptr;
}

void AlphaVM::avm_tablesetelem(avm_table* table,
                               const avm_memcell* key,
                               const avm_memcell* value) {
  if (!table) avm_error("tablesetelem on null table");
  validate_table_key(key);
  if (value && value->type == avm_memcell_t::nil_m) {
    avm_tabledelete(table, key);
    return;
  }

  const unsigned index = table_bucket_index(key);
  avm_table_bucket** buckets = table_bucket_array(table, key);
  for (avm_table_bucket* it = buckets[index]; it; it = it->next) {
    if (table_keys_equal(it->key, *key)) {
      avm_assign(&it->value, value);
      return;
    }
  }

  auto* bucket = new avm_table_bucket();
  avm_assign(&bucket->key, key);
  avm_assign(&bucket->value, value);
  bucket->next = buckets[index];
  buckets[index] = bucket;
  ++table->total;
}

void AlphaVM::avm_tabledelete(avm_table* table, const avm_memcell* key) {
  if (!table) return;
  const unsigned index = table_bucket_index(key);
  avm_table_bucket** buckets = table_bucket_array(table, key);
  avm_table_bucket* prev = nullptr;
  avm_table_bucket* it = buckets[index];
  while (it) {
    if (table_keys_equal(it->key, *key)) {
      if (prev) prev->next = it->next;
      else buckets[index] = it->next;
      avm_memcellclear(&it->key);
      avm_memcellclear(&it->value);
      delete it;
      --table->total;
      return;
    }
    prev = it;
    it = it->next;
  }
}

std::string AlphaVM::table_key_display(const avm_memcell& key) const {
  if (key.type == avm_memcell_t::number_m)
    return print_number(key.numVal);
  if (key.type == avm_memcell_t::string_m)
    return key.strVal;
  return "unsupported-key";
}

bool AlphaVM::is_array_like(const avm_table* table) const {
  if (!table) return true;
  for (unsigned i = 0; i < table->total; ++i) {
    avm_memcell key;
    key.type = avm_memcell_t::number_m;
    key.numVal = static_cast<double>(i);
    if (!table_bucket_array_const(table, &key)) return false;
    bool found = false;
    for (const avm_table_bucket* it = table_bucket_array_const(table, &key);
         it; it = it->next) {
      if (table_keys_equal(it->key, key)) {
        found = true;
        break;
      }
    }
    if (!found) return false;
  }
  return true;
}

void AlphaVM::avm_registerlibfunc(const std::string& id, library_func_t f) {
  libraryFuncs[id] = f;
}

void AlphaVM::avm_calllibfunc(const std::string& id) {
  auto it = libraryFuncs.find(id);
  if (it == libraryFuncs.end())
    avm_error("unsupported library function: " + id);

  topsp = top;
  totalActuals = 0;
  avm_memcellclear(&retval);
  (this->*(it->second))();
  if (!executionFinished)
    execute_funcexit(code[pc]);
}

unsigned AlphaVM::avm_totalactuals() const {
  const unsigned index = topsp + AVM_NUMACTUALS_OFFSET;
  if (index >= AVM_STACKSIZE) return 0;
  if (stack[index].type != avm_memcell_t::number_m) return 0;
  return static_cast<unsigned>(stack[index].numVal);
}

AlphaVM::avm_memcell* AlphaVM::avm_getactual(unsigned i) {
  if (i >= avm_totalactuals())
    return nullptr;
  const unsigned index = topsp + AVM_STACKENV_SIZE + 1 + i;
  if (index >= AVM_STACKSIZE)
    return nullptr;
  return &stack[index];
}

unsigned AlphaVM::caller_topsp() const {
  const unsigned index = topsp + AVM_SAVEDTOPSP_OFFSET;
  if (index >= AVM_STACKSIZE) return stackBaseTop;
  if (stack[index].type != avm_memcell_t::number_m) return stackBaseTop;
  return static_cast<unsigned>(stack[index].numVal);
}

unsigned AlphaVM::caller_totalactuals() const {
  const unsigned caller = caller_topsp();
  if (caller == stackBaseTop) return 0;
  const unsigned index = caller + AVM_NUMACTUALS_OFFSET;
  if (index >= AVM_STACKSIZE) return 0;
  if (stack[index].type != avm_memcell_t::number_m) return 0;
  return static_cast<unsigned>(stack[index].numVal);
}

AlphaVM::avm_memcell* AlphaVM::caller_actual(unsigned i) {
  const unsigned caller = caller_topsp();
  if (caller == stackBaseTop) return nullptr;
  if (i >= caller_totalactuals()) return nullptr;
  const unsigned index = caller + AVM_STACKENV_SIZE + 1 + i;
  if (index >= AVM_STACKSIZE) return nullptr;
  return &stack[index];
}

void AlphaVM::lib_print() {
  const unsigned n = avm_totalactuals();
  for (unsigned i = 0; i < n; ++i) {
    avm_memcell* arg = avm_getactual(i);
    if (arg) std::cout << avm_tostring(*arg);
  }
  std::cout.flush();
  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::nil_m;
}

void AlphaVM::lib_input() {
  std::string line;
  avm_memcellclear(&retval);
  if (!std::getline(std::cin, line)) {
    retval.type = avm_memcell_t::nil_m;
    return;
  }

  line = trim_copy(line);
  if (line.size() >= 2 && line.front() == '"' && line.back() == '"') {
    retval.type = avm_memcell_t::string_m;
    retval.strVal = line.substr(1, line.size() - 2);
    return;
  }

  if (line == "true") {
    retval.type = avm_memcell_t::bool_m;
    retval.boolVal = true;
  } else if (line == "false") {
    retval.type = avm_memcell_t::bool_m;
    retval.boolVal = false;
  } else if (line == "nil") {
    retval.type = avm_memcell_t::nil_m;
  } else {
    char* end = nullptr;
    const double n = std::strtod(line.c_str(), &end);
    if (end && *end == '\0' && end != line.c_str()) {
      retval.type = avm_memcell_t::number_m;
      retval.numVal = n;
    } else {
      retval.type = avm_memcell_t::string_m;
      retval.strVal = line;
    }
  }
}

void AlphaVM::lib_objectmemberkeys() {
  if (avm_totalactuals() != 1)
    avm_error("objectmemberkeys expects one table argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::table_m || !arg->tableVal)
    avm_error("objectmemberkeys expects one table argument");

  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::table_m;
  retval.tableVal = avm_tablenew();
  avm_tableincrefcounter(retval.tableVal);

  std::vector<avm_memcell> keys;
  keys.reserve(arg->tableVal->total);
  auto collect = [&keys](const auto& buckets) {
    for (const avm_table_bucket* head : buckets)
      for (const avm_table_bucket* it = head; it; it = it->next)
        keys.push_back(it->key);
  };
  collect(arg->tableVal->numIndexed);
  collect(arg->tableVal->strIndexed);

  std::sort(keys.begin(), keys.end(), [](const avm_memcell& lhs,
                                         const avm_memcell& rhs) {
    if (lhs.type != rhs.type)
      return static_cast<int>(lhs.type) < static_cast<int>(rhs.type);
    if (lhs.type == avm_memcell_t::number_m) return lhs.numVal < rhs.numVal;
    return lhs.strVal < rhs.strVal;
  });

  for (std::size_t i = 0; i < keys.size(); ++i) {
    avm_memcell outIndex;
    outIndex.type = avm_memcell_t::number_m;
    outIndex.numVal = static_cast<double>(i);
    avm_tablesetelem(retval.tableVal, &outIndex, &keys[i]);
  }
}

void AlphaVM::lib_objecttotalmembers() {
  if (avm_totalactuals() != 1)
    avm_error("objecttotalmembers expects one table argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::table_m || !arg->tableVal)
    avm_error("objecttotalmembers expects one table argument");

  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::number_m;
  retval.numVal = static_cast<double>(arg->tableVal->total);
}

void AlphaVM::lib_objectcopy() {
  if (avm_totalactuals() != 1)
    avm_error("objectcopy expects one table argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::table_m || !arg->tableVal)
    avm_error("objectcopy expects one table argument");

  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::table_m;
  retval.tableVal = avm_tablenew();
  avm_tableincrefcounter(retval.tableVal);

  auto copyBuckets = [this](const auto& buckets, avm_table* dst) {
    for (const avm_table_bucket* head : buckets) {
      for (const avm_table_bucket* it = head; it; it = it->next)
        avm_tablesetelem(dst, &it->key, &it->value);
    }
  };
  copyBuckets(arg->tableVal->numIndexed, retval.tableVal);
  copyBuckets(arg->tableVal->strIndexed, retval.tableVal);
}

void AlphaVM::lib_totalarguments() {
  avm_memcellclear(&retval);
  const unsigned caller = caller_topsp();
  if (caller == stackBaseTop) {
    retval.type = avm_memcell_t::nil_m;
    return;
  }
  retval.type = avm_memcell_t::number_m;
  retval.numVal = static_cast<double>(caller_totalactuals());
}

void AlphaVM::lib_argument() {
  if (avm_totalactuals() != 1)
    avm_error("argument expects one numeric argument");
  avm_memcell* indexCell = avm_getactual(0);
  if (!indexCell || indexCell->type != avm_memcell_t::number_m)
    avm_error("argument expects one numeric argument");

  avm_memcellclear(&retval);
  const unsigned caller = caller_topsp();
  if (caller == stackBaseTop) {
    retval.type = avm_memcell_t::nil_m;
    return;
  }

  const double raw = indexCell->numVal;
  if (raw < 0.0 || std::floor(raw) != raw)
    avm_error("argument index must be a non-negative integer");

  avm_memcell* actual = caller_actual(static_cast<unsigned>(raw));
  if (!actual) {
    retval.type = avm_memcell_t::nil_m;
    return;
  }
  avm_assign(&retval, actual);
}

void AlphaVM::lib_typeof() {
  if (avm_totalactuals() != 1)
    avm_error("typeof expects one argument");
  avm_memcell* arg = avm_getactual(0);
  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::string_m;
  retval.strVal = arg ? type_to_string(arg->type) : "undefined";
}

void AlphaVM::lib_strtonum() {
  if (avm_totalactuals() != 1)
    avm_error("strtonum expects one string argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::string_m)
    avm_error("strtonum expects one string argument");

  avm_memcellclear(&retval);
  char* end = nullptr;
  const double n = std::strtod(arg->strVal.c_str(), &end);
  if (end && *end == '\0' && end != arg->strVal.c_str()) {
    retval.type = avm_memcell_t::number_m;
    retval.numVal = n;
  } else {
    retval.type = avm_memcell_t::nil_m;
  }
}

void AlphaVM::lib_sqrt() {
  if (avm_totalactuals() != 1)
    avm_error("sqrt expects one numeric argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::number_m)
    avm_error("sqrt expects one numeric argument");

  avm_memcellclear(&retval);
  if (arg->numVal < 0.0) {
    retval.type = avm_memcell_t::nil_m;
  } else {
    retval.type = avm_memcell_t::number_m;
    retval.numVal = std::sqrt(arg->numVal);
  }
}

void AlphaVM::lib_cos() {
  if (avm_totalactuals() != 1)
    avm_error("cos expects one numeric argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::number_m)
    avm_error("cos expects one numeric argument");

  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::number_m;
  retval.numVal = std::cos(degrees_to_radians(arg->numVal));
  if (std::fabs(retval.numVal) < 1e-12) retval.numVal = 0.0;
}

void AlphaVM::lib_sin() {
  if (avm_totalactuals() != 1)
    avm_error("sin expects one numeric argument");
  avm_memcell* arg = avm_getactual(0);
  if (!arg || arg->type != avm_memcell_t::number_m)
    avm_error("sin expects one numeric argument");

  avm_memcellclear(&retval);
  retval.type = avm_memcell_t::number_m;
  retval.numVal = std::sin(degrees_to_radians(arg->numVal));
  if (std::fabs(retval.numVal) < 1e-12) retval.numVal = 0.0;
}
