/*
 * hpstrie.c - Hybrid Poptrie/LOUDS-Sparse Implementation.
 */

#include "hpstrie.h"
#include <string.h>

/* HPS-Trie Builder structure */
typedef struct {
  poptrie_node_t *nodes;
  u32 nodes_cap;
  u32 nodes_len;

  poptrie_leaf_t *leaves;
  u32 leaves_cap;
  u32 leaves_len;

  succinct_trie_desc_t *succinct_descs;
  u32 succinct_descs_cap;
  u32 succinct_descs_len;

  poptrie_leaf_t *succinct_leaves;
  u32 succinct_leaves_cap;
  u32 succinct_leaves_len;
} hpstrie_builder_t;

static u32 builder_alloc_nodes(arena_t *a, hpstrie_builder_t *b, u32 count,
                               int *err) {
  if (*err)
    return 0;
  if (count > POPTRIE_DIRECT_INDEX_MASK - b->nodes_len) {
    *err = 1;
    return 0;
  }
  if (b->nodes_len + count > b->nodes_cap) {
    u32 new_cap = b->nodes_cap <= POPTRIE_DIRECT_INDEX_MASK / 2
                      ? b->nodes_cap * 2
                      : POPTRIE_DIRECT_INDEX_MASK;
    if (new_cap < b->nodes_len + count) {
      new_cap = b->nodes_len + count;
    }
    size_t new_bytes;
    if (__builtin_mul_overflow((size_t)new_cap, sizeof(poptrie_node_t),
                               &new_bytes)) {
      *err = 1;
      return 0;
    }
    poptrie_node_t *new_nodes = (poptrie_node_t *)arena_realloc(
        a, b->nodes, sizeof(poptrie_node_t) * b->nodes_cap, new_bytes,
        POPTRIE_NODE_ALIGN);
    if (!new_nodes) {
      *err = 1;
      return 0;
    }
    b->nodes = new_nodes;
    b->nodes_cap = new_cap;
  }
  u32 idx = b->nodes_len;
  b->nodes_len += count;
  return idx;
}

static u32 builder_alloc_leaves(arena_t *a, hpstrie_builder_t *b, u32 count,
                                int *err) {
  if (*err)
    return 0;
  if (count > POPTRIE_DIRECT_INDEX_MASK - b->leaves_len) {
    *err = 1;
    return 0;
  }
  if (b->leaves_len + count > b->leaves_cap) {
    u32 new_cap = b->leaves_cap <= POPTRIE_DIRECT_INDEX_MASK / 2
                      ? b->leaves_cap * 2
                      : POPTRIE_DIRECT_INDEX_MASK;
    if (new_cap < b->leaves_len + count) {
      new_cap = b->leaves_len + count;
    }
    size_t new_bytes;
    if (__builtin_mul_overflow((size_t)new_cap, sizeof(poptrie_leaf_t),
                               &new_bytes)) {
      *err = 1;
      return 0;
    }
    poptrie_leaf_t *new_leaves = (poptrie_leaf_t *)arena_realloc(
        a, b->leaves, sizeof(poptrie_leaf_t) * b->leaves_cap, new_bytes, 8);
    if (!new_leaves) {
      *err = 1;
      return 0;
    }
    b->leaves = new_leaves;
    b->leaves_cap = new_cap;
  }
  u32 idx = b->leaves_len;
  b->leaves_len += count;
  return idx;
}

typedef struct {
  succinct_build_node_t nodes[2 * SUCCINCT_MAX_NODES + 1];
  u32 len;
  u32 internal_count;
  int overflow;
} temp_tree_pool_t;

static succinct_build_node_t *temp_node_new(temp_tree_pool_t *pool) {
  if (pool->len >= 2 * SUCCINCT_MAX_NODES + 1) {
    pool->overflow = 1;
    return NULL;
  }
  succinct_build_node_t *node = &pool->nodes[pool->len++];
  memset(node, 0, sizeof(*node));
  return node;
}

