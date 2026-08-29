/*
 * poptrie.h - High-performance pure Poptrie library.
 */

#ifndef POPTRIE_H
#define POPTRIE_H

#include "arena.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Data types */
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#ifdef POPTRIE_INDEX_ONLY
#define POPTRIE_INDEX_ONLY_VAL 1
#else
#define POPTRIE_INDEX_ONLY_VAL 0
#endif

/*
 * The default stride size for Poptrie internal nodes is 6 bits (64-way).
 * The first stage uses a direct-pointing table of size 2^S.
 */
#define POPTRIE_S                                                              \
  18 /* Default direct-pointing table size (2^18 = 262144 entries) */

/* Internal direct-table encoding. Values that collide with type bits are
 * stored in the leaf array so the full uint32_t payload domain remains
 * available. */
#define POPTRIE_DIRECT_INDEX_MASK 0x3FFFFFFFU
#define POPTRIE_DIRECT_TYPE_MASK 0xC0000000U
#define POPTRIE_DIRECT_LEAF 0x40000000U
#define POPTRIE_DIRECT_NODE 0x80000000U
#define POPTRIE_DIRECT_SUCCINCT 0xC0000000U
#define POPTRIE_DIRECT_NO_MATCH 0xFFFFFFFFU

#ifdef POPTRIE_NO_PADDING
#define POPTRIE_NODE_ALIGN 8
#else
#define POPTRIE_NODE_ALIGN 32
#endif

/*
 * Poptrie internal node (24 or 32 bytes - optionally cache aligned)
 */
typedef struct {
  u64 leafvec; /* 64-bit bitmap indicating which children are leaves */
  u64 vector;  /* 64-bit bitmap indicating which children are internal nodes */
  u32 base0;   /* Base index into the leaves array */
  u32 base1;   /* Base index into the nodes array */
#ifndef POPTRIE_NO_PADDING
  u64 _padding; /* Pad to 32 bytes so exactly two fit per cache line */
#endif
} poptrie_node_t;

/*
 * The leaf value is a 32-bit unsigned integer.
 * This can represent a next-hop ID, a GeoIP country index, a reputation score,
 * or an index into a larger user-defined metadata table.
 */
typedef u32 poptrie_leaf_t;

/*
 * IPv4 Routing Information Base (RIB) node
 */
typedef struct rib4_node {
  struct rib4_node *left;
  struct rib4_node *right;
  u32 prefix;
  u8 len;
  u32 value; /* Generic 32-bit value associated with the prefix */
  u8 has_value;
} rib4_node_t;

/*
 * IPv4 Forwarding Information Base (FIB) / Poptrie
 */
typedef struct {
  u32 *direct;            /* Direct-pointing table (size 2^s) */
  poptrie_node_t *nodes;  /* Array of compressed internal Poptrie nodes */
  poptrie_leaf_t *leaves; /* Array of Poptrie leaf values */
  u32 nodes_len;
  u32 leaves_len;
  int s; /* Direct-pointing table bit length */
} poptrie4_t;

/*
 * IPv6 Routing Information Base (RIB) node
 */
typedef struct rib6_node {
  struct rib6_node *left;
  struct rib6_node *right;
  u8 prefix[16];
  u8 len;
  u32 value; /* Generic 32-bit value associated with the prefix */
  u8 has_value;
} rib6_node_t;

/*
 * IPv6 Forwarding Information Base (FIB) / Poptrie
 */
typedef struct {
  u32 *direct;            /* Direct-pointing table (size 2^s) */
  poptrie_node_t *nodes;  /* Array of compressed internal Poptrie nodes */
  poptrie_leaf_t *leaves; /* Array of Poptrie leaf values */
  u32 nodes_len;
  u32 leaves_len;
  int s; /* Direct-pointing table bit length */
} poptrie6_t;

/*
 * IPv4 RIB API
 */
rib4_node_t *rib4_new(arena_t *a);
int rib4_insert(arena_t *a, rib4_node_t **root, u32 prefix, u8 len, u32 value);
int rib4_delete(rib4_node_t **root, u32 prefix, u8 len);
int rib4_lpm(const rib4_node_t *root, u32 addr, u8 max_len, u32 *val);
int rib4_has_descendants(const rib4_node_t *root, u32 addr, u8 len);
rib4_node_t *rib4_find_node(const rib4_node_t *root, u32 addr, u8 len);
u32 rib4_count_routes(const rib4_node_t *node);

/*
 * IPv4 Poptrie API
 */
poptrie4_t *poptrie4_build(arena_t *a, const rib4_node_t *rib_root, int s);
poptrie_leaf_t poptrie4_lookup(const poptrie4_t *p, u32 addr);
/* Returns 1 on match and stores the value/rank in value, or returns 0 when no
 * prefix matches. */
int poptrie4_lookup_ex(const poptrie4_t *p, u32 addr, poptrie_leaf_t *value);

/*
 * IPv6 RIB API
 */
rib6_node_t *rib6_new(arena_t *a);
int rib6_insert(arena_t *a, rib6_node_t **root, const u8 *prefix, u8 len,
                u32 value);
int rib6_delete(rib6_node_t **root, const u8 *prefix, u8 len);
int rib6_lpm(const rib6_node_t *root, const u8 *addr, u8 max_len, u32 *val);
int rib6_has_descendants(const rib6_node_t *root, const u8 *addr, u8 len);
rib6_node_t *rib6_find_node(const rib6_node_t *root, const u8 *addr, u8 len);
u32 rib6_count_routes(const rib6_node_t *node);

/*
 * IPv6 Poptrie API
 */
poptrie6_t *poptrie6_build(arena_t *a, const rib6_node_t *rib_root, int s);
poptrie_leaf_t poptrie6_lookup(const poptrie6_t *p, const u8 *ip);
/* Returns 1 on match and stores the value/rank in value, or returns 0 when no
 * prefix matches. */
int poptrie6_lookup_ex(const poptrie6_t *p, const u8 *ip,
                       poptrie_leaf_t *value);

#ifdef __cplusplus
}
#endif

#endif /* POPTRIE_H */
