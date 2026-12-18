# Member 1 Order Gateway

This module owns the Order Gateway and trader simulation for registration
number 249590. The gateway prepares the three exchange FIFOs in `/tmp/b17`
by default, while `trader_client` emits protocol-compliant sample orders.
Forwarding mode uses a receiver-to-dispatcher queue protected by a mutex and
condition variable.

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
