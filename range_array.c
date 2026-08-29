#include "range_array.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Unique Values Normalization
 */
#define MAX_UNIQUE_VALUES 4096
static uint32_t unique_values[MAX_UNIQUE_VALUES];
static uint16_t unique_values_count = 0;

static int get_or_create_value_id(uint32_t val, uint16_t *value_id) {
  for (uint16_t i = 0; i < unique_values_count; i++) {
    if (unique_values[i] == val) {
      *value_id = i;
      return 0;
    }
  }
  if (unique_values_count >= MAX_UNIQUE_VALUES) {
    return -1;
  }
  unique_values[unique_values_count] = val;
  *value_id = unique_values_count++;
  return 0;
}

/*
 * Compressed Range Structure Definitions
 */
typedef struct {
  uint32_t start_ip;
  uint16_t value_id;
} __attribute__((packed)) compressed_range4_t;

typedef struct {
  uint8_t start_ip[16];
  uint16_t value_id;
} __attribute__((packed)) compressed_range6_t;

static compressed_range4_t *ranges4 = NULL;
static uint32_t ranges4_len = 0;
static uint32_t ranges4_cap = 0;

static int emit_range4(uint32_t start, uint16_t value_id) {
  if (ranges4_len > 0 && ranges4[ranges4_len - 1].value_id == value_id) {
    return 0;
  }
  if (ranges4_len >= ranges4_cap) {
    if (ranges4_cap > UINT32_MAX / 2)
      return -1;
    uint32_t new_cap = ranges4_cap == 0 ? 1024 : ranges4_cap * 2;
    compressed_range4_t *new_ranges =
        realloc(ranges4, (size_t)new_cap * sizeof(compressed_range4_t));
    if (!new_ranges)
      return -1;
    ranges4 = new_ranges;
    ranges4_cap = new_cap;
  }
  ranges4[ranges4_len].start_ip = start;
  ranges4[ranges4_len].value_id = value_id;
  ranges4_len++;
  return 0;
}

static compressed_range6_t *ranges6 = NULL;
static uint32_t ranges6_len = 0;
static uint32_t ranges6_cap = 0;

static int emit_range6(const uint8_t *start, uint16_t value_id) {
  if (ranges6_len > 0 && ranges6[ranges6_len - 1].value_id == value_id) {
    return 0;
  }
  if (ranges6_len >= ranges6_cap) {
    if (ranges6_cap > UINT32_MAX / 2)
      return -1;
    uint32_t new_cap = ranges6_cap == 0 ? 1024 : ranges6_cap * 2;
    compressed_range6_t *new_ranges =
        realloc(ranges6, (size_t)new_cap * sizeof(compressed_range6_t));
    if (!new_ranges)
      return -1;
    ranges6 = new_ranges;
    ranges6_cap = new_cap;
  }
  memcpy(ranges6[ranges6_len].start_ip, start, 16);
  ranges6[ranges6_len].value_id = value_id;
  ranges6_len++;
  return 0;
}

static int emit_range6_with_depth(const uint8_t *prefix, uint8_t depth,
                                  uint16_t value_id) {
  uint8_t clean_ip[16];
  memcpy(clean_ip, prefix, 16);
  for (int d = depth; d < 128; d++) {
    uint8_t byte_idx = (uint8_t)(d >> 3);
    uint8_t bit_idx = 7 - (d & 7);
    clean_ip[byte_idx] &= (uint8_t)(~(1U << bit_idx));
  }
  return emit_range6(clean_ip, value_id);
}

/*
 * DFS Trie Traversals to Resolve Overlaps and Coalesce Ranges
 */
static int dfs4(const rib4_node_t *node, uint32_t current_prefix, uint8_t depth,
                uint32_t parent_val, uint32_t *last_val) {
  if (!node) {
    if (parent_val != *last_val) {
      uint16_t value_id;
      if (get_or_create_value_id(parent_val, &value_id) != 0 ||
          emit_range4(current_prefix, value_id) != 0)
        return -1;
      *last_val = parent_val;
    }
    return 0;
  }
  uint32_t node_val = node->has_value ? node->value : parent_val;
  if (!node->left && !node->right) {
    if (node_val != *last_val) {
      uint16_t value_id;
      if (get_or_create_value_id(node_val, &value_id) != 0 ||
          emit_range4(current_prefix, value_id) != 0)
        return -1;
      *last_val = node_val;
    }
    return 0;
  }
  uint32_t bit_mask = 1U << (31 - depth);
  if (dfs4(node->left, current_prefix, depth + 1, node_val, last_val) != 0)
    return -1;
  return dfs4(node->right, current_prefix | bit_mask, depth + 1, node_val,
              last_val);
}