#if HPSTRIE_SUCCINCT_MAX_EXPECTED_STEPS_X256 != 0
static u32 temp_tree_expected_steps_x256(const succinct_build_node_t *node) {
  if (!node || node->is_leaf)
    return 0;
  return 256U + temp_tree_expected_steps_x256(node->left) / 2U +
         temp_tree_expected_steps_x256(node->right) / 2U;
}
#endif

static int temp_tree_is_succinct_candidate(const succinct_build_node_t *node) {
#if HPSTRIE_SUCCINCT_MAX_EXPECTED_STEPS_X256 == 0
  (void)node;
  return 1;
#else
  return temp_tree_expected_steps_x256(node) <=
         HPSTRIE_SUCCINCT_MAX_EXPECTED_STEPS_X256;
#endif
}

/* Helper to build temporary succinct trees */
static succinct_build_node_t *
build_temp_succinct_tree4(temp_tree_pool_t *pool, const rib4_node_t *rib_root,
                          u32 path, u8 path_len, u8 max_depth) {
  succinct_build_node_t *node = temp_node_new(pool);
  if (!node)
    return NULL;

  if (path_len == max_depth) {
    node->is_leaf = 1;
    u32 lpm_val = 0;
    if (rib4_lpm(rib_root, path, path_len, &lpm_val)) {
      node->value = lpm_val;
      node->has_value = 1;
    }
    return node;
  }

  int has_desc = rib4_has_descendants(rib_root, path, path_len);
  if (!has_desc) {
    node->is_leaf = 1;
    u32 lpm_val = 0;
    if (rib4_lpm(rib_root, path, path_len, &lpm_val)) {
      node->value = lpm_val;
      node->has_value = 1;
    }
    return node;
  }

  if (pool->internal_count >= HPSTRIE_SUCCINCT_THRESHOLD) {
    pool->overflow = 1;
    return NULL;
  }
  pool->internal_count++;
  node->is_leaf = 0;
  node->left =
      build_temp_succinct_tree4(pool, rib_root, path, path_len + 1, max_depth);
  node->right = build_temp_succinct_tree4(
      pool, rib_root, path | (1U << (31 - path_len)), path_len + 1, max_depth);

  if (!node->left || !node->right)
    return NULL;

  return node;
}

