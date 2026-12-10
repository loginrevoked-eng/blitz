#include "module.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#define MODULE_LIBRARY_SUFFIX ".dll"
#else
#include <dlfcn.h>
#define MODULE_LIBRARY_SUFFIX ".so"
#endif

typedef struct module_action_state {
    module_t *module;
    module_action_done_fn done;
    void *done_context;
    unsigned refs;
    int completed;
} module_action_state_t;

static int module_has_suffix(const char *path, const char *suffix)
{
    size_t path_len = strlen(path);
    size_t suffix_len = strlen(suffix);
    if (path_len < suffix_len) return 0;
#ifdef _WIN32
    return _stricmp(path + path_len - suffix_len, suffix) == 0;
#else
    return strcmp(path + path_len - suffix_len, suffix) == 0;
#endif
}

static char *module_resolve_path(const char *name_or_path)
{
    if (!name_or_path || !*name_or_path) return NULL;

    int bare_name = strchr(name_or_path, '/') == NULL &&
                    strchr(name_or_path, '\\') == NULL;
    const char *prefix = bare_name ? "plugins/bin/" : "";
    int has_suffix = module_has_suffix(name_or_path, MODULE_LIBRARY_SUFFIX);
    size_t prefix_len = strlen(prefix);
    size_t name_len = strlen(name_or_path);
    size_t suffix_len = has_suffix ? 0 : strlen(MODULE_LIBRARY_SUFFIX);
    if (name_len > SIZE_MAX - prefix_len - suffix_len - 1) return NULL;

    char *path = malloc(prefix_len + name_len + suffix_len + 1);
    if (!path) return NULL;
    memcpy(path, prefix, prefix_len);
    memcpy(path + prefix_len, name_or_path, name_len);
    if (suffix_len)
        memcpy(path + prefix_len + name_len, MODULE_LIBRARY_SUFFIX, suffix_len);
    path[prefix_len + name_len + suffix_len] = '\0';
    return path;
}

static void module_log_error(const host_plugin_api_t *host_api,
                             const char *message, const char *detail)
{
    if (host_api && host_api->logging.error)
        host_api->logging.error("plugin module: %s%s%s", message,
                                detail ? ": " : "", detail ? detail : "");
}

static void module_action_state_release(module_action_state_t *state)
{
    if (--state->refs == 0) {
        free(state);
    }
}

static void module_action_complete(void *context,
                                   host_plugin_action_status_t status)
{
    module_action_state_t *state = context;
    module_t *module = state->module;
    if (state->completed) return;
    state->completed = 1;

    if (module->active_actions) module->active_actions--;
    module->completion_callbacks++;

    module_action_done_fn done = state->done;
    void *done_context = state->done_context;
    module_action_state_release(state);
    if (done) done(done_context, status);

    module->completion_callbacks--;
}

module_t *module_load(const char *name_or_path,
                      const host_plugin_api_t *host_api)
{
    if (!host_api || host_api->abi_version != HOST_PLUGIN_ABI_VERSION ||
        host_api->struct_size < sizeof(*host_api)) {
        module_log_error(host_api, "invalid host plugin API", NULL);
        return NULL;
    }

    char *path = module_resolve_path(name_or_path);
    if (!path) {
        module_log_error(host_api, "invalid module path or out of memory", name_or_path);
        return NULL;
    }

    module_t *module = calloc(1, sizeof(*module));
    if (!module) {
        free(path);
        module_log_error(host_api, "out of memory loading", name_or_path);
        return NULL;
    }
    module->path = path;
    module->host_api = host_api;

#ifdef _WIN32
    HMODULE library = LoadLibraryA(path);
    if (!library) {
        char detail[64];
        snprintf(detail, sizeof(detail), "Windows error %lu",
                 (unsigned long)GetLastError());
        module_log_error(host_api, path, detail);
        free(module->path);
        free(module);
        return NULL;
    }
    module->os_library_handle = (void *)library;
    plugin_vtable_entry_fn entry =
        (plugin_vtable_entry_fn)GetProcAddress(library, PLUGIN_VTABLE_ENTRY_SYMBOL);
#else
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        module_log_error(host_api, path, dlerror());
        free(module->path);
        free(module);
        return NULL;
    }
    module->os_library_handle = library;
    dlerror();
    plugin_vtable_entry_fn entry =
        (plugin_vtable_entry_fn)dlsym(library, PLUGIN_VTABLE_ENTRY_SYMBOL);
    const char *symbol_error = dlerror();
    if (symbol_error) entry = NULL;
#endif

    if (!entry) {
        module_log_error(host_api, "missing plugin entry symbol", PLUGIN_VTABLE_ENTRY_SYMBOL);
#ifdef _WIN32
        FreeLibrary((HMODULE)module->os_library_handle);
#else
        dlclose(module->os_library_handle);
#endif
        free(module->path);
        free(module);
        return NULL;
    }

    module->vtable = entry();
    if (!plugin_vtable_is_valid(module->vtable)) {
        module_log_error(host_api, "invalid plugin vtable", path);
#ifdef _WIN32
        FreeLibrary((HMODULE)module->os_library_handle);
#else
        dlclose(module->os_library_handle);
#endif
        free(module->path);
        free(module);
        return NULL;
    }

    if (!module->vtable->init(host_api, &module->plugin_state)) {
        module_log_error(host_api, "plugin initialization failed", path);
#ifdef _WIN32
        FreeLibrary((HMODULE)module->os_library_handle);
#else
        dlclose(module->os_library_handle);
#endif
        free(module->path);
        free(module);
        return NULL;
    }
    module->initialized = 1;
    return module;
}

int module_unload(module_t *module)
{
    if (!module) return 0;
    if (module->active_actions || module->action_calls ||
        module->completion_callbacks)
        return 0;

    if (module->initialized && !module->close_called) {
        module->close_called = 1;
        module->action_calls++;
        module->vtable->close(module->plugin_state);
        module->action_calls--;
        module->initialized = 0;
        module->plugin_state = NULL;
    }

#ifdef _WIN32
    if (!FreeLibrary((HMODULE)module->os_library_handle)) return 0;
#else
    if (dlclose(module->os_library_handle) != 0) return 0;
#endif
    free(module->path);
    free(module);
    return 1;
}

module_invoke_result_t module_invoke(module_t *module,
                                     uint32_t ip, uint16_t port,
                                     module_action_done_fn done,
                                     void *done_context)
{
    if (!module || !module->initialized || module->close_called)
        return MODULE_INVOKE_ERROR;
    module->action_calls++;
    int matches = module->vtable->portrule(module->plugin_state, port);
    module->action_calls--;
    if (!matches)
        return MODULE_INVOKE_NO_MATCH;
    if (!done || module->active_actions == UINT32_MAX)
        return MODULE_INVOKE_ERROR;

    module_action_state_t *state = calloc(1, sizeof(*state));
    if (!state) return MODULE_INVOKE_ERROR;
    state->module = module;
    state->done = done;
    state->done_context = done_context;
    state->refs = 2; /* invoke frame and eventual completion callback */
    module->active_actions++;
    module->action_calls++;

    int started = module->vtable->action(module->plugin_state, ip, port, module_action_complete, state);
    module->action_calls--;

    if (!started && !state->completed) {
        state->completed = 1;
        module->active_actions--;
        module_action_state_release(state); /* callback will not arrive */
        module_action_state_release(state); /* invoke frame */
        return MODULE_INVOKE_ERROR;
    }

    module_action_state_release(state); /* invoke frame */
    return started ? MODULE_INVOKE_STARTED : MODULE_INVOKE_ERROR;
}
