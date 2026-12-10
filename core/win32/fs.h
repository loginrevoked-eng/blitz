#ifndef FS_H
#define FS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Lists files in dir_path matching pattern (e.g., "*.txt", or NULL/"*" for all).
// Populates *out_files and *out_len. Returns 1 on success, 0 on failure.
int list_dir(const char *dir_path, const char *pattern, char ***out_files, uint32_t *out_len);

/* Reads an entire file into a NUL-terminated buffer owned by the caller.
 * The returned length excludes the trailing NUL. */
int fs_read_file(const char *path, char **out_data, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif // FS_H
