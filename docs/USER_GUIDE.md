# Stock Exchange Trading Engine: complete user and test guide

This guide describes the finished native Linux project. Run commands from the repository root unless a step says otherwise. The exchange is a teaching simulation: balances, orders, trades, and market history start fresh for each GUI session. It does not connect to a real stock exchange or move real money.

## 1. What the project contains

| Part | Purpose | Main files |
| --- | --- | --- |
| Order Gateway (Member 1) | Validates orders, accepts manual orders, starts three trader simulators, dispatches accepted orders by FCFS or Round Robin, and relays market controls | `module1-249590/gateway.cpp`, `order_queue.hpp`, `trader_client.cpp` |
| Matching Engine (Member 2) | Maintains price-time order books, reserves funds or shares, executes trades, and starts settlement children | `module2-249593/engine.cpp`, `order_book.hpp`, `settler.cpp` |
| Market Data Feed (Member 3) | Builds live ticker data and five-second OHLC candles, logs prices, and detects circuit-breaker thresholds | `module3-249579/feed.cpp`, `feed_pipeline.hpp`, `feed_logger.cpp` |
| GUI | Starts the three services, shows Orders, Order Book, and Market tabs, and stops the services on close | `app/exchange_gui.cpp` and the three panel sources |
| Page-cache demonstration | Compares FIFO and LRU page faults for a fixed chart-read trace or an entered trace | `module3-249579/page_cache.cpp` |
| xv6-riscv | Adds three system calls to a separate teaching operating system | `xv6/`, `patches/combined.patch` |

The Linux services communicate with three named FIFOs in a temporary directory:

```text
Trader processes / Orders tab
              |
              v
Gateway --orders_fifo--> Engine --trades_fifo--> Feed
   ^                                            |
   +--------------halt_fifo---------------------+
```

`docs/PROTOCOL.md` defines every record. The Gateway accepts traders `T0` through `T3` and stocks `ABC`, `XYZ`, and `PQR`. `T0` is the manual trader; `T1` through `T3` are simulated. The Engine starts each trader with 1,000,000 simulated cash units and 1,000 shares of each stock. It reserves cash for bids and shares for asks before putting orders into a book. When prices cross, the resting order sets the trade price. The Engine reports trades, order books, balances, and settlement counts to the GUI.

## 2. Native Linux prerequisites

On Ubuntu 24.04, install the build and demonstration tools:

```bash
sudo apt update
sudo apt install build-essential git pkg-config qtbase5-dev python3 python3-pil python3-matplotlib perl gcc-riscv64-linux-gnu binutils-riscv64-linux-gnu qemu-system-misc
```

`qtbase5-dev` supplies the Qt 5 headers for the GUI. `python3-pil` creates the scheduling and deadlock plots, and `python3-matplotlib` creates the Feed plots. QEMU and the RISC-V cross compiler are needed only for xv6. This is a native Linux workflow; WSL is not required.

Check your environment:

```bash
g++ --version
pkg-config --modversion Qt5Widgets
riscv64-linux-gnu-gcc --version
qemu-system-riscv64 --version
```

If Qt runtime libraries are already installed but development headers are unavailable, the GUI Makefile also accepts `QT5_DEV_ROOT=/path/to/extracted/qtbase5-dev`. A normal package installation needs no override.

## 3. Build and launch the full application

```bash
git switch main
git pull --ff-only origin main
make -f app/exchange_gui.mk exchange-gui
./build/exchange_gui ./module1-249590/gateway ./build/engine ./build/feed
```

The build creates `build/exchange_gui`, `build/engine`, `build/settler`, `build/feed`, `build/feed_logger`, `build/page_cache`, and Member 1's `gateway` and `trader_client`. Start the GUI from the repository root with the exact relative paths above. Its three arguments are the Gateway, Engine, and Feed executables. It locates `feed_logger` and `page_cache` beside `feed`, and the Gateway locates `trader_client` beside itself.

At startup the GUI creates a fresh temporary FIFO directory, starts the Engine, Feed, Gateway, and page-cache demonstration, and starts three simulated traders. On closing the window or pressing Ctrl-C in the launching terminal, it sends SIGINT to the three long-running services and waits for them. You do not need to create or remove FIFO files manually. The temporary session directory is removed on normal shutdown.

### Orders tab

