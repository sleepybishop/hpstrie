/*
 * test_poptrie.c - Correctness tests and performance benchmarks.
 */

#include "hpstrie.h"
#include "poptrie.h"
#include "sparse_louds.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Helper to convert IPv4 string to u32 */
static u32 ip4_parse(const char *ip_str) {
  unsigned int a, b, c, d;
  if (sscanf(ip_str, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
    return 0;
  }
  return (a << 24) | (b << 16) | (c << 8) | d;
}

/* Helper to parse IPv6 string to 16 bytes */
static void ip6_parse(const char *ip_str, u8 *ip) {
  unsigned int parts[8];
  memset(ip, 0, 16);
  if (sscanf(ip_str, "%x:%x:%x:%x:%x:%x:%x:%x", &parts[0], &parts[1], &parts[2],
             &parts[3], &parts[4], &parts[5], &parts[6], &parts[7]) == 8) {
    int i;
    for (i = 0; i < 8; i++) {
      ip[i * 2] = (parts[i] >> 8) & 0xFF;
      ip[i * 2 + 1] = parts[i] & 0xFF;
    }
  }
}

static u32 pop4_result_value(const poptrie4_t *p, u32 result) {
#ifdef POPTRIE_INDEX_ONLY
  return p->leaves[result];
#else
  (void)p;
  return result;
#endif
}

static u32 hps4_result_value(const hpstrie4_t *p, u32 result) {
#ifdef POPTRIE_INDEX_ONLY
  return result < p->leaves_len ? p->leaves[result]
                                : p->succinct_leaves[result - p->leaves_len];
#else
  (void)p;
  return result;
#endif
}

static u32 pop6_result_value(const poptrie6_t *p, u32 result) {
#ifdef POPTRIE_INDEX_ONLY
  return p->leaves[result];
#else
  (void)p;
  return result;
#endif
}

static u32 hps6_result_value(const hpstrie6_t *p, u32 result) {
#ifdef POPTRIE_INDEX_ONLY
  return result < p->leaves_len ? p->leaves[result]
                                : p->succinct_leaves[result - p->leaves_len];
#else
  (void)p;
  return result;
#endif
}

/* Test IPv4 correctness for both Poptrie and HPS-Trie */
static int test_ipv4_correctness(void) {
  printf("--- Running IPv4 Correctness Tests ---\n");

  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 64 * 1024);

  rib4_node_t *rib = NULL;

  /* Insert some routes */
  assert(rib4_insert(&a, &rib, ip4_parse("0.0.0.0"), 0, 1) ==
         0); /* Default route */
  assert(rib4_insert(&a, &rib, ip4_parse("10.0.0.0"), 8, 10) == 0);
  assert(rib4_insert(&a, &rib, ip4_parse("192.168.0.0"), 16, 20) == 0);
  assert(rib4_insert(&a, &rib, ip4_parse("192.168.1.0"), 24, 21) == 0);
  assert(rib4_insert(&a, &rib, ip4_parse("192.168.1.128"), 25, 22) == 0);
  assert(rib4_insert(&a, &rib, ip4_parse("192.168.1.132"), 30, 23) == 0);
  assert(rib4_insert(&a, &rib, ip4_parse("192.168.1.135"), 32, 24) == 0);

  /* Build Poptrie and HPS-Trie */
  poptrie4_t *pop = poptrie4_build(&a, rib, POPTRIE_S);
  hpstrie4_t *hps = hpstrie4_build(&a, rib, POPTRIE_S);
  assert(pop != NULL);
  assert(hps != NULL);

  printf("Poptrie4: Nodes: %u, Leaves: %u\n", pop->nodes_len, pop->leaves_len);
  printf("HPS-Trie4: Nodes: %u, Leaves: %u, Succinct Descs: %u, Succinct "
         "Leaves: %u\n",
         hps->nodes_len, hps->leaves_len, hps->succinct_descs_len,
         hps->succinct_leaves_len);

  /* Test lookups */
  struct {
    const char *ip;
    u32 expected_nh;
  } queries[] = {
      {"8.8.8.8", 1},        /* Matches default route */
      {"10.2.3.4", 10},      /* Matches 10.0.0.0/8 */
      {"192.168.2.1", 20},   /* Matches 192.168.0.0/16 */
      {"192.168.1.5", 21},   /* Matches 192.168.1.0/24 */
      {"192.168.1.130", 22}, /* Matches 192.168.1.128/25 */
      {"192.168.1.133", 23}, /* Matches 192.168.1.132/30 */
      {"192.168.1.135", 24}, /* Matches 192.168.1.135/32 */
      {"192.168.1.136", 22}  /* Matches 192.168.1.128/25 */
  };

  int i;
  for (i = 0; i < 8; i++) {
    u32 addr = ip4_parse(queries[i].ip);
    u32 got_pop = poptrie4_lookup(pop, addr);
    u32 got_hps = hpstrie4_lookup(hps, addr);
    u32 got_pop_value = pop4_result_value(pop, got_pop);
    u32 got_hps_value = hps4_result_value(hps, got_hps);
    u32 rib_got = 0;
    rib4_lpm(rib, addr, 32, &rib_got);

    printf("Lookup %s: Expected %u, Poptrie %u, HPS-Trie %u, RIB %u\n",
           queries[i].ip, queries[i].expected_nh, got_pop_value, got_hps_value,
           rib_got);
    assert(got_pop_value == queries[i].expected_nh);
    assert(got_hps_value == queries[i].expected_nh);
    assert(got_pop_value == rib_got);
  }

  /* Test route deletion */
  printf("Deleting route 192.168.1.128/25...\n");
  assert(rib4_delete(&rib, ip4_parse("192.168.1.128"), 25) == 0);

  /* To rebuild, we can just reset the arena and rebuild from scratch.
   * However, since the RIB is in the same arena, resetting it would destroy the
   * RIB. Instead, we can allocate a new arena for the rebuilt tries, or just
   * destroy the current arena at the end. For simplicity, we just use a
   * separate arena 'a2' to build the new tries. */
  arena_t a2;
  arena_init(&a2, NULL, NULL, NULL, 64 * 1024);

  poptrie4_t *pop2 = poptrie4_build(&a2, rib, POPTRIE_S);
  hpstrie4_t *hps2 = hpstrie4_build(&a2, rib, POPTRIE_S);
  assert(pop2 != NULL);
  assert(hps2 != NULL);

  u32 addr = ip4_parse("192.168.1.130");
  u32 got_pop = poptrie4_lookup(pop2, addr);
  u32 got_hps = hpstrie4_lookup(hps2, addr);
  u32 got_pop_value = pop4_result_value(pop2, got_pop);
  u32 got_hps_value = hps4_result_value(hps2, got_hps);
  printf("After deletion: Lookup 192.168.1.130: Expected 21, Poptrie %u, "
         "HPS-Trie %u\n",
         got_pop_value, got_hps_value);
  assert(got_pop_value == 21);
  assert(got_hps_value == 21);

  arena_destroy(&a);
  arena_destroy(&a2);
  printf("IPv4 Correctness Tests Passed!\n");
  return 0;
}