static void build_hpstrie4_node(arena_t *a, hpstrie_builder_t *b,
                                const rib4_node_t *rib_root, u32 path,
                                u8 path_len, u32 node_idx, int *err) {
  if (*err)
    return;

  u64 vector = 0;
  u64 leafvec = 0;
  u32 next_nodes[64];
  u32 next_leaves[64];
  u32 next_nodes_count = 0;
  u32 next_leaves_count = 0;
  u32 inherited_val = 0;

  rib4_lpm(rib_root, path, path_len, &inherited_val);

  u32 i;
  for (i = 0; i < 64; i++) {
    int rem = 32 - path_len;
    u32 sub_path;
    u8 sub_path_len;

    if (rem >= 6) {
      sub_path = path | ((u32)i << (rem - 6));
      sub_path_len = (u8)(path_len + 6);
    } else {
      sub_path = path | ((u32)(i >> (6 - rem)));
      sub_path_len = 32;
    }

    if (sub_path_len == 32) {
      u32 val = inherited_val;
      if (rib4_lpm(rib_root, sub_path, 32, &val)) {
        leafvec |= (1ULL << i);
        next_leaves[next_leaves_count++] = val;
      }
    } else {
      int has_desc = rib4_has_descendants(rib_root, sub_path, sub_path_len);
      if (has_desc) {
        vector |= (1ULL << i);
        next_nodes[next_nodes_count++] = sub_path;
      } else {
        u32 val = inherited_val;
        if (rib4_lpm(rib_root, sub_path, sub_path_len, &val)) {
          leafvec |= (1ULL << i);
          next_leaves[next_leaves_count++] = val;
        }
      }
    }
  }

  u32 base0 = 0;
  u32 base1 = 0;

  if (next_leaves_count > 0) {
    base0 = builder_alloc_leaves(a, b, next_leaves_count, err);
    if (*err)
      return;
    for (i = 0; i < next_leaves_count; i++) {
      b->leaves[base0 + i] = next_leaves[i];
    }
  }

  if (next_nodes_count > 0) {
    base1 = builder_alloc_nodes(a, b, next_nodes_count, err);
    if (*err)
      return;
  }

  b->nodes[node_idx].vector = vector;
  b->nodes[node_idx].leafvec = leafvec;
  b->nodes[node_idx].base0 = base0;
  b->nodes[node_idx].base1 = base1;

  for (i = 0; i < next_nodes_count; i++) {
    u32 sub_path = next_nodes[i];
    u8 sub_path_len = (u8)(path_len + 6);

    temp_tree_pool_t pool = {0};
    succinct_build_node_t *temp_tree =
        build_temp_succinct_tree4(&pool, rib_root, sub_path, sub_path_len, 32);
    if (!temp_tree && !pool.overflow) {
      *err = 1;
      return;
    }
    if (temp_tree && !temp_tree_is_succinct_candidate(temp_tree)) {
      temp_tree = NULL;
      pool.overflow = 1;
    }

    /* Serialize subtrees that satisfy both the node and expected-cost
     * thresholds. */
    if (temp_tree) {
      /* Mark this slot in the poptrie node as empty, but point base0 to the
       * succinct descriptor */
      b->nodes[base1 + i].vector = 0;
      b->nodes[base1 + i].leafvec = 0;

      u32 desc_idx = serialize_succinct_tree(
          a, &b->succinct_descs, &b->succinct_descs_len, &b->succinct_descs_cap,
          &b->succinct_leaves, &b->succinct_leaves_len, &b->succinct_leaves_cap,
          temp_tree);

      if (desc_idx == 0xFFFFFFFF) {
        *err = 1;
        return;
      }

      b->nodes[base1 + i].base0 = desc_idx;
      b->nodes[base1 + i].base1 = 0xFFFFFFFF; /* Sentinel for succinct child */
    } else {
      build_hpstrie4_node(a, b, rib_root, sub_path, sub_path_len, base1 + i,
                          err);
    }
  }
}

