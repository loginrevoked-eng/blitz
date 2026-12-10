#include "fs.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int list_dir(const char *dir_path, const char *pattern, char ***out_files, uint32_t *out_len) {
    if (!dir_path || !out_files || !out_len) return 0;

    *out_files = NULL;
    *out_len = 0;

    const char *pat = (pattern && pattern[0] != '\0') ? pattern : "*";

    char search_path[MAX_PATH];
    if (snprintf(search_path, MAX_PATH, "%s\\%s", dir_path, pat) >= MAX_PATH) {
        return 0;
    }

    WIN32_FIND_DATAA find_data;
    HANDLE hFind = FindFirstFileA(search_path, &find_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        return (GetLastError() == ERROR_FILE_NOT_FOUND) ? 1 : 0;
    }

    uint32_t cap = 0;
    int ok = 1;

    do {
        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            continue;
        }

        char full_path[MAX_PATH];
        if (snprintf(full_path, MAX_PATH, "%s\\%s", dir_path, find_data.cFileName) >= MAX_PATH) {
            continue;
        }

        if (*out_len == cap) {
            uint32_t new_cap = (cap == 0) ? 32 : (cap * 2);
            char **tmp = (char **)realloc(*out_files, new_cap * sizeof(char *));
            if (!tmp) {
                ok = 0;
                break;
            }
            *out_files = tmp;
            cap = new_cap;
        }

        size_t path_len = strlen(full_path) + 1;
        char *copy = (char *)malloc(path_len);
        if (!copy) {
            ok = 0;
            break;
        }
        memcpy(copy, full_path, path_len);
        (*out_files)[(*out_len)++] = copy;

    } while (FindNextFileA(hFind, &find_data) != 0);

    FindClose(hFind);

    if (!ok) {
        for (uint32_t i = 0; i < *out_len; i++) {
            free((*out_files)[i]);
        }
        free(*out_files);
        *out_files = NULL;
        *out_len = 0;
    }

    return ok;
}

int fs_read_file(const char *path, char **out_data, size_t *out_len) {
    if (!path || !out_data || !out_len) return 0;

    *out_data = NULL;
    *out_len = 0;

    FILE *file = fopen(path, "rb");
    if (!file) return 0;

    int ok = 0;
    if (fseek(file, 0, SEEK_END) != 0) goto done;
    long file_size = ftell(file);
    if (file_size < 0 || (uintmax_t)file_size > SIZE_MAX - 1) goto done;
    if (fseek(file, 0, SEEK_SET) != 0) goto done;

    size_t size = (size_t)file_size;
    char *data = malloc(size + 1);
    if (!data) goto done;

    if (size != 0 && fread(data, 1, size, file) != size) {
        free(data);
        goto done;
    }
    data[size] = '\0';

    *out_data = data;
    *out_len = size;
    ok = 1;

done:
    if (fclose(file) != 0 && ok) {
        free(*out_data);
        *out_data = NULL;
        *out_len = 0;
        ok = 0;
    }
    return ok;
}
