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

## Measurement conditions

Established 7 Dec, after discovering they were worth more than every
optimisation in this document combined. **Every figure recorded from 7 Dec
onward was taken under these conditions; every figure before was not**, which
is a large part of why the earlier spreads are so wide.

- **Mains power, Windows power mode set to Best Performance, battery saver
  off.** Identical code measured 1,269,705 ops/sec in battery-saving mode and
  4,599,998 half an hour later with it off — a factor of 2.6, with no change
  to the binary.
- **Heavy applications closed**, Chrome in particular.
- Builds **interleaved** within a single session, never one configuration
  then the other.
- **Best-of-N** per configuration, because interference is one-sided: the
  fastest run is the closest estimate of true speed.
- **No figure from one session is ever divided by a figure from another.**

The effect on repeatability is the point. Run-to-run spread on identical code
fell from **3.8x** (6 Dec, uncontrolled) to **5%** (7 Dec, controlled). A 1.1x
change is now measurable; before, it was invisible.

## Method
- Throughput comes from an untimed loop (pass 1), latency percentiles from a
  separate pass over the same operations (pass 2). See Finding 6 for why this
  distinction matters and what it was worth.
- Results accumulated into a volatile sink so the optimiser cannot delete
  the work.
- The harness changed on 3 Dec and again on 7 Dec — see "Workload change" and
  Finding 6.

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

## Finding 4: a contiguous node pool for the level queues (6 Dec 2026)

**Status: shipped in v1.1, removed again in v2.0.** The gain below is real and
was re-measured at 1.40x with the corrected harness (Finding 6). It was removed
because Finding 7 showed that a faster general-purpose allocator delivers most
of the same benefit with no code at all, leaving the pool worth only 1.13x on
top -- see the decision at the end of Finding 7. The implementation is
permanently available at tag `v1.1`.


**Change.** `std::list<RestingOrder>` inside each `Level` replaced by an
intrusive queue over one shared arena (`include/orderbook/node_pool.hpp`):
a `std::vector<Node>` where `prev`/`next` are 32-bit indices, with freed slots
kept on a free list and reused. `OrderLocation::position` becomes a
`NodePool::Index` instead of a list iterator. `OrderBook::reserve` now sizes
the arena as well as the id index.

**Hypothesis (written on 3 Dec, before the code existed).** Finding 3's
locality argument predicted this exactly: *"a contiguous node pool should help
cancels substantially and adds not at all. Adds are already at the clock floor,
so the pool experiment can only be measured on cancels — which is where the
hypothesis says the gain is."*

**Method.** The `std::list` baseline is tag `v1.0`, built in its own tree via
`git worktree add ../lob-baseline v1.0`, same compiler and flags. Nine paired
rounds, alternating pool/baseline, in one session. Best-of-N per configuration.

Both binaries printed `sink = 436039` on all eighteen runs, confirming they
performed byte-identical work.

### Results: nine interleaved rounds

| Round | node pool | baseline v1.0 | ratio |
|---|---|---|---|
| 1 | 4,240,769 | 3,708,855 | 1.14x |
| 2 | 4,212,674 | 3,399,668 | 1.24x |
| 3 | 3,868,135 | 3,635,030 | 1.06x |
| 4 | 4,599,998 | 3,828,324 | 1.20x |
| 5 | 4,568,407 | 4,018,261 | 1.14x |
| 6 | 4,685,225 | 3,968,556 | 1.18x |
| 7 | 4,601,736 | 3,887,292 | 1.18x |
| 8 | 4,547,422 | 3,622,957 | 1.26x |
| 9 | 3,314,742 | 2,809,885 | 1.18x |

**The pool wins 9 of 9.** That is the difference from Finding 3, where the
winner alternated and the honest conclusion was "no effect". Under a null
hypothesis of no difference, winning all nine paired rounds has probability
(1/2)^9, about 0.2%.

Round 9 is the clearest demonstration of why interleaving works: both
configurations collapsed together (4.69M -> 3.31M and 3.97M -> 2.81M) and the
ratio did not move. Drift of that size would have destroyed an all-of-A-then-
all-of-B comparison, which is precisely what happened in Finding 3.

