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

#ifdef POPTRIE_NO_PADDING
#ifdef POPTRIE_SUCCINCT_64
typedef u64 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcountll(x))
#define SUCCINCT_MAX_NODES 62
#else
typedef u32 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcount(x))
#define SUCCINCT_MAX_NODES 30
#endif

#define SUCCINCT_DESC_PADDING 0
#define SUCCINCT_DESC_ALIGN 8
#else
#ifdef POPTRIE_SUCCINCT_64
typedef u64 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcountll(x))
#define SUCCINCT_MAX_NODES 62
#define SUCCINCT_DESC_PADDING 28
#define SUCCINCT_DESC_ALIGN 64
#else
typedef u32 bm_t;
#define BM_POPCNT(x) ((u32)__builtin_popcount(x))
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
  bm_t has_left;      /* Bit i is 1 if node i has a left child */
  bm_t has_right;     /* Bit i is 1 if node i has a right child */
  bm_t left_is_leaf;  /* Bit i is 1 if node i's left child is a leaf */
  bm_t right_is_leaf; /* Bit i is 1 if node i's right child is a leaf */
  u32 leaf_start;     /* Starting index in the global succinct_leaves array */
#if SUCCINCT_DESC_PADDING > 0
  u8 _padding[SUCCINCT_DESC_PADDING];
#endif
} succinct_trie_desc_t;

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
