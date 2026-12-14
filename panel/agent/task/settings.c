#include "task.h"
#include <stdio.h>
#include <string.h>

static const char *SETTINGS_TABLE = "settings";

bool task_settings_get_libdir(SqliteDB *db, char *out_dir, size_t out_size) {
    if (!db || !out_dir || out_size == 0) {
        return false;
    }

    DbRowSet rs = {0};
    if (db_query_rows(db, SETTINGS_TABLE, &rs) != 0) {
        return false;
    }

    bool found = false;
    for (int r = 0; r < rs.row_count && !found; r++) {
        const DbRow *row = &rs.rows[r];
        const char *comp = NULL;
        const char *libdir = NULL;

        for (int f = 0; f < row->field_count; f++) {
            if (strcmp(row->fields[f].name, "component") == 0) {
                comp = row->fields[f].value;
            } else if (strcmp(row->fields[f].name, "libdir") == 0) {
                libdir = row->fields[f].value;
            }
        }

        if (comp && strcmp(comp, "task_executor") == 0 && libdir && libdir[0] != '\0') {
            snprintf(out_dir, out_size, "%s", libdir);
            found = true;
        }
    }

    db_rowset_free(&rs);
    return found;
}
