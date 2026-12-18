# Member 1 Order Gateway

This module owns the Order Gateway and trader simulation for registration
number 249590. The first executable prepares the three exchange FIFOs in
`/tmp/b17` by default.

Build and run the skeleton with:

```bash
make
./gateway --directory /tmp/b17
```

Use `Ctrl-C` to stop the process. The FIFO directory is removed only for
FIFOs created by this process, so an existing exchange setup is preserved.
