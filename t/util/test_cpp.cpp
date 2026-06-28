/*
 * test_cpp.cpp - C++ compatibility test.
 */

#include "arena.h"
#include "hpstrie.h"
#include "poptrie.h"
#include "sparse_louds.h"
#include <iostream>

int main() {
  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 4096);

  rib4_node_t *rib = rib4_new(&a);
  if (rib) {
    std::cout << "C++ compatibility test passed!" << std::endl;
  }

  arena_destroy(&a);
  return 0;
}