/* Test IPv6 correctness */
static int test_ipv6_correctness(void) {
  printf("--- Running IPv6 Correctness Tests ---\n");

  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 64 * 1024);

  rib6_node_t *rib = NULL;
  u8 ip[16];

  /* Insert some routes */
  ip6_parse("0000:0000:0000:0000:0000:0000:0000:0000", ip);
  assert(rib6_insert(&a, &rib, ip, 0, 1) == 0); /* Default route */

  ip6_parse("2001:0db8:0000:0000:0000:0000:0000:0000", ip);
  assert(rib6_insert(&a, &rib, ip, 32, 10) == 0);

  ip6_parse("2001:0db8:abcd:0000:0000:0000:0000:0000", ip);
  assert(rib6_insert(&a, &rib, ip, 48, 20) == 0);

  ip6_parse("2001:0db8:abcd:0012:0000:0000:0000:0000", ip);
  assert(rib6_insert(&a, &rib, ip, 64, 30) == 0);

  ip6_parse("2001:0db8:abcd:0012:3456:7890:abcd:ef00", ip);
  assert(rib6_insert(&a, &rib, ip, 120, 40) == 0);

  /* Build Poptrie and HPS-Trie */
  poptrie6_t *pop = poptrie6_build(&a, rib, POPTRIE_S);
  hpstrie6_t *hps = hpstrie6_build(&a, rib, POPTRIE_S);
  assert(pop != NULL);
  assert(hps != NULL);

  printf("Poptrie6: Nodes: %u, Leaves: %u\n", pop->nodes_len, pop->leaves_len);
  printf("HPS-Trie6: Nodes: %u, Leaves: %u, Succinct Descs: %u, Succinct "
         "Leaves: %u\n",
         hps->nodes_len, hps->leaves_len, hps->succinct_descs_len,
         hps->succinct_leaves_len);

  /* Test lookups */
  struct {
    const char *ip;
    u32 expected_nh;
  } queries[] = {
      {"2002:0000:0000:0000:0000:0000:0000:0001", 1},  /* Default route */
      {"2001:0db8:1234:0000:0000:0000:0000:0001", 10}, /* /32 route */
      {"2001:0db8:abcd:1234:0000:0000:0000:0001", 20}, /* /48 route */
      {"2001:0db8:abcd:0012:0000:0000:0000:0001", 30}, /* /64 route */
      {"2001:0db8:abcd:0012:3456:7890:abcd:ef01", 40}, /* /120 route */
      {"2001:0db8:abcd:0012:3456:7890:abcd:eeff", 30}  /* Fallback to /64 */
  };

  int i;
  for (i = 0; i < 6; i++) {
    u8 query_ip[16];
    ip6_parse(queries[i].ip, query_ip);
    u32 got_pop = poptrie6_lookup(pop, query_ip);
    u32 got_hps = hpstrie6_lookup(hps, query_ip);
    u32 got_pop_value = pop6_result_value(pop, got_pop);
    u32 got_hps_value = hps6_result_value(hps, got_hps);
    u32 rib_got = 0;
    rib6_lpm(rib, query_ip, 128, &rib_got);

    printf("Lookup %s: Expected %u, Poptrie %u, HPS-Trie %u, RIB %u\n",
           queries[i].ip, queries[i].expected_nh, got_pop_value, got_hps_value,
           rib_got);
    assert(got_pop_value == queries[i].expected_nh);
    assert(got_hps_value == queries[i].expected_nh);
    assert(got_pop_value == rib_got);
  }

  arena_destroy(&a);
  printf("IPv6 Correctness Tests Passed!\n");
  return 0;
}

