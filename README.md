# HPS-Trie (Hybrid Poptrie + Succinct Trie) [![CI](https://github.com/sleepybishop/hpstrie/actions/workflows/ci.yml/badge.svg)](https://github.com/sleepybishop/hpstrie/actions/workflows/ci.yml)

A fast ip lookup library implementing a hybrid **HPS-Trie (Hybrid Poptrie + Succinct Trie)** in C based off [SuRF/FST](#references--prior-art). The general purpose top layer is replaced by a poptrie and different strategies are available at compile time depending on how much ancillary data needs to be mapped.

---

## Ancillary Data Design

When linking IP prefixes to large or dense ancillary data (e.g., GeoIP location records, proxy metadata, next-hop info), you can design the trie in one of two ways. The choice of trie architecture has a massive impact on memory and cache efficiency.

  - Value Tags: The trie itself stores the values directly in its internal leaf arrays
  - Index Only: The trie acts as a pure structural index, returning a unique global leaf rank (offset) `[0, L-1]` upon lookup. The caller uses this index to query their own flat, dense external array in DRAM.*

---

## Module Architecture

The codebase is split into three clean, independent modules:

1. **`poptrie`** ([poptrie.h](poptrie.h) / [poptrie.c](poptrie.c))
   - A pure, standard Poptrie library (6-bit stride, 64-way compression, direct pointing table).
2. **`sparse_louds`** ([sparse_louds.h](sparse_louds.h) / [sparse_louds.c](sparse_louds.c))
   - A standalone Bit-Parallel LOUDS-Sparse Succinct Trie module. Represents binary tries of up to 64 nodes in a 40-byte descriptor using parallel 64-bit bit-vectors, executing $O(1)$ branchless lookup via `popcnt`.
3. **`hpstrie`** ([hpstrie.h](hpstrie.h) / [hpstrie.c](hpstrie.c))
   - The hybrid trie coordinator. It analyzes subtree density during the build phase and compiles sparse subtrees into succinct LOUDS-sparse tries, delegating lookups to the appropriate backend.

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