static int dfs6(const rib6_node_t *node, uint8_t *current_prefix, uint8_t depth,
                uint32_t parent_val, uint32_t *last_val) {
  if (!node) {
    if (parent_val != *last_val) {
      uint16_t value_id;
      if (get_or_create_value_id(parent_val, &value_id) != 0 ||
          emit_range6_with_depth(current_prefix, depth, value_id) != 0)
        return -1;
      *last_val = parent_val;
    }
    return 0;
  }
  uint32_t node_val = node->has_value ? node->value : parent_val;
  if (!node->left && !node->right) {
    if (node_val != *last_val) {
      uint16_t value_id;
      if (get_or_create_value_id(node_val, &value_id) != 0 ||
          emit_range6_with_depth(current_prefix, depth, value_id) != 0)
        return -1;
      *last_val = node_val;
    }
    return 0;
  }

  uint8_t byte_idx = depth >> 3;
  uint8_t bit_idx = 7 - (depth & 7);
  uint8_t orig_byte = current_prefix[byte_idx];

  current_prefix[byte_idx] = (uint8_t)(orig_byte & ~(1U << bit_idx));
  if (dfs6(node->left, current_prefix, depth + 1, node_val, last_val) != 0) {
    current_prefix[byte_idx] = orig_byte;
    return -1;
  }

  current_prefix[byte_idx] = orig_byte | (1 << bit_idx);
  if (dfs6(node->right, current_prefix, depth + 1, node_val, last_val) != 0) {
    current_prefix[byte_idx] = orig_byte;
    return -1;
  }

  current_prefix[byte_idx] = orig_byte;
  return 0;
}

void range_array_init(void) {
  ranges4_len = 0;
  ranges6_len = 0;
  unique_values_count = 0;
  uint16_t value_id;
  (void)get_or_create_value_id(0, &value_id);
}

int range_array_compile4(const rib4_node_t *rib4) {
  ranges4_len = 0;
  uint32_t last_val4 = 0;
  return dfs4(rib4, 0, 0, 0, &last_val4);
}

int range_array_compile6(const rib6_node_t *rib6) {
  ranges6_len = 0;
  uint32_t last_val6 = 0;
  uint8_t current_prefix6[16] = {0};
  return dfs6(rib6, current_prefix6, 0, 0, &last_val6);
}

/*
 * Binary Search Lookups
 */
uint32_t range_array_lookup4(uint32_t addr) {
  if (ranges4_len == 0)
    return 0;
  int low = 0;
  int high = (int)ranges4_len - 1;
  int ans = -1;
  while (low <= high) {
    int mid = low + (high - low) / 2;
    if (ranges4[mid].start_ip <= addr) {
      ans = mid;
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return ans == -1 ? 0 : unique_values[ranges4[ans].value_id];
}

static inline int compare_ipv6(const uint8_t *a, const uint8_t *b) {
  return memcmp(a, b, 16);
}

uint32_t range_array_lookup6(const uint8_t *ip) {
  if (ranges6_len == 0)
    return 0;
  int low = 0;
  int high = (int)ranges6_len - 1;
  int ans = -1;
  while (low <= high) {
    int mid = low + (high - low) / 2;
    if (compare_ipv6(ranges6[mid].start_ip, ip) <= 0) {
      ans = mid;
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return ans == -1 ? 0 : unique_values[ranges6[ans].value_id];
}

uint64_t range_array_mem4(void) {
  return ranges4_len * sizeof(compressed_range4_t);
}

uint64_t range_array_mem6(void) {
  return ranges6_len * sizeof(compressed_range6_t);
}

uint64_t range_array_mem_values(void) {
  return unique_values_count * sizeof(uint32_t);
}

uint32_t range_array_count4(void) { return ranges4_len; }

uint32_t range_array_count6(void) { return ranges6_len; }

uint32_t range_array_unique_values_count(void) { return unique_values_count; }

void range_array_free(void) {
  free(ranges4);
  ranges4 = NULL;
  ranges4_len = 0;
  ranges4_cap = 0;

  free(ranges6);
  ranges6 = NULL;
  ranges6_len = 0;
  ranges6_cap = 0;

  unique_values_count = 0;
}