/* Test specific succinct trie boundary cases */
static int test_succinct_boundary_cases(void) {
  printf("--- Running Succinct Trie Boundary Tests ---\n");

  /* 1. Single route (1-node succinct tree) */
  {
    printf("Running single-route succinct test...\n");
    arena_t a;
    arena_init(&a, NULL, NULL, NULL, 64 * 1024);

    rib4_node_t *rib = NULL;
    assert(rib4_insert(&a, &rib, ip4_parse("10.0.0.0"), 8, 42) == 0);

    /* Build with s = 4. 10.0.0.0/8 has 8 bits (> 4), so it will be a succinct
     * trie */
    hpstrie4_t *hps = hpstrie4_build(&a, rib, 4);
    assert(hps != NULL);
    assert(hps->succinct_descs_len > 0);

    u32 result = hpstrie4_lookup(hps, ip4_parse("10.0.0.1"));
    assert(hps4_result_value(hps, result) == 42);
    poptrie_leaf_t no_match;
    assert(!hpstrie4_lookup_ex(hps, ip4_parse("11.0.0.1"), &no_match));

    arena_destroy(&a);
  }

  /* 2. Left-skewed tree */
  {
    printf("Running left-skewed succinct test...\n");
    arena_t a;
    arena_init(&a, NULL, NULL, NULL, 64 * 1024);

    rib4_node_t *rib = NULL;
    assert(rib4_insert(&a, &rib, ip4_parse("16.0.0.0"), 8, 10) == 0);
    assert(rib4_insert(&a, &rib, ip4_parse("16.0.0.0"), 16, 20) == 0);
    assert(rib4_insert(&a, &rib, ip4_parse("16.0.0.0"), 24, 30) == 0);

    hpstrie4_t *hps = hpstrie4_build(&a, rib, 4);
    assert(hps != NULL);
    assert(hps->succinct_descs_len > 0);

    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("16.0.0.1"))) == 30);
    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("16.0.1.1"))) == 20);
    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("16.1.1.1"))) == 10);
    poptrie_leaf_t no_match;
    assert(!hpstrie4_lookup_ex(hps, ip4_parse("17.0.0.1"), &no_match));

    arena_destroy(&a);
  }

  /* 3. Right-skewed tree */
  {
    printf("Running right-skewed succinct test...\n");
    arena_t a;
    arena_init(&a, NULL, NULL, NULL, 64 * 1024);

    rib4_node_t *rib = NULL;
    assert(rib4_insert(&a, &rib, ip4_parse("128.0.0.0"), 1, 10) == 0);
    assert(rib4_insert(&a, &rib, ip4_parse("192.0.0.0"), 2, 20) == 0);
    assert(rib4_insert(&a, &rib, ip4_parse("224.0.0.0"), 3, 30) == 0);

    hpstrie4_t *hps = hpstrie4_build(&a, rib, 0);
    assert(hps != NULL);
    assert(hps->succinct_descs_len > 0);

    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("240.0.0.1"))) == 30);
    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("200.0.0.1"))) == 20);
    assert(hps4_result_value(
               hps, hpstrie4_lookup(hps, ip4_parse("150.0.0.1"))) == 10);
    poptrie_leaf_t no_match;
    assert(!hpstrie4_lookup_ex(hps, ip4_parse("10.0.0.1"), &no_match));

    arena_destroy(&a);
  }

  printf("Succinct Trie Boundary Tests Passed!\n");
  return 0;
}