### Best-of-nine

| Measure | baseline | node pool | change |
|---|---|---|---|
| throughput | 4,018,261/sec | 4,685,225/sec | **1.17x** |
| cancel p50 | 0.30 us | 0.20 us | **1.5x lower** |
| cancel mean | 0.32 us | 0.28 us | 1.14x lower |
| passive add mean | 0.14 us | 0.11 us | 1.27x lower |
| passive add p50 | 0.10 us | 0.10 us | unchanged (clock floor) |

**Results against the prediction.** Cancels improved most, as predicted, and by
the largest margin of any measure: p50 fell from 0.30 to 0.20 us. Add p50 did
not move, also as predicted - it sits at the timer's resolution and no change
to the code can move it.

**One result was not predicted:** passive add *mean* improved 1.27x while its
median stayed put. The `max` column explains it. Baseline passive-add max
reached 788, 1146 and 831 us across rounds; the pool's were 102, 145 and 322.
The baseline calls `new` for every resting order and keeps paying allocator
stalls; the pool allocates once and reuses slots thereafter. The median path
did not get faster - the tail got shorter, which pulls the mean down. This is
the same shape as Finding 1, where removing rehashes lowered means without
touching medians, arrived at by a different mechanism.

### The histogram: the mode moved, not just the tail

The locality hypothesis predicted a shift of the whole cancel distribution, not
the removal of a few slow outliers. Re-measured after the change:

| bucket | cancels, v1.0 | cancels, node pool |
|---|---|---|
| 100-200 ns | - | 77,566 |
| 200-400 ns | - | **108,095 (mode)** |
| 400-800 ns | **160,175 (mode)** | 95,463 |

The mode moved a full doubling bucket to the left and the 400-800 ns
population fell by about 40%. Passive adds also got denser in their fast
bucket: 448,300 in 100-200 ns against 346,928 before. A gain from some
unrelated source would be expected to thin the tail and leave the shape alone.

Cancels remain the slowest operation - mode at 200-400 ns against 100-200 ns
for passive adds. The gap narrowed from two buckets to one; it did not close.
What remains is the hash lookup and the map find, which the arena does not
touch. (Finding 5 removes the map find, and shows it was not the problem.)

**Unexplained, still:** passive adds keep a small bump at 12.8-51.2 us (189
operations, down from 379) where a smooth tail would decay monotonically. Not
investigated.

**A latent bug removed, not a performance result.** `OrderLocation` used to
hold a `std::list` iterator pointing into one specific list object, so a copied
`OrderBook` carried an index referring to the original's nodes. Nothing in the
engine copies a book - `std::map` constructs them in place - so the bug was
never live. An index is self-consistent under copying and the bug is now
structurally impossible.

**Caveats.**
- 1.17x is well inside this machine's 3.8x noise floor. A single pair of runs
  would prove nothing; the claim rests entirely on 9 of 9 paired rounds with
  every per-operation statistic moving the same way.
- These figures are comparable only to the 4,018,261/sec baseline measured in
  the same session. They are NOT comparable to the 2,783,286/sec recorded on
  3 Dec, by the rule adopted in Finding 3.
- 91 tests pass on the new implementation, including the differential test
  against the brute-force reference engine over 60,000 operations, so the
  speedup is not bought with a behaviour change.
- The goal of 6M ops/sec was not reached. Best observed is 4.69M.

---

## Finding 5: price levels as a flat array - measured, and not shipped (6 Dec 2026)

**Status: lives on branch `price-array`, deliberately not merged.** See the
decision at the end.

**Change.** Both `std::map<Price, Level>` replaced by flat
`std::vector<Level>` of 200,000 slots per side, one per tick, plus a
three-level hierarchical bitmap (`include/orderbook/level_mask.hpp`) recording
which slots are occupied. Prices become a bounded range, 1 to 200,000, and
orders outside it are rejected by the existing validation path.

Two details worth recording:

