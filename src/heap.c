/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * First-fit heap with block splitting and full coalescing.
 */

#include "heap.h"
#include "os_config.h"
#include "cortex_m3.h"
#include <stddef.h>

typedef struct block {
    uint32_t      size;      /* payload bytes */
    uint32_t      magic;     /* BLK_USED / BLK_FREE: catches bad frees */
    struct block *next;
} block_t;

#define BLOCK_HDR  ((uint32_t)sizeof(block_t))
#define BLK_USED   0xA110CA7Eu
#define BLK_FREE   0xF4EEB10Cu

static uint8_t  heap_pool[HEAP_SIZE] __attribute__((aligned(8)));
static block_t *heap_list;
static uint32_t total_used;

void os_heap_init(void) {
    heap_list        = (block_t *)heap_pool;
    heap_list->size  = HEAP_SIZE - BLOCK_HDR;
    heap_list->magic = BLK_FREE;
    heap_list->next  = NULL;
    total_used       = 0;
}

void *os_malloc(uint32_t size) {
    if (size == 0 || size > HEAP_SIZE)
        return NULL;
    size = (size + 7u) & ~7u;                /* 8-byte alignment (AAPCS) */

    uint32_t key = irq_save();
    for (block_t *cur = heap_list; cur != NULL; cur = cur->next) {
        if (cur->magic != BLK_FREE || cur->size < size)
            continue;
        if (cur->size >= size + BLOCK_HDR + 8u) {    /* split */
            block_t *fresh = (block_t *)((uint8_t *)cur + BLOCK_HDR + size);
            fresh->size  = cur->size - size - BLOCK_HDR;
            fresh->magic = BLK_FREE;
            fresh->next  = cur->next;
            cur->size    = size;
            cur->next    = fresh;
        }
        cur->magic  = BLK_USED;
        total_used += cur->size;
        irq_restore(key);
        return (uint8_t *)cur + BLOCK_HDR;
    }
    irq_restore(key);
    return NULL;
}

void os_free(void *ptr) {
    if (ptr == NULL)
        return;
    uint8_t *p = (uint8_t *)ptr;
    if (p < heap_pool + BLOCK_HDR || p >= heap_pool + HEAP_SIZE)
        return;                               /* not from this heap */

    uint32_t key = irq_save();
    block_t *blk = (block_t *)(p - BLOCK_HDR);
    if (blk->magic != BLK_USED) {             /* double free / garbage */
        irq_restore(key);
        return;
    }
    blk->magic  = BLK_FREE;
    total_used -= blk->size;

    /* Coalesce every run of adjacent free blocks (both neighbours). */
    for (block_t *cur = heap_list; cur != NULL; cur = cur->next) {
        while (cur->magic == BLK_FREE && cur->next != NULL &&
               cur->next->magic == BLK_FREE) {
            cur->size += BLOCK_HDR + cur->next->size;
            cur->next  = cur->next->next;
        }
    }
    irq_restore(key);
}

uint32_t os_heap_used(void) {
    return total_used;
}

uint32_t os_heap_free(void) {
    uint32_t key = irq_save();
    uint32_t sum = 0;
    for (block_t *cur = heap_list; cur != NULL; cur = cur->next)
        if (cur->magic == BLK_FREE)
            sum += cur->size;
    irq_restore(key);
    return sum;
}
