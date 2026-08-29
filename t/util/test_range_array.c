#include "range_array.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  arena_t arena;
  arena_init(&arena, NULL, NULL, NULL, 4096);
  range_array_init();

  rib4_node_t *first = NULL;
  rib4_node_t *second = NULL;
  assert(rib4_insert(&arena, &first, 0, 1, 11) == 0);
  assert(range_array_compile4(first) == 0);
  assert(range_array_lookup4(0x00000001U) == 11);
  assert(range_array_lookup4(0x80000000U) == 0);

  assert(rib4_insert(&arena, &second, 0, 1, 22) == 0);
  assert(range_array_compile4(second) == 0);
  assert(range_array_lookup4(0x00000001U) == 22);
  assert(range_array_lookup4(0x80000000U) == 0);
  assert(range_array_count4() == 2);

  rib6_node_t *rib6 = NULL;
  u8 prefix[16] = {0x20, 0x01};
  u8 inside[16] = {0x20, 0x01, 0x0d, 0xb8};
  u8 outside[16] = {0x30, 0x01};
  assert(rib6_insert(&arena, &rib6, prefix, 16, 33) == 0);
  assert(range_array_compile6(rib6) == 0);
  assert(range_array_lookup6(inside) == 33);
  assert(range_array_lookup6(outside) == 0);

  range_array_free();
  arena_destroy(&arena);
  puts("Range-array tests passed!");
  return 0;
}