*The index mapping replaces the comparators.* Bids map `index = maxPrice -
price` and asks map `index = price - minPrice`, so on both sides the best
price is the LOWEST occupied index. That is exactly what `std::greater` and
`std::less` bought when these were maps, and it preserves the property that
the matching loop never needs to know which side it is on.

*The bitmap is three levels.* A flat bitmap would be a regression, not an
improvement: with bids at price 10,000 the index is 190,000, which sits in
level-0 word 2,968, so finding the best bid would scan 2,968 words where a map
did ~17 comparisons. Level 1 holds one bit per level-0 word and level 2 one bit
per level-1 word, so the lookup is three loads and three `countr_zero` calls.

**Hypothesis (written before measuring).**
1. Cancels gain most - a `map::find` of O(log P) becomes one index computation.
2. Add p50 does not move - pinned at the 100 ns clock floor.
3. The matching loop is a wash - `map::begin()` was already O(1), `findFirst()`
   is three dependent loads.
4. Overall 1.05x-1.20x.

**Method.** Branch `price-array`; baseline is tag `v1.1` built in its own tree
via `git worktree`. Nine interleaved paired rounds, best-of-N. Then a second
session running all three builds (v1.0, v1.1, array) interleaved, to get a
cumulative figure that is legitimate rather than multiplied across sessions.
Then a reversed-order control. `sink = 436039` on every run throughout.

### Array vs v1.1, nine interleaved rounds

| Round | price array | v1.1 | ratio |
|---|---|---|---|
| 1 | 2,783,783 | 2,389,723 | 1.16x |
| 2 | 2,618,170 | 2,316,346 | 1.13x |
| 3 | 2,578,528 | 2,561,051 | 1.01x |
| 4 | 2,584,333 | 2,778,764 | 0.93x (v1.1) |
| 5 | 3,208,805 | 2,493,314 | 1.29x |
| 6 | 2,775,574 | 2,416,732 | 1.15x |
| 7 | 2,623,670 | 2,580,405 | 1.02x |
| 8 | 2,627,490 | 2,442,208 | 1.08x |
| 9 | 2,750,570 | 2,482,974 | 1.11x |

Best-of-nine: 3,208,805 vs 2,778,764 = **1.15x**, 8 of 9 paired rounds.

### Where the gain came from - and the prediction that was wrong

| Measure | v1.1 | price array | |
|---|---|---|---|
| passive add p50 | 0.20 us (all 9) | **0.10 us (all 9)** | 2x |
| passive add mean | 0.22 | 0.17 | 1.3x |
| aggressive add mean | 0.28 | 0.28 | wash |
| cancel p50 | 0.40-0.50 | 0.40 | marginal |
| cancel mean | 0.47 | 0.46 | marginal |

**Prediction 1 was wrong.** Cancels barely moved. The gain is almost entirely
in passive adds. The reason: a passive add used `bids_[price]`, a find-OR-
INSERT that allocates a tree node when a price level is new, while a cancel
used a plain `find`. Cancel's dominant cost was never the map lookup - it is
the hash lookup and the random jump into the node arena, neither of which this
change touches. Finding 4's histogram had already said so, and the hypothesis
was written without re-reading it.

Prediction 2 held in spirit but wasmeasurable this time: this session ran
slower overall, so v1.1's add p50 sat at 0.20 us, above the clock floor rather
than hidden under it. That is the only reason the 2x on add p50 is visible at
all.

Prediction 3 held exactly: `findFirst()` really is about as cheap as
`map::begin()`.

### Cumulative, all three builds in one session

Nine rounds, every build in every round, so the ratios are directly comparable
rather than multiplied across sessions.

| | best-of-nine |
|---|---|
| v1.0 (std::list + maps) | 2,216,752 |
| v1.1 (node pool + maps) | 2,718,991 |
| price array | 3,131,716 |

| comparison | ratio | paired wins |
|---|---|---|
| v1.1 vs v1.0 | 1.23x | 8/9 |
| array vs v1.1 | 1.15x | 8/9 |
| **array vs v1.0** | **1.41x** | **9/9** |

**An internal consistency check that nothing forced:** 1.227 x 1.152 = 1.413.
The two independently measured step ratios multiply to the directly measured
end-to-end ratio. If any one of the three were noise, they would not agree.

