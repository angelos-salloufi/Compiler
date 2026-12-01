#pragma once

#include <cstdint>
#include <string>

static constexpr std::uint32_t AVM_BINARY_MAGIC = 340200501u;

enum class vmopcode : std::uint32_t {
  assign_v,
  add_v,
  sub_v,
  mul_v,
  div_v,
  mod_v,

  jeq_v,
  jne_v,
  jle_v,
  jge_v,
  jlt_v,
  jgt_v,

  call_v,
  pusharg_v,
  funcenter_v,
  funcexit_v,

  newtable_v,
  tablegetelem_v,
  tablesetelem_v,

  jump_v,
  nop_v
};

enum class vmarg_t : std::uint32_t {
  label_a,
  global_a,
  formal_a,
  local_a,
  number_a,
  string_a,
  bool_a,
  nil_a,
  userfunc_a,
  libfunc_a,
  retval_a,
  noarg_a
};

struct vmarg {
  vmarg_t type { vmarg_t::noarg_a };
  unsigned val { 0 };
};

struct instruction {
  vmopcode opcode { vmopcode::nop_v };
  vmarg result;
  vmarg arg1;
  vmarg arg2;
  unsigned srcLine { 0 };
};

struct userfunc {
  unsigned address { 0 };
  unsigned localSize { 0 };
  std::string id;
};
