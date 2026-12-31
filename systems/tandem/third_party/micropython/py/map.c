/*
 * This file is part of the MicroPython project, http://micropython.org/
 *
 * The MIT License (MIT)
 *
 * Copyright (c) 2013, 2014 Damien P. George
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "py/mpconfig.h"
#include "py/misc.h"
#include "py/runtime.h"

#if MICROPY_DEBUG_VERBOSE // print debugging info
#define DEBUG_PRINT (1)
#else // don't print debugging info
#define DEBUG_PRINT (0)
#define DEBUG_printf(...) (void)0
#endif

#if MICROPY_OPT_MAP_LOOKUP_CACHE
// MP_STATE_VM(map_lookup_cache) provides a cache of index to the last known
// position of that index in any map. On a cache hit, this allows
// short-circuiting the full linear search in the case of an ordered map
// (i.e. all builtin modules and objects' locals dicts), and computation of
// the hash (and potentially some linear probing) in the case of a regular
// map. Note the same cache is shared across all maps.

// Gets the index into the cache for this index. Shift down by two to remove
// mp_obj_t tag bits.
#define MAP_CACHE_OFFSET(index) ((((uintptr_t)(index)) >> 2) % MICROPY_OPT_MAP_LOOKUP_CACHE_SIZE)
// Gets the map cache entry for the corresponding index.
#define MAP_CACHE_ENTRY(index) (MP_STATE_VM(map_lookup_cache)[MAP_CACHE_OFFSET(index)])
// Retrieve the mp_obj_t at the location suggested by the cache.
#define MAP_CACHE_GET(map, index) (&(map)->table[MAP_CACHE_ENTRY(index) % (map)->alloc])
// Update the cache for this index.
#define MAP_CACHE_SET(index, pos) MAP_CACHE_ENTRY(index) = (pos) & 0xff;
#else
#define MAP_CACHE_SET(index, pos)
#endif

// This table of sizes is used to control the growth of hash tables.
// The first set of sizes are chosen so the allocation fits exactly in a
// 4-word GC block, and it's not so important for these small values to be
// prime.  The latter sizes are prime and increase at an increasing rate.
static const uint16_t hash_allocation_sizes[] = {
    0, 2, 4, 6, 8, 10, 12, // +2
    17, 23, 29, 37, 47, 59, 73, // *1.25
    97, 127, 167, 223, 293, 389, 521, 691, 919, 1223, 1627, 2161, // *1.33
    3229, 4831, 7243, 10861, 16273, 24407, 36607, 54907, // *1.5
};

static size_t get_hash_alloc_greater_or_equal_to(size_t x) {
    for (size_t i = 0; i < MP_ARRAY_SIZE(hash_allocation_sizes); i++) {
        if (hash_allocation_sizes[i] >= x) {
            return hash_allocation_sizes[i];
        }
    }
    // ran out of primes in the table!
    // return something sensible, at least make it odd
    return (x + x / 2) | 1;
}

/******************************************************************************/
/* map                                                                        */

// Tandem: dicts keep the order things were put in, as CPython's do. The entries come one after the other (one that was
// taken out leaves a gap); up to 8 are looked through, more have an index behind them: a table of 1 + an entry's number.
typedef struct {
    uint32_t fill;     // entries in use, gaps included
    uint32_t taken;    // places in the index in use
    uint32_t bits;     // it has 1 << bits places
    uint16_t at[];
} map_index_t;
#define MAP_SMALL (8)
#define MAP_WIDE(alloc) ((alloc) >= 0xffff)
#define MAP_INDEX(map) ((map_index_t *)((map)->table + (map)->alloc))

static uint32_t map_bits(size_t alloc) {
    uint32_t bits = 4;
    while (((size_t)3 << bits) / 4 <= alloc) {
        bits++;
    }
    return bits;
}
static size_t map_bytes(size_t alloc) {
    return alloc * sizeof(mp_map_elem_t) + (alloc <= MAP_SMALL ? 0 : sizeof(map_index_t) + ((size_t)(MAP_WIDE(alloc) ? 4 : 2) << map_bits(alloc)));
}
static mp_map_elem_t *map_new_table(size_t alloc) {
    mp_map_elem_t *t = (mp_map_elem_t *)m_malloc0(map_bytes(alloc));
    if (alloc > MAP_SMALL) {
        ((map_index_t *)(t + alloc))->bits = map_bits(alloc);
    }
    return t;
}
static inline uint32_t map_at(const map_index_t *ix, bool wide, uint32_t i) {
    return wide ? ((const uint32_t *)(const void *)ix->at)[i] : ix->at[i];
}
static inline void map_put(map_index_t *ix, bool wide, uint32_t i, uint32_t v) {
    if (wide) {
        ((uint32_t *)(void *)ix->at)[i] = v;
    } else {
        ix->at[i] = (uint16_t)v;
    }
}
static inline uint32_t map_hash(mp_obj_t index) {
    const uint32_t h = mp_obj_is_qstr(index) ? qstr_hash(MP_OBJ_QSTR_VALUE(index)) : (uint32_t)MP_OBJ_SMALL_INT_VALUE(mp_unary_op(MP_UNARY_OP_HASH, index));
    return h * 2654435761u;
}

