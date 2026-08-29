/*
 * arena.h - Growing Arena Allocator with customizable page allocation.
 */

#ifndef ARENA_H
#define ARENA_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Custom page allocation callbacks */
typedef void *(*arena_alloc_fn)(size_t size, void *user_data);
typedef void (*arena_free_fn)(void *ptr, size_t size, void *user_data);

typedef struct arena_block {
  struct arena_block *next;
  size_t capacity;
  size_t offset;
} arena_block_t;

typedef struct {
  arena_alloc_fn alloc_fn;
  arena_free_fn free_fn;
  void *user_data;
  arena_block_t *blocks;
  size_t default_page_size;
} arena_t;

/* Default allocator wrappers using standard malloc/free */
static inline void *arena_default_alloc(size_t size, void *user_data) {
  (void)user_data;
  return malloc(size);
}

static inline void arena_default_free(void *ptr, size_t size, void *user_data) {
  (void)size;
  (void)user_data;
  free(ptr);
}

/* Initialize the arena. Custom allocation requires a matching alloc/free pair;
 * otherwise the standard malloc/free pair is used. */
static inline void arena_init(arena_t *a, arena_alloc_fn alloc_fn,
                              arena_free_fn free_fn, void *user_data,
                              size_t default_page_size) {
  int use_custom = alloc_fn != NULL && free_fn != NULL;
  a->alloc_fn = use_custom ? alloc_fn : arena_default_alloc;
  a->free_fn = use_custom ? free_fn : arena_default_free;
  a->user_data = use_custom ? user_data : NULL;
  a->blocks = NULL;
  a->default_page_size = default_page_size ? default_page_size : 4096;
}

/* Free all blocks in the arena */
static inline void arena_destroy(arena_t *a) {
  if (!a)
    return;
  arena_block_t *curr = a->blocks;
  while (curr) {
    arena_block_t *next = curr->next;
    a->free_fn(curr, sizeof(arena_block_t) + curr->capacity, a->user_data);
    curr = next;
  }
  a->blocks = NULL;
}

/* Reset the arena, keeping the first block to avoid re-allocation overhead */
static inline void arena_reset(arena_t *a) {
  if (!a || !a->blocks)
    return;

  arena_block_t *first = a->blocks;
  arena_block_t *curr = first->next;
  while (curr) {
    arena_block_t *next = curr->next;
    a->free_fn(curr, sizeof(arena_block_t) + curr->capacity, a->user_data);
    curr = next;
  }
  first->next = NULL;
  first->offset = 0;
}

/* Allocate aligned memory from the arena */
static inline void *arena_alloc(arena_t *a, size_t size, size_t align) {
  if (!a || align == 0)
    return NULL;

  arena_block_t *block = a->blocks;
  size_t padding = 0;

  if (block) {
    uintptr_t current_ptr =
        (uintptr_t)block + sizeof(arena_block_t) + block->offset;
    padding = (align - (current_ptr % align)) % align;
    if (block->offset + padding + size <= block->capacity) {
      block->offset += padding;
      void *ptr =
          (void *)((uintptr_t)block + sizeof(arena_block_t) + block->offset);
      block->offset += size;
      memset(ptr, 0, size);
      return ptr;
    }
  }

  /* Allocate a new block */
  /* The payload may need to move forward by align - 1 bytes. Reserve that
   * slack in the block rather than advancing the returned pointer beyond the
   * allocation. */
  if (size > SIZE_MAX - (align - 1))
    return NULL;
  size_t required_size = size + (align - 1);
  size_t block_data_size = required_size > a->default_page_size
                               ? required_size
                               : a->default_page_size;
  if (block_data_size > SIZE_MAX - sizeof(arena_block_t))
    return NULL;
  size_t total_size = sizeof(arena_block_t) + block_data_size;
  arena_block_t *new_block =
      (arena_block_t *)a->alloc_fn(total_size, a->user_data);
  if (!new_block)
    return NULL;

  new_block->capacity = block_data_size;
  new_block->next = a->blocks;
  a->blocks = new_block;

  uintptr_t current_ptr = (uintptr_t)new_block + sizeof(arena_block_t);
  padding = (align - (current_ptr % align)) % align;
  new_block->offset = padding;
  void *ptr = (void *)((uintptr_t)new_block + sizeof(arena_block_t) +
                       new_block->offset);
  new_block->offset += size;
  memset(ptr, 0, size);
  return ptr;
}

/* Reallocate memory in the arena, optimizing in-place growth if possible */
static inline void *arena_realloc(arena_t *a, void *ptr, size_t old_size,
                                  size_t new_size, size_t align) {
  if (!a || align == 0)
    return NULL;
  if (!ptr) {
    return arena_alloc(a, new_size, align);
  }

  arena_block_t *block = a->blocks;
  if (block) {
    uintptr_t ptr_val = (uintptr_t)ptr;
    uintptr_t block_start = (uintptr_t)block + sizeof(arena_block_t);
    /* Check if ptr is the most recent allocation in the current block */
    if (ptr_val >= block_start && ptr_val < block_start + block->capacity) {
      if (ptr_val + old_size == block_start + block->offset) {
        if (new_size <= old_size) {
          block->offset -= old_size - new_size;
          return ptr;
        }
        size_t diff = new_size - old_size;
        if (diff <= block->capacity - block->offset) {
          block->offset += diff;
          memset((void *)(ptr_val + old_size), 0, diff);
          return ptr;
        }
      }
    }
  }

  /* Fallback: allocate new space and copy */
  void *new_ptr = arena_alloc(a, new_size, align);
  if (!new_ptr)
    return NULL;
  memcpy(new_ptr, ptr, old_size < new_size ? old_size : new_size);
  return new_ptr;
}

#ifdef __cplusplus
}
#endif

#endif /* ARENA_H */
