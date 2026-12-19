# Member 1 — Order Gateway and Trader Simulation

**Ain Ul Noor · Registration 249590 · Group B17**

## Order flow

The Gateway receives manual orders from the Qt Orders panel through standard
input. It starts three trader processes with `fork` and `exec` and redirects
their standard output into unnamed pipes with `dup2`. The Gateway uses `poll`
to watch the inputs and validates the order fields. Once the Feed supplies a
reference price for a stock, orders must fall within 20% of that price. The
Gateway reports accepted and rejected orders with `ACC` and `REJ`.

The Gateway's receiver thread adds accepted orders to
per-trader queues. A mutex protects the queues, and a POSIX semaphore wakes
the dispatcher when work is available. The dispatcher sends orders to the
Matching Engine over `orders_fifo`. During startup the Gateway retries
opening the FIFO until the Engine opens the reading end.

## Signals and circuit breaker

The Feed sends `HALT` and `RESUME` over `halt_fifo`. The Gateway uses
`killpg` to send `SIGSTOP` and `SIGCONT` to the trader process group. It
forwards these commands to the Engine and reports the halt state to the GUI.
`SIGALRM` schedules a statistics update, and `SIGINT` requests shutdown.
The shared Qt window launches Gateway, Engine, and Feed as separate
`QProcess` instances and waits asynchronously for them to exit.

## Scheduling experiment

FCFS selects the earliest arrival across all traders. Round Robin visits the
trader queues in turn and skips empty queues. The benchmark feeds both
policies the same simulated orders. In multi-trader cases, T0 submits two
orders per round and the other traders submit one each. Simulated service
takes 4 ms for T0 orders and 2 ms for other orders. Waiting time is dispatch
start minus arrival time.

| Traders | Orders | Mean FCFS wait (ms) | Mean Round Robin wait (ms) |
| ---: | ---: | ---: | ---: |
| 1 | 40 | 0.000 | 0.000 |
| 2 | 120 | 3.000 | 2.333 |
| 3 | 160 | 23.500 | 17.500 |
| 4 | 200 | 63.300 | 44.400 |

Round Robin reduced the mean waiting time in this simulated workload.

![Average order waiting time by trader count](../graphs/bench_scheduling.png)

## xv6 system call

System call 23, `getsyscalls(pid)`, returns a process's count of recognized
system calls. The kernel initializes it when allocating a process and uses
the process lock to protect updates and reads. An invalid or missing PID
returns `-1`. The query itself also counts as a system call. The standalone
patch is in [member1.patch](../patches/member1.patch).

## Demonstration results

- The standalone Qt Orders panel submitted a manual order and displayed its
  `ACC` response.
- Integration testing with the Member 3 Feed verified that the Engine paused
  matching during a halt, matched the waiting order after resume, and sent a
  trade to the Feed.
- xv6 booted in QEMU. The `calltest` counter increased from 4 to 7 as expected.