static int test_api_edge_cases(void) {
  printf("--- Running API Edge-Case Tests ---\n");

  arena_t allocation_arena;
  arena_init(&allocation_arena, NULL, NULL, NULL, 16);
  void *aligned = arena_alloc(&allocation_arena, 4097, 64);
  assert(aligned != NULL);
  assert(((uintptr_t)aligned & 63U) == 0);
  arena_destroy(&allocation_arena);

  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 64 * 1024);
  rib4_node_t *rib4 = NULL;
  rib6_node_t *rib6 = NULL;
  u8 ip6[16] = {0};

  assert(rib4_insert(&a, &rib4, 0, 33, 1) == -1);
  assert(rib6_insert(&a, &rib6, ip6, 129, 1) == -1);
  assert(poptrie4_build(&a, rib4, -1) == NULL);
  assert(poptrie6_build(&a, rib6, -1) == NULL);
  assert(hpstrie4_build(&a, rib4, -1) == NULL);
  assert(hpstrie6_build(&a, rib6, -1) == NULL);

  assert(rib4_insert(&a, &rib4, 0, 0, 0xFFFFFFFFU) == 0);
  poptrie4_t *pop4 = poptrie4_build(&a, rib4, 4);
  hpstrie4_t *hps4 = hpstrie4_build(&a, rib4, 4);
  assert(pop4 != NULL && hps4 != NULL);
  poptrie_leaf_t pop_result;
  poptrie_leaf_t hps_result;
  assert(poptrie4_lookup_ex(pop4, 0x12345678U, &pop_result));
  assert(hpstrie4_lookup_ex(hps4, 0x12345678U, &hps_result));
  assert(pop4_result_value(pop4, pop_result) == 0xFFFFFFFFU);
  assert(hps4_result_value(hps4, hps_result) == 0xFFFFFFFFU);

  rib4_node_t *empty4 = NULL;
  poptrie4_t *empty_pop = poptrie4_build(&a, empty4, 0);
  hpstrie4_t *empty_hps = hpstrie4_build(&a, empty4, 0);
  assert(empty_pop != NULL && empty_hps != NULL);
  assert(!poptrie4_lookup_ex(empty_pop, 0, &pop_result));
  assert(!hpstrie4_lookup_ex(empty_hps, 0, &hps_result));

  rib4_node_t *zero4 = NULL;
  assert(rib4_insert(&a, &zero4, 0x0A000000U, 8, 0) == 0);
  poptrie4_t *zero_pop = poptrie4_build(&a, zero4, 4);
  hpstrie4_t *zero_hps = hpstrie4_build(&a, zero4, 4);
  assert(zero_pop != NULL && zero_hps != NULL);
  assert(poptrie4_lookup_ex(zero_pop, 0x0A010203U, &pop_result));
  assert(hpstrie4_lookup_ex(zero_hps, 0x0A010203U, &hps_result));
  assert(pop4_result_value(zero_pop, pop_result) == 0);
  assert(hps4_result_value(zero_hps, hps_result) == 0);
  assert(!poptrie4_lookup_ex(zero_pop, 0x0B010203U, &pop_result));
  assert(!hpstrie4_lookup_ex(zero_hps, 0x0B010203U, &hps_result));

  rib4_node_t *pruned4 = NULL;
  assert(rib4_insert(&a, &pruned4, 0x0A000001U, 8, 7) == 0);
  assert(pruned4 != NULL);
  assert(rib4_delete(&pruned4, 0x0A000000U, 8) == 0);
  assert(pruned4 == NULL);

  rib6_node_t *pruned6 = NULL;
  ip6[0] = 0x20;
  ip6[1] = 0x01;
  assert(rib6_insert(&a, &pruned6, ip6, 16, 9) == 0);
  assert(pruned6 != NULL);
  assert(rib6_delete(&pruned6, ip6, 16) == 0);
  assert(pruned6 == NULL);

  arena_destroy(&a);

  /* Exercise the wide-load IPv6 direct-index path at byte-aligned and
   * unaligned table widths. */
  {
    static const int strides[] = {0, 1, 7, 15, 16, 17};
    size_t stride_idx;
    for (stride_idx = 0; stride_idx < sizeof(strides) / sizeof(strides[0]);
         stride_idx++) {
      arena_t stride_arena;
      arena_init(&stride_arena, NULL, NULL, NULL, 64 * 1024);
      rib6_node_t *stride_rib = NULL;
      u8 route[16];
      u8 inside[16];
      u8 outside[16];
      ip6_parse("2001:0db8:0000:0000:0000:0000:0000:0000", route);
      ip6_parse("2001:0db8:1234:0000:0000:0000:0000:0001", inside);
      ip6_parse("3001:0db8:1234:0000:0000:0000:0000:0001", outside);
      assert(rib6_insert(&stride_arena, &stride_rib, route, 0, 11) == 0);
      assert(rib6_insert(&stride_arena, &stride_rib, route, 32, 22) == 0);
      hpstrie6_t *stride_hps =
          hpstrie6_build(&stride_arena, stride_rib, strides[stride_idx]);
      assert(stride_hps != NULL);
      assert(hps6_result_value(stride_hps,
                               hpstrie6_lookup(stride_hps, inside)) == 22);
      assert(hps6_result_value(stride_hps,
                               hpstrie6_lookup(stride_hps, outside)) == 11);
      arena_destroy(&stride_arena);
    }
  }

  printf("API Edge-Case Tests Passed!\n");
  return 0;
}

