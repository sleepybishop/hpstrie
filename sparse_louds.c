/*
 * sparse_louds.c - Bit-Parallel LOUDS-Sparse Succinct Trie module.
 */

#include "sparse_louds.h"
#include <string.h>

void free_temp_succinct_tree(arena_t *a, succinct_build_node_t *node) {
  if (!node)
    return;
  free_temp_succinct_tree(a, node->left);
  free_temp_succinct_tree(a, node->right);
  a->free_fn(node, sizeof(succinct_build_node_t), a->user_data);
}

u32 count_temp_internal_nodes(const succinct_build_node_t *node) {
  if (!node || node->is_leaf)
    return 0;
  return 1 + count_temp_internal_nodes(node->left) +
         count_temp_internal_nodes(node->right);
}

static u32 alloc_succinct_leaves(arena_t *a, u32 **leaves, u32 *leaves_len,
                                 u32 *leaves_cap, u32 count, int *err) {
  if (*err)
    return 0;
  if (*leaves_len + count > *leaves_cap) {
    u32 new_cap = *leaves_cap * 2;
    if (new_cap < *leaves_len + count) {
      new_cap = *leaves_len + count;
    }
    u32 *new_leaves = (u32 *)arena_realloc(
        a, *leaves, sizeof(u32) * (*leaves_cap), sizeof(u32) * new_cap, 8);
    if (!new_leaves) {
      *err = 1;
      return 0;
    }
    *leaves = new_leaves;
    *leaves_cap = new_cap;
  }
  u32 idx = *leaves_len;
  *leaves_len += count;
  return idx;
}

static u32 alloc_succinct_desc(arena_t *a, succinct_trie_desc_t **descs,
                               u32 *descs_len, u32 *descs_cap, int *err) {
  if (*err)
    return 0;
  if (*descs_len + 1 > *descs_cap) {
    u32 new_cap = *descs_cap * 2;
    if (new_cap < *descs_len + 1) {
      new_cap = *descs_len + 1;
    }
    succinct_trie_desc_t *new_descs = (succinct_trie_desc_t *)arena_realloc(
        a, *descs, sizeof(succinct_trie_desc_t) * (*descs_cap),
        sizeof(succinct_trie_desc_t) * new_cap, SUCCINCT_DESC_ALIGN);
    if (!new_descs) {
      *err = 1;
      return 0;
    }
    *descs = new_descs;
    *descs_cap = new_cap;
  }
  u32 idx = *descs_len;
  *descs_len += 1;
  return idx;
}

u32 serialize_succinct_tree(arena_t *a, succinct_trie_desc_t **descs,
                            u32 *descs_len, u32 *descs_cap, u32 **leaves,
                            u32 *leaves_len, u32 *leaves_cap,
                            succinct_build_node_t *temp_root) {
  int err = 0;
  u32 desc_idx = alloc_succinct_desc(a, descs, descs_len, descs_cap, &err);
  if (err)
    return 0xFFFFFFFF;

  succinct_trie_desc_t *desc = &(*descs)[desc_idx];
  memset(desc, 0, sizeof(succinct_trie_desc_t));

  desc->leaf_start = *leaves_len;

  if (temp_root->is_leaf) {
    desc->has_left = 1;
    desc->has_right = 1;
    desc->left_is_leaf = 1;
    desc->right_is_leaf = 1;
    u32 leaf_idx =
        alloc_succinct_leaves(a, leaves, leaves_len, leaves_cap, 2, &err);
    if (err)
      return 0xFFFFFFFF;
    (*leaves)[leaf_idx] = temp_root->value;
    (*leaves)[leaf_idx + 1] = temp_root->value;
    return desc_idx;
  }

  /* BFS Queue (stack-allocated since succinct trees max out at
   * SUCCINCT_MAX_NODES) */
  succinct_build_node_t *queue[64];
  int head = 0;
  int tail = 0;

  queue[tail++] = temp_root;

  int node_idx = 0;

  while (head < tail) {
    succinct_build_node_t *curr = queue[head++];

    if (curr->left) {
      desc->has_left |= ((bm_t)1 << node_idx);
      if (curr->left->is_leaf) {
        desc->left_is_leaf |= ((bm_t)1 << node_idx);
        u32 leaf_idx =
            alloc_succinct_leaves(a, leaves, leaves_len, leaves_cap, 1, &err);
        if (err)
          return 0xFFFFFFFF;
        (*leaves)[leaf_idx] = curr->left->value;
      } else {
        queue[tail++] = curr->left;
      }
    }
    if (curr->right) {
      desc->has_right |= ((bm_t)1 << node_idx);
      if (curr->right->is_leaf) {
        desc->right_is_leaf |= ((bm_t)1 << node_idx);
        u32 leaf_idx =
            alloc_succinct_leaves(a, leaves, leaves_len, leaves_cap, 1, &err);
        if (err)
          return 0xFFFFFFFF;
        (*leaves)[leaf_idx] = curr->right->value;
      } else {
        queue[tail++] = curr->right;
      }
    }

    node_idx++;
  }

  return desc_idx;
}

