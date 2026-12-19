# FIFO protocol

The default directory is `/tmp/b17`. Write one newline-terminated message per
write, with single spaces between fields. IDs are unique strings such as
`T1-42`. Traders are `T0`–`T3`, stocks are `ABC`, `XYZ`, and `PQR`, and
prices and quantities are positive integers.

| FIFO | Direction | Records |
| --- | --- | --- |
| `orders_fifo` | Gateway → Engine | `ORDER id trader stock B/S price qty`, `HALT`, `RESUME` |
| `trades_fifo` | Engine → Feed | `TRADE tid stock price qty buyer seller ts_ms` |
| `halt_fifo` | Feed → Gateway | `PRICE stock price`, `HALT`, `RESUME` |

Trade timestamps use Unix milliseconds. Open the first FIFO before the second
and use one endpoint per descriptor so the reader can detect EOF.

| Process | First open | Second open |
| --- | --- | --- |
| Gateway | `orders_fifo` for writing | `halt_fifo` for reading |
| Engine | `orders_fifo` for reading | `trades_fifo` for writing |
| Feed | `trades_fifo` for reading | `halt_fifo` for writing |

For a terminal-only engine run, start `./build/engine`, then open an order
writer and a trade reader in separate terminals. Keep the writer open for the
session. The engine accepts a FIFO directory and an optional deadlock mode.

The Engine sends trade records to the feed and echoes them to stdout. Its GUI
status records include `HALTED 0/1`, `REJ id reason`,
`BOOK stock BIDS price:qty,... ASKS price:qty,...`, and
`BAL trader cash stock:shares,...`. An empty book side is represented by `-`.
Settlement adds `SETTLER trade_id pid` when a child starts and
`SETTLE settled unsettled` after a child exits.

Start the engine with `engine [fifo-directory] [--deadlock=banker|detect]`.
The default policy is Banker. Both modes emit the same FIFO and GUI records.