/* Benchmark lookups comparing Poptrie and HPS-Trie */
static int run_benchmarks(void) {
  printf("--- Running Performance Benchmarks ---\n");

  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 1024 * 1024); /* 1MB pages */

  rib4_node_t *rib4 = NULL;
  int num_routes = 100000;
  int num_lookups = 10000000;
  int i;

  printf("Generating %d random IPv4 routes...\n", num_routes);
  srand(42);

  rib4_insert(&a, &rib4, 0, 0, 1);

  for (i = 0; i < num_routes; i++) {
    u32 prefix = ((u32)rand() << 16) | (u32)rand();
    u8 len = (u8)(8 + (rand() % 25));
    u32 nh = (u32)(2 + (rand() % 1000));
    rib4_insert(&a, &rib4, prefix & (0xFFFFFFFF << (32 - len)), len, nh);
  }

  printf("Building Pure Poptrie...\n");
  clock_t start = clock();
  poptrie4_t *pop4 = poptrie4_build(&a, rib4, POPTRIE_S);
  clock_t end = clock();
  double pop_build_time = (double)(end - start) / CLOCKS_PER_SEC;
  printf("Pure Poptrie built in %.3f seconds. Nodes: %u, Leaves: %u\n",
         pop_build_time, pop4->nodes_len, pop4->leaves_len);

  printf("Building Hybrid HPS-Trie...\n");
  start = clock();
  hpstrie4_t *hps4 = hpstrie4_build(&a, rib4, POPTRIE_S);
  end = clock();
  double hps_build_time = (double)(end - start) / CLOCKS_PER_SEC;
  printf("Hybrid HPS-Trie built in %.3f seconds. Nodes: %u, Leaves: %u, "
         "Succinct Descs: %u, Succinct Leaves: %u\n",
         hps_build_time, hps4->nodes_len, hps4->leaves_len,
         hps4->succinct_descs_len, hps4->succinct_leaves_len);

  size_t direct_bytes = ((size_t)1U << POPTRIE_S) * sizeof(u32);
  size_t pop_bytes = direct_bytes +
                     (size_t)pop4->nodes_len * sizeof(poptrie_node_t) +
                     (size_t)pop4->leaves_len * sizeof(poptrie_leaf_t);
  size_t hps_bytes =
      direct_bytes + (size_t)hps4->nodes_len * sizeof(poptrie_node_t) +
      (size_t)hps4->leaves_len * sizeof(poptrie_leaf_t) +
      (size_t)hps4->succinct_descs_len * sizeof(succinct_trie_desc_t) +
      (size_t)hps4->succinct_leaves_len * sizeof(poptrie_leaf_t);
  printf("Lookup storage: Pure %.2f MiB, HPS %.2f MiB (%.1f%%)\n",
         (double)pop_bytes / (1024.0 * 1024.0),
         (double)hps_bytes / (1024.0 * 1024.0),
         100.0 * (double)hps_bytes / (double)pop_bytes);

  u32 *queries = malloc(sizeof(u32) * (size_t)num_lookups);
  if (!queries) {
    arena_destroy(&a);
    return -1;
  }
  for (i = 0; i < num_lookups; i++) {
    queries[i] = ((u32)rand() << 16) | (u32)rand();
  }

