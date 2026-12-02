import time
import argparse
import signal
import sys
from pathlib import Path
from typing import override

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "pyext"))

import synblast

ACTIVE_CTX: synblast.SynBlast | None = None
STOPPING = False


def handle_signal(signum: int, _frame) -> None:
    global STOPPING
    if ACTIVE_CTX is None or STOPPING:
        return
    STOPPING = True
    signal_name = signal.Signals(signum).name
    ACTIVE_CTX.stop(
        reason=synblast.QUIT_CTRL_C,
        message=f"{signal_name} received",
    )


class Scanner(synblast.SynBlast):
    @override
    def beol_cb(self, buckets: list[synblast.Bucket]) -> None:
        for bucket in buckets:
            print(f"Bucket completed: {bucket['start']} ({bucket['width']} IPs)")


def parse_args():
    parser = argparse.ArgumentParser(description="Run a SYN scan and show live PPS")
    _ = parser.add_argument("--cidr", default="10.4.81.0/24")
    _ = parser.add_argument("--ports", type=int, nargs="+", default=[3389])
    _ = parser.add_argument("--source-port", type=int, default=8080)
    _ = parser.add_argument("--pps", type=int, default=1000)
    _ = parser.add_argument("--tick-ms", type=int, default=100)
    _ = parser.add_argument("--bucket-width", type=int, default=0)
    _ = parser.add_argument("--cooldown-ms", type=int, default=0)
    _ = parser.add_argument("--verbose", action="store_true")
    return parser.parse_args()


def print_pending_hosts(ctx: synblast.SynBlast) -> None:
    while True:
        found_host = False

        open_host = ctx.next_host(which="open")
        if open_host is not None:
            found_host = True
            print(f"OPEN -> {open_host[0]}:{open_host[1]}")

        host = ctx.next_host()
        if host is not None:
            found_host = True
            print(f"Host {host[0]} responded on port {host[1]}")

        if not found_host:
            break


def wait_for_tx_with_pps(ctx: synblast.SynBlast) -> None:
    print("started....")
    while True:
        tx = ctx.stats().tx
        pps = ctx.get_pps()
        print(f"\rTX: {tx:,} | {pps:,.0f} PPS", end="", flush=True)
        time.sleep(0.05)


def main() -> None:
    args = parse_args()
    ctx = Scanner(
        cidr=args.cidr,
        ports=args.ports,
        source_port=args.source_port,
        pps=args.pps,
        tick_ms=args.tick_ms,
        bucket_width=args.bucket_width,
        cooldown_ms=args.cooldown_ms,
    )
    if not args.verbose:
        _ = ctx.set_logging_off()
    ctx.start()

    global ACTIVE_CTX, STOPPING
    ACTIVE_CTX = ctx
    STOPPING = False
    previous_handlers = {
        sig: signal.signal(sig, handle_signal)
        for sig in (signal.SIGINT, signal.SIGTERM)
    }
    try:
        print("started...")
        wait_for_tx_with_pps(ctx)
        print_pending_hosts(ctx)
        ctx.wait(component=synblast.WAIT_ALL, drain_ms=5000)
        print_pending_hosts(ctx)
    except KeyboardInterrupt:
        ctx.stop(reason=synblast.QUIT_CTRL_C, message="Ctrl+C pressed by user")
        print_pending_hosts(ctx)
    finally:
        for sig, handler in previous_handlers.items():
            signal.signal(sig, handler)
        ACTIVE_CTX = None
        ctx.stop()
        print(ctx.stats().summary())
        STOPPING = False


if __name__ == "__main__":
    main()
