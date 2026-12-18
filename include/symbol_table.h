/*
 * include/symbol_table.h
 *
 * Symbol table for MotionC. It records every declared shape (name, kind,
 * where it was declared, and a pointer to its AST node) so that duplicate
 * names can be detected and later phases can look shapes up by name.
 *
 * Data structure: the symbols live in a growable array (so they keep their
 * declaration order), and a hash table of array indexes (open addressing,
 * linear probing) gives fast lookup by name.
 *
 * Ownership:
 *   - The table owns its two internal arrays; symtab_destroy() frees them.
 *   - A Symbol does NOT own its name or its Shape: both point into the
 *     source text and the AST, which must outlive the table.
 *   - Pointers returned by symtab_lookup()/symtab_at()/the `existing`
 *     out-parameter stay valid only until the next symtab_declare().
 */
#ifndef MOTIONC_SYMBOL_TABLE_H
#define MOTIONC_SYMBOL_TABLE_H

#include <stddef.h>
#include <stdio.h>

#include "ast.h"

typedef struct {
    StringRef      name;
    ShapeKind      kind;
    SourceLocation loc;     /* location of the shape keyword              */
    const Shape   *shape;   /* the AST node (not owned); may be NULL      */
    size_t         index;   /* declaration order, starting at 0           */
} Symbol;

typedef struct SymbolTable SymbolTable;

typedef enum {
    SYMTAB_INSERTED,
    SYMTAB_DUPLICATE,       /* the name is already declared */
    SYMTAB_OUT_OF_MEMORY
} SymtabStatus;

/* Create an empty table. Returns NULL if memory runs out. */
SymbolTable *symtab_create(void);

/* Free the table. NULL is allowed. */
void symtab_destroy(SymbolTable *table);

/* Declare a shape. On SYMTAB_DUPLICATE nothing is added and, if `existing`
 * is not NULL, *existing is set to the earlier declaration. */
SymtabStatus symtab_declare(SymbolTable *table, StringRef name, ShapeKind kind,
                            SourceLocation loc, const Shape *shape,
                            const Symbol **existing);

/* Find a shape by name; NULL if it is not declared. */
const Symbol *symtab_lookup(const SymbolTable *table, StringRef name);

size_t        symtab_count(const SymbolTable *table);
const Symbol *symtab_at(const SymbolTable *table, size_t index);

/* Print the table as aligned text (used by `motionc check`). */
void symtab_print(const SymbolTable *table, FILE *out);

#endif /* MOTIONC_SYMBOL_TABLE_H */