void mp_map_init(mp_map_t *map, size_t n) {
    map->alloc = n;
    map->table = n == 0 ? NULL : map_new_table(n);
    map->used = 0;
    map->all_keys_are_qstrs = 1;
    map->is_fixed = 0;
    map->is_ordered = 0;
    map->is_indexed = 1;
}

void mp_map_copy(mp_map_t *map, const mp_map_t *from) {
    if (from->is_indexed) {
        const bool ordered = from->is_ordered;
        mp_map_init(map, from->alloc);
        if (from->alloc) {
            memcpy(map->table, from->table, map_bytes(from->alloc));
        }
        map->used = from->used;
        map->all_keys_are_qstrs = from->all_keys_are_qstrs;
        map->is_ordered = ordered;
        return;
    }
    mp_map_init(map, from->used);
    for (size_t i = 0; i < from->alloc; i++) {
        if (mp_map_slot_is_filled(from, i)) {
            mp_map_lookup(map, from->table[i].key, MP_MAP_LOOKUP_ADD_IF_NOT_FOUND)->value = from->table[i].value;
        }
    }
}

void mp_map_init_fixed_table(mp_map_t *map, size_t n, const mp_obj_t *table) {
    map->alloc = n;
    map->used = n;
    map->all_keys_are_qstrs = 1;
    map->is_fixed = 1;
    map->is_ordered = 1;
    map->is_indexed = 0;
    map->table = (mp_map_elem_t *)table;
}

// Differentiate from mp_map_clear() - semantics is different
void mp_map_deinit(mp_map_t *map) {
    if (!map->is_fixed) {
        m_del(mp_map_elem_t, map->table, map->alloc);
    }
    map->used = map->alloc = 0;
}

void mp_map_clear(mp_map_t *map) {
    if (!map->is_fixed) {
        m_del(mp_map_elem_t, map->table, map->alloc);
    }
    map->alloc = 0;
    map->used = 0;
    map->all_keys_are_qstrs = 1;
    map->is_fixed = 0;
    map->table = NULL;
}

// Its entries again, without the gaps, in a table with room for `alloc`.
static void map_rebuild(mp_map_t *map, size_t alloc) {
    const size_t old_alloc = map->alloc;
    const mp_map_elem_t *old = map->table;
    mp_map_elem_t *t = map_new_table(alloc);
    map_index_t *ix = alloc > MAP_SMALL ? (map_index_t *)(t + alloc) : NULL;
    const bool wide = MAP_WIDE(alloc);
    size_t n = 0;
    for (size_t i = 0; i < old_alloc; i++) {
        if (old[i].key == MP_OBJ_NULL || old[i].key == MP_OBJ_SENTINEL) {
            continue;
        }
        t[n] = old[i];
        if (ix) {
            const uint32_t mask = (1u << ix->bits) - 1;
            uint32_t p = map_hash(old[i].key) >> (32 - ix->bits);
            while (map_at(ix, wide, p)) {
                p = (p + 1) & mask;
            }
            map_put(ix, wide, p, (uint32_t)n + 1);
        }
        n++;
    }
    if (ix) {
        ix->fill = ix->taken = (uint32_t)n;
    }
    map->alloc = alloc;
    map->table = t;
    m_del(mp_map_elem_t, (mp_map_elem_t *)old, old_alloc);
}

