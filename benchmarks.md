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
- 200,000 operations per workload, first 5,000 untimed as warm-up.
- Each operation timed individually; percentiles from the sorted list.
- Trade counts accumulated into a volatile sink so the optimiser cannot
  delete the work.
- Single run (not yet median-of-N — see Limitations).

## Workloads
- **add-only**: 200,000 limit orders, bids 10000-10999 and asks 12000-12999,
  so nothing ever crosses. ~1,000 price levels per side, ~100 orders each.
  Measures the pure resting path: level lookup, queue append, index insert.
- **sweeping**: 180,000 resting sells (1,000 units each, 1,000 price levels),
  then 20,000 market buys of 5,000 units each, so each aggressor sweeps about
  five resting orders. Note both phases are timed together, so P50 reflects
  the resting phase and the sweeps appear in the upper percentiles.

## Baseline (2 Dec 2026) — std::map levels, std::list queues, unordered_map index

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

## Limitations
- Single run per workload; numbers vary between runs, so treat differences
  under ~10% as noise until medians of several runs are recorded.
- Synthetic, uniform workloads on one machine. These show relative changes,
  not absolute performance.
- No cancel or modify workload yet.
## Finding 1: reserving the id index (2 Dec 2026)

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

P99.9 did not move. That tail is now the remaining allocation inside the timed
region: one `std::list` node per resting order and one `std::map` node per new
price level. Those are the target of the next experiment.

**Caveats.**
- The "before" column is a single run, so the ratios have an untrustworthy
  denominator. The after-numbers are a median of 5.
- Max varied widely across the five runs (97, 98, 98, 126, 770 us). The 770 us
  outlier is more likely an OS interrupt or a core migration than the code.
  Treat max as indicative, not reproducible.
## Finding 2: reserving the trades vector (2 Dec 2026)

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