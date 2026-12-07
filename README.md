# Limit Order Book and Matching Engine

![CI](https://github.com/Viswanadh2310/own-limit-order-book/actions/workflows/ci.yml/badge.svg)

A single-threaded limit order book and matching engine in C++20, written from
scratch: price-time priority matching, four order types, and cancel by order id
without searching the book. Every trade it produces is checked against an
independently written brute-force engine across 60,000 random operations.

## Features

- **Four order types.** Limit (rests), Market (any price, never rests), IOC
  (fills what it can, discards the rest), FOK (all-or-nothing — checks
  availability before touching the book).
- **Price-time priority.** Best price trades first; at the same price, the
  order that arrived first trades first.
- **Cancel and modify by order id.** Cancel is O(1) in the depth of the price
  level; modify is cancel-then-re-add, so it loses time priority.
- **Multi-symbol matching engine.** One order book per symbol, ids assigned by
  the engine, outcomes reported as an execution report rather than exceptions.
- **Integer tick prices.** 10100 means 101.00. No floating point anywhere.
- **Input validation.** Zero quantity, non-positive price on a non-market
  order, and duplicate ids are all rejected without changing the book.
- **Market depth queries.** Aggregate quantity per price level, best first.
- **Command-line tool** reading commands from a file or stdin.
- **Latency benchmark** with per-operation percentiles and CSV output.
- **Market simulation** with inventory-skewing market makers and noise traders.

## Build and run

Requires g++ with C++20 (tested on GCC 16.2, MSYS2 UCRT64), CMake 3.24+, Ninja,
and Python 3 with pandas and matplotlib for the plots. GoogleTest is downloaded
automatically by CMake.

```bash
cmake -S . -B build -G Ninja
cmake --build build
./build/unit_tests          # 73 tests
```

The benchmark can optionally route its allocations through mimalloc, which is
worth about 1.70x on this engine (Finding 7). Off by default, so CI is
unaffected:

```bash
cmake -S . -B build-mi -G Ninja -DCMAKE_BUILD_TYPE=Release -DLOB_MIMALLOC=ON
cmake --build build-mi
./build-mi/bench_orderbook
```

The command-line tool:

```bash
./build/ob examples/orders.txt      # or:  ./build/ob < examples/orders.txt
```

The benchmark (writes results/bench_summary.csv and results/latency_hist.csv):

```bash
./build/bench_orderbook
```

The simulation (writes results/sim_book.csv and results/sim_trades.csv):

```bash
./build/market_sim
```

The charts:

```bash
pip install -r analysis/requirements.txt
python analysis/plot_latency.py
python analysis/plot_sim.py
```

A sanitizer build. Note this does not link on MSYS2, where the asan and ubsan
runtimes are not packaged; CI runs it on Linux, where all 73 tests pass clean
under both sanitizers:

```bash
cmake -S . -B build-asan -G Ninja -DLOB_SANITIZE=ON
cmake --build build-asan
./build-asan/unit_tests
```

## Using the command-line tool

One command per line:

```
ADD <symbol> <BUY|SELL> <LIMIT|MARKET|IOC|FOK> <quantity> <price>
CANCEL <id>
MODIFY <id> <newPrice> <newQuantity>
BOOK <symbol>
STATS
```

Prices are integer ticks. A market order's price field is ignored, so pass 0.
The engine assigns ids in order, starting at 1; a rejected order still
consumes an id.

`examples/orders.txt` is the worked example from the Day 1 paper exercise in
`examples/paper_exercise.md` — six orders derived by hand, before any of this
code existed. The CLI output below matches that hand-derived answer exactly,
which makes the example a correctness demonstration rather than just a demo.
CI runs it on every push.

```
$ ./build/ob examples/orders.txt
ORDER 1 RESTING filled=0 remaining=50
ORDER 2 RESTING filled=0 remaining=30
ORDER 3 RESTING filled=0 remaining=20
ORDER 4 RESTING filled=0 remaining=40
ORDER 5 FILLED filled=60 remaining=0
TRADE buy=5 sell=1 qty=50 price=10100
TRADE buy=5 sell=3 qty=10 price=10100
ORDER 6 CANCELLED filled=40 remaining=30
TRADE buy=4 sell=6 qty=40 price=9900
BOOK AAPL
  ASKS:
    10200 x 30
    10100 x 10
  BIDS:
STATS orders=6 trades=3 symbols=1 resting=2
```

Order 5 buys all 50 from order 1 and 10 from order 3, filling completely. The
market sell then takes 40 from the resting bid at 9900 and discards its
remaining 30, because market orders never rest.

## Project layout

| Path | What it holds |
|---|---|
| `include/orderbook/` | Public headers — the contract |
| `include/orderbook/types.hpp` | `OrderId`, `Price`, `Quantity`, `Side`, `OrderType`, `Order`, `Trade` |
| `include/orderbook/order_book.hpp` | `OrderBook` — one symbol, the matching algorithm |
| `include/orderbook/matching_engine.hpp` | `MatchingEngine` — many symbols, ids, execution reports |
| `src/` | Implementations, plus `main.cpp` for the CLI |
| `tests/` | 73 GoogleTest cases, the brute-force reference engine, the differential test |
| `bench/` | Latency benchmark |
| `sim/` | Market simulation |
| `analysis/` | Python plotting scripts |
| `results/` | Benchmark and simulation output, and the charts |
| `examples/` | The paper exercise and its CLI input |
| `benchmarks.md` | Measurement lab notes: hypotheses, numbers, what went wrong |

`include/` is what a user of the library sees; `src/` is how it works;
`tests/` proves it; `bench/` measures it; `sim/` exercises it; `analysis/`
draws it; `build/` is disposable.

## Design

### Data structures

| Structure | Holds | Why |
|---|---|---|
| `std::map<Price, Level, std::greater<>>` (bids) | price → level, highest first | Sorted, so `begin()` is the best bid. O(log P) to find a level, O(1) for the best. |
| `std::map<Price, Level, std::less<>>` (asks) | price → level, lowest first | Same, so `begin()` is the best ask. Matching code is identical on both sides. |
| `std::list<RestingOrder>` inside each level | the FIFO queue at one price | `push_back` to join, `pop_front` to fill, `erase(it)` in O(1) from anywhere. List iterators stay valid as other orders come and go, which is what lets the index store a position. |
| `Level::totalQuantity` | running sum of the queue | FOK's availability check and the depth queries read one number instead of walking the queue. |
| `std::unordered_map<OrderId, OrderLocation>` | id → {side, price, list iterator} | O(1) lookup. Cancel reaches the order directly instead of searching its level. |

The comparator is the trick: because bids sort descending and asks ascending,
`begin()` means "most aggressive resting order" on both sides, so the matching
loop does not need to know which side it is on.

### Why a list, and not a deque — and the arena I measured and didn't keep

The order index stores a *position* so that a cancel can reach an order without
searching its level. That single requirement decides the container.

`std::deque` was rejected first: its iterators are invalidated by pushes and
pops at either end, which is exactly what a busy price level does all day.
`std::list` was chosen because its iterators stay valid no matter what happens
to the rest of the queue — a slower container bought for a correctness
property, which is usually the right trade.

The benchmark then challenged the choice. Cancels measured several times slower
than adds, the opposite of the prediction, and the histogram showed the entire
cancel distribution shifted right rather than a few outliers dragging the mean.
Every cancel was paying. That is the signature of cache misses, not of
algorithmic cost: a cancel reaches a randomly chosen order among 10,000+
separately allocated list nodes.

So the list was replaced by an intrusive queue over one contiguous arena, and
it worked — **1.40× throughput**, with the cancel histogram's mode moving a
full doubling bucket to the left. That implementation is permanently available
at tag `v1.1`, and Finding 4 in `benchmarks.md` has the measurements.

It is not in this version, for a reason worth stating. A later experiment
(Finding 7) swapped the general-purpose allocator for mimalloc and got **1.70×
on this engine with no code at all** — because the arena and a fast allocator
solve the same problem from opposite ends. Measured together, the arena was
worth only **1.13×** on top of mimalloc, against roughly 120 lines, 18 tests
and a free-list invariant to maintain. That didn't pay, by the same test that
rejected the price-array experiment in Finding 5.

The result worth keeping from that work isn't the arena. It's the diagnosis:
**this engine's cost is dominated by allocation, not by algorithms.**

### Why integer ticks

Binary floating point cannot represent most decimal fractions exactly:
`0.1 + 0.2` gives `0.30000000000000004`. In an order book that is not a
rounding annoyance, it is a correctness failure with two distinct symptoms. A
buyer at "101.00" and a seller at "101.00" whose values differ in the last bit
compare unequal, so two orders that should trade never do. And `std::map` keyed
on a double would file those two values as *separate price levels*, splitting
one queue into two and silently destroying time priority between them.

So prices are integer counts of ticks throughout: `10100` means 101.00, and no
floating point appears anywhere in the engine. `Price` is `std::int64_t` —
signed, because spreads and mid-price arithmetic are done in the same type and
a spread is legitimately negative in a crossed book. `Quantity` is
`std::uint64_t` — unsigned, because a negative quantity is meaningless and the
type should say so rather than relying on a check.

### Why trades happen at the resting order's price

The resting order was there first and advertised its terms to the entire
market; the incoming order arrived and accepted them. The aggressor's limit
price is a *ceiling on what it is willing to pay*, not an offer of what it will
pay — a buyer willing to go up to 102 who finds someone selling at 101 pays
101, and keeps the difference.

If the aggressor's price were used instead, posting a resting order would
become unsafe: an order sitting at 101 could be filled at whatever price an
incoming order happened to name, so the rational move would be never to post
one. Liquidity would drain out of the book, depth would collapse and spreads
would widen. Price-time priority rewards whoever commits to a price first, and
executing at the resting price is how that reward actually gets paid.

### Why modify loses time priority

A modify is implemented as cancel-then-re-add, so the order joins the *back*
of the queue at its new price. That is the intended behaviour, not a shortcut
in the implementation. Time priority is earned by committing to a price and
waiting for the market to come to you; if an order could change its price while
keeping its place at the front of the queue, it would hold the best position in
the book without ever committing to anything. Real exchanges work the same way
— a price change always forfeits queue position.

## Testing

Four layers, each catching what the others cannot.

**1. 73 unit tests** (`tests/test_order_book.cpp`, `tests/test_matching_engine.cpp`).
Each isolates one rule, so a failure names the rule that broke: exact fills,
partial fills on both sides, multi-level sweeps, time priority within a level,
every order type, cancel and modify edge cases, validation, and the five
execution-report statuses.

**2. A brute-force reference engine and a differential test**
(`tests/reference_book.hpp`, `tests/test_differential.cpp`). The reference keeps
every resting order in one vector and scans it linearly for every operation —
obviously correct because it is simple enough to read in one sitting, and
sharing no code with `OrderBook`, since shared code would mean shared bugs. The
differential test runs 200 random seeds of 300 operations through both engines
and compares every field of every trade, plus the result of every cancel:
60,000 operations where two independent implementations must agree exactly.

**3. A randomized invariant test.** 20,000 random operations, asserting after
every single one that the book is never crossed — a bid at or above an ask
would mean two orders that should have matched are both still resting.

**4. Sanitizers in CI.** A second CI job builds with AddressSanitizer and
UndefinedBehaviorSanitizer and runs all 73 tests. This catches memory errors
the tests cannot see. It runs on Linux because the sanitizer runtimes are not
packaged for MSYS2.

**And the differential test was itself tested.** A deliberate bug was planted
in the reference engine — newest order wins ties instead of oldest, inverting
time priority — to confirm the test fails when it should. It caught it at seed
1, operation 46. An untested safety net is decoration.

## Performance

Single-threaded, on a 13th-gen Intel Core i5-1334U laptop, GCC 16.2 with -O3.
Workload: a 10,000-order warm-up book, then 1,000,000 operations at 60% passive
adds, 10% aggressive adds, 30% cancels.

The benchmark runs **two passes over the same pre-generated operations**. Pass 1
puts one timer around a loop that does nothing but call the engine, and is where
the throughput figure comes from. Pass 2 replays the identical operations on a
fresh book with a timer around each one, and is where the percentiles come from.
They are reported separately on purpose — see below.

| Operation | n | mean | p50 | p90 | p99 | p99.9 |
|---|---|---|---|---|---|---|
| passive add | 600,116 | 0.09 | 0.10 | 0.10 | 0.40 | 1.30 |
| aggressive add | 99,565 | 0.11 | 0.10 | 0.20 | 0.50 | 1.20 |
| cancel | 300,319 | 0.30 | 0.30 | 0.50 | 0.80 | 2.10 |

Microseconds, from pass 2, built with mimalloc.

**Throughput: about 10M operations/sec**, best of five 10,124,275 — against
5,949,247 for the same engine with the system allocator, measured interleaved
in the same session. Figures are taken on mains power with Windows set to Best
Performance; see "Measurement conditions" in `benchmarks.md`, which turned out
to matter more than any optimisation here.

![Latency distribution](results/latency_hist.png)
![Latency percentiles](results/latency_percentiles.png)

### What actually made it fast

| change | measured | kept? |
|---|---|---|
| **Fixing the benchmark** — one timer around a bare loop instead of timing each operation inside a loop that also rolled dice and queried the book | ~40% of the old figure was harness, not engine | yes |
| **A faster allocator** — mimalloc via `operator new`, no engine code changed | **1.70×** | yes, opt-in |
| A contiguous node arena for the level queues | 1.40× alone, but only **1.13×** once the allocator is fast | no — tag `v1.1` |
| Flat price-level arrays with a hierarchical bitmap | 1.15× | no — branch `price-array` |
| Link-time optimisation | 1.01× | no |

The two changes that survived have something in common: neither touched the
matching algorithm. One corrected the instrument, the other replaced a library.
The two that didn't survive were both real optimisations that worked.

**Two things the measurement itself taught:**

*The stopwatch costs 21 ns per reading.* Pass 1 and pass 2 differ only in the
timers, which isolates them exactly: ~43 ns per operation, against a median
operation of roughly 100 ns. That is why add medians sit at 0.10 µs and no
change to the add path can move them — the instrument is half the measurement.

*Absolute numbers on this machine are unreliable.* The same binary measured
between 1.27M and 10.07M ops/sec across two days, depending on power state,
background load and which kind of CPU core Windows scheduled it on. Every ratio
quoted above was measured with builds interleaved inside a single session and
taken best-of-N. None was obtained by dividing one session's figure by
another's.

`benchmarks.md` has seven findings, including one where a confounded method
produced a convincing and entirely false 35% result, and two optimisations that
worked and were turned down anyway.

## Market simulation

`sim/market_sim.cpp` runs 20,000 steps with a fixed seed:

- A **fair value** that random-walks with normal noise each step — the true
  price nobody can observe.
- **Three market makers** quoting ±2, ±5 and ±9 ticks around fair value, so the
  book has layers rather than one price. Each cancels and re-quotes every step,
  and skews both quotes against its inventory: a maker holding too much lowers
  its prices, making itself the best seller and the worst buyer, so the market
  trades with it on the side that reduces its position.
- **Noise traders** arriving on half the steps with market or IOC orders.

Over 20,000 steps and 11,040 trades, the simulated market tracked fair value
with a mean spread of 4.6 ticks. The final mid was 9,989 against a fair value
of 9,991.75 — within three ticks after an 80-tick move.

![Price](results/sim_price.png)

Fair value, the bid-ask band and individual trades over the first 500 steps.
The band tracks fair value throughout, including the sharp fall around step
150-220, and trades sit on the edges of the band rather than inside it —
buyers lift the offer, sellers hit the bid.

![Spread](results/sim_spread.png)
![Depth](results/sim_depth.png)
![Order flow](results/sim_flow.png)

Spread is stable around 4.6 ticks across the whole run. Depth shows quotes
being consumed and replenished each step. Signed order flow stays near zero,
confirming the noise traders are balanced and the price moves came from fair
value rather than one-sided pressure.

## Limitations

- **Single-threaded.** Real venues handle concurrent order entry.
- **In memory only.** No persistence; a crash loses the book.
- **No self-trade prevention**, no stop or iceberg orders, no auctions, halts
  or circuit breakers.
- **Synthetic data on one machine.** The numbers show relative change, not
  exchange-grade performance.
- **p50 is pinned at the 100 ns clock resolution**, so improvements to the add
  path cannot be measured with this timer.
- **Results depend on the machine's power state more than on the code.** The
  same binary has measured anywhere from 1.27M to 10.12M ops/sec depending on
  battery-saver mode, background load and which kind of CPU core Windows
  scheduled it onto. Controlling for that cut run-to-run spread from 3.8x to
  5%; `benchmarks.md` lists the conditions every figure here was taken under.
  Ratios are always measured with builds interleaved inside one session and
  taken best-of-N, and no absolute figure should be compared with one from
  another session.
- **Add latency cannot be measured on this hardware.** Two clock reads cost
  ~43 ns against a median operation of ~100 ns, so add medians are pinned at
  the instrument's floor and will stay there until a cycle-counter timer
  replaces `steady_clock`.
- **The fastest configuration depends on an external allocator.** mimalloc is
  a build option, not a dependency of the library, and the 9-10M figure is only
  valid with it linked.

## Future work

- **Replace `std::unordered_map` for the order index.** Finding 7 showed the
  engine is allocation-bound, and after the level queues the biggest remaining
  allocation is a hash node for every resting order — 60% of operations. An
  open-addressing table allocates nothing per insert, so it would capture in
  the engine's own code much of what mimalloc currently captures with a build
  flag, and unlike the alternatives it needs no API change.
- **A cycle-counter timer**, to get below the 21 ns-per-reading floor. Add
  medians have been unmeasurable for the entire project.
- **A ladder of price levels**, if the array experiment on branch `price-array`
  is ever resumed — an array windowed around the current price rather than the
  full range, which is what made that version cost 6.4 MB per book.
- **Threading**, which is a different project rather than an optimisation.
