/*
 * sparse_louds.h - Bit-Parallel LOUDS-Sparse Succinct Trie module.
 */

#ifndef SPARSE_LOUDS_H
#define SPARSE_LOUDS_H

#include "poptrie.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(POPTRIE_NO_PADDING) || defined(POPTRIE_SUCCINCT_COMPACT)
#ifdef POPTRIE_SUCCINCT_64
typedef u64 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcountll(x))
#define SUCCINCT_BM_BITS 64U
#define SUCCINCT_MAX_NODES 62
#else
typedef u32 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcount(x))
#define SUCCINCT_BM_BITS 32U
#define SUCCINCT_MAX_NODES 30
#endif

#define SUCCINCT_DESC_PADDING 0
#define SUCCINCT_DESC_ALIGN 8
#else
#ifdef POPTRIE_SUCCINCT_64
typedef u64 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcountll(x))
#define SUCCINCT_BM_BITS 64U
#define SUCCINCT_MAX_NODES 62
#define SUCCINCT_DESC_PADDING 28
#define SUCCINCT_DESC_ALIGN 64
#else
typedef u32 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcount(x))
#define SUCCINCT_BM_BITS 32U
#define SUCCINCT_MAX_NODES 30
#define SUCCINCT_DESC_PADDING 12
#define SUCCINCT_DESC_ALIGN 32
#endif

#endif

#ifndef POPTRIE_INDEX_ONLY
#define SUCCINCT_NO_MATCH 0
#else
#define SUCCINCT_NO_MATCH 0xFFFFFFFFU
#endif

/*
 * Bit-Parallel Succinct Trie Descriptor (optionally cache aligned)
 * Represents a succinct binary trie of up to 30 or 64 nodes.
 * Rank operations are constant-time; traversal is bounded by the descriptor's
 * maximum depth.
 */
typedef struct {
  /* Child slots are ordered left, right for each BFS-ordered internal node.
   * Keeping leaf and internal children in separate vectors eliminates the
   * orientation-specific rank sums used by the previous four-bitmap layout. */
  bm_t leaf_slots[2];
  bm_t internal_slots[2];
  u32 leaf_start; /* Starting index in the global succinct_leaves array */
#if SUCCINCT_DESC_PADDING > 0
  u8 _padding[SUCCINCT_DESC_PADDING];
#endif
} succinct_trie_desc_t;

static inline int succinct_slot_test(const bm_t slots[2], u32 slot) {
  return (int)((slots[slot / SUCCINCT_BM_BITS] >> (slot % SUCCINCT_BM_BITS)) &
               (bm_t)1);
}

static inline u32 succinct_slot_rank(const bm_t slots[2], u32 slot) {
  u32 word = slot / SUCCINCT_BM_BITS;
  u32 bit = slot % SUCCINCT_BM_BITS;
  u32 rank = word == 0 ? 0 : BM_POPCNT(slots[0]);
  if (bit != 0) {
    bm_t mask = ((bm_t)1 << bit) - 1;
    rank += BM_POPCNT(slots[word] & mask);
  }
  return rank;
}

/* Unchecked lookup cores for callers that have already validated the trie and
 * output pointers. Keeping these in the header allows the hybrid lookup path
 * to inline succinct traversal without requiring link-time optimization. */
static inline int succinct_trie4_lookup_fast(const succinct_trie_desc_t *descs,
                                             const u32 *leaves, u32 desc_idx,
                                             u32 addr, u32 *value) {
  const succinct_trie_desc_t *desc = &descs[desc_idx];
  u32 curr = 0;

  for (;;) {
    u32 slot = (curr << 1) | (addr >> 31);
    addr <<= 1;

    if (succinct_slot_test(desc->leaf_slots, slot)) {
      u32 leaf_idx =
          desc->leaf_start + succinct_slot_rank(desc->leaf_slots, slot);
      *value = !POPTRIE_INDEX_ONLY_VAL ? leaves[leaf_idx] : leaf_idx;
      return 1;
    }
    if (!succinct_slot_test(desc->internal_slots, slot))
      return 0;
    curr = 1 + succinct_slot_rank(desc->internal_slots, slot);
  }
}

static inline int succinct_trie6_lookup_fast(const succinct_trie_desc_t *descs,
                                             const u32 *leaves, u32 desc_idx,
                                             const u8 *ip, u32 bit_offset,
                                             u32 *value) {
  const succinct_trie_desc_t *desc = &descs[desc_idx];
  u32 curr = 0;

  for (;;) {
    u32 direction = ((u32)ip[bit_offset >> 3] >> (7U - (bit_offset & 7U))) & 1U;
    u32 slot = (curr << 1) | direction;
    bit_offset++;

    if (succinct_slot_test(desc->leaf_slots, slot)) {
      u32 leaf_idx =
          desc->leaf_start + succinct_slot_rank(desc->leaf_slots, slot);
      *value = !POPTRIE_INDEX_ONLY_VAL ? leaves[leaf_idx] : leaf_idx;
      return 1;
    }
    if (!succinct_slot_test(desc->internal_slots, slot))
      return 0;
    curr = 1 + succinct_slot_rank(desc->internal_slots, slot);
  }
}

/*
 * Temporary binary tree structure used for building and serializing succinct
 * tries.
 */
typedef struct succinct_build_node {
  struct succinct_build_node *left;
  struct succinct_build_node *right;
  u32 value;
  u8 is_leaf;
  u8 has_value;
} succinct_build_node_t;

void free_temp_succinct_tree(arena_t *a, succinct_build_node_t *node);
u32 count_temp_internal_nodes(const succinct_build_node_t *node);

/* BFS Serialization. Returns descriptor index, or 0xFFFFFFFF on allocation
 * failure. */
u32 serialize_succinct_tree(arena_t *a, succinct_trie_desc_t **descs,
                            u32 *descs_len, u32 *descs_cap, u32 **leaves,
                            u32 *leaves_len, u32 *leaves_cap,
                            succinct_build_node_t *temp_root);

u32 succinct_trie4_lookup(const succinct_trie_desc_t *descs, const u32 *leaves,
                          u32 desc_idx, u32 addr);
int succinct_trie4_lookup_ex(const succinct_trie_desc_t *descs,
                             const u32 *leaves, u32 desc_idx, u32 addr,
                             u32 *value);

u32 succinct_trie6_lookup(const succinct_trie_desc_t *descs, const u32 *leaves,
                          u32 desc_idx, const u8 *ip, int bit_offset);
int succinct_trie6_lookup_ex(const succinct_trie_desc_t *descs,
                             const u32 *leaves, u32 desc_idx, const u8 *ip,
                             int bit_offset, u32 *value);

#ifdef __cplusplus
}
#endif

#endif /* SPARSE_LOUDS_H */