hpstrie4_t *hpstrie4_build(arena_t *a, const rib4_node_t *rib_root, int s) {
  if (!a || s < 0 || s > 24)
    return NULL;

  hpstrie4_t *h = (hpstrie4_t *)arena_alloc(a, sizeof(hpstrie4_t), 8);
  if (!h)
    return NULL;

  h->s = s;
  h->direct = (u32 *)arena_alloc(a, (1ULL << s) * sizeof(u32), 8);
  if (!h->direct)
    return NULL;

  hpstrie_builder_t b;
  b.nodes_cap = 1024;
  b.nodes = (poptrie_node_t *)arena_alloc(
      a, sizeof(poptrie_node_t) * b.nodes_cap, POPTRIE_NODE_ALIGN);
  b.nodes_len = 0;

  b.leaves_len = 0;
  b.succinct_leaves_len = 0;
  b.succinct_descs_len = 0;

  b.leaves_cap = 1024;
  b.leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.leaves_cap, 8);
  b.succinct_leaves_cap = 1024;
  b.succinct_leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.succinct_leaves_cap, 8);
  b.succinct_descs_cap = 256;
  b.succinct_descs = (succinct_trie_desc_t *)arena_alloc(
      a, sizeof(succinct_trie_desc_t) * b.succinct_descs_cap,
      SUCCINCT_DESC_ALIGN);

  if (!b.nodes || !b.leaves || !b.succinct_leaves || !b.succinct_descs)
    return NULL;

  int err = 0;
  int have_direct_leaf = 0;
  u32 last_direct_value = 0;
  u32 last_direct_index = 0;
  u32 i;
  for (i = 0; i < (1U << s); i++) {
    u32 path = s == 0 ? 0 : i << (32 - s);
    int has_desc = rib4_has_descendants(rib_root, path, (u8)s);

    if (has_desc) {
      temp_tree_pool_t pool = {0};
      succinct_build_node_t *temp_tree =
          build_temp_succinct_tree4(&pool, rib_root, path, (u8)s, 32);
      if (!temp_tree && !pool.overflow)
        return NULL;
      if (temp_tree && !temp_tree_is_succinct_candidate(temp_tree)) {
        temp_tree = NULL;
        pool.overflow = 1;
      }

      if (temp_tree) {
        u32 desc_idx = serialize_succinct_tree(
            a, &b.succinct_descs, &b.succinct_descs_len, &b.succinct_descs_cap,
            &b.succinct_leaves, &b.succinct_leaves_len, &b.succinct_leaves_cap,
            temp_tree);
        if (desc_idx == 0xFFFFFFFF) {
          return NULL;
        }
        h->direct[i] = POPTRIE_DIRECT_SUCCINCT | desc_idx;
      } else {
        u32 node_idx = builder_alloc_nodes(a, &b, 1, &err);
        if (err)
          return NULL;
        h->direct[i] = POPTRIE_DIRECT_NODE | node_idx;
        build_hpstrie4_node(a, &b, rib_root, path, (u8)s, node_idx, &err);
        if (err)
          return NULL;
      }
    } else {
      u32 lpm_val = 0;
      if (rib4_lpm(rib_root, path, (u8)s, &lpm_val)) {
        if (!POPTRIE_INDEX_ONLY_VAL && lpm_val <= POPTRIE_DIRECT_INDEX_MASK) {
          h->direct[i] = lpm_val;
        } else {
          if (!have_direct_leaf || last_direct_value != lpm_val) {
            last_direct_index = builder_alloc_leaves(a, &b, 1, &err);
            if (err)
              return NULL;
            b.leaves[last_direct_index] = lpm_val;
            last_direct_value = lpm_val;
            have_direct_leaf = 1;
          }
          h->direct[i] = POPTRIE_DIRECT_LEAF | last_direct_index;
        }
      } else {
        h->direct[i] = POPTRIE_DIRECT_NO_MATCH;
      }
    }
  }

  h->nodes = b.nodes;
  h->nodes_len = b.nodes_len;
  h->leaves = b.leaves;
  h->leaves_len = b.leaves_len;
  h->succinct_descs = b.succinct_descs;
  h->succinct_descs_len = b.succinct_descs_len;
  h->succinct_leaves = b.succinct_leaves;
  h->succinct_leaves_len = b.succinct_leaves_len;

  return h;
}

int hpstrie4_lookup_ex(const hpstrie4_t *p, u32 addr, poptrie_leaf_t *value) {
  if (!p || !value)
    return 0;
  u32 dir_idx = (p->s == 0) ? 0 : (addr >> (32 - p->s));
  u32 entry = p->direct[dir_idx];
  u32 node_idx;

  if (entry == POPTRIE_DIRECT_NO_MATCH)
    return 0;

  u32 entry_type = entry & POPTRIE_DIRECT_TYPE_MASK;
  if (entry_type == 0) {
    *value = entry;
    return 1;
  }
  if (entry_type == POPTRIE_DIRECT_LEAF) {
    u32 leaf_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
    *value = !POPTRIE_INDEX_ONLY_VAL ? p->leaves[leaf_idx] : leaf_idx;
    return 1;
  }

  addr <<= p->s;

  /* If it's a succinct trie directly from the direct table */
  if (entry_type == POPTRIE_DIRECT_SUCCINCT) {
    u32 desc_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
    u32 succinct_value;
    if (!succinct_trie4_lookup_fast(p->succinct_descs, p->succinct_leaves,
                                    desc_idx, addr, &succinct_value))
      return 0;
    *value = !POPTRIE_INDEX_ONLY_VAL ? succinct_value
                                     : p->leaves_len + succinct_value;
    return 1;
  }

  node_idx = entry & POPTRIE_DIRECT_INDEX_MASK;

  while (1) {
    const poptrie_node_t *node = &p->nodes[node_idx];

    /* If it's a pointer to a succinct trie */
    if (node->base1 == UINT32_MAX) {
      u32 desc_idx = node->base0;
      u32 succinct_value;
      if (!succinct_trie4_lookup_fast(p->succinct_descs, p->succinct_leaves,
                                      desc_idx, addr, &succinct_value))
        return 0;
      *value = !POPTRIE_INDEX_ONLY_VAL ? succinct_value
                                       : p->leaves_len + succinct_value;
      return 1;
    }

    u32 chunk = addr >> 26;
    addr <<= 6;
    u64 bit = 1ULL << chunk;

    if (node->vector & bit) {
      u32 offset = (u32)__builtin_popcountll(node->vector & (bit - 1));
      node_idx = node->base1 + offset;
    } else if (node->leafvec & bit) {
      u32 offset = (u32)__builtin_popcountll(node->leafvec & (bit - 1));
      *value = !POPTRIE_INDEX_ONLY_VAL ? p->leaves[node->base0 + offset]
                                       : (node->base0 + offset);
      return 1;
    } else {
      return 0;
    }
  }
}