static mp_map_elem_t *map_indexed_lookup(mp_map_t *map, mp_obj_t index, mp_map_lookup_kind_t kind, bool compare_only_ptrs) {
again:
    if (map->alloc <= MAP_SMALL) {
        mp_map_elem_t *e = map->table, *top = e + map->used;
        for (; e < top; e++) {
            if (e->key == index || (!compare_only_ptrs && mp_obj_equal(e->key, index))) {
                if (kind == MP_MAP_LOOKUP_REMOVE_IF_FOUND) {
                    // what it was goes after the last, for the caller to look at
                    const mp_obj_t value = e->value;
                    memmove(e, e + 1, (size_t)(top - e - 1) * sizeof(*e));
                    map->used--;
                    e = top - 1;
                    e->key = MP_OBJ_NULL;
                    e->value = value;
                    return e;
                }
                MAP_CACHE_SET(index, e - map->table);
                return e;
            }
        }
        if (kind != MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
            return NULL;
        }
        if (map->used == map->alloc) {
            map_rebuild(map, map->alloc < 4 ? 4 : map->alloc * 2);
            goto again;
        }
        e = map->table + map->used++;
        e->key = index;
        e->value = MP_OBJ_NULL;
        if (!mp_obj_is_qstr(index)) {
            map->all_keys_are_qstrs = 0;
        }
        return e;
    }
    const uint32_t hash = map_hash(index);
    map_index_t *ix = MAP_INDEX(map);
    const bool wide = MAP_WIDE(map->alloc);
    const uint32_t mask = (1u << ix->bits) - 1;
    uint32_t p = hash >> (32 - ix->bits);
    for (uint32_t v; (v = map_at(ix, wide, p)) != 0; p = (p + 1) & mask) {
        mp_map_elem_t *e = &map->table[v - 1];
        if (e->key != index && (compare_only_ptrs || e->key == MP_OBJ_NULL || e->key == MP_OBJ_SENTINEL || !mp_obj_equal(e->key, index))) {
            continue;
        }
        if (kind == MP_MAP_LOOKUP_REMOVE_IF_FOUND) {
            map->used--;
            e->key = MP_OBJ_SENTINEL;
            // the last ones can be used again (what the index says of them is seen to be wrong, by the key)
            while (ix->fill && map->table[ix->fill - 1].key == MP_OBJ_SENTINEL) {
                map->table[--ix->fill].key = MP_OBJ_NULL;
            }
            return e;
        }
        MAP_CACHE_SET(index, v - 1);
        return e;
    }
    if (kind != MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
        return NULL;
    }
    if (ix->fill == map->alloc || ix->taken >= mask - (mask >> 2)) {
        map_rebuild(map, map->used * 4 > map->alloc * 3 ? map->alloc * 2 : map->alloc);
        goto again;
    }
    map_put(ix, wide, p, ++ix->fill);
    ix->taken++;
    map->used++;
    mp_map_elem_t *e = &map->table[ix->fill - 1];
    e->key = index;
    e->value = MP_OBJ_NULL;
    if (!mp_obj_is_qstr(index)) {
        map->all_keys_are_qstrs = 0;
    }
    return e;
}

// MP_MAP_LOOKUP behaviour:
//  - returns NULL if not found, else the slot it was found in with key,value non-null
// MP_MAP_LOOKUP_ADD_IF_NOT_FOUND behaviour:
//  - returns slot, with key non-null and value=MP_OBJ_NULL if it was added
// MP_MAP_LOOKUP_REMOVE_IF_FOUND behaviour:
//  - returns NULL if not found, else the slot if was found in with key null and value non-null
mp_map_elem_t *MICROPY_WRAP_MP_MAP_LOOKUP(mp_map_lookup)(mp_map_t * map, mp_obj_t index, mp_map_lookup_kind_t lookup_kind) {
    // If the map is a fixed array then we must only be called for a lookup
    assert(!map->is_fixed || lookup_kind == MP_MAP_LOOKUP);

    #if MICROPY_OPT_MAP_LOOKUP_CACHE
    // Try the cache for lookup or add-if-not-found.
    if (lookup_kind != MP_MAP_LOOKUP_REMOVE_IF_FOUND && map->alloc) {
        mp_map_elem_t *slot = MAP_CACHE_GET(map, index);
        // Note: Just comparing key for value equality will have false negatives, but
        // these will be handled by the regular path below.
        if (slot->key == index) {
            return slot;
        }
    }
    #endif

    // Work out if we can compare just pointers
    bool compare_only_ptrs = map->all_keys_are_qstrs;
    if (compare_only_ptrs) {
        if (mp_obj_is_qstr(index)) {
            // Index is a qstr, so can just do ptr comparison.
        } else if (mp_obj_is_exact_type(index, &mp_type_str)) {
            // Index is a non-interned string.
            // We can either intern the string, or force a full equality comparison.
            // We chose the latter, since interning costs time and potentially RAM,
            // and it won't necessarily benefit subsequent calls because these calls
            // most likely won't pass the newly-interned string.
            compare_only_ptrs = false;
        } else if (lookup_kind != MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
            // If we are not adding, then we can return straight away a failed
            // lookup because we know that the index will never be found.
            return NULL;
        }
    }

    if (map->is_indexed) {
        return map_indexed_lookup(map, index, lookup_kind, compare_only_ptrs);
    }

    // a table that was made beforehand is looked through
    {
        for (mp_map_elem_t *elem = &map->table[0], *top = &map->table[map->used]; elem < top; elem++) {
            if (elem->key == index || (!compare_only_ptrs && mp_obj_equal(elem->key, index))) {
                MAP_CACHE_SET(index, elem - map->table);
                return elem;
            }
        }
        return NULL;
    }
}

/******************************************************************************/
/* set                                                                        */

