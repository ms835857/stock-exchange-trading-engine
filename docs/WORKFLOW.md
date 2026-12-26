# Stock Exchange Trading Engine workflow

```mermaid
flowchart LR
    A["Receive orders"] --> B["Match the book"] --> C["Settle trades"]
```

![Receive orders → Match the book → Settle trades](media/workflow.png)

Inspect matching and resource-manager test results. Check that child completion and release of resources occur in the expected order.
