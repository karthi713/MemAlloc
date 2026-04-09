# memalloc

A small custom heap allocator implemented in C using `sbrk`, with a built-in smoke test in `main`.

## What it does

- Initializes a private heap region on first allocation.
- Tracks allocator-level metadata (`main_hdr`) and per-block metadata (`blockhdr`).
- Uses a best-fit search to choose free blocks for allocation.
- Splits larger free blocks when possible.
- Coalesces adjacent free blocks during free.
- Attempts to shrink the heap in page-sized chunks when the tail block is free.

## Public API

- `void *an_malloc(size_t size)`
- `bool an_free(void *ptr)`

These are implemented in `memalloc.c`.

## Build

```bash
gcc -std=c11 -Wall -Wextra -pedantic -O2 memalloc.c -o memalloc
```

## Run

```bash
./memalloc
```

Expected output includes heap state snapshots and ends with:

```text
Test completed successfully
```

## High-level design

- The allocator reserves memory in page-sized chunks (`PAGE_SIZE = 4096`).
- The first page stores:
  - `main_hdr` at the heap start
  - the first free `blockhdr` immediately after `main_hdr`
- Each block stores:
  - linked list pointers (`prev`, `next`)
  - usage bit (`isUsed`)
  - payload length (`length`)
  - a marker (`BLOCK_MARKER`) for basic validation
- Allocated pointer returned to callers points to payload bytes right after `blockhdr`.

## Notes and limitations

- Synchronization uses a simple busy-wait lock (`main_hdr.lock`), not a robust thread-safe primitive.
- Uses `sbrk`, which is considered legacy on many systems and is not portable to all platforms.
- There is no `realloc`/`calloc` implementation yet.
- Error checking is minimal and intended for learning/demo purposes.

## File

- `memalloc.c`: allocator implementation and smoke test `main`.