#ifdef POPTRIE_INDEX_ONLY
  u32 *pop4_val = malloc(sizeof(u32) * pop4->leaves_len);
  if (!pop4_val) {
    free(queries);
    arena_destroy(&a);
    return -1;
  }
  for (i = 0; i < (int)pop4->leaves_len; i++)
    pop4_val[i] = (u32)(i + 5);
  u32 *hps4_val =
      malloc(sizeof(u32) * (hps4->leaves_len + hps4->succinct_leaves_len));
  if (!hps4_val) {
    free(pop4_val);
    free(queries);
    arena_destroy(&a);
    return -1;
  }
  for (i = 0; i < (int)(hps4->leaves_len + hps4->succinct_leaves_len); i++)
    hps4_val[i] = (u32)(i + 5);
#endif

  /* Benchmark Pure Poptrie */
  printf("Performing %d lookups on Pure Poptrie...\n", num_lookups);
  volatile u32 sum_pop = 0;
  start = clock();
  for (i = 0; i < num_lookups; i++) {
#ifndef POPTRIE_INDEX_ONLY
    sum_pop += poptrie4_lookup(pop4, queries[i]);
#else
    u32 idx = poptrie4_lookup(pop4, queries[i]);
    if (idx != 0xFFFFFFFF)
      sum_pop += pop4_val[idx];
#endif
  }
  end = clock();
  double pop_lookup_time = (double)(end - start) / CLOCKS_PER_SEC;
  double pop_speed = (double)num_lookups / pop_lookup_time / 1000000.0;
  printf("Pure Poptrie: %.3f seconds, %.2f Million Lookups Per Second (Mlps)\n",
         pop_lookup_time, pop_speed);

  /* Benchmark Hybrid HPS-Trie */
  printf("Performing %d lookups on Hybrid HPS-Trie...\n", num_lookups);
  volatile u32 sum_hps = 0;
  start = clock();
  for (i = 0; i < num_lookups; i++) {
#ifndef POPTRIE_INDEX_ONLY
    sum_hps += hpstrie4_lookup(hps4, queries[i]);
#else
    u32 idx = hpstrie4_lookup(hps4, queries[i]);
    if (idx != 0xFFFFFFFF)
      sum_hps += hps4_val[idx];
#endif
  }
  end = clock();
  double hps_lookup_time = (double)(end - start) / CLOCKS_PER_SEC;
  double hps_speed = (double)num_lookups / hps_lookup_time / 1000000.0;
  printf(
      "Hybrid HPS-Trie: %.3f seconds, %.2f Million Lookups Per Second (Mlps)\n",
      hps_lookup_time, hps_speed);

  printf("Verifying HPS-Trie results against Pure Poptrie...\n");
  for (i = 0; i < num_lookups; i++) {
    u32 got_pop;
    u32 got_hps;
    int pop_found = poptrie4_lookup_ex(pop4, queries[i], &got_pop);
    int hps_found = hpstrie4_lookup_ex(hps4, queries[i], &got_hps);
    assert(pop_found == hps_found);
    if (pop_found) {
      assert(pop4_result_value(pop4, got_pop) ==
             hps4_result_value(hps4, got_hps));
    }
  }
  printf("Verification passed!\n");

  free(queries);