u32 succinct_trie4_lookup(const succinct_trie_desc_t *descs, const u32 *leaves,
                          u32 desc_idx, u32 addr) {
  const succinct_trie_desc_t *desc = &descs[desc_idx];
  u32 curr = 0;

  while (1) {
    u8 bit = addr >> 31;
    addr <<= 1;

    bm_t bit_mask = (bm_t)1 << curr;

    if (bit == 0) {
      if (!(desc->has_left & bit_mask))
        return 0;
      bm_t mask = bit_mask - 1;
      u32 num_leaves_before = BM_POPCNT(desc->left_is_leaf & mask) +
                              BM_POPCNT(desc->right_is_leaf & mask);
      if (desc->left_is_leaf & bit_mask) {
        return leaves[desc->leaf_start + num_leaves_before];
      } else {
        bm_t left_internal = desc->has_left & ~desc->left_is_leaf;
        bm_t right_internal = desc->has_right & ~desc->right_is_leaf;
        u32 num_internal_before =
            BM_POPCNT(left_internal & mask) + BM_POPCNT(right_internal & mask);
        curr = 1 + num_internal_before;
      }
    } else {
      if (!(desc->has_right & bit_mask))
        return 0;
      bm_t mask = bit_mask - 1;
      u32 num_leaves_before = BM_POPCNT(desc->left_is_leaf & mask) +
                              BM_POPCNT(desc->right_is_leaf & mask);
      if (desc->right_is_leaf & bit_mask) {
        u32 leaf_offset =
            num_leaves_before + ((desc->left_is_leaf & bit_mask) ? 1 : 0);
        return leaves[desc->leaf_start + leaf_offset];
      } else {
        bm_t left_internal = desc->has_left & ~desc->left_is_leaf;
        bm_t right_internal = desc->has_right & ~desc->right_is_leaf;
        u32 num_internal_before =
            BM_POPCNT(left_internal & mask) + BM_POPCNT(right_internal & mask);
        u32 internal_offset =
            num_internal_before + ((left_internal & bit_mask) ? 1 : 0);
        curr = 1 + internal_offset;
      }
    }
  }
}

u32 succinct_trie6_lookup(const succinct_trie_desc_t *descs, const u32 *leaves,
                          u32 desc_idx, const u8 *padded_ip, int bit_offset) {
  const succinct_trie_desc_t *desc = &descs[desc_idx];
  u32 curr = 0;

  while (1) {
    u8 bit = (padded_ip[bit_offset >> 3] >> (7 - (bit_offset & 7))) & 1;
    bit_offset++;

    bm_t bit_mask = (bm_t)1 << curr;

    if (bit == 0) {
      if (!(desc->has_left & bit_mask))
        return 0;
      bm_t mask = bit_mask - 1;
      u32 num_leaves_before = BM_POPCNT(desc->left_is_leaf & mask) +
                              BM_POPCNT(desc->right_is_leaf & mask);
      if (desc->left_is_leaf & bit_mask) {
        return leaves[desc->leaf_start + num_leaves_before];
      } else {
        bm_t left_internal = desc->has_left & ~desc->left_is_leaf;
        bm_t right_internal = desc->has_right & ~desc->right_is_leaf;
        u32 num_internal_before =
            BM_POPCNT(left_internal & mask) + BM_POPCNT(right_internal & mask);
        curr = 1 + num_internal_before;
      }
    } else {
      if (!(desc->has_right & bit_mask))
        return 0;
      bm_t mask = bit_mask - 1;
      u32 num_leaves_before = BM_POPCNT(desc->left_is_leaf & mask) +
                              BM_POPCNT(desc->right_is_leaf & mask);
      if (desc->right_is_leaf & bit_mask) {
        u32 leaf_offset =
            num_leaves_before + ((desc->left_is_leaf & bit_mask) ? 1 : 0);
        return leaves[desc->leaf_start + leaf_offset];
      } else {
        bm_t left_internal = desc->has_left & ~desc->left_is_leaf;
        bm_t right_internal = desc->has_right & ~desc->right_is_leaf;
        u32 num_internal_before =
            BM_POPCNT(left_internal & mask) + BM_POPCNT(right_internal & mask);
        u32 internal_offset =
            num_internal_before + ((left_internal & bit_mask) ? 1 : 0);
        curr = 1 + internal_offset;
      }
    }
  }
}
