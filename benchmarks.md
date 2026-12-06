# Benchmarks

## Setup
- CPU: 13th Gen Intel Core i5-1334U (10 cores / 12 threads, 1.30 GHz base,
  12 MB L3). Laptop part with performance and efficiency cores and aggressive
  frequency scaling — a thread can migrate between core types mid-run, so
  absolute numbers vary more than on a desktop CPU.
- Compiler: g++ 16.2.0 (MSYS2 UCRT64), -std=c++20, Release
- OS: Windows 11
- Single-threaded
- Clock: std::chrono::steady_clock, ~100 ns resolution on Windows,
  so any latency at or below 0.1 us is at the limit of what can be measured.

## Method
- Each operation timed individually; percentiles from the sorted list.
- Results accumulated into a volatile sink so the optimiser cannot delete
  the work.
- The harness changed on 3 Dec — see "Workload change" below.

---

# Old workload (2 Dec 2026) — replaced

These sections describe the first benchmark harness: 200,000 operations per
workload, first 5,000 untimed as warm-up, no cancels. Kept as a record of the
two changes measured against it. The numbers cannot be compared with anything
measured after 3 Dec.

## Workloads
- **add-only**: 200,000 limit orders, bids 10000-10999 and asks 12000-12999,
  so nothing ever crosses. ~1,000 price levels per side, ~100 orders each.
  Measures the pure resting path: level lookup, queue append, index insert.
- **sweeping**: 180,000 resting sells (1,000 units each, 1,000 price levels),
  then 20,000 market buys of 5,000 units each, so each aggressor sweeps about
  five resting orders. Both phases timed together, so P50 reflects the resting
  phase and the sweeps appear in the upper percentiles.

## Baseline — std::map levels, std::list queues, unordered_map index

| Workload | P50 | P99 | P99.9 | max | throughput |
|---|---|---|---|---|---|
| add-only | 0.10 us | 0.20 us | 21.80 us | 5,443.60 us | 4,371,002 ops/sec |
| sweeping | 0.10 us | 1.30 us | 21.40 us | 8,908.00 us | 3,012,849 ops/sec |

### Observations
- P50 of 0.10 us is at clock resolution; the true median is at or below 100 ns
  and cannot be resolved with this timer.
- The max is ~54,000x the median. Nothing in the algorithm takes milliseconds,
  so this is almost certainly memory allocation inside the timed region:
  map nodes per new price level, list nodes per resting order, and rehashing
  of the id index as it grows past 200,000 entries.
- P99.9 of ~21 us says roughly one order in a thousand pays an allocation stall.
- Next experiment: reserve the id index before the timed loop and re-measure
  max and P99.9.

## Finding 1: reserving the id index

**Change.** `OrderBook::reserve(n)` forwards to `index_.reserve(n)`, called
once before the timed loop. Behaviour is unchanged; only the hash table's
bucket array is sized up front instead of growing during the run.

**Hypothesis (written before measuring).** The millisecond max came from
`std::unordered_map` rehashing: when the table outgrows its buckets it
allocates a larger array and re-inserts every entry, and the single order that
triggers it pays the whole cost inside its own timing. Predicted: max drops a
lot, P99.9 drops somewhat, P50 barely moves.

**Method.** After: median of 5 runs. Before: a single run (see caveat below).

| Measure (add-only) | Before | After | Change |
|---|---|---|---|
| P50 | 0.10 us | 0.10 us | unchanged |
| P99 | 0.20 us | 0.20 us | unchanged |
| P99.9 | 21.80 us | 20.00 us | within noise |
| max | 5,443.60 us | 98.00 us | ~56x lower |
| throughput | 4,371,002/sec | 6,404,656/sec | ~1.46x |

| Measure (sweeping) | Before | After | Change |
|---|---|---|---|
| P99 | 1.30 us | 0.90 us | ~1.4x lower |
| P99.9 | 21.40 us | 19.00 us | within noise |
| max | 8,908.00 us | 267.20 us | ~33x lower |
| throughput | 3,012,849/sec | 4,827,199/sec | ~1.60x |

