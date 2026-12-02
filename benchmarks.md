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