## Workload change (3 Dec 2026)

The benchmark was rewritten to the plan's specification: a 10,000-order warm-up
book, then 1,000,000 operations at 60% passive adds, 10% aggressive adds and
30% cancels, with each operation type timed separately. The earlier add-only
and sweeping workloads no longer exist, so Findings 1 and 2 above cannot be
reproduced against these numbers and are kept only as a record of those changes.

## Baseline on the realistic workload (3 Dec 2026)

| Operation | n | mean | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|
| passive add | 600,635 | 0.18 | ≤0.10 | 0.30 | 0.60 | 1.80 | 757.50 |
| aggressive add | 99,532 | 0.23 | ≤0.10 | 0.40 | 1.20 | 2.60 | 459.90 |
| cancel | 299,833 | 0.51 | 0.50 | 0.80 | 1.40 | 4.70 | 384.70 |

All figures in microseconds. Total: 1,000,000 operations in 0.359 s =
2,783,286 ops/sec. Single run. Raw data in `results/bench_summary.csv` and
`results/latency_hist.csv`.

**p50 for both add types is at the clock floor.** Windows `steady_clock` ticks
about every 100 ns, so 0.10 means "at or below one tick", not "100 ns". Adds
cannot be measured more precisely with this timer, and any future improvement
to them would be invisible here.

**Absolute numbers vary a lot between runs on this machine.** The same binary
and the same seed measured 1.06M ops/sec at 22:00 on 2 Dec and 2.78M at 12:40
on 3 Dec — a factor of 2.6, with no code change in between. The i5-1334U has
performance and efficiency cores and heavy frequency scaling, so a run's speed
depends on which core it lands on and how warm the machine is. Only ratios
measured in the same session mean anything; absolute figures do not transfer
between days.

### Cancels are the slowest operation, and the histogram says why

Predicted before measuring: cancels would be the fastest, since a cancel is one
hash lookup, one map find and an O(1) list erase, while a passive add does a map
insert, a list insert and a hash insert. Measured the opposite — cancel p50 is
0.50 us against ≤0.10 us for adds. The relative ordering held across both
measurement sessions despite the 2.6x difference in absolute speed, so it is a
property of the code rather than noise.

The histogram shows the whole cancel distribution shifted right, not a few slow
outliers dragging the average: cancels peak in the 400-800 ns bucket (160,175 of
299,833) while passive adds peak at 100-200 ns (346,928 of 600,635). Every
cancel pays the cost.

That fits the locality hypothesis. A cancel reaches a randomly chosen order
among 10,000+ separately allocated `std::list` nodes; a passive add appends to a
list end that was likely touched recently. Random access across scattered heap
nodes is the worst case for a linked list.

It predicts that a contiguous node pool should help cancels substantially and
adds not at all. Adds are already at the clock floor, so the pool experiment can
only be measured on cancels — which is where the hypothesis says the gain is.

**Unexplained:** passive adds show a bump at 12.8-51.2 us (379 operations)
sitting above the neighbouring buckets, where a smooth tail would decay
monotonically. Not investigated.