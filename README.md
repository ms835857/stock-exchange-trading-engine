# Stock Exchange Trading Engine

Group B17 operating systems lab project. The order gateway, matching engine,
and market data feed are separate Linux processes. See the
[FIFO protocol](docs/PROTOCOL.md) for the interface between them.

The three member modules and xv6 system calls are integrated on `main`.
For prerequisites, every feature, step-by-step GUI use, tests, benchmarks,
xv6 commands, and troubleshooting, read the [complete user guide](docs/USER_GUIDE.md).
The [final group report](report/FINAL_REPORT.md) records architecture and results.

On native Linux with Qt 5 development headers installed:

```bash
make -f app/exchange_gui.mk exchange-gui
./build/exchange_gui ./module1-249590/gateway ./build/engine ./build/feed
```

| Member | Feature branch | Module |
| --- | --- | --- |
| 1 | `member1/gateway` | Order gateway and trader simulator |
| 2 | `member2/engine` | Matching engine and settlement manager |
| 3 | `member3/feed` | Market data feed |

Run `make test` for Engine and resource-manager checks. Run
`python3 extra-feature/test_circuit_breaker.py --engine build/engine --gateway module1-249590/gateway --feed build/feed`
for the full Linux FIFO chain. The test uses temporary FIFO directories.
Normal merge commits preserve each member's history.

The first engine checkpoint implements FIFO input/output, price-time matching,
cash and share reservations, and HALT/RESUME. To see the flow with real FIFOs,
run `make test` from the repository root. The test acts as the gateway and feed
and checks the trades and the resulting order book.

Start with `read_orders` in `module2-249593/engine.cpp`. It frames FIFO input
as lines and hands each record to the session. In
`module2-249593/order_book.hpp`, `process_order` reserves assets and then
consumes crossing orders, using the resting order's price for each fill.
The `BAL` record reports available cash and shares after reservations.

The engine now runs a reader, a matcher, and a trade dispatcher as separate
threads. The reader and dispatcher communicate through mutex protected queues
and POSIX semaphores. The matcher owns the order book, so only one thread
updates balances or matching state. The matcher thread uses a 1 MiB stack set
with `pthread_attr_setstacksize`. Send SIGINT to stop an idle engine cleanly.

Each trade also starts `build/settler` with a one trade pipe. The child waits
100 ms, appends a `SETTLED TRADE ...` record to the FIFO directory's
`settled.log`, and exits. The dispatcher reaps children and prints cumulative
`SETTLE settled unsettled` counts. `SETTLER trade_id pid` identifies a child
for the kill demonstration. To allow a reliable kill test, the test suite sets
`SETTLER_DELAY_MS=2000` for that one engine run.

The settlement dispatcher accepts `--deadlock=banker` (default) or
`--deadlock=detect` after the optional FIFO directory. Each trade requires the
buyer's cash lock and the seller's share lock. Banker's mode grants both after
a safety check. Detection mode may hold one lock while waiting for the other,
then checks a wait-for graph and aborts a trade if its request closes a cycle.
The dispatcher releases locks when the child exits and retries waiting trades.
The engine's fixed cash-then-shares order rarely forms a cycle, so
`test_resource_manager` includes a deliberate two-trade cycle.

Run `make bench` to write `graphs/bench_deadlock.csv` and a PNG graph. It times
10,000 resource requests for each algorithm at 4, 8, 16, 32, and 64 accounts.
The included graph records one run on the current Linux machine. Re-run the
benchmark on the demo machine before reporting final performance numbers.

The Member 2 Qt panel is in `app/book_panel.h` and `app/book_panel.cpp` and is
integrated into the shared window. It consumes complete newline-terminated
stdout records without waiting on the GUI thread. To preview it alone, run
`make gui-demo`, then run `./build/book_panel_demo`. The preview's
`--smoke` option checks that a split `BOOK` record, trade, and balance render.

## xv6-riscv baseline and syscall slots

The `xv6/` tree started as an untouched archive of MIT's `mit-pdos/xv6-riscv`
`riscv` branch at upstream commit
`fa2ddcb7ca87a77af579380a6eafd5aff163b44f`. It entered this repository
in commit `fe7728d55c9094d1f585503714c399840e9ae701` with the exact message
`xv6: original source`. That commit remains the baseline for
`patches/combined.patch`.

The last upstream system call is `SYS_sync` at 22. The reserved slots are
Member 1 `getsyscalls` = 23, Member 2 `setpriority` = 24, and Member 3
`getlifetime` = 25. All three are integrated in the current `xv6/` tree.

Member 2's `setpriority(pid, priority)` uses syscall 24. Priorities range from
1 through 9, with 5 as the default. Forked children inherit their parent's
priority. On a Linux machine with the RISC-V cross compiler and QEMU installed,
run `make -C xv6 qemu CPUS=1` and type `priotest` at the xv6 shell. It checks
invalid arguments and runs three CPU-bound children at priorities 9, 5, and 1.
The single-CPU setting makes their observed finish order easier to explain.
The Member 2 patch is `patches/member2.patch`, based on commit `fe7728d`.
Run `calltest`, `priotest`, and `lifetest` at the xv6 prompt to check all three
calls. Individual patches remain in `patches/`; `patches/combined.patch` applies
the whole integration to a clean export of the original-source commit.

## Project guide

[Project brief](PRD.md) · [Run locally](docs/RUNBOOK.md) · [Architecture](docs/ARCHITECTURE.md) · [Review status](PROJECT_STATUS.md)

![Receive orders → Match the book → Settle trades](docs/media/workflow.png)
