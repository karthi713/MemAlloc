#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void *sbrk(intptr_t increment);

static const int MAGICAL_BYTES = 0x55;
static const int BLOCK_MARKER = 0xDD;
static const intptr_t PAGE_SIZE = 4096;

typedef struct main_hdr {
	int checker;
	bool lock;
	int amount_of_blocks;
	int amount_of_pages;
} main_hdr;

typedef struct blockhdr {
	int marker;
	struct blockhdr *prev;
	struct blockhdr *next;
	bool isUsed;
	size_t length;
} blockhdr;

static char *heap_start = NULL;

static main_hdr *get_malloc_header(void) {
	assert(heap_start != NULL);
	main_hdr *malloc_hdr = (main_hdr *)heap_start;
	assert(malloc_hdr->checker == MAGICAL_BYTES);
	return malloc_hdr;
}

static blockhdr *find_first_block(void) {
	main_hdr *malloc_hdr = get_malloc_header();
	return (blockhdr *)((char *)malloc_hdr + sizeof(main_hdr));
}

static blockhdr *find_last_block(void) {
	blockhdr *block = find_first_block();
	while (block->next != NULL) {
		block = block->next;
	}
	return block;
}

static blockhdr *find_previous_used_block(blockhdr *ptr) {
	blockhdr *mov_ptr = ptr;
	while (mov_ptr->prev != NULL) {
		mov_ptr = mov_ptr->prev;
		if (mov_ptr->isUsed) {
			return mov_ptr;
		}
	}
	return NULL;
}

static bool init_allocator(void) {
	if (heap_start != NULL) {
		return true;
	}

	void *start = sbrk(0);
	if (start == (void *)-1) {
		return false;
	}

	if (sbrk(PAGE_SIZE) == (void *)-1) {
		return false;
	}

	heap_start = (char *)start;
	main_hdr *malloc_hdr = (main_hdr *)heap_start;
	malloc_hdr->checker = MAGICAL_BYTES;
	malloc_hdr->lock = false;
	malloc_hdr->amount_of_blocks = 1;
	malloc_hdr->amount_of_pages = 1;

	blockhdr *first_block = (blockhdr *)(heap_start + sizeof(main_hdr));
	first_block->marker = BLOCK_MARKER;
	first_block->prev = NULL;
	first_block->next = NULL;
	first_block->isUsed = false;
	first_block->length = (size_t)PAGE_SIZE - sizeof(main_hdr) - sizeof(blockhdr);

	return true;
}

static void reduce_heap_size_if_possible(void) {
	blockhdr *last_block = find_last_block();
	blockhdr *prev_used_block = find_previous_used_block(last_block);
	(void)prev_used_block;

	if (last_block->isUsed) {
		return;
	}

	main_hdr *malloc_hdr = get_malloc_header();
	while (malloc_hdr->amount_of_pages > 1 && last_block->length > (size_t)PAGE_SIZE) {
		if (sbrk(-PAGE_SIZE) == (void *)-1) {
			break;
		}
		last_block->length -= (size_t)PAGE_SIZE;
		malloc_hdr->amount_of_pages -= 1;
	}
}

static void lock_allocator(main_hdr *malloc_hdr) {
	while (malloc_hdr->lock) {
		/* busy wait */
	}
	malloc_hdr->lock = true;
}

static void unlock_allocator(main_hdr *malloc_hdr) {
	malloc_hdr->lock = false;
}

static bool grow_heap(size_t required_payload) {
	main_hdr *malloc_hdr = get_malloc_header();
	blockhdr *last = find_last_block();

	size_t needed = required_payload;
	if (last->isUsed) {
		needed += sizeof(blockhdr);
	}

	size_t pages = (needed + (size_t)PAGE_SIZE - 1) / (size_t)PAGE_SIZE;
	intptr_t grow_bytes = (intptr_t)(pages * (size_t)PAGE_SIZE);

	if (sbrk(grow_bytes) == (void *)-1) {
		return false;
	}

	malloc_hdr->amount_of_pages += (int)pages;

	if (last->isUsed) {
		blockhdr *new_block = (blockhdr *)((char *)last + sizeof(blockhdr) + last->length);
		new_block->marker = BLOCK_MARKER;
		new_block->prev = last;
		new_block->next = NULL;
		new_block->isUsed = false;
		new_block->length = pages * (size_t)PAGE_SIZE - sizeof(blockhdr);
		last->next = new_block;
		malloc_hdr->amount_of_blocks += 1;
	} else {
		last->length += pages * (size_t)PAGE_SIZE;
	}

	return true;
}

