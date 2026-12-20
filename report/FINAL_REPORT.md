# Stock Exchange Trading Engine

## Group B17 - Operating Systems semester project

**Final integrated report - 19 December 2026**

**Contributors:** Member 1 Ain Ul Noor (249590) (Order Gateway and trader simulation); Member 2 / group lead Muhammad Saad (249593) (Matching Engine, settlement, circuit-breaker integration and xv6 integration); Member 3 Amna Munawar (249579) (Market Data Feed and page replacement). The individual contributions are preserved in their Git histories and in the individual report files under `report/`.

## Abstract

The project implements a simulated stock exchange as three cooperating Linux processes: an Order Gateway, a Matching Engine, and a Market Data Feed. They communicate using named FIFOs. Trader children send orders through unnamed pipes; threads and POSIX semaphores coordinate work within processes; signals pause traders, request snapshots, and stop services. A Qt 5 window launches the processes and displays order submission, books, trades, balances, ticker data, and circuit-breaker controls. The project also compares scheduling, resource allocation, and page replacement policies and extends xv6-riscv with three system calls. The integrated Linux pipeline and all three xv6 demonstrations passed the checks recorded below.

## 1. System design

The Gateway starts three simulated trader child processes and accepts manual T0 orders from the GUI. Its receiver polls child pipes, standard input, and Feed controls. It validates order fields and, after a reference trade price exists, rejects prices more than 20% away. A mutex protects the per-trader queues; a POSIX semaphore wakes a dispatcher thread. The default policy is first-come, first-served (FCFS), with Round Robin available on the command line. The Gateway writes accepted orders and relayed HALT/RESUME records to `orders_fifo`.

The Engine reads `orders_fifo` on a reader thread, matches on a single owner thread, and dispatches trades on another thread. Price-time priority chooses the best price and preserves insertion order at equal prices. The resting order sets the execution price. Cash for bids and shares for asks are reserved at entry. Each completed trade launches a `settler` child through a one-trade pipe. The dispatcher tracks settled and unsettled children and reaps them. Its resource manager offers Banker safety checks and a wait-for-graph detection mode. The Engine writes trades to `trades_fifo` and status records to standard output for the GUI.

The Feed reads trade records and GUI controls. A reader and detached builder communicate through a mutex-protected event queue and semaphore. The builder owns per-stock last, high, low, and volume state and emits `TICK` and five-second OHLC `CANDLE` records. A logger child records prices. A rolling ten-second price window compares price swings with the configured circuit-breaker threshold. HALT/RESUME and latest prices travel through `halt_fifo` to the Gateway, which forwards the controls to the Engine and stops or continues trader children with process-group signals.

| FIFO | Writer -> reader | Main records |
| --- | --- | --- |
| `orders_fifo` | Gateway -> Engine | `ORDER`, `HALT`, `RESUME` |
| `trades_fifo` | Engine -> Feed | `TRADE` |
| `halt_fifo` | Feed -> Gateway | `PRICE`, `HALT`, `RESUME` |

The Qt GUI starts the services with `QProcess`, uses a temporary FIFO directory for each session, reads status streams asynchronously, and shuts down the three long-running processes on window close or Ctrl-C. Its Market panel also starts a short-lived page-cache process to populate FIFO and LRU fault counts. Full protocol fields and run instructions are in `docs/PROTOCOL.md` and `docs/USER_GUIDE.md`.

## 2. Operating-systems concepts demonstrated

| Concept | Implementation and observation |
| --- | --- |
| Processes and `fork`/`exec` | Gateway starts trader clients; Engine starts a settler per trade; Feed starts its logger. |
| Pipes and FIFOs | Unnamed pipes carry child output or one trade; named FIFOs connect the three main services. |
| Threads and synchronization | Mutexes protect queues and output; POSIX semaphores wake dispatchers and builders; the Engine uses a 1 MiB matcher stack. |
| Signals and process groups | SIGINT requests shutdown; Gateway sends SIGSTOP/SIGCONT to its trader group; Feed accepts SIGUSR1 for snapshots. |
| CPU scheduling | FCFS and Round Robin dispatchers are compared using the same synthetic workload. xv6 adds priority-based scheduling. |
| Deadlock handling | Engine resource manager supports Banker prevention and wait-for-graph detection with victim abort. |
| Paging | FIFO and LRU page replacement count misses on an identical fixed chart-read trace. |
| System calls | xv6 adds `getsyscalls`, `setpriority`, and `getlifetime` at slots 23-25. |

## 3. Experiments and results

### 3.1 Gateway scheduling

The benchmark gives FCFS and Round Robin the same 40-round synthetic order stream. T0 submits two orders per round in the multi-trader cases; other traders submit one. It assigns four milliseconds of service to T0 orders and two milliseconds to other orders. The numbers are simulated mean waiting times, not measured desktop order latency.

| Traders | Orders | FCFS mean wait (ms) | RR mean wait (ms) |
| ---: | ---: | ---: | ---: |
| 1 | 40 | 0.000 | 0.000 |
| 2 | 120 | 3.000 | 2.333 |
| 3 | 160 | 23.500 | 17.500 |
| 4 | 200 | 63.300 | 44.400 |

Data and plot: `graphs/bench_scheduling.csv` and `graphs/bench_scheduling.png`.

### 3.2 Engine resource-allocation benchmark

Each algorithm processed 10,000 resource requests at each account count. The following measurements were regenerated on the final integration machine; values are microseconds per request and are environment-specific. The targeted resource-manager test also confirmed Banker waiting and release and a deliberate wait-for cycle with victim abort.

