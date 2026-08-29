# HPS-Trie (Hybrid Poptrie + Succinct Trie) [![CI](https://github.com/sleepybishop/hpstrie/actions/workflows/ci.yml/badge.svg)](https://github.com/sleepybishop/hpstrie/actions/workflows/ci.yml)

A fast ip lookup library implementing a hybrid **HPS-Trie (Hybrid Poptrie + Succinct Trie)** in C based off [SuRF/FST](#references--prior-art). The general purpose top layer is replaced by a poptrie and different strategies are available at compile time depending on how much ancillary data needs to be mapped.

---

## Ancillary Data Design

When linking IP prefixes to large or dense ancillary data (e.g., GeoIP location records, proxy metadata, next-hop info), you can design the trie in one of two ways. The choice of trie architecture has a massive impact on memory and cache efficiency.

  - Value mode: The trie returns the full 32-bit values stored in its leaf arrays. Use the `*_lookup_ex` APIs when a stored zero must be distinguished from no match.
  - Index-only mode: With `POPTRIE_INDEX_ONLY`, lookup returns a global leaf rank `[0, L-1]`. The compact `leaves` arrays retain the build-time 32-bit mapping so callers can construct a larger external payload array. HPS ranks address `leaves` first, followed by `succinct_leaves`.

---

## Module Architecture

The codebase is split into four modules:

1. **`poptrie`** ([poptrie.h](poptrie.h) / [poptrie.c](poptrie.c))
   - A pure, standard Poptrie library (6-bit stride, 64-way compression, direct pointing table).
2. **`sparse_louds`** ([sparse_louds.h](sparse_louds.h) / [sparse_louds.c](sparse_louds.c))
   - A standalone bit-parallel LOUDS-Sparse succinct trie module. It uses bounded-depth traversal and constant-time `popcnt` rank operations. The default compact 64-bit descriptor is 40 bytes; omit `POPTRIE_SUCCINCT_COMPACT` to use cache-aligned 64-byte descriptors.
3. **`hpstrie`** ([hpstrie.h](hpstrie.h) / [hpstrie.c](hpstrie.c))
   - The hybrid trie coordinator. It analyzes subtree size and expected traversal cost during the build phase and compiles suitable sparse subtrees into succinct LOUDS-sparse tries, delegating lookups to the appropriate backend. `HPSTRIE_SUCCINCT_MAX_EXPECTED_STEPS_X256` tunes the shape-aware cutoff (default: `768`, or three expected bit steps; `0` disables the cutoff).
4. **`range_array`** ([range_array.h](range_array.h) / [range_array.c](range_array.c))
   - An alternative process-global range index. Compilation replaces the previous index for that address family and reports allocation/value-table failures. This module is not safe for concurrent mutation.

HPS-Trie primarily trades lookup throughput for a smaller structure and faster builds; it is not expected to outperform pure Poptrie for every route distribution. Benchmark both implementations against representative data.

`HPSTRIE_SUCCINCT_THRESHOLD` controls the maximum number of internal nodes moved into one succinct descriptor and defaults to `SUCCINCT_MAX_NODES`. Lower values favor more Poptrie nodes; higher values favor compression.

IPv4 prefix lengths must be in `[0,32]`, IPv6 lengths in `[0,128]`, and direct-table widths in `[0,24]`. Invalid inputs are rejected.

---

## Building and Testing

### Prerequisites
- GCC or Clang
- Make
- Perl (for running tests via `prove`)

### Compilation
To build the test and benchmark binary:
```bash
make
```

### Running Tests
To run the test suite
```bash
make check
```

### Running Benchmarks
To run the performance benchmark comparing Pure Poptrie and Hybrid HPS-Trie:
```bash
./test_poptrie bench
```

### Formatting Code
To format the C source files:
```bash
make indent
```

---

## References & Prior Art

* **SuRF (Succinct Range Filter)**: The design of the hybrid LOUDS-Sparse succinct trie in HPS-Trie is heavily inspired by **SuRF** (specifically its Fast Succinct Trie (FST) structure), which partitions a trie into a dense upper level (LOUDS-Dense) and a sparse lower level (LOUDS-Sparse) to optimize both space and query performance.
  * *Paper*: Huchen Zhang, Hyeontaek Lim, Viktor Leis, David G. Andersen, Michael Kaminsky, Kimberly Keeton, Andy Pavlo. [SuRF: Practical Range Query Filtering with Succinct Tries](https://db.cs.cmu.edu/papers/2018/surf-sigmod2018.pdf). In *Proceedings of the 2018 ACM SIGMOD International Conference on Management of Data (SIGMOD '18)*.
* **Poptrie**: The dense indexing portion of this library is based on the original Poptrie paper:
  * *Paper*: Hirochika Asai, Yasuhiro Ohara. [Poptrie: A Compressed Trie with Popcount for Fast IP Routing Table Lookup](https://dl.acm.org/doi/10.1145/2740070.2626294). In *Proceedings of the 2015 ACM SIGCOMM Conference (SIGCOMM '15)*.
