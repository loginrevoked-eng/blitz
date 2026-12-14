#include "task.h"
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

static task_runtime_t *find_runtime_by_name(task_executor_t *exec, const char *name) {
    for (size_t i = 0; i < exec->task_count; i++) {
        if (strcmp(exec->tasks[i].meta.name, name) == 0) {
            return &exec->tasks[i];
        }
    }
    return NULL;
}

bool task_loader_load_all(task_executor_t *exec) {
    if (!exec) {
        return false;
    }

    char libdir[TASK_MAX_PATH];
    if (!task_settings_get_libdir(&exec->db, libdir, sizeof(libdir))) {
        fprintf(stderr, "[TASK] No 'task_executor' row with 'libdir' found in settings table\n");
        return false;
    }

    DIR *dir = opendir(libdir);
    if (!dir) {
        fprintf(stderr, "[TASK] Failed to open libdir '%s'\n", libdir);
        return false;
    }

    bool all_ok = true;
    struct dirent *ent;

    while ((ent = readdir(dir)) != NULL) {
        const char *fname = ent->d_name;
        size_t flen = strlen(fname);

        if (flen <= 3 || strcmp(fname + flen - 3, ".so") != 0) {
            continue;
        }

        char base_name[TASK_MAX_LIB_NAME];
        size_t name_len = flen - 3;
        if (name_len >= sizeof(base_name)) {
            continue;
        }
        memcpy(base_name, fname, name_len);
        base_name[name_len] = '\0';

        task_runtime_t *rt = find_runtime_by_name(exec, base_name);
        if (!rt || rt->loaded) {
            continue;
        }

        char full_path[TASK_MAX_PATH];
        snprintf(full_path, sizeof(full_path), "%s/%s", libdir, fname);

        void *handle = dlopen(full_path, RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            fprintf(stderr, "[TASK] dlopen failed for '%s': %s\n", full_path, dlerror());
            all_ok = false;
            continue;
        }

        dlerror();
        void *sym = dlsym(handle, rt->meta.exported_sym);
        const char *err = dlerror();
        if (err != NULL || !sym) {
            fprintf(stderr, "[TASK] dlsym failed for '%s' (%s): %s\n",
                    full_path, rt->meta.exported_sym, err ? err : "NULL symbol");
            dlclose(handle);
            all_ok = false;
            continue;
        }

        rt->dl_handle = handle;
        rt->fn = (task_fn_t)sym;
        rt->loaded = true;
    }

    closedir(dir);
    return all_ok;
}

void task_loader_unload_all(task_executor_t *exec) {
    if (!exec) {
        return;
    }

    for (size_t i = 0; i < exec->task_count; i++) {
        task_runtime_t *rt = &exec->tasks[i];
        if (rt->dl_handle) {
            dlclose(rt->dl_handle);
            rt->dl_handle = NULL;
        }
        rt->fn = NULL;
        rt->loaded = false;
    }
}
