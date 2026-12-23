# Hyperion

Hyperion is a graph-based research harness written in C17. The model writes its own execution graph, one call at a time.

## How it works

A run starts with one question. The model can use a tool and revisit the same node, or write a prompt for each branch. Each branch returns a finding and selects the observations to share with its parent.

The scheduler runs sibling calls in parallel and joins their results. The default limits are 32 calls, 12 nodes and a maximum depth of three.

## One split

```mermaid
flowchart TD
    Q["Will the shaft fit the bore?"] --> S["Find the largest shaft diameter"]
    Q --> B["Find the smallest bore diameter"]
    S -->|20.02 mm| R["Root computes minimum diametral clearance"]
    B -->|20.05 mm| R
    R --> A["0.03 mm of clearance"]
```

## Research question

How much evidence does the root need to verify a finding? In this example, the two diameters and their sources let the root check the arithmetic without reading either branch’s full history.

[Model guide](hyperion_guide.md) · [Scheduler](agent.c) · [Testing](TESTING.md) · [Rules](rules.md) · [MIT](LICENSE)