poptrie_leaf_t hpstrie4_lookup(const hpstrie4_t *p, u32 addr) {
  poptrie_leaf_t value;
  return hpstrie4_lookup_ex(p, addr, &value)
             ? value
             : (!POPTRIE_INDEX_ONLY_VAL ? 0 : POPTRIE_DIRECT_NO_MATCH);
}

/*
 * IPv6 HPS-Trie Build
 */

static succinct_build_node_t *
build_temp_succinct_tree6(temp_tree_pool_t *pool, const rib6_node_t *rib_root,
                          const u8 *path, u8 path_len, u8 max_depth) {
  succinct_build_node_t *node = temp_node_new(pool);
  if (!node)
    return NULL;

  if (path_len == max_depth) {
    node->is_leaf = 1;
    u32 lpm_val = 0;
    if (rib6_lpm(rib_root, path, path_len, &lpm_val)) {
      node->value = lpm_val;
      node->has_value = 1;
    }
    return node;
  }

  int has_desc = rib6_has_descendants(rib_root, path, path_len);
  if (!has_desc) {
    node->is_leaf = 1;
    u32 lpm_val = 0;
    if (rib6_lpm(rib_root, path, path_len, &lpm_val)) {
      node->value = lpm_val;
      node->has_value = 1;
    }
    return node;
  }

  if (pool->internal_count >= HPSTRIE_SUCCINCT_THRESHOLD) {
    pool->overflow = 1;
    return NULL;
  }
  pool->internal_count++;
  node->is_leaf = 0;

  u8 path_left[16];
  u8 path_right[16];
  memcpy(path_left, path, 16);
  memcpy(path_right, path, 16);

  int byte_idx = path_len >> 3;
  int bit_idx = path_len & 7;

  path_left[byte_idx] &= (u8)(~(1U << (7 - bit_idx)));
  path_right[byte_idx] |= (1 << (7 - bit_idx));

  node->left = build_temp_succinct_tree6(pool, rib_root, path_left,
                                         path_len + 1, max_depth);
  node->right = build_temp_succinct_tree6(pool, rib_root, path_right,
                                          path_len + 1, max_depth);

  if (!node->left || !node->right)
    return NULL;

  return node;
}