**Results.** The max confirmed the hypothesis. P50 and P99 were unchanged as
predicted: the typical order never triggered a rehash.

The throughput gain was NOT predicted and is the more interesting result.
Removing rare stalls should not speed up the median path, yet throughput rose
~1.46x across all five runs (5.97M-6.52M/sec, never overlapping the baseline).
The likely explanation is that each rehash evicts the working set from cache,
so every subsequent operation pays for it — a cost spread across all orders
rather than concentrated in the one that triggered it. Not verified: doing so
would need cache-miss counters, which this setup does not have.

P99.9 did not move. That tail is the remaining allocation inside the timed
region: one `std::list` node per resting order and one `std::map` node per new
price level.

**Caveats.**
- The "before" column is a single run, so the ratios have an untrustworthy
  denominator. The after-numbers are a median of 5.
- Max varied widely across the five runs (97, 98, 98, 126, 770 us). The 770 us
  outlier is more likely an OS interrupt or a core migration than the code.
  Treat max as indicative, not reproducible.

## Finding 2: reserving the trades vector

**Change.** Before each matching loop, if the incoming order crosses the best
opposite price (or ignores price, for Market orders), `trades.reserve(8)`.
Orders that cannot cross are untouched, so the no-trade case pays nothing.

**Hypothesis (before measuring).** A sweeping order pushes several trades into
a vector that starts empty, so it reallocates at 1, 2, 4, 8. Reserving once
should help orders that produce several trades, do nothing for orders that
produce none, and be roughly neutral for orders producing exactly one (one
guaranteed allocation replaces one conditional allocation). Expected to show
up in the sweeping workload and not in add-only.

**Method.** Median of 5 runs, discarding the first run after a build.

| Measure | Before | After | Change |
|---|---|---|---|
| sweeping P99 | 0.90 us | 0.65 us | ~1.4x lower |
| sweeping P99.9 | 19.00 us | 19.60 us | noise |
| sweeping throughput | 4,827,199/sec | 5,027,937/sec | ~4%, within noise |
| add-only, all measures | — | — | unchanged |

**Results.** Only sweeping P99 moved. That is the predicted place: aggressive
orders are 10% of this workload, so they occupy the top of the distribution —
P99 sits inside that band and P50 does not.

The ~4% throughput difference is NOT a result. Runs ranged 3.58M-5.28M/sec,
and one run halved for reasons unrelated to the change (P50 doubled in the
same run, which this change cannot cause). Below the 10% noise threshold.

**Cost not measured.** Every crossing order now pays one guaranteed allocation,
including those producing a single trade. This workload is dominated by
multi-fill orders so it nets positive; a workload of mostly single-fill orders
might not. The reserve size of 8 is tuned to this synthetic workload, where
each aggressor sweeps about five resting orders.

---

# Current workload (3 Dec 2026)

## Workload change

The benchmark was rewritten to the plan's specification: a 10,000-order warm-up
book, then 1,000,000 operations at 60% passive adds, 10% aggressive adds and
30% cancels, with each operation type timed separately. The earlier add-only
and sweeping workloads no longer exist, so Findings 1 and 2 cannot be
reproduced against these numbers.

Results are written to `results/bench_summary.csv` (the percentile table) and
`results/latency_hist.csv` (counts per doubling latency bucket, in nanoseconds).

## Baseline on the realistic workload.
| Operation | n | mean | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|
| passive add | 600,635 | 0.18 | ≤0.10 | 0.30 | 0.60 | 1.80 | 757.50 |
| aggressive add | 99,532 | 0.23 | ≤0.10 | 0.40 | 1.20 | 2.60 | 459.90 |
| cancel | 299,833 | 0.51 | 0.50 | 0.80 | 1.40 | 4.70 | 384.70 |

All figures in microseconds. Total: 1,000,000 operations in 0.359 s =
2,783,286 ops/sec. Single run.