### Control: was it position bias?

Every round above ran in the same order - array, then v1.1, then v1.0. If a
first-run-after-a-pause effect existed, it would favour the array in every
round. So the order was reversed and the array moved to LAST position:

| Round | v1.0 (1st) | v1.1 (2nd) | array (3rd) |
|---|---|---|---|
| 1 | 2,259,485 | 2,484,728 | 3,075,979 |
| 2 | 2,338,594 | 2,539,710 | 2,493,219 |
| 3 | 2,123,884 | 2,711,753 | 2,818,050 |

The array beat v1.0 in all three, from the worst position - **12 of 12 paired
rounds across both orderings.** Best-of-three reversed gives a cumulative
1.32x against the forward run's 1.41x, which is the expected direction: best-of-3
picks a less lucky maximum than best-of-9. Direction and ordering are identical
from both ends, so position bias is ruled out.

**The conservative claim, and the one to use: about 1.3x faster than v1.0,
12 of 12 paired rounds, two orderings, measured within single sessions.**

### Why it was not merged

The change works and the measurement is sound. It still costs more than it is
worth here:

- **6.4 MB per order book** (two 200,000-slot arrays of 16-byte Levels). This
  engine is multi-symbol by design, one book per symbol, so 100 symbols would
  mean 640 MB of arrays that are more than 99% empty. That is the decisive one.
- **A bounded price range**, which revokes a property the book previously had
  and a test previously asserted.
- **~200 extra lines** and a hierarchical-bitmap invariant to maintain.

1.3x does not pay for breaking multi-symbol support. Production engines do use
price arrays, but they use a *ladder* - a window that shifts with the market -
which keeps the speed without the memory or the bounded contract. That is a
substantially larger piece of work, and it is the right next step if this path
is ever resumed.

The branch is kept as evidence that the experiment was done properly rather
than skipped. `LevelMask` and the index-mapping trick carry over unchanged if a
ladder is ever built.

---

## Finding 6: the benchmark was measuring itself (7 Dec 2026)

**Change.** `bench/bench_orderbook.cpp` rewritten into two passes. Pass 1
pre-generates every operation into a vector, warms the book, then puts one
timer around a loop that does nothing but call the engine. Pass 2 replays the
identical operations on a fresh book with a timer around each one, purely for
the percentile table. Throughput now comes from pass 1 and never from pass 2.

**Why.** The previous single loop had its timer around everything, and inside
each iteration it also drew three random numbers, called `bestBid()` or
`bestAsk()` to clamp the price, read the clock twice, and pushed to a latency
vector. All of that was being counted as engine time.

**The cost of the harness, measured.** Pass 1 and pass 2 run the same
operations on the same book and differ only in the timers, which isolates the
clock cost exactly:

| | per operation |
|---|---|
| pass 1, no timers | 132 ns |
| pass 2, two clock reads each | ~175 ns |
| **difference** | **~43 ns, about 21 ns per `steady_clock::now()`** |

Against the old figure of 222 ns/op: ~43 ns was clock reads and ~47 ns was the
random draws, the book queries and the vector writes. **About 40% of every
throughput number recorded before this finding was harness, not engine.**

That also quantifies something this document had only been able to assert:
passive-add medians sit "at the clock floor". The floor is 21 ns per reading,
43 ns per measured operation, against a median operation of around 100 ns. The
stopwatch is roughly half of what it is trying to measure.

**Consequences.**
- Every ratio recorded in Findings 1-5 is compressed toward 1, because the
  harness added the same constant to both sides of every comparison.
- Absolute figures before this finding are superseded, not merely stale.
- The workload also changed: without book queries inside the loop, operations
  are labelled by intent rather than outcome, and cancels target each id at
  most once. `sink` moved from 436,039 to 856,322, which is proof the work
  itself differs. Latency figures before and after are not comparable.

