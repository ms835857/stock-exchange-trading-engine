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
