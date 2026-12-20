import errno
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time


FIFO_NAMES = {"orders_fifo", "trades_fifo", "halt_fifo"}


def wait_for_fifos(directory, engine):
    deadline = time.monotonic() + 3
    while {path.name for path in directory.iterdir()} != FIFO_NAMES:
        assert engine.poll() is None, "engine exited during FIFO setup"
        assert time.monotonic() < deadline, "timed out waiting for FIFOs"
        time.sleep(0.01)


def wait_for_gateway_connection(path):
    deadline = time.monotonic() + 3
    while True:
        try:
            return os.open(path, os.O_WRONLY | os.O_NONBLOCK)
        except OSError as error:
            if error.errno != errno.ENXIO or time.monotonic() >= deadline:
                raise
        time.sleep(0.01)


def start_engine(binary, directory, env=None, mode="banker"):
    return subprocess.Popen(
        [binary, directory, f"--deadlock={mode}"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env
    )


def matching_demo(binary, directory, mode="banker"):
    with start_engine(binary, directory, mode=mode) as engine:
        try:
            wait_for_fifos(directory, engine)
            gateway_fd = wait_for_gateway_connection(directory / "orders_fifo")
            feed_fd = os.open(directory / "trades_fifo", os.O_RDONLY | os.O_NONBLOCK)
            with os.fdopen(gateway_fd, "w") as gateway, os.fdopen(feed_fd) as feed:
                gateway.write("ORDER T1-1 T1 ABC S 101 8\nORDER T2")
                gateway.flush()
                gateway.write(
                    "-1 T2 ABC S 100 4\n"
                    "ORDER T3-1 T3 ABC S 100 5\n"
                    "HALT\n"
                    "ORDER T0-1 T0 ABC B 105 7\n"
                    "RESUME\n"
                    "ORDER T0-2 T0 XYZ B 50 2\n"
                    "ORDER T2-2 T2 XYZ S 45 1\n"
                    "ORDER T1-2 T1 ABC S 102 993\n"
                    "ORDER T0-3 T0 PQR B 999190 1\n"
                    "ORDER T0-4 T0 PQR B 999199 1\n"
                    "ORDER T0-5 T0 PQR B 1 2\n"
                    + "X" * 300 + "\n"
                )
                gateway.close()
                stdout, stderr = engine.communicate(timeout=3)
                trades = feed.read().splitlines()
        finally:
            if engine.poll() is None:
                engine.kill()

        assert engine.returncode == 0 and not stderr, (engine.returncode, stderr)
        expected = ["TRADE 1 ABC 100 4 T0 T2", "TRADE 2 ABC 100 3 T0 T3",
                    "TRADE 3 XYZ 50 1 T0 T2"]
        assert [trade.rsplit(" ", 1)[0] for trade in trades] == expected, trades
        assert all(int(trade.rsplit(" ", 1)[1]) > 0 for trade in trades)
        assert all(trade in stdout.splitlines() for trade in trades)
        assert stdout.index("HALTED 1") < stdout.index("HALTED 0") < stdout.index(trades[0])
        assert "BOOK ABC BIDS - ASKS 100:2,101:8" in stdout
        assert "BOOK XYZ BIDS 50:1 ASKS -" in stdout
        assert "REJ T1-2 insufficient_balance" in stdout
        assert "REJ T0-4 insufficient_balance" in stdout
        assert "REJ T0-5 insufficient_balance" not in stdout
        assert "REJ - malformed_order" in stdout
        assert "BAL T0 8 ABC:1007,XYZ:1001,PQR:1000" in stdout
        assert {path.name for path in directory.iterdir()} == {"settled.log"}, "engine left FIFOs behind after EOF"
        assert "SETTLE 3 0" in stdout
        assert len((directory / "settled.log").read_text().splitlines()) == 3


def stop_during_startup(binary, directory):
    with start_engine(binary, directory) as engine:
        try:
            wait_for_fifos(directory, engine)
            engine.send_signal(signal.SIGINT)
            _, stderr = engine.communicate(timeout=3)
        finally:
            if engine.poll() is None:
                engine.kill()
        assert engine.returncode == 0 and not stderr, (engine.returncode, stderr)
        assert not list(directory.iterdir()), "engine left FIFOs behind after SIGINT"


def stop_with_idle_workers(binary, directory):
    with start_engine(binary, directory) as engine:
        try:
            wait_for_fifos(directory, engine)
            gateway_fd = wait_for_gateway_connection(directory / "orders_fifo")
            feed_fd = os.open(directory / "trades_fifo", os.O_RDONLY | os.O_NONBLOCK)
            with os.fdopen(gateway_fd, "w") as gateway, os.fdopen(feed_fd):
                gateway.write("ORDER T1-1 T1 ABC S 100 1\n")
                gateway.flush()
                time.sleep(0.1)
                engine.send_signal(signal.SIGINT)
                _, stderr = engine.communicate(timeout=3)
        finally:
            if engine.poll() is None:
                engine.kill()
        assert engine.returncode == 0 and not stderr, (engine.returncode, stderr)
        assert not list(directory.iterdir()), "engine left FIFOs behind after worker shutdown"


def killed_settler(binary, directory):
    env = dict(os.environ, SETTLER_DELAY_MS="2000")
    with start_engine(binary, directory, env=env) as engine:
        try:
            wait_for_fifos(directory, engine)
            gateway_fd = wait_for_gateway_connection(directory / "orders_fifo")
            feed_fd = os.open(directory / "trades_fifo", os.O_RDONLY | os.O_NONBLOCK)
            with os.fdopen(gateway_fd, "w") as gateway, os.fdopen(feed_fd):
                gateway.write("ORDER T1-1 T1 ABC S 100 1\n")
                gateway.write("ORDER T0-1 T0 ABC B 100 1\n")
                gateway.flush()
                while True:
                    status_line = engine.stdout.readline()
                    assert status_line, "engine stopped before spawning settler"
                    if status_line.startswith("SETTLER "):
                        os.kill(int(status_line.split()[2]), signal.SIGKILL)
                        break
                gateway.close()
                stdout, stderr = engine.communicate(timeout=3)
        finally:
            if engine.poll() is None:
                engine.kill()
        assert engine.returncode == 0 and not stderr, (engine.returncode, stderr)
        assert "SETTLE 0 1" in stdout, stdout
        assert not (directory / "settled.log").exists()
        assert not list(directory.iterdir()), "engine left FIFOs behind after killed settler"


def main():
    binary = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="b17-engine-") as root:
        matching_demo(binary, Path(root))
        (Path(root) / "settled.log").unlink()
        matching_demo(binary, Path(root), mode="detect")
        (Path(root) / "settled.log").unlink()
        stop_during_startup(binary, Path(root))
        stop_with_idle_workers(binary, Path(root))
        killed_settler(binary, Path(root))
    print("PASS: FIFO trade flow, matching priority, partial fills, reservations, halt/resume, cleanup, idle worker shutdown, killed settler")


if __name__ == "__main__":
    main()