**Confirmation.** Finding 4's node pool was re-measured on the corrected
harness: 1.40x over v1.0, against the 1.23x recorded a day earlier. The
predicted value, derived from the old numbers by subtracting the measured 90 ns
harness from both sides, was 1.386x. Two measurements taken a day apart on a
machine whose absolute throughput moved by 2.6x agree to within 2% once the
instrument is corrected for. The old numbers were not wrong; they were
diluted.

---

## Finding 7: the allocator was the bottleneck all along (7 Dec 2026)

**Change.** No engine code at all. `bench/mi_override.cpp` routes the global
`operator new`/`delete` through mimalloc, enabled by `-DLOB_MIMALLOC=ON`. On
Windows, replacing `malloc` transparently needs mimalloc's redirect DLL;
overriding `operator new` is portable and sufficient, because every allocation
the book makes -- list nodes, map nodes, vector buffers, hash storage -- goes
through it.

**Method.** Four binaries, interleaved in one session: v1.0 and the node pool,
each with the system allocator and with mimalloc. Three rounds, best-of-N.

| build | best of 3 |
|---|---|
| v1.0, system allocator | 5,438,915 |
| v1.0 + mimalloc | **8,619,865** |
| node pool, system allocator | 7,498,287 |
| node pool + mimalloc | **9,731,830** |

| comparison | ratio |
|---|---|
| mimalloc on v1.0 | **1.58x** |
| mimalloc on the node pool | 1.30x |
| node pool, system allocator on both | 1.38x |
| node pool, mimalloc on both | **1.13x** |

**The uncomfortable result, recorded as it happened:** `v1.0 + mimalloc`
(8.62M) beats `node pool + system allocator` (7.50M). One build flag, and no
code, outperformed a day of engineering.

**Two predictions, both wrong on magnitude.** The forecast before measuring was
"v1.0 + mimalloc reaches 6.0-6.5M" and "the node pool barely moves". v1.0
reached 8.62M and the node pool gained 30%. The direction was right -- the
version that allocates more gains more -- but the sizes were badly estimated,
which is now the third time in this document a confident magnitude has missed.

**Why the node pool gained 30% when it supposedly stopped allocating.** It
stopped allocating *list nodes*. It still allocates an `unordered_map` node for
every resting order entering the id index, a `trades` vector on every
aggressive add, and a `std::map` node whenever a price level is created. The
first of those happens on 60% of operations and is now the dominant allocation
in either build.

**Decision: the node pool was removed from `main` in v2.0.** Once the allocator
is fast, the pool is worth 1.13x, and it costs about 120 lines, 18 tests and a
free-list invariant to maintain. That is the same cost-versus-benefit test that
rejected the price array in Finding 5, applied consistently: 1.13x does not pay
for a second storage mechanism when a build flag already captured most of the
same benefit. The implementation stands at tag `v1.1` and the measurement
stands here.

**Caveats.**
- Three rounds, not nine.
- mimalloc is an external dependency. The claim is "9-10M ops/sec with
  mimalloc", stated with the dependency, never as a bare number.
- The mimalloc builds were also noticeably more stable than the system-allocator
  ones (spread 8.7-9.7M against 5.6-7.5M), which is a second, unquantified
  benefit.
- Re-measured on v2.0 under the controlled conditions above, five interleaved
  rounds:

  | | best of 5 | spread |
  |---|---|---|
  | system allocator | 5,949,247 | 5.67-5.95M (5%) |
  | mimalloc | **10,124,275** | 9.21-10.12M (10%) |

  5 of 5 to mimalloc; per-round ratios 1.62, 1.63, 1.75, 1.70, 1.65.
  **Best-of-five ratio 1.70x.** This supersedes the 1.58x above, which came
  from three rounds in a noisier session; the honest range is 1.6-1.7x.

---

## Limitations
- Single run per workload for the 3 Dec numbers. Run-to-run variation on this
  CPU reached 2.6x across days, so only same-session before/after comparisons
  are meaningful.
- Synthetic, uniform workloads on one machine.
- p50 for adds is at the timer's resolution and cannot be improved upon
  without a cycle-counter timer.
- No modify workload.
- Finding 4's ratio is a within-session comparison of two builds. It says the
  pool is faster than the list on this workload and this machine; it does not
  support any absolute ops/sec claim.