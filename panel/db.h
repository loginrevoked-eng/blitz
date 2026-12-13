#ifndef DB_H
#define DB_H

#include <sqlite3.h>

typedef struct {
    sqlite3 *conn;
} SqliteDB;

typedef struct {
    char name[64];
    char value[256];
} DbField;

int db_open(SqliteDB *db, const char *path);
void db_close(SqliteDB *db);

int db_create_table(SqliteDB *db, const char *table, const DbField *columns_def, int count,
                     const char *primary_key);
int db_ensure_columns(SqliteDB *db, const char *table, const char **names, int count);
int db_upsert_row(SqliteDB *db, const char *table, const DbField *row, int count, const char *primary_key);

/* --- generic read, added for callers (e.g. main.c) that must stay
 * agnostic to the underlying DB engine and to any particular table's
 * schema --------------------------------------------------------------- */

typedef struct {
    DbField fields[32]; /* every column of one row, as name/value text pairs */
    int field_count;
} DbRow;

typedef struct {
    DbRow *rows; /* heap-allocated, db_rowset_free() owns it */
    int row_count;
} DbRowSet;

/* Reads every row of `table` into *out. Every column's value is coerced
 * to text, whatever its SQL type, and returned under its real column
 * name -- so the caller needs to know neither the schema nor the engine.
 * Returns 0 on success; caller must db_rowset_free(out) either way after
 * a successful call. */
int db_query_rows(SqliteDB *db, const char *table, DbRowSet *out);
void db_rowset_free(DbRowSet *out);

#endif