static void build_hpstrie6_node(arena_t *a, hpstrie_builder_t *b,
                                const rib6_node_t *rib_root, const u8 *path,
                                u8 path_len, u32 node_idx, int *err) {
  if (*err)
    return;

  u64 vector = 0;
  u64 leafvec = 0;
  u8 next_nodes[64][16];
  u32 next_leaves[64];
  u32 next_nodes_count = 0;
  u32 next_leaves_count = 0;
  u32 inherited_val = 0;

  rib6_lpm(rib_root, path, path_len, &inherited_val);

  u32 i;
  for (i = 0; i < 64; i++) {
    u8 sub_path[16];
    memcpy(sub_path, path, 16);

    int bit_offset = path_len;
    int j;
    for (j = 0; j < 6; j++) {
      if (bit_offset + j < 128) {
        int byte_idx = (bit_offset + j) >> 3;
        int bit_idx = (bit_offset + j) & 7;
        int bit_val = (i >> (5 - j)) & 1;
        if (bit_val) {
          sub_path[byte_idx] |= (1 << (7 - bit_idx));
        } else {
          sub_path[byte_idx] &= (u8)(~(1U << (7 - bit_idx)));
        }
      }
    }

    u8 sub_path_len = (u8)((path_len + 6 <= 128) ? (path_len + 6) : 128);

    if (sub_path_len == 128) {
      u32 val = inherited_val;
      if (rib6_lpm(rib_root, sub_path, 128, &val)) {
        leafvec |= (1ULL << i);
        next_leaves[next_leaves_count++] = val;
      }
    } else {
      int has_desc = rib6_has_descendants(rib_root, sub_path, sub_path_len);
      if (has_desc) {
        vector |= (1ULL << i);
        memcpy(next_nodes[next_nodes_count++], sub_path, 16);
      } else {
        u32 val = inherited_val;
        if (rib6_lpm(rib_root, sub_path, sub_path_len, &val)) {
          leafvec |= (1ULL << i);
          next_leaves[next_leaves_count++] = val;
        }
      }
    }
  }

  u32 base0 = 0;
  u32 base1 = 0;

  if (next_leaves_count > 0) {
    base0 = builder_alloc_leaves(a, b, next_leaves_count, err);
    if (*err)
      return;
    for (i = 0; i < next_leaves_count; i++) {
      b->leaves[base0 + i] = next_leaves[i];
    }
  }

  if (next_nodes_count > 0) {
    base1 = builder_alloc_nodes(a, b, next_nodes_count, err);
    if (*err)
      return;
  }

  b->nodes[node_idx].vector = vector;
  b->nodes[node_idx].leafvec = leafvec;
  b->nodes[node_idx].base0 = base0;
  b->nodes[node_idx].base1 = base1;

  for (i = 0; i < next_nodes_count; i++) {
    const u8 *sub_path = next_nodes[i];
    u8 sub_path_len = (u8)((path_len + 6 <= 128) ? (path_len + 6) : 128);

    temp_tree_pool_t pool = {0};
    succinct_build_node_t *temp_tree =
        build_temp_succinct_tree6(&pool, rib_root, sub_path, sub_path_len, 128);
    if (!temp_tree && !pool.overflow) {
      *err = 1;
      return;
    }
    if (temp_tree && !temp_tree_is_succinct_candidate(temp_tree)) {
      temp_tree = NULL;
      pool.overflow = 1;
    }

    if (temp_tree) {
      b->nodes[base1 + i].vector = 0;
      b->nodes[base1 + i].leafvec = 0;

      u32 desc_idx = serialize_succinct_tree(
          a, &b->succinct_descs, &b->succinct_descs_len, &b->succinct_descs_cap,
          &b->succinct_leaves, &b->succinct_leaves_len, &b->succinct_leaves_cap,
          temp_tree);

      if (desc_idx == 0xFFFFFFFF) {
        *err = 1;
        return;
      }

      b->nodes[base1 + i].base0 = desc_idx;
      b->nodes[base1 + i].base1 = 0xFFFFFFFF;
    } else {
      build_hpstrie6_node(a, b, rib_root, sub_path, sub_path_len, base1 + i,
                          err);
    }
  }
}