#ifdef POPTRIE_INDEX_ONLY
  free(pop4_val);
  free(hps4_val);
#endif
  arena_destroy(&a);
  printf("Benchmarks completed successfully!\n");
  return 0;
}

static void insert_ipv4_range(arena_t *a, rib4_node_t **rib, u32 start, u32 end,
                              u32 value) {
  while (1) {
    u8 max_len = 32;
    while (max_len > 0) {
      u32 mask = 1U << (32 - max_len);
      if ((start & (mask - 1)) != 0) {
        max_len++;
        break;
      }
      if (start + mask - 1 > end) {
        max_len++;
        break;
      }
      max_len--;
    }
    rib4_insert(a, rib, start, max_len, value);
    if (max_len == 0)
      break;
    u32 size = 1U << (32 - max_len);
    if (start > 0xFFFFFFFF - size) {
      break; /* Prevent overflow */
    }
    start += size;
    if (start > end) {
      break;
    }
  }
}

static int run_dbip_benchmark(const char *filepath) {
  printf("--- Running DB-IP Real-World Benchmark (%s) ---\n", filepath);
  FILE *f = fopen(filepath, "r");
  if (!f) {
    perror("Failed to open DB-IP CSV");
    return -1;
  }

  arena_t a;
  arena_init(&a, NULL, NULL, NULL, 4 * 1024 * 1024); /* 4MB pages */

  rib4_node_t *rib = NULL;
  char line[256];
  u32 count = 0;

  printf("Parsing IPv4 ranges and building RIB...\n");
  while (fgets(line, sizeof(line), f)) {
    char start_str[64], end_str[64], cc[8];
    if (sscanf(line, "%63[^,],%63[^,],%7s", start_str, end_str, cc) == 3) {
      if (strchr(start_str, ':')) {
        continue; /* Skip IPv6 for now */
      }
      u32 start = ip4_parse(start_str);
      u32 end = ip4_parse(end_str);
      u32 val = ((u32)(unsigned char)cc[0] << 8) | (u32)(unsigned char)cc[1];
      insert_ipv4_range(&a, &rib, start, end, val);
      count++;
    }
  }
  fclose(f);
  printf("Loaded %u ranges into RIB. Arena used: %.2f MB\n", count,
         (double)a.blocks->capacity / 1024.0 / 1024.0);

  printf("Building Pure Poptrie...\n");
  clock_t t0 = clock();
  poptrie4_t *pop = poptrie4_build(&a, rib, POPTRIE_S);
  clock_t t1 = clock();
  double pop_build_time = (double)(t1 - t0) / CLOCKS_PER_SEC;
  if (!pop) {
    fprintf(stderr, "Failed to build Poptrie!\n");
    return -1;
  }
  printf("Pure Poptrie built in %.3f seconds. Nodes: %u, Leaves: %u\n",
         pop_build_time, pop->nodes_len, pop->leaves_len);

  printf("Building Hybrid HPS-Trie...\n");
  t0 = clock();
  hpstrie4_t *hps = hpstrie4_build(&a, rib, POPTRIE_S);
  t1 = clock();
  double hps_build_time = (double)(t1 - t0) / CLOCKS_PER_SEC;
  if (!hps) {
    fprintf(stderr, "Failed to build HPS-Trie!\n");
    return -1;
  }
  printf("Hybrid HPS-Trie built in %.3f seconds. Nodes: %u, Leaves: %u, "
         "Succinct Descs: %u\n",
         hps_build_time, hps->nodes_len, hps->leaves_len,
         hps->succinct_descs_len);

  /* Run lookups */
  int num_lookups = 10000000;
  u32 *queries = malloc(sizeof(u32) * (size_t)num_lookups);
  if (!queries) {
    arena_destroy(&a);
    return -1;
  }
  int i;
  for (i = 0; i < num_lookups; i++) {
    queries[i] = ((u32)rand() << 16) | (u32)rand();
  }

#ifdef POPTRIE_INDEX_ONLY
  u32 *pop_val = malloc(sizeof(u32) * pop->leaves_len);
  if (!pop_val) {
    free(queries);
    arena_destroy(&a);
    return -1;
  }
  for (i = 0; i < (int)pop->leaves_len; i++)
    pop_val[i] = (u32)(i + 5);
  u32 *hps_val =
      malloc(sizeof(u32) * (hps->leaves_len + hps->succinct_leaves_len));
  if (!hps_val) {
    free(pop_val);
    free(queries);
    arena_destroy(&a);
    return -1;
  }
  for (i = 0; i < (int)(hps->leaves_len + hps->succinct_leaves_len); i++)
    hps_val[i] = (u32)(i + 5);
#endif

  printf("Performing %d lookups on Pure Poptrie...\n", num_lookups);
  volatile u32 sum_pop = 0;
  t0 = clock();
  for (i = 0; i < num_lookups; i++) {
#ifndef POPTRIE_INDEX_ONLY
    sum_pop += poptrie4_lookup(pop, queries[i]);
#else
    u32 idx = poptrie4_lookup(pop, queries[i]);
    if (idx != 0xFFFFFFFF)
      sum_pop += pop_val[idx];
#endif
  }
  t1 = clock();
  double pop_lookup_time = (double)(t1 - t0) / CLOCKS_PER_SEC;
  printf("Pure Poptrie: %.3f seconds, %.2f Mlps\n", pop_lookup_time,
         num_lookups / pop_lookup_time / 1e6);

  printf("Performing %d lookups on Hybrid HPS-Trie...\n", num_lookups);
  volatile u32 sum_hps = 0;
  t0 = clock();
  for (i = 0; i < num_lookups; i++) {
#ifndef POPTRIE_INDEX_ONLY
    sum_hps += hpstrie4_lookup(hps, queries[i]);
#else
    u32 idx = hpstrie4_lookup(hps, queries[i]);
    if (idx != 0xFFFFFFFF)
      sum_hps += hps_val[idx];
#endif
  }
  t1 = clock();
  double hps_lookup_time = (double)(t1 - t0) / CLOCKS_PER_SEC;
  printf("Hybrid HPS-Trie: %.3f seconds, %.2f Mlps\n", hps_lookup_time,
         num_lookups / hps_lookup_time / 1e6);

  free(queries);
#ifdef POPTRIE_INDEX_ONLY
  free(pop_val);
  free(hps_val);
#endif
  arena_destroy(&a);
  return 0;
}