static void split_block_if_needed(blockhdr *block, size_t size) {
	main_hdr *malloc_hdr = get_malloc_header();
	if (block->length <= size + sizeof(blockhdr) + 16U) {
		return;
	}

	size_t remaining = block->length - size - sizeof(blockhdr);
	blockhdr *new_block = (blockhdr *)((char *)block + sizeof(blockhdr) + size);
	new_block->marker = BLOCK_MARKER;
	new_block->prev = block;
	new_block->next = block->next;
	new_block->isUsed = false;
	new_block->length = remaining;

	if (new_block->next != NULL) {
		new_block->next->prev = new_block;
	}

	block->next = new_block;
	block->length = size;
	malloc_hdr->amount_of_blocks += 1;
}

void *add_used_block(size_t size) {
	main_hdr *malloc_hdr = get_malloc_header();
	lock_allocator(malloc_hdr);

	blockhdr *block = find_first_block();
	blockhdr *best = NULL;

	while (block != NULL) {
		assert(block->marker == BLOCK_MARKER);
		if (!block->isUsed && block->length >= size) {
			if (best == NULL || block->length < best->length) {
				best = block;
			}
		}
		block = block->next;
	}

	if (best == NULL) {
		if (!grow_heap(size)) {
			unlock_allocator(malloc_hdr);
			return NULL;
		}

		block = find_first_block();
		while (block != NULL) {
			if (!block->isUsed && block->length >= size) {
				if (best == NULL || block->length < best->length) {
					best = block;
				}
			}
			block = block->next;
		}
	}

	if (best == NULL) {
		unlock_allocator(malloc_hdr);
		return NULL;
	}

	best->isUsed = true;
	split_block_if_needed(best, size);
	unlock_allocator(malloc_hdr);
	return (void *)((char *)best + sizeof(blockhdr));
}

void *an_malloc(size_t size) {
	if (size == 0U) {
		return NULL;
	}
	if (!init_allocator()) {
		return NULL;
	}
	return add_used_block(size);
}

bool an_free(void *ptr) {
	if (ptr == NULL || heap_start == NULL) {
		return false;
	}

	main_hdr *malloc_hdr = get_malloc_header();
	lock_allocator(malloc_hdr);

	blockhdr *block = (blockhdr *)((char *)ptr - sizeof(blockhdr));
	if (block->marker != BLOCK_MARKER || !block->isUsed) {
		unlock_allocator(malloc_hdr);
		return false;
	}

	block->isUsed = false;
	memset(ptr, 0, block->length);

	if (block->next != NULL && !block->next->isUsed) {
		blockhdr *next_block = block->next;
		block->length += sizeof(blockhdr) + next_block->length;
		block->next = next_block->next;
		if (block->next != NULL) {
			block->next->prev = block;
		}
		malloc_hdr->amount_of_blocks -= 1;
	}

	if (block->prev != NULL && !block->prev->isUsed) {
		blockhdr *prev_block = block->prev;
		prev_block->length += sizeof(blockhdr) + block->length;
		prev_block->next = block->next;
		if (prev_block->next != NULL) {
			prev_block->next->prev = prev_block;
		}
		malloc_hdr->amount_of_blocks -= 1;
		block = prev_block;
	}

	(void)block;
	reduce_heap_size_if_possible();
	unlock_allocator(malloc_hdr);
	return true;
}

static void print_heap_state(const char *tag) {
	if (heap_start == NULL) {
		printf("%s: allocator not initialized\n", tag);
		return;
	}

	main_hdr *hdr = get_malloc_header();
	printf("%s: pages=%d blocks=%d\n", tag, hdr->amount_of_pages, hdr->amount_of_blocks);

	blockhdr *cur = find_first_block();
	int idx = 0;
	while (cur != NULL) {
		printf("  block[%d] used=%d size=%zu\n", idx, cur->isUsed ? 1 : 0, cur->length);
		cur = cur->next;
		idx += 1;
	}
}

int main(void) {
	printf("Custom allocator smoke test\n");

	int *arr = (int *)an_malloc(10 * sizeof(int));
	if (arr == NULL) {
		fprintf(stderr, "an_malloc failed for arr\n");
		return 1;
	}
	for (int i = 0; i < 10; i++) {
		arr[i] = i * i;
	}

	char *msg = (char *)an_malloc(64);
	if (msg == NULL) {
		fprintf(stderr, "an_malloc failed for msg\n");
		return 1;
	}
	strcpy(msg, "allocator is running");

	print_heap_state("after two allocations");
	printf("arr[3]=%d, msg=%s\n", arr[3], msg);

	if (!an_free(arr)) {
		fprintf(stderr, "an_free failed for arr\n");
		return 1;
	}
	print_heap_state("after freeing arr");

	void *x = an_malloc(24);
	if (x == NULL) {
		fprintf(stderr, "an_malloc failed for x\n");
		return 1;
	}
	print_heap_state("after re-allocation");

	if (!an_free(msg) || !an_free(x)) {
		fprintf(stderr, "an_free failed at end\n");
		return 1;
	}

	print_heap_state("after freeing all");
	printf("Test completed successfully\n");
	return 0;
}



























