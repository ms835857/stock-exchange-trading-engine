"""Run the Engine and Feed with a simulated Gateway and volatile orders."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import csv
import errno
import os
from pathlib import Path
import select
import signal
import subprocess
import tempfile
import time


THRESHOLDS = (3, 6, 10, 15, 40)
ORDERS_PER_SECOND = 5  # Each slot offers one matching sell/buy pair.
COOLDOWN_SECONDS = 3
VOLATILE_PRICES = (100, 102, 98, 101, 105, 100, 108, 99, 112, 100,
                   117, 102, 125, 100, 132, 97, 107, 101, 115, 100)


def stop_process(process):
    if process.poll() is None or process.returncode != 0:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    process.wait(timeout=3)


def open_orders(path, engine):
    deadline = time.monotonic() + 5
    while engine.poll() is None:
        try:
            return os.open(path, os.O_WRONLY | os.O_NONBLOCK)
        except OSError as error:
            if error.errno != errno.ENXIO:
                raise
        if time.monotonic() >= deadline:
            break
        time.sleep(0.01)
    raise RuntimeError("Engine did not open orders_fifo")


class Gateway:
    def __init__(self, orders, updates):
        self.orders = orders
        self.updates = updates
        self.pending = b""

    def send(self, record):
        message = record.encode("ascii") + b"\n"
        if os.write(self.orders, message) != len(message):
            raise RuntimeError("incomplete write to orders_fifo")

    def receive_controls(self, deadline):
        ready, _, _ = select.select([self.updates], [], [], max(0, deadline - time.monotonic()))
        if not ready:
            return []
        chunk = os.read(self.updates, 4096)
        if not chunk:
            raise RuntimeError("Feed closed halt_fifo during the experiment")
        *lines, self.pending = (self.pending + chunk).split(b"\n")
        controls = [line.decode("ascii") for line in lines if line in (b"HALT", b"RESUME")]
        for command in controls:
            self.send(command)
        return controls

    def offer_trade(self, slot):
        # Use an empty one-share book for each pair. The resting sell sets the price.
        price = VOLATILE_PRICES[slot % len(VOLATILE_PRICES)]
        self.send(f"ORDER S-{slot} T1 ABC S {price} 1")
        self.send(f"ORDER B-{slot} T2 ABC B {price} 1")


def send_feed_control(feed, controls):
    feed.stdin.write(controls)
    feed.stdin.flush()


def run_orders(gateway, feed, duration, threshold):
    # The manual HALT/RESUME round trip confirms that the FIFO chain is ready.
    # No orders are sent during this setup, and the two controls are excluded.
    send_feed_control(feed, f"THRESH {threshold}\nHALT\nRESUME\n")
    deadline = time.monotonic() + 5
    setup_controls = []
    while len(setup_controls) < 2 and time.monotonic() < deadline:
        setup_controls.extend(gateway.receive_controls(deadline))
    if setup_controls != ["HALT", "RESUME"]:
        raise RuntimeError(f"FIFO setup handshake failed: {setup_controls}")

    start = time.monotonic()
    end = start + duration
    slots = duration * ORDERS_PER_SECOND
    slot = submitted = halts = resumes = 0
    halted = False
    resume_at = None
    while (now := time.monotonic()) < end:
        if resume_at is not None and now >= resume_at:
            send_feed_control(feed, "RESUME\n")
            resume_at = None

        next_slot = start + slot / ORDERS_PER_SECOND if slot < slots else end
        deadline = min(next_slot, resume_at if resume_at is not None else end, end)
        for command in gateway.receive_controls(deadline):
            if command == "HALT":
                halts += 1
                halted = True
                resume_at = time.monotonic() + COOLDOWN_SECONDS
            else:
                resumes += 1
                halted = False

        now = time.monotonic()
        if now >= next_slot and now < end:
            if not halted:
                gateway.offer_trade(slot)
                submitted += 1
            slot += 1

    if slot != slots:
        raise RuntimeError(f"only scheduled {slot}/{slots} order slots")
    return round(time.monotonic() - start, 3), submitted, halts, resumes


def run_threshold(threshold, duration, engine_bin, feed_bin):
    with tempfile.TemporaryDirectory(prefix=f"breaker-{threshold}-") as name, ExitStack() as resources:
        directory = Path(name)
        for fifo in ("orders_fifo", "trades_fifo", "halt_fifo"):
            os.mkfifo(directory / fifo, 0o600)

        processes = {}
        for role, binary in (("engine", engine_bin), ("feed", feed_bin)):
            output = resources.enter_context((directory / f"{role}.stdout").open("w"))
            errors = resources.enter_context((directory / f"{role}.stderr").open("w"))
            process = subprocess.Popen([binary, directory], cwd=directory, stdout=output,
                                       stderr=errors, stdin=subprocess.PIPE if role == "feed" else None,
                                       text=True, start_new_session=True)
            resources.callback(stop_process, process)
            processes[role] = process

        engine, feed = processes["engine"], processes["feed"]
        updates = os.open(directory / "halt_fifo", os.O_RDONLY | os.O_NONBLOCK)
        resources.callback(os.close, updates)
        orders = open_orders(directory / "orders_fifo", engine)
        try:
            elapsed, submitted, halts, resumes = run_orders(Gateway(orders, updates), feed, duration, threshold)
        finally:
            os.close(orders)  # Engine drains its orders, then Feed sees trade EOF.

        for role, process in processes.items():
            code = process.wait(timeout=8)
            errors = (directory / f"{role}.stderr").read_text().strip()
            if code != 0 or errors:
                raise RuntimeError(f"{role} exited {code}: {errors}")
        feed.stdin.close()

        engine_output = (directory / "engine.stdout").read_text().splitlines()
        feed_output = (directory / "feed.stdout").read_text().splitlines()
        logger_output = (directory / "price_history.txt").read_text().splitlines()
        executed = sum(line.startswith("TRADE ") for line in engine_output)
        ticks = sum(line.startswith("TICK ") for line in feed_output)
        if executed != submitted or executed != ticks or executed != len(logger_output):
            raise RuntimeError(f"trade counts disagree: {submitted=}, {executed=}, {ticks=}, logged={len(logger_output)}")
        for output in (engine_output, feed_output):
            if output.count("HALTED 1") != halts + 1 or output.count("HALTED 0") != resumes + 1:
                raise RuntimeError("Feed or Engine HALT/RESUME counts disagree with Gateway")
        if not feed_output or feed_output[-1] != "OFFLINE":
            raise RuntimeError("Feed did not drain the trade FIFO on Engine EOF")

    return {
        "threshold_percent": threshold,
        "duration_seconds": duration,
        "elapsed_seconds": elapsed,
        "cooldown_seconds": COOLDOWN_SECONDS,
        "scheduled_pairs": duration * ORDERS_PER_SECOND,
        "submitted_pairs": submitted,
        "executed_trades": executed,
        "automatic_halts": halts,
        "resumes": resumes,
    }


def plot_results(rows, destination):
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from matplotlib.ticker import MaxNLocator

    labels = [f'{row["threshold_percent"]}%' for row in rows]
    counts = [row["executed_trades"] for row in rows]
    fig, ax = plt.subplots(figsize=(8, 4.8), layout="constrained")
    ax.set_title("Executed trades by circuit-breaker threshold", loc="left", fontweight="bold", pad=13)
    ax.set_xlabel("Circuit-breaker threshold")
    ax.set_ylabel(f'Executed trades in {rows[0]["duration_seconds"]} seconds')
    ax.set_ylim(0, max(counts) * 1.16)
    ax.yaxis.set_major_locator(MaxNLocator(integer=True))
    ax.spines[["top", "right"]].set_visible(False)
    ax.grid(axis="y", color="#dbe2ea")
    ax.set_axisbelow(True)
    bars = ax.bar(labels, counts, width=0.58, color="#23598c")
    ax.bar_label(bars, padding=4, color="#173a5d", fontweight="bold")
    fig.savefig(destination, dpi=160, facecolor="white")
    plt.close(fig)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, default=Path("build/circuit-engine/build/engine"))
    parser.add_argument("--feed", type=Path, default=Path("build/feed"))
    parser.add_argument("--duration", type=int, default=60, help="seconds per threshold (default: 60)")
    parser.add_argument("--output-dir", type=Path, default=Path("graphs"))
    args = parser.parse_args()
    if args.duration < 1:
        parser.error("duration must be a positive number of seconds")

    engine, feed = args.engine.resolve(), args.feed.resolve()
    for binary in (engine, feed, engine.with_name("settler"), feed.with_name("feed_logger")):
        if not binary.is_file() or not os.access(binary, os.X_OK):
            parser.error(f"missing executable: {binary}")
    print(f"Running {len(THRESHOLDS)} isolated sessions for {args.duration} seconds each", flush=True)
    with ThreadPoolExecutor(max_workers=len(THRESHOLDS)) as workers:
        runs = {threshold: workers.submit(run_threshold, threshold, args.duration, engine, feed)
                for threshold in THRESHOLDS}
        rows = [run.result() for run in runs.values()]

    args.output_dir.mkdir(parents=True, exist_ok=True)
    csv_path = args.output_dir / "circuit_breaker_trades.csv"
    png_path = args.output_dir / "circuit_breaker_trades.png"
    with csv_path.open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    plot_results(rows, png_path)
    for row in rows:
        print(f'{row["threshold_percent"]:>2}%: {row["executed_trades"]:>3} trades, '
              f'{row["automatic_halts"]:>2} halts, {row["elapsed_seconds"]:.3f} seconds')
    print(csv_path)
    print(png_path)


if __name__ == "__main__":
    main()
