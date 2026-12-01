#include "avm.h"

#include <cstdio>
#include <exception>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "Usage: %s <bytecode.abc>\n", argv[0]);
    return 1;
  }

  try {
    AlphaVM vm;
    vm.load_binary(argv[1]);
    vm.run();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "AVM ERROR: %s\n", e.what());
    return 1;
  }

  return 0;
}