1. Wait until **Gateway** reads **Running**. Statistics update about once per second.
2. Select a stock (`ABC`, `XYZ`, or `PQR`), **Buy** or **Sell**, a positive price, and a positive quantity.
3. Press **Submit order**. **Accepted** means the Gateway validated and queued the order; it does not mean a trade has occurred. **Rejected** includes the reason. Orders with a price outside 80%-120% of the latest traded price for that stock are rejected as `PRICE_RANGE`.
4. Watch **Trading** for **Active** or **Halted**. The Gateway pauses simulated trader children during HALT and resumes them on RESUME. Accepted orders may remain queued while halted.

The default dispatcher is first-come, first-served (FCFS). The command-line Gateway also supports `--rr` for Round Robin scheduling. The GUI currently uses FCFS.

### Order Book tab

The **Order book** table shows the current bid and ask depth for each stock. **Recent trades** shows executed trades, with newest first. **Available balances** excludes cash or shares reserved for open orders. The settlement line shows completed and outstanding settlement children. Orders can rest in the book until a crossing order arrives; an accepted order may therefore have no immediate trade.

### Market tab

The **Live ticker** shows last price, session high, session low, and total traded volume. Select a stock beside **Trade price** to view its recent prices. The **Page faults** table shows FIFO and LRU misses for a fixed chart-read trace with one through five cache frames; it is a separate OS demonstration, not the live chart's own cache.

Set a positive **Circuit breaker threshold** percentage and press **Apply**. The Feed compares recent trade prices over a ten-second window and sends HALT if a rise or fall exceeds that percentage. Press **Halt** to halt manually and **Resume** to resume. The Feed emits `TICK` records for the ticker and five-second `CANDLE` records for completed OHLC windows. The shared Market tab plots recent trade prices, while the candle records are available from the Feed process output.

### A simple manual check

With the application running, submit `ABC` Sell at price `100`, quantity `1`; then submit `ABC` Buy at price `100`, quantity `1`. Look for accepted messages, a trade in **Recent trades**, changed balances, and an updated `ABC` ticker. The simulators run at the same time and may match one of these orders first. For deterministic assertions, use the automated tests below.

## 4. Build and run each component separately

```bash
make                              # Engine and settler
make -C module1-249590            # Gateway and trader client
make -f module3-249579/market_panel.mk build/feed build/feed_logger build/page_cache
```

The Gateway's default FIFO directory is `/tmp/b17`. For a standalone Gateway preview without an Engine, run `./gateway --directory /tmp/b17 --interactive` from `module1-249590/`, or use its `orders-demo` target after installing Qt. To forward real orders, start the Engine and Feed with the same directory, then run the Gateway with `--directory DIR --interactive --spawn-traders --forward`. `--rr` selects Round Robin. For a manual order sent through the Gateway's standard input, use a newline-terminated record such as `ORDER T0-example T0 ABC B 100 1`.

For a standalone Feed preview with synthetic trades and controls:

```bash
./module3-249579/demo_market_panel.sh
```

The script creates its own temporary FIFOs and runs a separate Market panel. Press Ctrl-C or close the window to stop it. The Member 2 panel preview is `make gui-demo` followed by `./build/book_panel_demo --smoke` or `./build/book_panel_demo`.

### Protocol and control records

| Record | Direction | Meaning |
| --- | --- | --- |
| `ORDER id trader stock B/S price qty` | Gateway to Engine | Submit one order |
| `TRADE id stock price qty buyer seller timestamp_ms` | Engine to Feed | Executed trade |
| `PRICE stock price` | Feed to Gateway | Latest price for Gateway price validation |
| `HALT`, `RESUME` | Feed to Gateway to Engine | Circuit breaker control |
| `THRESH percent` | GUI to Feed standard input | Set automatic breaker threshold |

The Feed responds to SIGUSR1 by writing `market_snapshot.txt`. The GUI uses an ephemeral working directory, so use a controlled component run when you want to retain snapshots or logs. The Engine's settlement children append `SETTLED TRADE ...` to `settled.log` in the FIFO directory. The Feed logger writes price history there. See `docs/PROTOCOL.md` for the exact FIFO startup order and output records.

## 5. Functional tests

Run these from the repository root after building the corresponding components:

```bash
make test
python3 extra-feature/test_circuit_breaker.py --engine build/engine --gateway module1-249590/gateway --feed build/feed
./build/page_cache --csv
```

