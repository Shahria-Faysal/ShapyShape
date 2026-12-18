/*
 * src/compiler/symbol_table.c
 *
 * Symbol table: growable array of symbols + open-addressing hash index.
 * See include/symbol_table.h.
 */
#include "symbol_table.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define INITIAL_SLOTS 16u   /* must be a power of two */

struct SymbolTable {
    Symbol *symbols;        /* in declaration order                        */
    size_t  count;
    size_t  capacity;

    size_t *slots;          /* hash index: 0 = empty, else symbol index + 1 */
    size_t  slot_count;     /* always a power of two                        */
};

/* ------------------------------------------------------------------------
 * Hashing
 * ---------------------------------------------------------------------- */

/* FNV-1a: a simple, well-known string hash. */
static uint32_t hash_name(StringRef name)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < name.length; i++) {
        hash ^= (unsigned char)name.start[i];
        hash *= 16777619u;
    }
    return hash;
}

static int names_equal(StringRef a, StringRef b)
{
    return a.length == b.length && memcmp(a.start, b.start, a.length) == 0;
}

/* Return the slot that holds `name`, or the empty slot where it belongs.
 * The table is never full (load factor <= 1/2), so the loop always ends. */
static size_t find_slot(const SymbolTable *table, StringRef name)
{
    size_t mask = table->slot_count - 1;
    size_t slot = hash_name(name) & mask;

    while (table->slots[slot] != 0) {
        const Symbol *symbol = &table->symbols[table->slots[slot] - 1];
        if (names_equal(symbol->name, name)) {
            return slot;
        }
        slot = (slot + 1) & mask;           /* linear probing */
    }
    return slot;
}

/* Rebuild the hash index with `new_slot_count` slots. On failure the table
 * is left exactly as it was. */
static int rehash(SymbolTable *table, size_t new_slot_count)
{
    size_t *slots = calloc(new_slot_count, sizeof *slots);
    if (slots == NULL) {
        return 0;
    }

    size_t mask = new_slot_count - 1;
    for (size_t i = 0; i < table->count; i++) {
        size_t slot = hash_name(table->symbols[i].name) & mask;
        while (slots[slot] != 0) {
            slot = (slot + 1) & mask;
        }
        slots[slot] = i + 1;
    }

    free(table->slots);
    table->slots      = slots;
    table->slot_count = new_slot_count;
    return 1;
}

/* ------------------------------------------------------------------------
 * Public functions
 * ---------------------------------------------------------------------- */

SymbolTable *symtab_create(void)
{
    SymbolTable *table = calloc(1, sizeof *table);
    if (table == NULL) {
        return NULL;
    }
    table->slots = calloc(INITIAL_SLOTS, sizeof *table->slots);
    if (table->slots == NULL) {
        free(table);
        return NULL;
    }
    table->slot_count = INITIAL_SLOTS;
    return table;
}

void symtab_destroy(SymbolTable *table)
{
    if (table == NULL) {
        return;
    }
    free(table->symbols);
    free(table->slots);
    free(table);
}

SymtabStatus symtab_declare(SymbolTable *table, StringRef name, ShapeKind kind,
                            SourceLocation loc, const Shape *shape,
                            const Symbol **existing)
{
    size_t slot = find_slot(table, name);
    if (table->slots[slot] != 0) {
        if (existing != NULL) {
            *existing = &table->symbols[table->slots[slot] - 1];
        }
        return SYMTAB_DUPLICATE;
    }

    /* Keep the hash table at most half full. */
    if ((table->count + 1) * 2 > table->slot_count) {
        if (!rehash(table, table->slot_count * 2)) {
            return SYMTAB_OUT_OF_MEMORY;
        }
        slot = find_slot(table, name);      /* slots moved: look again */
    }

    if (table->count == table->capacity) {
        size_t  new_capacity = table->capacity == 0 ? 8 : table->capacity * 2;
        Symbol *bigger = realloc(table->symbols, new_capacity * sizeof *bigger);
        if (bigger == NULL) {
            return SYMTAB_OUT_OF_MEMORY;
        }
        table->symbols  = bigger;
        table->capacity = new_capacity;
    }

    Symbol *symbol = &table->symbols[table->count];
    symbol->name   = name;
    symbol->kind   = kind;
    symbol->loc    = loc;
    symbol->shape  = shape;
    symbol->index  = table->count;
    table->count++;

    table->slots[slot] = table->count;      /* index + 1 */
    return SYMTAB_INSERTED;
}

const Symbol *symtab_lookup(const SymbolTable *table, StringRef name)
{
    size_t slot = find_slot(table, name);
    if (table->slots[slot] == 0) {
        return NULL;
    }
    return &table->symbols[table->slots[slot] - 1];
}

size_t symtab_count(const SymbolTable *table)
{
    return table->count;
}

const Symbol *symtab_at(const SymbolTable *table, size_t index)
{
    if (index >= table->count) {
        return NULL;
    }
    return &table->symbols[index];
}

void symtab_print(const SymbolTable *table, FILE *out)
{
    fprintf(out, "Symbol table (%lu shape%s)\n", (unsigned long)table->count,
            table->count == 1 ? "" : "s");
    if (table->count == 0) {
        return;
    }

    size_t name_width = 4;                   /* at least as wide as "Name" */
    for (size_t i = 0; i < table->count; i++) {
        if (table->symbols[i].name.length > name_width) {
            name_width = table->symbols[i].name.length;
        }
    }

    fprintf(out, "  %-3s %-*s  %-9s  %-8s  %-10s  %s\n", "#", (int)name_width,
            "Name", "Kind", "Declared", "Properties", "Animations");

    for (size_t i = 0; i < table->count; i++) {
        const Symbol *symbol = &table->symbols[i];
        char declared[32];
        snprintf(declared, sizeof declared, "%d:%d", symbol->loc.line,
                 symbol->loc.column);

        unsigned long properties = symbol->shape ? (unsigned long)symbol->shape->property_count : 0;
        unsigned long animations = symbol->shape ? (unsigned long)symbol->shape->animation_count : 0;

        fprintf(out, "  %-3lu %-*.*s  %-9s  %-8s  %-10lu  %lu\n",
                (unsigned long)symbol->index, (int)name_width,
                (int)symbol->name.length, symbol->name.start,
                ast_shape_kind_name(symbol->kind), declared, properties,
                animations);
    }
}
