#include "symtable.h"

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct SymTable {
  std::deque<std::string> names_pool;
  std::vector<std::unique_ptr<Binding>> bindings;
  std::vector<std::vector<Binding *>> scopes;
  std::unordered_set<std::string> libfuncs;
  unsigned int length = 0;

  const char *intern(const char *s) {
    if (!s)
      return "";
    names_pool.emplace_back(s);
    return names_pool.back().c_str();
  }

  void ensure_scope(int scope) {
    if (scope < 0)
      return;
    if ((size_t)scope >= scopes.size()) {
      scopes.resize((size_t)scope + 1);
    }
  }

  Binding *insert_impl(const char *name, TYPE type, unsigned int lineno,
                       int scope, int isActive) {
    assert(name);
    ensure_scope(scope);

    auto b = std::make_unique<Binding>();
    b->name = intern(name);
    b->type = type;
    b->scope = scope;
    b->isActive = isActive;
    b->lineno = lineno;

    b->argm = nullptr;
    b->next = nullptr;
    b->scope_next = nullptr;

    b->space = 0;
    b->offset = 0;
    b->iaddress = 0;
    b->taddress = 0;
    b->totalLocals = 0;
    b->isTemp = 0;

    Binding *raw = b.get();
    bindings.emplace_back(std::move(b));
    scopes[(size_t)scope].push_back(raw);
    ++length;
    return raw;
  }

  Binding *lookup_in_scope_impl(const char *name, int scope, int onlyActive) {
    if (!name || scope < 0)
      return nullptr;
    if ((size_t)scope >= scopes.size())
      return nullptr;

    auto &vec = scopes[(size_t)scope];
    for (auto it = vec.rbegin(); it != vec.rend(); ++it) {
      Binding *b = *it;
      if (std::strcmp(b->name, name) == 0) {
        if (!onlyActive || b->isActive)
          return b;
      }
    }
    return nullptr;
  }

  void init_libfuncs() {
    const char *names[] = {"print",
                           "input",
                           "objectmemberkeys",
                           "objecttotalmembers",
                           "objectcopy",
                           "totalarguments",
                           "argument",
                           "typeof",
                           "strtonum",
                           "sqrt",
                           "cos",
                           "sin"};
    for (const char *n : names)
      libfuncs.insert(n);

    ensure_scope(0);
    for (const auto &n : libfuncs) {
      insert_impl(n.c_str(), LIBFUNC, 0u, 0, 1);
    }
  }
};

extern "C" {

SymTable_T *SymTable_init(void) {
  auto *st = new SymTable();
  st->init_libfuncs();
  return st;
}

void SymTable_destroy(SymTable_T *st) { delete st; }

unsigned int getSymtableLength(SymTable_T *st) { return st ? st->length : 0u; }

Binding *SymTable_insert(SymTable_T *st, const char *name, TYPE type,
                         unsigned int lineno, int scope, int isActive) {
  if (!st || !name)
    return nullptr;
  return st->insert_impl(name, type, lineno, scope, isActive);
}

Binding *SymTable_lookup_in_scope(SymTable_T *st, const char *name, int scope,
                                  int onlyActive) {
  if (!st)
    return nullptr;
  return st->lookup_in_scope_impl(name, scope, onlyActive);
}

Binding *SymTable_lookup_from(SymTable_T *st, const char *name, int startScope,
                              int onlyActive) {
  if (!st || !name || startScope < 0)
    return nullptr;
  for (int s = startScope; s >= 0; --s) {
    if (Binding *b = st->lookup_in_scope_impl(name, s, onlyActive))
      return b;
  }
  return nullptr;
}

Binding *SymTable_lookup_global(SymTable_T *st, const char *name,
                                int onlyActive) {
  return SymTable_lookup_in_scope(st, name, 0, onlyActive);
}

void SymTable_hide_scope(SymTable_T *st, int scope) {
  if (!st || scope < 0)
    return;
  if ((size_t)scope >= st->scopes.size())
    return;
  for (Binding *b : st->scopes[(size_t)scope])
    b->isActive = 0;
}

Binding *SymTable_find_userfunc_in_range(SymTable_T *st, int start,
                                         int finish) {
  if (!st || start < 0 || finish < 0 || finish < start)
    return nullptr;
  int maxScope = (int)st->scopes.size() - 1;
  if (start > maxScope)
    return nullptr;
  if (finish > maxScope)
    finish = maxScope;

  for (int s = start; s <= finish; ++s) {
    for (Binding *b : st->scopes[(size_t)s]) {
      if (b->isActive && b->type == USERFUNC)
        return b;
    }
  }
  return nullptr;
}

int SymTable_is_libfunc_name(SymTable_T *st, const char *name) {
  if (!st || !name)
    return 0;
  return st->libfuncs.find(name) != st->libfuncs.end();
}

/* argument helpers */
static int arg_exists(Argm_func *head, const char *name) {
  for (Argm_func *it = head; it; it = it->next) {
    if (std::strcmp(it->name, name) == 0)
      return 1;
  }
  return 0;
}

int SymTable_insert_arg(Binding *functionNode, const char *name) {
  if (!functionNode || !name)
    return 0;
  if (functionNode->type != USERFUNC && functionNode->type != LIBFUNC)
    return 0;
  if (arg_exists(functionNode->argm, name))
    return 0;

  auto *node = (Argm_func *)std::calloc(1, sizeof(Argm_func));
  if (!node)
    return 0;
  node->name = ::strdup(name); // ok for Phase 2 (no frees); safe lifetime
  node->next = nullptr;

  if (!functionNode->argm) {
    functionNode->argm = node;
    return 1;
  }
  Argm_func *tail = functionNode->argm;
  while (tail->next)
    tail = tail->next;
  tail->next = node;
  return 1;
}

const char *SymTable_type_to_str(TYPE type) {
  switch (type) {
  case GLOBAL_VAR:
    return "global";
  case LOCAL_VAR:
    return "local";
  case FORMAL:
    return "formal";
  case USERFUNC:
    return "userfunc";
  case LIBFUNC:
    return "libfunc";
  default:
    return "";
  }
}

void SymTable_print_by_scope(SymTable_T *st, FILE *out) {
  if (!st)
    return;
  if (!out)
    out = stdout;

  for (size_t s = 0; s < st->scopes.size(); ++s) {
    const auto &vec = st->scopes[s];
    if (vec.empty())
      continue;

    std::fprintf(out, "----------- Scope %zu -------------\n", s);
    for (Binding *b : vec) {
      std::fprintf(out,
                   "Name: %s, Type: %s, Line: %u, Scope: %d, Space: %u, "
                   "Offset: %u, Temp: %u\n",
                   b->name, SymTable_type_to_str(b->type), b->lineno, b->scope,
                   b->space, b->offset, b->isTemp);
    }
  }
}

} // extern C