**p50 for both add types is at the clock floor.** Windows `steady_clock` ticks
about every 100 ns, so 0.10 means "at or below one tick", not "100 ns". Adds
cannot be measured more precisely with this timer, and any future improvement
to them would be invisible here.

**Absolute numbers vary a lot between runs on this machine.** The same binary
and the same seed measured 1.06M ops/sec at 22:00 on 2 Dec and 2.78M at 12:40
on 3 Dec — a factor of 2.6, with no code change in between. Only ratios
measured in the same session mean anything.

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

---

## Finding 3: link-time optimisation — no measurable effect, and a broken method (6 Dec 2026)

**Change.** `INTERPROCEDURAL_OPTIMIZATION` on the `orderbook` library and the
benchmark, via a `LOB_LTO` CMake option.

**Hypothesis (written before measuring).** `addOrder` is compiled into a static
library, so the benchmark calls it across a translation-unit boundary and GCC
cannot inline it or optimise through it. LTO removes that boundary. Expected a
modest gain on the median path (1.0x-1.15x) and no change to the tail, since
the tail is allocation rather than code.

### First attempt, and why it was wrong

Measured five runs without LTO, then five runs with it, in that order:

| | median ops/sec |
|---|---|
| no LTO | 3,160,973 |
| LTO | 2,068,494 |

That reads as LTO being 35% slower, with every percentile worse too. The
ranges did not overlap, so it looked conclusive.

It was not. Ten minutes later the **same LTO binary** measured 1,691,421 —
20% slower again with no change at all. The machine was drifting, and
measuring all of A then all of B cannot separate a real effect from a
monotonic drift: any downward trend looks exactly like "B is slower".

### Second attempt: interleaved

Rebuilt both configurations into separate trees and alternated them, so drift
hits both equally and cancels out of the ratio:

| Round | no LTO | LTO | winner |
|---|---|---|---|
| 1 | 1,580,053 | 950,791 | no LTO, 1.66x |
| 2 | 1,426,918 | 1,908,297 | LTO, 1.34x |
| 3 | 2,065,913 | 2,043,986 | tie, 1.01x |

**The winner alternates**, which is on its own enough to rule out a consistent
difference. Taking the best of three for each configuration — the run least
contaminated by interference, since interference only ever makes a run slower:

```
no LTO  best:  2,065,913
LTO     best:  2,043,986     →  1.01x
```

**Conclusion: LTO has no measurable effect on this workload.** The change was
reverted and the option removed.

### The more important result: this machine's noise floor

Every measurement from the session, in order:

```
3.56  2.92  3.01  3.16  3.62      no LTO
1.99  2.10  2.07  1.97  2.18      LTO
1.69                              LTO, 10 minutes later
1.58  0.95  1.43  1.91  2.07  2.04  alternating
```

Identical workload, identical seed, **0.95M to 3.62M ops/sec — a factor of
3.8 — within twenty-five minutes.** The drift is not even monotonic: it fell,
then recovered during the interleaved block. The cause is the i5-1334U's
performance/efficiency cores, turbo behaviour and thermal state, plus
background load, none of which can be pinned or disabled from this setup.

**Consequence for any future optimisation.** The remaining candidates (a node
pool for the level queues, an id-indexed array for the order index) are worth
roughly 1.2x-1.4x each on comparable hardware. That is smaller than this
machine's run-to-run variation, so neither could be validated here. They
remain worth doing for the design, but any speedup claimed from them on this
hardware would not be supportable by measurement.

**Method rules adopted as a result:**
- Never compare all-of-A then all-of-B. Interleave.
- Prefer best-of-N over median-of-N when comparing builds: interference is
  one-sided, so the fastest run is the closest estimate of true speed.
- Absolute figures from different sessions are not comparable at all.

---

## Limitations
- Single run per workload for the 3 Dec numbers. Run-to-run variation on this
  CPU reached 2.6x across days, so only same-session before/after comparisons
  are meaningful.
- Synthetic, uniform workloads on one machine.
- p50 for adds is at the timer's resolution and cannot be improved upon
  without a cycle-counter timer.
- No modify workload.