int main(int argc, char *argv[]) {
  if (argc < 2) {
    /* Run everything by default */
    int ret = 0;
    ret |= test_ipv4_correctness();
    ret |= test_ipv6_correctness();
    ret |= test_succinct_boundary_cases();
    ret |= test_api_edge_cases();
    ret |= run_benchmarks();
    return ret;
  }

  if (strcmp(argv[1], "ipv4") == 0) {
    return test_ipv4_correctness();
  } else if (strcmp(argv[1], "ipv6") == 0) {
    return test_ipv6_correctness();
  } else if (strcmp(argv[1], "succinct") == 0) {
    return test_succinct_boundary_cases();
  } else if (strcmp(argv[1], "edge") == 0) {
    return test_api_edge_cases();
  } else if (strcmp(argv[1], "bench") == 0) {
    return run_benchmarks();
  } else if (strcmp(argv[1], "dbip") == 0) {
    if (argc < 3) {
      printf("Usage: %s dbip <path_to_dbip.csv>\n", argv[0]);
      return -1;
    }
    return run_dbip_benchmark(argv[2]);
  } else {
    printf("Unknown argument: %s\n", argv[1]);
    printf(
        "Usage: %s [ipv4|ipv6|succinct|edge|bench|dbip <path_to_dbip.csv>]\n",
        argv[0]);
    return -1;
  }
}
