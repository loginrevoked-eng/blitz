#include "db.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* I don't have the original db.c, so this whole file is a best-effort
 * implementation of db.h's declared contract, written to make main.c's
 * use of the abstraction compile and work -- not a drop-in replacement
 * for whatever db.c you already have. If you do already have one, use
 * these two additions (db_query_rows / db_rowset_free) and their
 * declarations in db.h, and ignore the rest of this file. */

int db_open(SqliteDB *db, const char *path)
{
    return sqlite3_open(path, &db->conn) == SQLITE_OK ? 0 : -1;
}

void db_close(SqliteDB *db)
{
    if (db->conn) {
        sqlite3_close(db->conn);
        db->conn = NULL;
    }
}

/* ASSUMPTION: in columns_def, DbField.name is the column name and
 * DbField.value is its SQL type ("TEXT", "INTEGER", ...) -- columns_def
 * describes schema, not row data, so value can't mean the same thing it
 * does in db_upsert_row's `row` argument. Adjust if your real db.c used
 * a different convention. */
int db_create_table(SqliteDB *db, const char *table, const DbField *columns_def,
                     int count, const char *primary_key)
{
    char sql[4096];
    int off = snprintf(sql, sizeof sql, "CREATE TABLE IF NOT EXISTS %s (", table);

    for (int i = 0; i < count && off < (int)sizeof sql; i++) {
        int is_pk = primary_key && strcmp(columns_def[i].name, primary_key) == 0;
        off += snprintf(sql + off, sizeof sql - off, "%s%s %s%s",
                        i ? ", " : "", columns_def[i].name, columns_def[i].value,
                        is_pk ? " PRIMARY KEY" : "");
    }
    snprintf(sql + off, sizeof sql - off, ");");

    char *errmsg = NULL;
    int rc = sqlite3_exec(db->conn, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        sqlite3_free(errmsg);
        return -1;
    }
    return 0;
}

/* Adds any of `names` that don't already exist, as TEXT columns. */
int db_ensure_columns(SqliteDB *db, const char *table, const char **names, int count)
{
    for (int i = 0; i < count; i++) {
        char sql[512];
        snprintf(sql, sizeof sql, "ALTER TABLE %s ADD COLUMN %s TEXT;", table, names[i]);

        char *errmsg = NULL;
        int rc = sqlite3_exec(db->conn, sql, NULL, NULL, &errmsg);
        if (rc != SQLITE_OK) {
            int already_exists = errmsg && strstr(errmsg, "duplicate column") != NULL;
            sqlite3_free(errmsg);
            if (!already_exists)
                return -1;
        }
    }
    return 0;
}

/* INSERT ... ON CONFLICT(primary_key) DO UPDATE, binding every value as
 * text (DbField.value is a string either way). */
int db_upsert_row(SqliteDB *db, const char *table, const DbField *row, int count,
                   const char *primary_key)
{
    char cols[1024] = {0}, placeholders[256] = {0}, updates[2048] = {0};
    int coff = 0, poff = 0, uoff = 0;

    for (int i = 0; i < count; i++) {
        coff += snprintf(cols + coff, sizeof cols - coff, "%s%s", i ? ", " : "", row[i].name);
        poff += snprintf(placeholders + poff, sizeof placeholders - poff, "%s?", i ? ", " : "");
        if (!primary_key || strcmp(row[i].name, primary_key) != 0) {
            uoff += snprintf(updates + uoff, sizeof updates - uoff, "%s%s=excluded.%s",
                             uoff ? ", " : "", row[i].name, row[i].name);
        }
    }

    char sql[4096];
    snprintf(sql, sizeof sql,
             "INSERT INTO %s (%s) VALUES (%s) ON CONFLICT(%s) DO UPDATE SET %s;",
             table, cols, placeholders, primary_key ? primary_key : "", updates);

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK)
        return -1;

    for (int i = 0; i < count; i++)
        sqlite3_bind_text(stmt, i + 1, row[i].value, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* Reads every row of `table` into *out, coercing every column's value to
 * text regardless of its SQL type, with the real column names -- so a
 * caller never needs to know the schema or the underlying DB engine. */
int db_query_rows(SqliteDB *db, const char *table, DbRowSet *out)
{
    char sql[256];
    snprintf(sql, sizeof sql, "SELECT * FROM %s;", table);

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK)
        return -1;

    out->rows = NULL;
    out->row_count = 0;
    int cap = 0;
    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (out->row_count == cap) {
            cap = cap ? cap * 2 : 16;
            DbRow *grown = realloc(out->rows, (size_t)cap * sizeof *grown);
            if (!grown) {
                sqlite3_finalize(stmt);
                db_rowset_free(out);
                return -1;
            }
            out->rows = grown;
        }

        DbRow *dst = &out->rows[out->row_count++];
        int ncols = sqlite3_column_count(stmt);
        if (ncols > (int)(sizeof dst->fields / sizeof dst->fields[0]))
            ncols = (int)(sizeof dst->fields / sizeof dst->fields[0]);
        dst->field_count = ncols;

        for (int i = 0; i < ncols; i++) {
            const char *name = sqlite3_column_name(stmt, i);
            const unsigned char *text = sqlite3_column_text(stmt, i);
            snprintf(dst->fields[i].name, sizeof dst->fields[i].name, "%s", name ? name : "");
            snprintf(dst->fields[i].value, sizeof dst->fields[i].value, "%s",
                    text ? (const char *)text : "");
        }
    }
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        db_rowset_free(out);
        return -1;
    }
    return 0;
}

void db_rowset_free(DbRowSet *out)
{
    free(out->rows);
    out->rows = NULL;
    out->row_count = 0;
}