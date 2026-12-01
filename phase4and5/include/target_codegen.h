#pragma once

#include "ir.h"
#include "vm_types.h"

#include <string>
#include <unordered_map>
#include <vector>

class TargetCodeGenerator {
public:
  void generate_all(const std::vector<quad>& quads, unsigned totalGlobals);
  void write_text(const std::string& path) const;
  void write_binary(const std::string& path) const;

  const std::vector<instruction>& get_instructions() const { return instructions; }

private:
  struct incomplete_jump {
    unsigned instrNo;
    unsigned iaddress;
  };

  std::vector<quad> sourceQuads;
  std::vector<instruction> instructions;
  std::vector<double> numConsts;
  std::vector<std::string> stringConsts;
  std::vector<userfunc> userFuncs;
  std::vector<std::string> libFuncs;
  std::unordered_map<const Binding*, unsigned> userFuncIndexBySymbol;
  std::vector<incomplete_jump> incompleteJumps;
  std::vector<std::vector<unsigned>> funcReturnStack;
  std::vector<unsigned> funcSkipJumpStack;
  unsigned currProcessedQuad { 0 };
  unsigned totalGlobals { 0 };

  unsigned nextinstructionlabel() const;
  void emit_instruction(const instruction& t);
  void reset_operand(vmarg* arg) const;
  void make_operand(ExprPtr e, vmarg* arg);
  void make_numberoperand(vmarg* arg, double val);
  void make_booloperand(vmarg* arg, bool val) const;
  void make_retvaloperand(vmarg* arg) const;

  unsigned consts_newnumber(double n);
  unsigned consts_newstring(const std::string& s);
  unsigned libfuncs_newused(const std::string& name);
  unsigned userfuncs_newfunc(Binding* sym);

  void generate_simple(vmopcode op, quad& q);
  void generate_uminus(quad& q);
  void generate_relational(vmopcode op, quad& q);
  void generate_jump(quad& q);
  void generate_param(quad& q);
  void generate_call(quad& q);
  void generate_getretval(quad& q);
  void generate_funcstart(quad& q);
  void generate_return(quad& q);
  void generate_funcend(quad& q);
  void generate_not(quad& q);
  void generate_and(quad& q);
  void generate_or(quad& q);
  void generate_nop(quad& q);

  void patch_incomplete_jumps();
};
