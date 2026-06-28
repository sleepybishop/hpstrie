/*
 * hpstrie.h - Hybrid Poptrie/LOUDS-Sparse data structure (HPS-Trie).
 */

#ifndef HPSTRIE_H
#define HPSTRIE_H

#include "poptrie.h"
#include "sparse_louds.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * IPv4 HPS-Trie
 */
typedef struct {
  u32 *direct;            /* Direct-pointing table (size 2^s) */
  poptrie_node_t *nodes;  /* Array of compressed internal Poptrie nodes */
  poptrie_leaf_t *leaves; /* Array of Poptrie leaf values */
  succinct_trie_desc_t *succinct_descs; /* Array of succinct trie descriptors */
  poptrie_leaf_t *succinct_leaves;      /* Array of succinct trie leaf values */
  u32 nodes_len;
  u32 leaves_len;
  u32 succinct_descs_len;
  u32 succinct_leaves_len;
  int s; /* Direct-pointing table bit length */
} hpstrie4_t;

/*
 * IPv6 HPS-Trie
 */
typedef struct {
  u32 *direct;            /* Direct-pointing table (size 2^s) */
  poptrie_node_t *nodes;  /* Array of compressed internal Poptrie nodes */
  poptrie_leaf_t *leaves; /* Array of Poptrie leaf values */
  succinct_trie_desc_t *succinct_descs; /* Array of succinct trie descriptors */
  poptrie_leaf_t *succinct_leaves;      /* Array of succinct trie leaf values */
  u32 nodes_len;
  u32 leaves_len;
  u32 succinct_descs_len;
  u32 succinct_leaves_len;
  int s; /* Direct-pointing table bit length */
} hpstrie6_t;

/*
 * API
 */
hpstrie4_t *hpstrie4_build(arena_t *a, const rib4_node_t *rib_root, int s);
poptrie_leaf_t hpstrie4_lookup(const hpstrie4_t *p, u32 addr);

hpstrie6_t *hpstrie6_build(arena_t *a, const rib6_node_t *rib_root, int s);
poptrie_leaf_t hpstrie6_lookup(const hpstrie6_t *p, const u8 *ip);

#ifdef __cplusplus
}
#endif

#endif /* HPSTRIE_H */
