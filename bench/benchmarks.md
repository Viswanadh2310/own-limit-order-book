## Workload change (3 Dec 2026)

The benchmark was rewritten to the plan's specification: a 10,000-order warm-up
book, then 1,000,000 operations at 60% passive adds, 10% aggressive adds and
30% cancels, with each operation type timed separately. The earlier add-only
and sweeping workloads no longer exist, so Findings 1 and 2 above cannot be
reproduced against these numbers and are kept only as a record of those changes.

## Baseline on the realistic workload (3 Dec 2026)

| Operation | n | mean | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|
| passive add | 600,635 | 0.57 | 0.40 | 0.80 | 1.30 | 15.30 | 459.80 |
| aggressive add | 99,532 | 0.69 | 0.50 | 1.30 | 3.00 | 6.80 | 174.90 |
| cancel | 299,833 | 1.14 | 1.10 | 1.70 | 2.50 | 11.20 | 993.60 |

Total: 1,000,000 operations in 0.947 s = 1,055,647 ops/sec. Single run.

### Unexplained: cancels are the slowest operation

Predicted before measuring: cancels would be the fastest, since a cancel is one
hash lookup, one map find and an O(1) list erase, while a passive add does a map
insert, a list insert and a hash insert. Measured the opposite — cancel p50 is
~2.75x passive add p50.

Leading hypothesis, not verified: locality. A cancel jumps to a randomly chosen
order among 10,000+ separately allocated list nodes, while a passive add appends
to the end of a list that was likely touched recently. Random access across
scattered heap nodes is the worst case for std::list.

This predicts that replacing std::list with a contiguous node pool should help
cancels more than adds. That is the next experiment.