#pragma once

#include "vm_types.h"

#include <array>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AlphaVM {
public:
  AlphaVM();
  ~AlphaVM();

  void load_binary(const std::string& path);
  void run();

private:
  static constexpr unsigned AVM_STACKSIZE = 4096;
  static constexpr unsigned AVM_TABLE_HASHSIZE = 211;

  static constexpr unsigned AVM_NUMACTUALS_OFFSET = 4;
  static constexpr unsigned AVM_SAVEDPC_OFFSET = 3;
  static constexpr unsigned AVM_SAVEDTOP_OFFSET = 2;
  static constexpr unsigned AVM_SAVEDTOPSP_OFFSET = 1;
  static constexpr unsigned AVM_STACKENV_SIZE = 4;

  enum class avm_memcell_t {
    number_m,
    string_m,
    bool_m,
    table_m,
    userfunc_m,
    libfunc_m,
    nil_m,
    undef_m
  };

  struct avm_table;

  struct avm_memcell {
    avm_memcell_t type { avm_memcell_t::undef_m };
    double numVal { 0.0 };
    bool boolVal { false };
    unsigned funcVal { 0 };
    std::string strVal;
    std::string libfuncVal;
    avm_table* tableVal { nullptr };
  };

  struct avm_table_bucket {
    avm_memcell key;
    avm_memcell value;
    avm_table_bucket* next { nullptr };
  };

  struct avm_table {
    unsigned refCounter { 0 };
    unsigned total { 0 };
    std::array<avm_table_bucket*, AVM_TABLE_HASHSIZE> strIndexed {};
    std::array<avm_table_bucket*, AVM_TABLE_HASHSIZE> numIndexed {};
  };

  using library_func_t = void (AlphaVM::*)();

  unsigned totalGlobals { 0 };
  unsigned codeSize { 0 };
  std::vector<std::string> stringConsts;
  std::vector<double> numConsts;
  std::vector<userfunc> userFuncs;
  std::vector<std::string> libFuncs;
  std::vector<instruction> code;

  std::array<avm_memcell, AVM_STACKSIZE> stack;
  avm_memcell retval;
  avm_memcell ax;
  avm_memcell bx;
  avm_memcell cx;

  unsigned pc { 0 };
  unsigned currLine { 0 };
  unsigned top { 0 };
  unsigned topsp { 0 };
  unsigned totalActuals { 0 };
  unsigned stackBaseTop { 0 };
  bool executionFinished { false };

  std::unordered_map<std::string, library_func_t> libraryFuncs;

  void reset_runtime();
  void clear_runtime_cells();
  void validate_loaded_program() const;

  void execute_cycle();
  void execute_assign(const instruction& instr);
  void execute_arithmetic(const instruction& instr);
  void execute_jump(const instruction& instr);
  void execute_relational(const instruction& instr);
  void execute_call(const instruction& instr);
  void execute_pusharg(const instruction& instr);
  void execute_funcenter(const instruction& instr);
  void execute_funcexit(const instruction& instr);
  void execute_newtable(const instruction& instr);
  void execute_tablegetelem(const instruction& instr);
  void execute_tablesetelem(const instruction& instr);
  void execute_nop(const instruction& instr);

  avm_memcell* avm_translate_operand(const vmarg& arg, avm_memcell* reg);
  avm_memcell* translate_lvalue(const vmarg& arg);
  avm_memcell value_from_operand(const vmarg& arg, avm_memcell* reg);

  void avm_memcellclear(avm_memcell* cell);
  void avm_assign(avm_memcell* lv, const avm_memcell* rv);

  void avm_push_envvalue(unsigned val);
  void avm_callsaveenvironment();
  unsigned avm_get_envvalue(unsigned i);
  void set_pc_to_label(unsigned label);
  void stack_overflow_check();

  bool avm_tobool(const avm_memcell& cell);
  bool equality_result(const avm_memcell& lhs, const avm_memcell& rhs);
  std::string type_to_string(avm_memcell_t type) const;
  std::string avm_tostring(const avm_memcell& cell) const;
  std::string print_number(double value) const;
  std::string cell_to_string_recursive(
      const avm_memcell& cell,
      std::unordered_set<const avm_table*>& visiting) const;
  std::string table_to_string(
      const avm_table* table,
      std::unordered_set<const avm_table*>& visiting) const;

  [[noreturn]] void avm_error(const std::string& message);
  void avm_warning(const std::string& message) const;

  avm_table* avm_tablenew();
  void avm_tableincrefcounter(avm_table* table);
  void avm_tabledecrefcounter(avm_table* table);
  void avm_tabledestroy(avm_table* table);
  avm_memcell* avm_tablegetelem(avm_table* table, const avm_memcell* key);
  void avm_tablesetelem(avm_table* table,
                        const avm_memcell* key,
                        const avm_memcell* value);
  void avm_tabledelete(avm_table* table, const avm_memcell* key);
  unsigned table_bucket_index(const avm_memcell* key) const;
  avm_table_bucket** table_bucket_array(avm_table* table, const avm_memcell* key);
  const avm_table_bucket* table_bucket_array_const(const avm_table* table,
                                                   const avm_memcell* key) const;
  bool table_keys_equal(const avm_memcell& lhs, const avm_memcell& rhs) const;
  void validate_table_key(const avm_memcell* key);
  std::string table_key_display(const avm_memcell& key) const;
  bool is_array_like(const avm_table* table) const;

  void avm_registerlibfunc(const std::string& id, library_func_t f);
  void avm_calllibfunc(const std::string& id);
  unsigned avm_totalactuals() const;
  avm_memcell* avm_getactual(unsigned i);
  unsigned caller_topsp() const;
  unsigned caller_totalactuals() const;
  avm_memcell* caller_actual(unsigned i);

  void lib_print();
  void lib_input();
  void lib_objectmemberkeys();
  void lib_objecttotalmembers();
  void lib_objectcopy();
  void lib_totalarguments();
  void lib_argument();
  void lib_typeof();
  void lib_strtonum();
  void lib_sqrt();
  void lib_cos();
  void lib_sin();
};