| Accounts | Banker (us) | Wait-for detection (us) |
| ---: | ---: | ---: |
| 4 | 0.863 | 0.938 |
| 8 | 0.535 | 0.657 |
| 16 | 0.902 | 1.282 |
| 32 | 1.706 | 2.332 |
| 64 | 4.399 | 5.225 |

Data and plot: `graphs/bench_deadlock.csv` and `graphs/bench_deadlock.png`. The numbers should be regenerated on the demonstration machine before making performance claims about that machine.

### 3.3 Page replacement

Both algorithms start with empty caches and read the page sequence `1,2,3,4,1,2,5,1,2,3,4,5`. FIFO evicts the earliest loaded page; LRU updates recency on each hit.

| Frames | FIFO faults | LRU faults |
| ---: | ---: | ---: |
| 1 | 12 | 12 |
| 2 | 12 | 12 |
| 3 | 9 | 10 |
| 4 | 10 | 8 |
| 5 | 5 | 5 |

For this trace, FIFO faults increase from 9 to 10 when capacity grows from three to four frames, illustrating Belady's anomaly. Data and plot: `graphs/page_cache_faults.csv` and `graphs/page_cache_faults.png`.

### 3.4 Circuit-breaker threshold experiment

Member 3's recorded experiment ran five isolated 60-second Engine/Feed sessions with a simulated Gateway harness. Each session had 300 scheduled matching opportunities and a three-second cooldown before a requested resume. The later group end-to-end test used the real Gateway and separately verified HALT, queued orders, RESUME, and a subsequent trade.

| Threshold | Executed trades | Automatic halts |
| ---: | ---: | ---: |
| 3% | 21 | 19 |
| 6% | 25 | 19 |
| 10% | 77 | 15 |
| 15% | 78 | 15 |
| 40% | 300 | 0 |

Data and plot: `graphs/circuit_breaker_trades.csv` and `graphs/circuit_breaker_trades.png`. The results describe this workload and cooldown policy; they are not a general market performance claim.

## 4. xv6-riscv integration

The repository preserves the original MIT xv6-riscv source in commit `fe7728d` (`xv6: original source`). Member patches occupy distinct syscall numbers and are merged into the current `xv6/` tree. `patches/combined.patch` is a single diff from that baseline and was checked by applying it to a fresh export of the baseline.

| Slot | System call | Kernel behavior | Verification program |
| ---: | --- | --- | --- |
| 23 | `getsyscalls(pid)` | Returns the recognized syscall count for an existing PID, or -1 for an invalid PID. | `calltest` |
| 24 | `setpriority(pid, priority)` | Sets a live process's priority from 1 through 9; forked children inherit it. | `priotest` |
| 25 | `getlifetime()` | Returns elapsed global timer ticks since allocation; fork creates a fresh start and exec retains it. | `lifetest` |

The integrated kernel and filesystem image built with a RISC-V cross compiler and booted in QEMU with one virtual CPU. The observed output included `calltest passed: before=4 after=7`, priority 9 then 5 then 1 finishing, `priotest: PASS`, and `lifetest: PASS`. A single CPU makes the priority demonstration easier to interpret.

## 5. Verification record

| Check | Result | Scope |
| --- | --- | --- |
| `make test` | PASS | Matching, partial fills, reservations, HALT/RESUME, settlement shutdown and kill, Banker and wait-for cycle. |
| `extra-feature/test_circuit_breaker.py` | PASS in real-trader and controlled-trader modes | Real Gateway, Engine, Feed FIFO chain. |
| `make -f app/exchange_gui.mk exchange-gui` | PASS | Qt 5 GUI, three services, Feed logger, page cache. |
| GUI offscreen startup/shutdown | PASS | All service processes started and exited on SIGINT. |
| Orders panel manual submission | PASS | Qt button submitted a T0 order to a running Gateway and displayed its accepted response. |
| Order Book panel smoke check | PASS | The existing panel check consumed split book, trade, and balance records. |
| Market page-fault table smoke check | PASS | Short-lived `page_cache` output reached the Qt table, including the three-frame 9/10 row. |
| `make -C xv6 ...` and QEMU | PASS | Integrated kernel built and all three xv6 user checks passed. |
| `patches/combined.patch` application | PASS | Applied to a clean export of `fe7728d`; selected integrated source files matched. |

The automated GUI checks cover startup, shutdown, manual order submission, Order Book record handling, and Market table data flow. Human visual inspection of the rendered controls is a useful presentation rehearsal; automated pipeline tests carry the deterministic trading assertions. The exchange deliberately uses simulated traders, fixed initial balances, and an ephemeral GUI session rather than a durable production database.

## 6. Reproduction and deliverables

On native Ubuntu Linux, install the packages listed in `docs/USER_GUIDE.md`, then run:

```bash
make -f app/exchange_gui.mk exchange-gui
./build/exchange_gui ./module1-249590/gateway ./build/engine ./build/feed
make test
python3 extra-feature/test_circuit_breaker.py --engine build/engine --gateway module1-249590/gateway --feed build/feed
make -C xv6 qemu CPUS=1
```

At the xv6 prompt, run `calltest`, `priotest`, and `lifetest`; exit QEMU with Ctrl-A then X. The repository contains the source, member patches, combined patch, benchmark CSVs and plots, individual member reports, this report, and a detailed user guide. Normal merge commits preserve member histories without a force push.
