#include "task.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TASK_TABLE = "libtasks";

bool task_store_init(SqliteDB *db) {
    if (!db) {
        return false;
    }

    DbField cols[5] = {
        { .name = "name",          .value = "TEXT" },
        { .name = "url",           .value = "TEXT" },
        { .name = "exported_sym",  .value = "TEXT" },
        { .name = "interval",      .value = "INTEGER" },
        { .name = "last_executed", .value = "INTEGER" }
    };

    return db_create_table(db, TASK_TABLE, cols, 5, "name") == 0;
}

bool task_store_upsert(SqliteDB *db, const libtask_t *meta) {
    if (!db || !meta || meta->name[0] == '\0') {
        return false;
    }

    DbField row[5];

    snprintf(row[0].name, sizeof(row[0].name), "name");
    snprintf(row[0].value, sizeof(row[0].value), "%s", meta->name);

    snprintf(row[1].name, sizeof(row[1].name), "url");
    snprintf(row[1].value, sizeof(row[1].value), "%s", meta->url);

    snprintf(row[2].name, sizeof(row[2].name), "exported_sym");
    snprintf(row[2].value, sizeof(row[2].value), "%s", meta->exported_sym);

    snprintf(row[3].name, sizeof(row[3].name), "interval");
    snprintf(row[3].value, sizeof(row[3].value), "%" PRIu64, meta->interval);

    snprintf(row[4].name, sizeof(row[4].name), "last_executed");
    snprintf(row[4].value, sizeof(row[4].value), "%" PRIu64, meta->last_executed);

    return db_upsert_row(db, TASK_TABLE, row, 5, "name") == 0;
}

size_t task_store_load_all(SqliteDB *db, libtask_t *out, size_t max_out) {
    if (!db || !out || max_out == 0) {
        return 0;
    }

    DbRowSet rs = {0};
    if (db_query_rows(db, TASK_TABLE, &rs) != 0) {
        return 0;
    }

    size_t count = 0;
    for (int r = 0; r < rs.row_count && count < max_out; r++) {
        const DbRow *row = &rs.rows[r];
        libtask_t item;
        memset(&item, 0, sizeof(item));

        for (int f = 0; f < row->field_count; f++) {
            const char *k = row->fields[f].name;
            const char *v = row->fields[f].value;

            if (strcmp(k, "name") == 0) {
                snprintf(item.name, sizeof(item.name), "%s", v);
            } else if (strcmp(k, "url") == 0) {
                snprintf(item.url, sizeof(item.url), "%s", v);
            } else if (strcmp(k, "exported_sym") == 0) {
                snprintf(item.exported_sym, sizeof(item.exported_sym), "%s", v);
            } else if (strcmp(k, "interval") == 0) {
                item.interval = strtoull(v, NULL, 10);
            } else if (strcmp(k, "last_executed") == 0) {
                item.last_executed = strtoull(v, NULL, 10);
            }
        }

        if (item.name[0] != '\0') {
            out[count++] = item;
        }
    }

    db_rowset_free(&rs);
    return count;
}
