# Synblast

Synblast is a Windows SYN scanner that can be embedded in another C program.
Include **`synblast/scan.h`** for the embedder API.

> Scan only networks and hosts you own or have permission to test. Synblast
> requires Windows and the Npcap SDK.

## Quick start

1. Zero-initialize a `syn_scan_ctx_t`.
2. Initialize `ctx.options` and set the required options: CIDR, ports, source
   port, packet rate, and tick interval. The scanner generates a fresh
   random cookie key for each scan start.
3. Call `syn_scan_start(&ctx)`.
4. Wait for completion, consume targets, then call `syn_scan_ctx_clear(&ctx)`.

The complete example is [`synblast/example.c`](synblast/example.c). Build it
with the Synblast Makefile:

```sh
make -C synblast example NPCAP_ROOT=C:/npcap-sdk-1.17
```

This writes `synblast/build/example.exe`.

## Public API

### Configure

Start with `syn_scan_options_init(&ctx.options)`. Each builder method returns
`SYN_SCAN_BUILDER_OK` on success.

| Set | Builder method |
|---|---|
| Target range and ports | `syn_scan_add_cidr`, `syn_scan_add_ports` |
| Picker behavior | `syn_scan_add_cooldown_ms`, `syn_scan_add_flags`, `syn_scan_add_beol_callback` |
| Packet settings | `syn_scan_add_src_port` |
| Rate and batching | `syn_scan_add_pps`, `syn_scan_add_tick_ms`, `syn_scan_add_tx_batch_pkts` |
| Dashboard | `syn_scan_add_stat_dashboard`, `syn_scan_add_stat_update_interval_ms` |
| Open-target callback | `syn_scan_add_open_target_callback` |

Optional route and output queue overrides are `syn_scan_ctx_use_route()` and
`syn_scan_use_queue()`. The route is copied. A supplied queue must be empty
when scanning starts; Synblast borrows it and does not free it.

### Run and control

| Method | Purpose |
|---|---|
| `syn_scan_start(ctx)` | Initialize and start the scan from `ctx.options`. |
| `syn_scan_stop(ctx, reason, fmt, ...)` | Request a graceful stop with a quit reason and optional printf-style message. Call a wait method to finish shutdown. |
| `syn_scan_abort(ctx)` | Stop TX and RX without the reply-drain grace period; wait or clear afterward. |
| `syn_scan_wait(...)` | Wait synchronously for quit, TX, RX, or all components. |
| `syn_scan_wait_async(...)` | Run that wait on a thread; wait on the returned Windows `HANDLE`, then close it with `CloseHandle()`. |
| `syn_scan_pause_tx(ctx)` / `syn_scan_resume_tx(ctx)` | Pause or resume packet production. RX continues. |
| `syn_scan_restart(ctx)` | Restart with the same configuration after the previous wait completes. Queued targets are cleared. |
| `syn_scan_ctx_clear(ctx)` | Stop and release context resources. |

### Read results and status

- `syn_scan_consume_target(ctx, &target)` pops one open target and returns
  `true` when one was available.
- `syn_scan_queue_empty(ctx)` checks whether open targets are queued. Treat the
  result as a momentary snapshot; a target may arrive immediately afterward.
- `syn_scan_format_config(ctx, buffer, capacity)` and
  `syn_scan_format_stats(ctx, buffer, capacity)` write formatted text and
  return the required character count, excluding the terminating NUL.
- `syn_scan_calculate_epps(ctx)` returns the current effective packet rate.

The open-target callback receives the IPv4 address in network byte order,
the port, and its userdata.

## Notes

- Keep the context alive until the scan and any asynchronous wait have finished.
- Keep callback userdata and a supplied queue alive until the context is cleared.
- Call `syn_scan_ctx_clear()` before reusing or leaving the context.
- Use a CIDR for a network you are authorized to scan; the example uses a
  private `/24` as a placeholder.
