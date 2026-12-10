# Sqwidward

## Native plugin API

Native plugins are shared libraries loaded by the core. The public interface is declared in `core/module/abi.h` and `core/module/pvtable.h`. The current ABI version is `3`.

### Building and loading plugins

Build the plugins included in this repository with:

```sh
make -C plugins
```

The plugin Makefiles place the resulting shared libraries in `plugins/bin/`. On Linux, libraries use the `.so` suffix; on Windows, the core loader expects `.dll` files.

The core can load one module by name or path, or load every platform library in a directory:

```sh
./build/linux-luajit/main --module pagedownloader
./build/linux-luajit/main --modules-dir plugins/bin
```

A bare module name resolves under `plugins/bin/` and gets the platform suffix added if it is missing. A path containing a directory is used as supplied. Directory loading finds `.so` files on Linux and `.dll` files on Windows. The equivalent configuration keys are `module` and `modules_dir` in `scan.conf`.

### Plugin entry point and vtable

Every library exports the symbol `sqwidward_plugin_v1`, declared by `PLUGIN_VTABLE_ENTRY_SYMBOL`. It returns a pointer to a static `plugin_vtable_t`:

```c
static const plugin_vtable_t plugin_vtable = {
    .abi_version = PLUGIN_VTABLE_ABI_VERSION,
    .struct_size = sizeof(plugin_vtable_t),
    .name = "example",
    .init = example_init,
    .portrule = example_portrule,
    .action = example_action,
    .close = example_close,
};

const plugin_vtable_t *sqwidward_plugin_v1(void)
{
    return &plugin_vtable;
}
```

The loader checks that `abi_version` matches the host, `struct_size` is at least the current structure size, and all four callbacks are present.

| Field | Contract |
| --- | --- |
| `abi_version` | Set to `PLUGIN_VTABLE_ABI_VERSION` (currently `3`). |
| `struct_size` | Set to `sizeof(plugin_vtable_t)`. |
| `name` | Optional display name used in host diagnostics. |
| `init` | Called once after the library is loaded. Return `1` on success and store plugin-owned state in `*plugin_state`; return `0` to reject loading. |
| `portrule` | Called for each open endpoint. Return nonzero to run `action` for that endpoint. |
| `action` | Start work for the endpoint. Return `1` if accepted and call `done` exactly once when finished; return `0` if it could not start and do not call `done`. |
| `close` | Called once after the module has no running actions or plugin TCP work. Release the state created by `init`. |

`init`, `portrule`, `action`, `close`, and host TCP callbacks run on the core's libuv loop thread. Keep this work nonblocking: use the host TCP API for network operations rather than blocking sockets. The host invokes `portrule` before `action`; a nonmatching port does not consume an action slot. Native actions and Lua actions share the core's `max_coro` active-action limit.

### Action arguments and completion

The action callback has this type:

```c
int action(void *plugin_state, uint32_t ip, uint16_t port,
           plugin_action_done_fn done, void *done_context);
```

`ip` is an IPv4 address in network byte order. Convert it to dotted-decimal text with `uv_inet_ntop(AF_INET, &ip, buffer, sizeof(buffer))` when calling the host TCP `connect` method. `port` is the endpoint's host-order TCP port.

The callback's return value reports whether work was accepted, while `done` reports the final result. Accepted work must call `done(done_context, status)` exactly once. Completion can happen before `action` returns, so do not access action-owned state after calling a host API that may trigger completion unless that state is still valid. If `action` returns `0`, it must not call `done`.

The result values are:

| Value | Meaning | Host handling |
| --- | --- | --- |
| `HOST_PLUGIN_ACTION_SUCCESS` | Action completed successfully. | Logged at debug level. |
| `HOST_PLUGIN_ACTION_ERROR_OCCURRED` | This endpoint's action failed. | Logged at debug level. |
| `HOST_PLUGIN_ACTION_CRITICAL_ERROR` | A critical plugin action failure. | Logged at error level. |

The enum is supplied by the host in `abi.h`; plugins should use these names rather than duplicating numeric values.

### Host API

`init` receives a borrowed pointer to `host_plugin_api_t`. The table and its `core_context` remain owned by the host and stay valid until the plugin is closed. A plugin must not modify or free them. Check `abi_version` and `struct_size` before using the table, and check optional function pointers for `NULL`.

#### Logging API

`host->logging` provides `debug`, `log`, `info`, `info_m`, `warn`, `error`, and `fatal`. Each accepts a printf-style format string and arguments and routes the message through the host logger. The function pointers may be checked for `NULL` before use.

#### Core API

All methods in `host->core` operate on the borrowed `host->core_context`:

| Method | Purpose |
| --- | --- |
| `get_last_error(context)` | Get the core's current `core_error_t`. |
| `error_name(error)` | Get the symbolic name for a core error. |
| `error_to_string(error)` | Get its readable description. |
| `stats_summary(context, out, cap)` | Write the core statistics summary into the caller's buffer. |
| `get_active_coros(context)` | Get the number of currently active Lua and native actions. |
| `get_max_coro(context)` | Get the configured active-action limit. |
| `get_uv_loop(context)` | Get the core's libuv loop; use it for host TCP calls. |

Treat the loop and core context as borrowed. Do not close the loop or retain either pointer beyond the plugin lifetime.

#### Asynchronous TCP API

`host->uv_tcp` exposes `connect`, `read`, `write`, `start_tls`, `close`, and `status_string`. Check `host->uv_tcp.abi_version` and `struct_size` and verify the methods you need are non-`NULL`; TCP methods are absent on host platforms without a TCP implementation.

TCP operations must run on the core loop thread. Each connection permits one in-flight operation. An operation returning `CORE_UVTCP_OK` was accepted and calls its callback once; a non-OK return means it was not accepted and its callback will not run. A callback may run before the initiating call returns, so initialize callback state before starting an operation. Close each connection with `host->uv_tcp.close` when finished.

Callback data is borrowed and valid only for the duration of the callback. Copy it if it must be kept. For read callbacks, `data` is non-`NULL` only when read bytes are supplied; on EOF or timeout it may contain partial bytes already received. `uv_status` is a libuv error value only for `CORE_UVTCP_UV_ERROR`.

| Method | Purpose |
| --- | --- |
| `connect(loop, ip, port, timeout_ms, callback, userdata, &tcp)` | Connect to an IPv4 address in dotted-decimal form. The callback reports the connection result and the output receives the connection handle. |
| `read(tcp, mode, length, timeout_ms, callback, userdata)` | Read from the connection. Modes are `CORE_UVTCP_READ_ANY` (at least one byte), `CORE_UVTCP_READ_EXACT` (the requested length), and `CORE_UVTCP_READ_ALL` (until the peer closes). |
| `write(tcp, data, length, timeout_ms, callback, userdata)` | Write the supplied bytes. The caller's data is copied by the host for the operation. |
| `start_tls(tcp, hostname, verify, timeout_ms, callback, userdata)` | Start TLS on a connected socket. `hostname` supplies SNI; certificate-chain and hostname checks are enabled when `verify` is nonzero. |
| `close(tcp)` | Close the connection. Do not use the handle afterward. A pending operation completes with `CORE_UVTCP_CLOSED`. |
| `status_string(status)` | Get a readable string for a `core_uvtcp_status_t`. |

Timeout `0` disables the timeout. The TCP status enum and callback type are declared in `core/linux/core-uvtcp.h`.

### Module lifecycle

The core loads the library, looks up `sqwidward_plugin_v1`, validates the vtable, and calls `init`. For each open endpoint it checks `portrule` and starts matching actions. At shutdown, `close` is called only after the module has no active actions or completion callbacks. If an action is still active, unload is refused and the library remains loaded; the core reports the outstanding module work.

The plugin owns its state and asynchronous action data. Keep the module library loaded while callbacks can still enter its code, finish or close all plugin TCP handles before `close`, and free action data exactly once on every completion or start-failure path.

## Checking a Lua script

Use the command-line-only `--test-script` option to initialize the LuaJIT script engine, register the `tcp` and `logger` APIs, load one script, and call its `test()` function with no arguments without starting the scanner:

```sh
./build/linux-luajit/main --test-script scripts/example.lua
```

This mode does not read a `test_script` setting from `scan.conf`. It only requires a `test()` function, either global or returned in a table. It does not require or call `portrule` or `action`. The engine calls `test()` in a Luatcp coroutine, so it can use the normal `tcp` and `logger` APIs. The function receives no arguments.

Lua scripts can log success with `logger.sui("message")` or `logger.core_logger_sui("message")`. The corresponding level constant is `logger.CORE_LOGGER_SUI`, and `sui` is accepted as a core logger threshold.

### Lua TCP TLS verification

Lua TCP sockets use `socket:start_tls(hostname, verify)`. The second argument is required and must be a boolean:

```lua
socket:start_tls("example.com", true)  -- verify the certificate chain and hostname
socket:start_tls("example.com", false) -- encrypt without checking the certificate
```

Both modes send SNI using `hostname`. With `false`, TLS still encrypts the connection, but the peer certificate and hostname are not authenticated. Use `true` when the remote server's identity must be verified.