hpstrie6_t *hpstrie6_build(arena_t *a, const rib6_node_t *rib_root, int s) {
  if (!a || s < 0 || s > 24)
    return NULL;

  hpstrie6_t *h = (hpstrie6_t *)arena_alloc(a, sizeof(hpstrie6_t), 8);
  if (!h)
    return NULL;

  h->s = s;
  h->direct = (u32 *)arena_alloc(a, (1ULL << s) * sizeof(u32), 8);
  if (!h->direct)
    return NULL;

  hpstrie_builder_t b;
  b.nodes_cap = 1024;
  b.nodes = (poptrie_node_t *)arena_alloc(
      a, sizeof(poptrie_node_t) * b.nodes_cap, POPTRIE_NODE_ALIGN);
  b.nodes_len = 0;

  b.leaves_len = 0;
  b.succinct_leaves_len = 0;
  b.succinct_descs_len = 0;

  b.leaves_cap = 1024;
  b.leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.leaves_cap, 8);
  b.succinct_leaves_cap = 1024;
  b.succinct_leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.succinct_leaves_cap, 8);
  b.succinct_descs_cap = 256;
  b.succinct_descs = (succinct_trie_desc_t *)arena_alloc(
      a, sizeof(succinct_trie_desc_t) * b.succinct_descs_cap,
      SUCCINCT_DESC_ALIGN);

  if (!b.nodes || !b.leaves || !b.succinct_leaves || !b.succinct_descs)
    return NULL;

  int err = 0;
  int have_direct_leaf = 0;
  u32 last_direct_value = 0;
  u32 last_direct_index = 0;
  u32 i;
  for (i = 0; i < (1U << s); i++) {
    u8 path[16];
    memset(path, 0, 16);

    int bit;
    for (bit = 0; bit < s; bit++) {
      int val = (i >> (s - 1 - bit)) & 1;
      if (val) {
        path[bit >> 3] |= (1 << (7 - (bit & 7)));
      }
    }

    int has_desc = rib6_has_descendants(rib_root, path, (u8)s);

    if (has_desc) {
      temp_tree_pool_t pool = {0};
      succinct_build_node_t *temp_tree =
          build_temp_succinct_tree6(&pool, rib_root, path, (u8)s, 128);
      if (!temp_tree && !pool.overflow)
        return NULL;
      if (temp_tree && !temp_tree_is_succinct_candidate(temp_tree)) {
        temp_tree = NULL;
        pool.overflow = 1;
      }

      if (temp_tree) {
        u32 desc_idx = serialize_succinct_tree(
            a, &b.succinct_descs, &b.succinct_descs_len, &b.succinct_descs_cap,
            &b.succinct_leaves, &b.succinct_leaves_len, &b.succinct_leaves_cap,
            temp_tree);
        if (desc_idx == 0xFFFFFFFF) {
          return NULL;
        }
        h->direct[i] = POPTRIE_DIRECT_SUCCINCT | desc_idx;
      } else {
        u32 node_idx = builder_alloc_nodes(a, &b, 1, &err);
        if (err)
          return NULL;
        h->direct[i] = POPTRIE_DIRECT_NODE | node_idx;
        build_hpstrie6_node(a, &b, rib_root, path, (u8)s, node_idx, &err);
        if (err)
          return NULL;
      }
    } else {
      u32 lpm_val = 0;
      if (rib6_lpm(rib_root, path, (u8)s, &lpm_val)) {
        if (!POPTRIE_INDEX_ONLY_VAL && lpm_val <= POPTRIE_DIRECT_INDEX_MASK) {
          h->direct[i] = lpm_val;
        } else {
          if (!have_direct_leaf || last_direct_value != lpm_val) {
            last_direct_index = builder_alloc_leaves(a, &b, 1, &err);
            if (err)
              return NULL;
            b.leaves[last_direct_index] = lpm_val;
            last_direct_value = lpm_val;
            have_direct_leaf = 1;
          }
          h->direct[i] = POPTRIE_DIRECT_LEAF | last_direct_index;
        }
      } else {
        h->direct[i] = POPTRIE_DIRECT_NO_MATCH;
      }
    }
  }

  h->nodes = b.nodes;
  h->nodes_len = b.nodes_len;
  h->leaves = b.leaves;
  h->leaves_len = b.leaves_len;
  h->succinct_descs = b.succinct_descs;
  h->succinct_descs_len = b.succinct_descs_len;
  h->succinct_leaves = b.succinct_leaves;
  h->succinct_leaves_len = b.succinct_leaves_len;

  return h;
}

