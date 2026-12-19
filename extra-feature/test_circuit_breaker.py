"""Run a live HALT/RESUME check across Gateway, Engine, and Feed.

Pass paths to the three built binaries. The crossing order is written to the
Engine FIFO while the Gateway's trader clients are stopped by the Feed's HALT.
"""

import argparse
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time


def wait_for(label, predicate, processes, logs, timeout=5):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        for name, process in processes.items():
            if process.poll() is not None:
                raise AssertionError(f"{name} exited early ({process.returncode})\n{logs[name].read_text()}")
        time.sleep(0.02)
    details = "\n".join(f"[{name}]\n{path.read_text()}" for name, path in logs.items())
    raise AssertionError(f"timed out waiting for {label}\n{details}")


def run(engine_path, gateway_path, feed_path, controlled_traders=False):
    with tempfile.TemporaryDirectory(prefix="b17-circuit-") as temporary:
        directory = Path(temporary)
        fifo_directory = directory / "fifos"
        fifo_directory.mkdir()
        logs = {name: directory / f"{name}.log" for name in ("engine", "gateway", "feed")}
        processes = {}
        handles = {}
        gateway_directory = gateway_path.parent
        if controlled_traders:
            gateway_directory = directory / "traders"
            gateway_directory.mkdir()
            generator = gateway_directory / "trader_client"
            generator.write_text(
                "#!/usr/bin/env python3\n"
                "import os, sys, time\n"
                "trader = sys.argv[1]\n"
                "for index in range(200):\n"
                "    os.write(1, f'ORDER {trader}-{index} {trader} ABC B 100 1\\n'.encode())\n"
                "    time.sleep(0.05)\n"
            )
            generator.chmod(0o755)

        def start(name, command, cwd, with_stdin=False):
            handle = logs[name].open("w")
            handles[name] = handle
            processes[name] = subprocess.Popen(
                command,
                cwd=cwd,
                stdin=subprocess.PIPE if with_stdin else subprocess.DEVNULL,
                stdout=handle,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )

        try:
            start("engine", [str(engine_path), str(fifo_directory)], engine_path.parent)
            start("feed", [str(feed_path), str(fifo_directory)], feed_path.parent, True)
            wait_for("Engine order FIFO", lambda: (fifo_directory / "orders_fifo").is_fifo(),
                     processes, logs)
            start("gateway", [str(gateway_path), "--directory", str(fifo_directory),
                              "--spawn-traders", "--forward"], gateway_directory)
            wait_for("Gateway order in Engine book",
                     lambda: "BOOK ABC BIDS 100:" in logs["engine"].read_text(),
                     processes, logs)
            if controlled_traders:
                wait_for("multiple trader orders", lambda: logs["gateway"].read_text().count("ACC ") >= 6,
                         processes, logs)

            feed_control = processes["feed"].stdin
            feed_control.write(b"HALT\n")
            feed_control.flush()
            for name in ("feed", "gateway", "engine"):
                wait_for(f"{name} HALTED 1",
                         lambda name=name: "HALTED 1" in logs[name].read_text(),
                         processes, logs)
            if controlled_traders:
                time.sleep(0.2)
                accepted_while_halted = logs["gateway"].read_text().count("ACC ")
                time.sleep(0.25)
                assert logs["gateway"].read_text().count("ACC ") == accepted_while_halted, \
                    "Trader clients continued sending orders after HALT"

            before = logs["engine"].read_text().count("TRADE ")
            with (fifo_directory / "orders_fifo").open("w") as order_writer:
                order_writer.write("ORDER T0-HALT-1 T0 ABC S 100 1\n")
            time.sleep(0.3)
            assert logs["engine"].read_text().count("TRADE ") == before, \
                "Engine matched an order while halted"

            feed_control.write(b"RESUME\n")
            feed_control.flush()
            for name in ("feed", "gateway", "engine"):
                wait_for(f"{name} HALTED 0",
                         lambda name=name: "HALTED 0" in logs[name].read_text(),
                         processes, logs)
            if controlled_traders:
                wait_for("trader orders after RESUME",
                         lambda: logs["gateway"].read_text().count("ACC ") > accepted_while_halted,
                         processes, logs)
            wait_for("trade after RESUME",
                     lambda: logs["engine"].read_text().count("TRADE ") > before,
                     processes, logs)
            wait_for("Feed market tick",
                     lambda: "TICK ABC 100" in logs["feed"].read_text(),
                     processes, logs)
            wait_for("successful settlement",
                     lambda: "SETTLE 1 0" in logs["engine"].read_text(),
                     processes, logs)
            trade = next(line for line in logs["engine"].read_text().splitlines()
                         if line.startswith("TRADE "))
        finally:
            for process in processes.values():
                if process.poll() is None:
                    os.killpg(process.pid, signal.SIGINT)
            for process in processes.values():
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait()
            for handle in handles.values():
                handle.close()
        for name, process in processes.items():
            assert process.returncode == 0, f"{name} exited {process.returncode}: {logs[name].read_text()}"
        kind = "controlled traders" if controlled_traders else "real traders"
        print(f"PASS ({kind}): Feed → Gateway → Engine HALT/RESUME, queued trade {trade}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--gateway", type=Path, required=True)
    parser.add_argument("--feed", type=Path, required=True)
    args = parser.parse_args()
    engine = args.engine.resolve()
    gateway = args.gateway.resolve()
    feed = args.feed.resolve()
    run(engine, gateway, feed)
    run(engine, gateway, feed, controlled_traders=True)


if __name__ == "__main__":
    main()
