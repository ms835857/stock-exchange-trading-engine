# Member 1 Order Gateway

This module owns the Order Gateway and trader simulation for registration
number 249590. The gateway prepares the three exchange FIFOs in `/tmp/b17`
by default, while `trader_client` emits protocol-compliant sample orders.
Forwarding mode uses a mutex to protect the trader queues and a POSIX semaphore
to wake the dispatcher. FCFS selects the earliest enqueued order across all
traders. Round Robin visits T1, T2, T3, then T0 and skips empty queues.

Build and run the skeleton with:

```bash
make
./gateway --directory /tmp/b17

./trader_client T1
./trader_client T2 --volatile

# Start three trader children and relay their pipe output
./gateway --directory /tmp/b17 --spawn-traders

# Read manual orders from standard input
printf 'ORDER T0-manual T0 ABC B 100 2\n' | ./gateway --directory /tmp/b17 --interactive

# Forward accepted orders to a reader such as the matching engine
cat /tmp/b17/orders_fifo &
printf 'ORDER T0-manual T0 ABC B 100 2\n' | ./gateway --directory /tmp/b17 --interactive --forward

# Use Round Robin instead of the default FCFS dispatcher policy
./gateway --directory /tmp/b17 --spawn-traders --forward --rr
```

Use `Ctrl-C` to stop the process. The FIFO directory is removed only for
FIFOs created by this process, so an existing exchange setup is preserved.

With Qt 5 development headers installed, run `make orders-demo` and
`./orders_panel_demo` from this directory to try manual orders with a local
Gateway. The preview runs the Gateway in standalone interactive mode.

From the repository root, build and start the shared window with:

```bash
make -f app/exchange_gui.mk exchange-gui
./build/exchange_gui ./module1-249590/gateway ./build/engine ./build/feed
```

The Feed executable and its adjacent `feed_logger` come from Member 3.
When Member 3's source is present, the build also includes the Market panel
and builds both Feed binaries. For a separate Feed build, pass its executable
path as the third argument. Closing the window or pressing `Ctrl-C` sends
`SIGINT` to the three processes and waits for them before removing the run
directory.

## Scheduling benchmark

Run `make -C module1-249590 scheduling-bench` from the repository root with
Python 3 and Pillow installed. It writes a CSV and PNG to `graphs/`.
Each policy receives the same simulated workload for one to four traders,
over 40 rounds. In the multi-trader cases, T0 submits two orders per round
and every other trader submits one. Waiting time is simulated dispatch
start minus arrival time. The model assigns four milliseconds of service
to T0 orders and two to other orders.