static inline u32 hpstrie6_direct_index(const u8 *ip, int bits) {
  if (bits == 0)
    return 0;
  u32 first_24 = ((u32)ip[0] << 16) | ((u32)ip[1] << 8) | (u32)ip[2];
  return first_24 >> (24 - (u32)bits);
}

static inline u32 hpstrie6_chunk(const u8 *ip, u32 bit_offset) {
  u32 byte_idx = bit_offset >> 3;
  u32 bit_idx = bit_offset & 7U;
  u32 val = (u32)ip[byte_idx] << 8;
  if (byte_idx + 1 < 16)
    val |= ip[byte_idx + 1];
  return (val >> (10U - bit_idx)) & 0x3fU;
}

int hpstrie6_lookup_ex(const hpstrie6_t *p, const u8 *ip,
                       poptrie_leaf_t *value) {
  if (!p || !ip || !value)
    return 0;
  u32 dir_idx = hpstrie6_direct_index(ip, p->s);
  u32 entry;
  u32 bit_offset;

  entry = p->direct[dir_idx];

  if (entry == POPTRIE_DIRECT_NO_MATCH)
    return 0;

  u32 entry_type = entry & POPTRIE_DIRECT_TYPE_MASK;
  if (entry_type == 0) {
    *value = entry;
    return 1;
  }
  if (entry_type == POPTRIE_DIRECT_LEAF) {
    u32 leaf_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
    *value = !POPTRIE_INDEX_ONLY_VAL ? p->leaves[leaf_idx] : leaf_idx;
    return 1;
  }

  bit_offset = (u32)p->s;

  if (entry_type == POPTRIE_DIRECT_SUCCINCT) {
    u32 desc_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
    u32 succinct_value;
    if (!succinct_trie6_lookup_fast(p->succinct_descs, p->succinct_leaves,
                                    desc_idx, ip, bit_offset, &succinct_value))
      return 0;
    *value = !POPTRIE_INDEX_ONLY_VAL ? succinct_value
                                     : p->leaves_len + succinct_value;
    return 1;
  }

  u32 node_idx = entry & POPTRIE_DIRECT_INDEX_MASK;

  while (1) {
    const poptrie_node_t *node = &p->nodes[node_idx];

    if (node->base1 == UINT32_MAX) {
      u32 desc_idx = node->base0;
      u32 succinct_value;
      if (!succinct_trie6_lookup_fast(p->succinct_descs, p->succinct_leaves,
                                      desc_idx, ip, bit_offset,
                                      &succinct_value))
        return 0;
      *value = !POPTRIE_INDEX_ONLY_VAL ? succinct_value
                                       : p->leaves_len + succinct_value;
      return 1;
    }

    u32 chunk = hpstrie6_chunk(ip, bit_offset);
    bit_offset += 6;
    u64 bit = 1ULL << chunk;

    if (node->vector & bit) {
      u32 offset = (u32)__builtin_popcountll(node->vector & (bit - 1));
      node_idx = node->base1 + offset;
    } else if (node->leafvec & bit) {
      u32 offset = (u32)__builtin_popcountll(node->leafvec & (bit - 1));
      *value = !POPTRIE_INDEX_ONLY_VAL ? p->leaves[node->base0 + offset]
                                       : (node->base0 + offset);
      return 1;
    } else {
      return 0;
    }
  }
}

poptrie_leaf_t hpstrie6_lookup(const hpstrie6_t *p, const u8 *ip) {
  poptrie_leaf_t value;
  return hpstrie6_lookup_ex(p, ip, &value)
             ? value
             : (!POPTRIE_INDEX_ONLY_VAL ? 0 : POPTRIE_DIRECT_NO_MATCH);
}