#if MICROPY_PY_BUILTINS_SET

void mp_set_init(mp_set_t *set, size_t n) {
    set->alloc = n;
    set->used = 0;
    set->table = m_new0(mp_obj_t, set->alloc);
}

static void mp_set_rehash(mp_set_t *set) {
    size_t old_alloc = set->alloc;
    mp_obj_t *old_table = set->table;
    set->alloc = get_hash_alloc_greater_or_equal_to(set->alloc + 1);
    set->used = 0;
    set->table = m_new0(mp_obj_t, set->alloc);
    for (size_t i = 0; i < old_alloc; i++) {
        if (old_table[i] != MP_OBJ_NULL && old_table[i] != MP_OBJ_SENTINEL) {
            mp_set_lookup(set, old_table[i], MP_MAP_LOOKUP_ADD_IF_NOT_FOUND);
        }
    }
    m_del(mp_obj_t, old_table, old_alloc);
}

mp_obj_t mp_set_lookup(mp_set_t *set, mp_obj_t index, mp_map_lookup_kind_t lookup_kind) {
    // Note: lookup_kind can be MP_MAP_LOOKUP_ADD_IF_NOT_FOUND_OR_REMOVE_IF_FOUND which
    // is handled by using bitwise operations.

    if (set->alloc == 0) {
        if (lookup_kind & MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
            mp_set_rehash(set);
        } else {
            return MP_OBJ_NULL;
        }
    }
    mp_uint_t hash = MP_OBJ_SMALL_INT_VALUE(mp_unary_op(MP_UNARY_OP_HASH, index));
    size_t pos = hash % set->alloc;
    size_t start_pos = pos;
    mp_obj_t *avail_slot = NULL;
    for (;;) {
        mp_obj_t elem = set->table[pos];
        if (elem == MP_OBJ_NULL) {
            // found NULL slot, so index is not in table
            if (lookup_kind & MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
                if (avail_slot == NULL) {
                    avail_slot = &set->table[pos];
                }
                set->used++;
                *avail_slot = index;
                return index;
            } else {
                return MP_OBJ_NULL;
            }
        } else if (elem == MP_OBJ_SENTINEL) {
            // found deleted slot, remember for later
            if (avail_slot == NULL) {
                avail_slot = &set->table[pos];
            }
        } else if (mp_obj_equal(elem, index)) {
            // found index
            if (lookup_kind & MP_MAP_LOOKUP_REMOVE_IF_FOUND) {
                // delete element
                set->used--;
                if (set->table[(pos + 1) % set->alloc] == MP_OBJ_NULL) {
                    // optimisation if next slot is empty
                    set->table[pos] = MP_OBJ_NULL;
                } else {
                    set->table[pos] = MP_OBJ_SENTINEL;
                }
            }
            return elem;
        }

        // not yet found, keep searching in this table
        pos = (pos + 1) % set->alloc;

        if (pos == start_pos) {
            // search got back to starting position, so index is not in table
            if (lookup_kind & MP_MAP_LOOKUP_ADD_IF_NOT_FOUND) {
                if (avail_slot != NULL) {
                    // there was an available slot, so use that
                    set->used++;
                    *avail_slot = index;
                    return index;
                } else {
                    // not enough room in table, rehash it
                    mp_set_rehash(set);
                    // restart the search for the new element
                    start_pos = pos = hash % set->alloc;
                }
            } else {
                return MP_OBJ_NULL;
            }
        }
    }
}

mp_obj_t mp_set_remove_first(mp_set_t *set) {
    for (size_t pos = 0; pos < set->alloc; pos++) {
        if (mp_set_slot_is_filled(set, pos)) {
            mp_obj_t elem = set->table[pos];
            // delete element
            set->used--;
            if (set->table[(pos + 1) % set->alloc] == MP_OBJ_NULL) {
                // optimisation if next slot is empty
                set->table[pos] = MP_OBJ_NULL;
            } else {
                set->table[pos] = MP_OBJ_SENTINEL;
            }
            return elem;
        }
    }
    return MP_OBJ_NULL;
}

void mp_set_clear(mp_set_t *set) {
    m_del(mp_obj_t, set->table, set->alloc);
    set->alloc = 0;
    set->used = 0;
    set->table = NULL;
}

#endif // MICROPY_PY_BUILTINS_SET

#if defined(DEBUG_PRINT) && DEBUG_PRINT
void mp_map_dump(mp_map_t *map) {
    for (size_t i = 0; i < map->alloc; i++) {
        if (map->table[i].key != MP_OBJ_NULL) {
            mp_obj_print(map->table[i].key, PRINT_REPR);
        } else {
            DEBUG_printf("(nil)");
        }
        DEBUG_printf(": %p\n", map->table[i].value);
    }
    DEBUG_printf("---\n");
}
#endif
