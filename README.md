# Stock Exchange Trading Engine

Group B17 operating systems lab project. The order gateway, matching engine,
and market data feed are separate Linux processes. See the
[FIFO protocol](docs/PROTOCOL.md) for the interface between them.

| Member | Feature branch | Module |
| --- | --- | --- |
| 1 | `member1/gateway` | Order gateway and trader simulator |
| 2 | `member2/engine` | Matching engine and settlement manager |
| 3 | `member3/feed` | Market data feed |

Build with `make` and run with `make test` on the Member 2 branch once its
engine files are present. The test uses Python 3 and a temporary FIFO directory.
Use regular merge commits for pull requests to retain each member's commits.

## xv6-riscv baseline and syscall slots

The shared `xv6/` tree is an untouched archive of MIT's `mit-pdos/xv6-riscv`
`riscv` branch at upstream commit
`fa2ddcb7ca87a77af579380a6eafd5aff163b44f`. It entered this repository
in commit `fe7728d55c9094d1f585503714c399840e9ae701` with the exact message
`xv6: original source`. Keep that commit as the patch baseline.

The last upstream system call is `SYS_sync` at 22. The reserved slots are
Member 1 `getsyscalls` = 23, Member 2 `setpriority` = 24, and Member 3
`getlifetime` = 25. Members should use these slots in their own branches.