`make test` checks FIFO trade flow, price-time matching, partial fills, asset reservations, HALT/RESUME, idle shutdown, a killed settlement child, Banker resource allocation, and a deliberate wait-for cycle. The circuit breaker script launches real Gateway, Engine, and Feed processes in isolated temporary directories and checks both real simulated traders and controlled trader orders. It should print two `PASS` lines. The page-cache command prints a CSV table; the fixed three-frame result is FIFO `9` faults and LRU `10` faults.

To try a custom cache trace:

```bash
./build/page_cache --frames 3 1 2 3 1 4 1
```

### Benchmarks and plots

```bash
make bench
make -C module1-249590 scheduling-bench
./build/page_cache --csv > graphs/page_cache_faults.csv
python3 module3-249579/plot_page_cache.py graphs/page_cache_faults.csv graphs/page_cache_faults.png
python3 module3-249579/circuit_breaker_experiment.py --engine build/engine --feed build/feed --duration 60 --output-dir graphs
```

The deadlock benchmark compares Banker and wait-for detection request costs at several account counts. The scheduling benchmark compares FCFS and Round Robin simulated waiting times. The page-cache CSV/PNG compares FIFO and LRU faults. The threshold experiment runs five isolated sessions in parallel for the requested seconds per threshold and writes executed-trade counts. The experiment's default is 60 seconds; start with a shorter duration for a quick rehearsal. Rerun benchmarks on the presentation machine before quoting its timings.

## 6. xv6-riscv system calls

The repository includes a separate xv6 teaching OS. It is not required to launch the Linux exchange. The original upstream source entered Git in commit `fe7728d` (`xv6: original source`). The three added calls are:

| Number | Call | Demonstration |
| --- | --- | --- |
| 23 | `getsyscalls(pid)` | Returns a live process's recognized system-call count; `calltest` checks it increases. |
| 24 | `setpriority(pid, priority)` | Sets scheduling priority 1-9; `priotest` checks invalid inputs and a high-to-low finish order with one CPU. |
| 25 | `getlifetime()` | Returns the calling process's elapsed global clock ticks since allocation; `lifetest` checks time advance, fresh fork lifetime, and lifetime surviving exec. |

Build and boot on native Linux:

```bash
make -C xv6 qemu CPUS=1
```

At the xv6 `$` prompt, enter these commands one at a time:

```text
calltest
priotest
lifetest
```

Look for `calltest passed`, `priotest: PASS`, and `lifetest: PASS`. QEMU may warn that the kernel has an RWX load segment during linking; that warning did not prevent the verified boot. Exit QEMU by pressing **Ctrl-A**, then **X**. `patches/member1.patch`, `member2.patch`, and `member3.patch` preserve the individual work against the original xv6 baseline. `patches/combined.patch` contains all three integrated changes and should apply to a clean copy of commit `fe7728d`.

## 7. Common problems

| Symptom | Check |
| --- | --- |
| `Install qtbase5-dev` or missing `Qt5Widgets.pc` | Install `qtbase5-dev` and `pkg-config`, then rebuild. |
| `Executable unavailable` at GUI startup | Build the project first and launch from the repository root with the three executable paths shown above. `page_cache` must be beside `feed`. |
| Gateway never shows Running | Check that `module1-249590/gateway` and `trader_client` both exist and are executable. Run `make -C module1-249590`. |
| Accepted order but no trade | Check for a crossing price and quantity in Order Book; accepted orders may wait. Also check whether trading is halted. |
| No page-fault rows | Rebuild with the current `app/exchange_gui.mk`; `build/page_cache` must exist. |
| `make -C xv6 qemu` cannot find compiler or QEMU | Install the RISC-V cross compiler, binutils, and `qemu-system-misc` packages. If a toolchain path changed, run `make -C xv6 clean` before rebuilding. |
| Graph script cannot import Pillow or matplotlib | Install `python3-pil` or `python3-matplotlib` respectively. |

## 8. Git and submission

Keep code changes on a feature or integration branch, run the tests, then merge into `main` with a normal merge commit. Do not force-push or rewrite the member histories. Verify a clean working tree with `git status --short --branch`. `build/` and the Gateway's generated executables are ignored; benchmark CSV/PNG files under `graphs/` are tracked evidence. The group report is in `report/`.

The editable report source is `report/FINAL_REPORT.md`. To rebuild its PDF after editing the text or graphs, install `python3-reportlab` and run `python3 report/render_report.py`. The PDF is written to `report/FINAL_REPORT.pdf`.
