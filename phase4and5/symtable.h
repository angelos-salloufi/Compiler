#ifndef SYMTABLE_H
#define SYMTABLE_H

#include "include/ir.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum Types {
  GLOBAL_VAR, /* global variable */
  LOCAL_VAR,  /* local variable */
  FORMAL,     /* formal function argument */
  USERFUNC,   /* user-defined function */
  LIBFUNC     /* library function */
} TYPE;

/* single-linked list to hold the arguments of a function parameters */
typedef struct Arguments {
  char *name;
  struct Arguments *next;
} Argm_func;

/* Represents one symbol table entry */
typedef struct Bindings {
  const char *name;    /* identifier */
  TYPE type;           /* kind of symbol */
  int scope;           /* scope level */
  int isActive;        /* 1 active, 0 inactive */
  unsigned int lineno; /* line of first definition */

  Argm_func *argm; /* linked list of function args */

  /*from old phase 2025 RIP */
  struct Bindings *next;
  struct Bindings *scope_next;

  unsigned space;      /* stores scopespace_t as integer */
  unsigned offset;     /* offset inside that scope space */
  unsigned iaddress;   /* quad address of function start */
  unsigned taddress;   /* target-code address of function start */
  unsigned totalLocals;
  unsigned isTemp;     /* 1 for _tN */
} Binding;

/* used for phase 3 compatability*/
typedef struct SymTable SymTable_T;

SymTable_T *SymTable_init(void);       /* inserts library funcs by default */
void SymTable_destroy(SymTable_T *st); /* optional cleanup */

unsigned int getSymtableLength(SymTable_T *st);

Binding *SymTable_insert(SymTable_T *st, const char *name, TYPE type,
                         unsigned int lineno, int scope, int isActive);

Binding *SymTable_lookup_in_scope(SymTable_T *st, const char *name, int scope,
                                  int onlyActive);

Binding *SymTable_lookup_from(SymTable_T *st, const char *name, int startScope,
                              int onlyActive);

Binding *SymTable_lookup_global(SymTable_T *st, const char *name,
                                int onlyActive);

void SymTable_hide_scope(SymTable_T *st, int scope);

Binding *SymTable_find_userfunc_in_range(SymTable_T *st, int start, int finish);

int SymTable_is_libfunc_name(SymTable_T *st, const char *name);

int SymTable_insert_arg(Binding *functionNode, const char *name);

const char *SymTable_type_to_str(TYPE type);
void SymTable_print_by_scope(SymTable_T *st, FILE *out);

#ifdef __cplusplus
}
#endif

#endif
