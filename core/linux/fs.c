#include "fs.h"
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int list_dir(const char *dir_path, const char *pattern, char ***out_files, uint32_t *out_len) {
    if (!dir_path || !out_files || !out_len) return 0;
    *out_files = NULL; *out_len = 0;
    DIR *dir = opendir(dir_path);
    if (!dir) return 0;
    const char *pat = pattern && *pattern ? pattern : "*";
    uint32_t cap = 0; int ok = 1; struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") || fnmatch(pat, entry->d_name, 0)) continue;
        size_t n = strlen(dir_path) + strlen(entry->d_name) + 2;
        char *path = malloc(n); if (!path) { ok = 0; break; }
        snprintf(path, n, "%s/%s", dir_path, entry->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) { free(path); continue; }
        if (*out_len == cap) {
            uint32_t nc = cap ? cap * 2 : 32;
            char **tmp = realloc(*out_files, (size_t)nc * sizeof(**out_files));
            if (!tmp) { free(path); ok = 0; break; }
            *out_files = tmp; cap = nc;
        }
        (*out_files)[(*out_len)++] = path;
    }
    int saved_errno = errno; closedir(dir); errno = saved_errno;
    if (!ok) { for (uint32_t i=0; i<*out_len; ++i) free((*out_files)[i]); free(*out_files); *out_files=NULL; *out_len=0; }
    return ok;
}

int fs_read_file(const char *path, char **out_data, size_t *out_len) {
    if (!path || !out_data || !out_len) return 0;
    *out_data=NULL; *out_len=0;
    FILE *f=fopen(path,"rb"); if(!f) return 0;
    int ok=0;
    if(fseek(f,0,SEEK_END)) goto done;
    long sz=ftell(f); if(sz<0 || (uintmax_t)sz>SIZE_MAX-1 || fseek(f,0,SEEK_SET)) goto done;
    char *p=malloc((size_t)sz+1); if(!p) goto done;
    if(sz && fread(p,1,(size_t)sz,f)!=(size_t)sz) { free(p); goto done; }
    p[sz]='\0'; *out_data=p; *out_len=(size_t)sz; ok=1;
done: if(fclose(f)!=0 && ok) { free(*out_data); *out_data=NULL; *out_len=0; ok=0; } return ok;
}
