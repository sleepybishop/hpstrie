/*
 * poptrie.c - High-performance pure Poptrie library implementation.
 */

#include "poptrie.h"
#include <string.h>

/* Poptrie Builder structure */
typedef struct {
  poptrie_node_t *nodes;
  u32 nodes_cap;
  u32 nodes_len;

  poptrie_leaf_t *leaves;
  u32 leaves_cap;
  u32 leaves_len;
} poptrie_builder_t;

/* Helper to allocate contiguous internal nodes in the builder */
static u32 builder_alloc_nodes(arena_t *a, poptrie_builder_t *b, u32 count,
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

/* Helper to allocate contiguous leaf nodes in the builder */
static u32 builder_alloc_leaves(arena_t *a, poptrie_builder_t *b, u32 count,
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

/*
 * IPv4 RIB API
 */

rib4_node_t *rib4_new(arena_t *a) {
  return (rib4_node_t *)arena_alloc(a, sizeof(rib4_node_t), 8);
}

int rib4_insert(arena_t *a, rib4_node_t **root, u32 prefix, u8 len, u32 value) {
  if (!a || !root || len > 32)
    return -1;
  rib4_node_t **curr = root;
  u8 i;
  for (i = 0; i < len; i++) {
    if (!*curr) {
      *curr = rib4_new(a);
      if (!*curr)
        return -1;
      (*curr)->prefix = i == 0 ? 0 : prefix & (0xFFFFFFFFU << (32 - i));
      (*curr)->len = i;
    }
    if ((prefix >> (31 - i)) & 1) {
      curr = &((*curr)->right);
    } else {
      curr = &((*curr)->left);
    }
  }
  if (!*curr) {
    *curr = rib4_new(a);
    if (!*curr)
      return -1;
    (*curr)->prefix = len == 0 ? 0 : prefix & (0xFFFFFFFFU << (32 - len));
    (*curr)->len = len;
  }
  (*curr)->has_value = 1;
  (*curr)->value = value;
  return 0;
}

int rib4_delete(rib4_node_t **node, u32 prefix, u8 len) {
  if (!node || len > 32 || !*node || (*node)->len > len)
    return -1;

  if ((*node)->len == len) {
    if (!(*node)->has_value)
      return -1;
    (*node)->has_value = 0;
    if (!(*node)->left && !(*node)->right)
      *node = NULL;
    return 0;
  }

  int bit = (prefix >> (31 - (*node)->len)) & 1;
  int ret;
  if (bit) {
    ret = rib4_delete(&((*node)->right), prefix, len);
  } else {
    ret = rib4_delete(&((*node)->left), prefix, len);
  }
  if (ret == 0 && !(*node)->has_value && !(*node)->left && !(*node)->right)
    *node = NULL;
  return ret;
}

int rib4_lpm(const rib4_node_t *root, u32 addr, u8 max_len, u32 *val) {
  if (max_len > 32 || !val)
    return 0;
  const rib4_node_t *curr = root;
  int found = 0;
  while (curr && curr->len <= max_len) {
    if (curr->has_value) {
      *val = curr->value;
      found = 1;
    }
    if (curr->len == max_len)
      break;
    if ((addr >> (31 - curr->len)) & 1) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return found;
}

int rib4_has_descendants(const rib4_node_t *root, u32 addr, u8 len) {
  if (len > 32)
    return 0;
  const rib4_node_t *curr = root;
  while (curr && curr->len < len) {
    if ((addr >> (31 - curr->len)) & 1) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return (curr != NULL);
}

rib4_node_t *rib4_find_node(const rib4_node_t *root, u32 addr, u8 len) {
  if (len > 32)
    return NULL;
  const rib4_node_t *curr = root;
  while (curr && curr->len < len) {
    if ((addr >> (31 - curr->len)) & 1) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return (curr && curr->len == len) ? (rib4_node_t *)curr : NULL;
}

u32 rib4_count_routes(const rib4_node_t *node) {
  if (!node)
    return 0;
  return (node->has_value ? 1 : 0) + rib4_count_routes(node->left) +
         rib4_count_routes(node->right);
}

/*
 * IPv6 RIB API
 */

rib6_node_t *rib6_new(arena_t *a) {
  return (rib6_node_t *)arena_alloc(a, sizeof(rib6_node_t), 8);
}

int rib6_insert(arena_t *a, rib6_node_t **root, const u8 *prefix, u8 len,
                u32 value) {
  if (!a || !root || !prefix || len > 128)
    return -1;
  rib6_node_t **curr = root;
  u8 i;
  for (i = 0; i < len; i++) {
    if (!*curr) {
      *curr = rib6_new(a);
      if (!*curr)
        return -1;
      u8 j;
      for (j = 0; j < 16; j++) {
        if (j < (i >> 3)) {
          (*curr)->prefix[j] = prefix[j];
        } else if (j == (i >> 3)) {
          (*curr)->prefix[j] = prefix[j] & (0xFF << (8 - (i & 7)));
        } else {
          (*curr)->prefix[j] = 0;
        }
      }
      (*curr)->len = i;
    }
    u8 bit = (prefix[i >> 3] >> (7 - (i & 7))) & 1;
    if (bit) {
      curr = &((*curr)->right);
    } else {
      curr = &((*curr)->left);
    }
  }
  if (!*curr) {
    *curr = rib6_new(a);
    if (!*curr)
      return -1;
    memcpy((*curr)->prefix, prefix, 16);
    if (len < 128) {
      u8 byte = len >> 3;
      u8 bits = len & 7;
      if (bits)
        (*curr)->prefix[byte] &= (u8)(0xFFU << (8 - bits));
      else if (byte < 16)
        (*curr)->prefix[byte] = 0;
      for (u8 j = (u8)(byte + (bits ? 1 : 0)); j < 16; j++)
        (*curr)->prefix[j] = 0;
    }
    (*curr)->len = len;
  }
  (*curr)->has_value = 1;
  (*curr)->value = value;
  return 0;
}

int rib6_delete(rib6_node_t **node, const u8 *prefix, u8 len) {
  if (!node || !prefix || len > 128 || !*node || (*node)->len > len)
    return -1;

  if ((*node)->len == len) {
    if (!(*node)->has_value)
      return -1;
    (*node)->has_value = 0;
    if (!(*node)->left && !(*node)->right)
      *node = NULL;
    return 0;
  }

  u8 bit = (prefix[(*node)->len >> 3] >> (7 - ((*node)->len & 7))) & 1;
  int ret;
  if (bit) {
    ret = rib6_delete(&((*node)->right), prefix, len);
  } else {
    ret = rib6_delete(&((*node)->left), prefix, len);
  }
  if (ret == 0 && !(*node)->has_value && !(*node)->left && !(*node)->right)
    *node = NULL;
  return ret;
}

int rib6_lpm(const rib6_node_t *root, const u8 *addr, u8 max_len, u32 *val) {
  if (!addr || !val || max_len > 128)
    return 0;
  const rib6_node_t *curr = root;
  int found = 0;
  while (curr && curr->len <= max_len) {
    if (curr->has_value) {
      *val = curr->value;
      found = 1;
    }
    if (curr->len == max_len)
      break;
    u8 bit = (addr[curr->len >> 3] >> (7 - (curr->len & 7))) & 1;
    if (bit) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return found;
}

int rib6_has_descendants(const rib6_node_t *root, const u8 *addr, u8 len) {
  if (!addr || len > 128)
    return 0;
  const rib6_node_t *curr = root;
  while (curr && curr->len < len) {
    u8 bit = (addr[curr->len >> 3] >> (7 - (curr->len & 7))) & 1;
    if (bit) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return (curr != NULL);
}

rib6_node_t *rib6_find_node(const rib6_node_t *root, const u8 *addr, u8 len) {
  if (!addr || len > 128)
    return NULL;
  const rib6_node_t *curr = root;
  while (curr && curr->len < len) {
    u8 bit = (addr[curr->len >> 3] >> (7 - (curr->len & 7))) & 1;
    if (bit) {
      curr = curr->right;
    } else {
      curr = curr->left;
    }
  }
  return (curr && curr->len == len) ? (rib6_node_t *)curr : NULL;
}

u32 rib6_count_routes(const rib6_node_t *node) {
  if (!node)
    return 0;
  return (node->has_value ? 1 : 0) + rib6_count_routes(node->left) +
         rib6_count_routes(node->right);
}

/*
 * IPv4 Poptrie Builder
 */

static void build_poptrie4_node(arena_t *a, poptrie_builder_t *b,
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
    build_poptrie4_node(a, b, rib_root, next_nodes[i], (u8)(path_len + 6),
                        base1 + i, err);
  }
}

poptrie4_t *poptrie4_build(arena_t *a, const rib4_node_t *rib_root, int s) {
  if (!a || s < 0 || s > 24)
    return NULL;

  poptrie4_t *p = (poptrie4_t *)arena_alloc(a, sizeof(poptrie4_t), 8);
  if (!p)
    return NULL;

  p->s = s;
  p->direct = (u32 *)arena_alloc(a, (1ULL << s) * sizeof(u32), 8);
  if (!p->direct)
    return NULL;

  poptrie_builder_t b;
  b.nodes_cap = 1024;
  b.nodes = (poptrie_node_t *)arena_alloc(
      a, sizeof(poptrie_node_t) * b.nodes_cap, POPTRIE_NODE_ALIGN);
  b.nodes_len = 0;

  b.leaves_len = 0;
  b.leaves_cap = 1024;
  b.leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.leaves_cap, 8);

  if (!b.nodes || !b.leaves)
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
      u32 node_idx = builder_alloc_nodes(a, &b, 1, &err);
      if (err)
        return NULL;
      p->direct[i] = POPTRIE_DIRECT_NODE | node_idx;
      build_poptrie4_node(a, &b, rib_root, path, (u8)s, node_idx, &err);
      if (err)
        return NULL;
    } else {
      u32 lpm_val = 0;
      if (rib4_lpm(rib_root, path, (u8)s, &lpm_val)) {
        if (!POPTRIE_INDEX_ONLY_VAL && lpm_val <= POPTRIE_DIRECT_INDEX_MASK) {
          p->direct[i] = lpm_val;
        } else {
          if (!have_direct_leaf || last_direct_value != lpm_val) {
            last_direct_index = builder_alloc_leaves(a, &b, 1, &err);
            if (err)
              return NULL;
            b.leaves[last_direct_index] = lpm_val;
            last_direct_value = lpm_val;
            have_direct_leaf = 1;
          }
          p->direct[i] = POPTRIE_DIRECT_LEAF | last_direct_index;
        }
      } else {
        p->direct[i] = POPTRIE_DIRECT_NO_MATCH;
      }
    }
  }

  p->nodes = b.nodes;
  p->nodes_len = b.nodes_len;
  p->leaves = b.leaves;
  p->leaves_len = b.leaves_len;

  return p;
}

int poptrie4_lookup_ex(const poptrie4_t *p, u32 addr, poptrie_leaf_t *value) {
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

  node_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
  addr <<= p->s;

  while (1) {
    const poptrie_node_t *node = &p->nodes[node_idx];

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

poptrie_leaf_t poptrie4_lookup(const poptrie4_t *p, u32 addr) {
  poptrie_leaf_t value;
  return poptrie4_lookup_ex(p, addr, &value)
             ? value
             : (!POPTRIE_INDEX_ONLY_VAL ? 0 : POPTRIE_DIRECT_NO_MATCH);
}

/*
 * IPv6 Poptrie Builder
 */

static void build_poptrie6_node(arena_t *a, poptrie_builder_t *b,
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
    build_poptrie6_node(a, b, rib_root, next_nodes[i], (u8)(path_len + 6),
                        base1 + i, err);
  }
}

poptrie6_t *poptrie6_build(arena_t *a, const rib6_node_t *rib_root, int s) {
  if (!a || s < 0 || s > 24)
    return NULL;

  poptrie6_t *p = (poptrie6_t *)arena_alloc(a, sizeof(poptrie6_t), 8);
  if (!p)
    return NULL;

  p->s = s;
  p->direct = (u32 *)arena_alloc(a, (1ULL << s) * sizeof(u32), 8);
  if (!p->direct)
    return NULL;

  poptrie_builder_t b;
  b.nodes_cap = 1024;
  b.nodes = (poptrie_node_t *)arena_alloc(
      a, sizeof(poptrie_node_t) * b.nodes_cap, POPTRIE_NODE_ALIGN);
  b.nodes_len = 0;

  b.leaves_len = 0;
  b.leaves_cap = 1024;
  b.leaves = (poptrie_leaf_t *)arena_alloc(
      a, sizeof(poptrie_leaf_t) * b.leaves_cap, 8);

  if (!b.nodes || !b.leaves)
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
      u32 node_idx = builder_alloc_nodes(a, &b, 1, &err);
      if (err)
        return NULL;
      p->direct[i] = POPTRIE_DIRECT_NODE | node_idx;
      build_poptrie6_node(a, &b, rib_root, path, (u8)s, node_idx, &err);
      if (err)
        return NULL;
    } else {
      u32 lpm_val = 0;
      if (rib6_lpm(rib_root, path, (u8)s, &lpm_val)) {
        if (!POPTRIE_INDEX_ONLY_VAL && lpm_val <= POPTRIE_DIRECT_INDEX_MASK) {
          p->direct[i] = lpm_val;
        } else {
          if (!have_direct_leaf || last_direct_value != lpm_val) {
            last_direct_index = builder_alloc_leaves(a, &b, 1, &err);
            if (err)
              return NULL;
            b.leaves[last_direct_index] = lpm_val;
            last_direct_value = lpm_val;
            have_direct_leaf = 1;
          }
          p->direct[i] = POPTRIE_DIRECT_LEAF | last_direct_index;
        }
      } else {
        p->direct[i] = POPTRIE_DIRECT_NO_MATCH;
      }
    }
  }

  p->nodes = b.nodes;
  p->nodes_len = b.nodes_len;
  p->leaves = b.leaves;
  p->leaves_len = b.leaves_len;

  return p;
}

int poptrie6_lookup_ex(const poptrie6_t *p, const u8 *ip,
                       poptrie_leaf_t *value) {
  if (!p || !ip || !value)
    return 0;
  u32 dir_idx = (ip[0] << 8) | ip[1];
  u32 entry;
  u32 node_idx;
  u8 padded_ip[18];
  int bit_offset;

  if (p->s != 16) {
    dir_idx = 0;
    int b;
    for (b = 0; b < p->s; b++) {
      int bit = (ip[b >> 3] >> (7 - (b & 7))) & 1;
      if (bit) {
        dir_idx |= (1U << (p->s - 1 - b));
      }
    }
  }

  entry = p->direct[dir_idx];

  memcpy(padded_ip, ip, 16);
  padded_ip[16] = 0;
  padded_ip[17] = 0;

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

  node_idx = entry & POPTRIE_DIRECT_INDEX_MASK;
  bit_offset = p->s;

  while (1) {
    const poptrie_node_t *node = &p->nodes[node_idx];

    int byte_idx = bit_offset >> 3;
    int bit_idx = bit_offset & 7;
    u32 val = (padded_ip[byte_idx] << 8) | padded_ip[byte_idx + 1];
    u32 chunk = (val >> (10 - bit_idx)) & 0x3f;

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

poptrie_leaf_t poptrie6_lookup(const poptrie6_t *p, const u8 *ip) {
  poptrie_leaf_t value;
  return poptrie6_lookup_ex(p, ip, &value)
             ? value
             : (!POPTRIE_INDEX_ONLY_VAL ? 0 : POPTRIE_DIRECT_NO_MATCH);
}
