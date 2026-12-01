/* Run from clibs:
 * rtk proxy clang -std=gnu89 -Wall -Wextra test_pch_ds.c -o /tmp/clibs-test-pch-ds
 * rtk proxy /tmp/clibs-test-pch-ds
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *dirty_realloc(void *ptr, size_t size)
{
    int fresh = ptr == NULL;
    void *result = realloc(ptr, size);
    assert(result != NULL);
    if (fresh)
        memset(result, 0xa5, size);
    return result;
}

#define PCH_REALLOC(A, P, N) dirty_realloc(P, N)
#define PCH_FREE(A, P) free(P)
#define PCH_DS_IMPLEMENTATION
#include "pch_ds.h"

typedef struct
{
    int key;
    int value;
} Entry;

int main(void)
{
    Entry *map = NULL;
    int first = 0, second = 8, fixed = 1000, moving = 0, next;

    /* Array iteration and cloning must respect bounds and allocation ownership. */
    {
        int *values = NULL, *copy = NULL, *empty = NULL, *original_copy;
        int source_arena = 0, destination_arena = 0;
        int value = -1, visits = 0;
        size_t i;

        arrforeach(i, value, values) { ++visits; }
        assert(visits == 0 && value == -1);
        arrinit(values, &source_arena);
        arrforeach(i, value, values) { ++visits; }
        assert(visits == 0 && value == -1);
        arrpush(values, 0);
        arrforeach(i, value, values)
        {
            assert(i == 0 && value == 0);
            ++visits;
        }
        assert(visits == 1);

        arrsetcap(values, 64);
        PCH_DS_HDR(values)->meta.ring.head = 7;
        PCH_DS_HDR(values)->meta.ring.tail = 11;
        arrclone(values, copy, &destination_arena);
        assert(arrlen(copy) == 1 && arrcap(copy) == 1 && copy[0] == 0);
        assert(PCH_DS_HDR(copy)->arena == &destination_arena);
        assert(PCH_DS_HDR(copy)->meta.ring.head == 7 && PCH_DS_HDR(copy)->meta.ring.tail == 11);
        original_copy = copy;
        arrclone(copy, copy, &destination_arena);
        assert(copy == original_copy && arrlen(copy) == 1 && copy[0] == 0);

        arrpush(copy, 42);
        arrclone(copy, values, &source_arena);
        assert(arrlen(values) == 2 && arrcap(values) == 64);
        assert(PCH_DS_HDR(values)->arena == &source_arena);
        assert(values[0] == 0 && values[1] == 42);
        arrclone(empty, copy, &destination_arena);
        assert(arrlen(copy) == 0 && arrcap(copy) == 2);
        assert(PCH_DS_HDR(copy)->arena == &destination_arena);
        arrclone(values, copy, &destination_arena);
        assert(arrlen(copy) == 2 && copy[0] == 0 && copy[1] == 42);
        arrforeach(i, value, copy) { assert(value == (i == 0 ? 0 : 42)); }
        assert(i == 2);
        arrfree(values);
        arrfree(copy);
    }

    /* High key bits must affect the bucket selected by a low-bit mask. */
    {
        unsigned char used[4096] = {0};
        size_t i, distinct = 0;
        for (i = 0; i < 1024; ++i)
        {
            size_t key = i << (sizeof(i) * CHAR_BIT - 10);
            size_t bucket = pch_hash_bytes_fast(&key, sizeof(key)) & 4095;
            if (!used[bucket])
            {
                used[bucket] = 1;
                ++distinct;
            }
        }
        assert(distinct > 768);
    }

    /* Strings with a shared prefix should not cluster in a single bucket. */
    {
        unsigned char used[4096] = {0};
        unsigned i, distinct = 0;
        char key[9];
        for (i = 0; i < 1024; ++i)
        {
            size_t bucket;
            snprintf(key, sizeof(key), "item%04u", i);
            bucket = pch_hash_string_fast(key) & 4095;
            if (!used[bucket])
            {
                used[bucket] = 1;
                ++distinct;
            }
        }
        assert(distinct > 768);
    }

    /* Fresh maps must work with memory that was not already zeroed. */
    bhinit(map, NULL);
    while ((pch_hash_bytes_fast(&first, sizeof(first)) & 7) !=
           (pch_hash_bytes_fast(&second, sizeof(second)) & 7))
        ++second;
    bhput(map, first, 10);
    bhput(map, second, 20);
    assert(mlen(map) == 2);
    assert(bhgeti(map, first) >= 0 && bhget(map, first) == 10);
    assert(bhgeti(map, second) >= 0 && bhget(map, second) == 20);

    /* These keys collide in the default eight buckets. Search beyond deletion. */
    assert(bhdel(map, first));
    bhput(map, second, 30);
    assert(mlen(map) == 1);
    assert(bhgeti(map, second) >= 0 && bhget(map, second) == 30);

    /* Repeated movement must not exhaust tombstones and lose a live entry. */
    mclear(map);
    bhput(map, fixed, 40);
    bhput(map, moving, 50);
    for (next = 1; next <= 64; next++)
    {
        assert(bhdel(map, moving));
        bhput(map, next, 50);
        assert(mlen(map) == 2);
        assert(bhgeti(map, fixed) >= 0 && bhget(map, fixed) == 40);
        assert(bhgeti(map, next) >= 0 && bhget(map, next) == 50);
        moving = next;
    }
    mfree(map);
    puts("pch_ds regression checks passed.");
    return 0;
}
