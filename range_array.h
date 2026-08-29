#ifndef RANGE_ARRAY_H
#define RANGE_ARRAY_H

#include "poptrie.h"
#include <stdint.h>

void range_array_init(void);

/* Compilation replaces the previously compiled index for that address family.
 * Returns 0 on success and -1 on allocation/value-table failure. */
int range_array_compile4(const rib4_node_t *rib4);
int range_array_compile6(const rib6_node_t *rib6);

uint32_t range_array_lookup4(uint32_t ip);
uint32_t range_array_lookup6(const uint8_t *ip);

uint64_t range_array_mem4(void);
uint64_t range_array_mem6(void);
uint64_t range_array_mem_values(void);

uint32_t range_array_count4(void);
uint32_t range_array_count6(void);
uint32_t range_array_unique_values_count(void);

void range_array_free(void);

#endif // RANGE_ARRAY_H
