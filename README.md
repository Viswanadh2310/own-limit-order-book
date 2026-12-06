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
./build/unit_tests          # 91 tests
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
runtimes are not packaged; CI runs it on Linux, where all 91 tests pass clean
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
| `include/orderbook/node_pool.hpp` | `NodePool` and `NodeList` — the contiguous arena the level queues live in |
| `include/orderbook/matching_engine.hpp` | `MatchingEngine` — many symbols, ids, execution reports |
| `src/` | Implementations, plus `main.cpp` for the CLI |
| `tests/` | 91 GoogleTest cases, the brute-force reference engine, the differential test |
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
| `NodeList` inside each level | the FIFO queue at one price | Two 32-bit indices, not a container. Append to join, unlink the head to fill, unlink anywhere in O(1). |
| `NodePool` — one `std::vector<Node>` per book | every resting order on both sides | One contiguous arena instead of a heap allocation per order. Freed slots go on a free list and are reused, so indices stay valid forever. |
| `Level::totalQuantity` | running sum of the queue | FOK's availability check and the depth queries read one number instead of walking the queue. |
| `std::unordered_map<OrderId, OrderLocation>` | id → {side, price, pool index} | O(1) lookup. Cancel reaches the order directly instead of searching its level. |

The comparator is the trick: because bids sort descending and asks ascending,
`begin()` means "most aggressive resting order" on both sides, so the matching
loop does not need to know which side it is on.

### Why an arena, and not a container

The queue at a price level went through three designs, and the reasons are
worth keeping.

`std::deque` was rejected first. The order index stores a *position* so that a
cancel can reach an order without searching its level, and deque iterators are
invalidated by pushes and pops at either end — which is exactly what a busy
price level does all day. `std::list` was chosen instead: its iterators stay
valid no matter what happens to the rest of the queue.

Then the benchmark contradicted the choice. Cancels measured five times slower
than adds, the opposite of the prediction, and the histogram showed the entire
cancel distribution shifted right rather than a few slow outliers dragging the
mean. Every cancel was paying. That is the signature of cache misses, not of
algorithmic cost: a cancel reaches a randomly chosen order among 10,000+
separately allocated list nodes, while an add appends to a tail the cache
touched moments ago.

So the list was replaced by an intrusive queue over one contiguous arena
(`include/orderbook/node_pool.hpp`). Each `Level` holds two 32-bit indices
instead of a container; every level's nodes live together in one
`std::vector`, and freed slots are reused from a free list. `OrderLocation`
stores a `uint32_t` rather than an iterator — half the width of a pointer, and
self-consistent if an `OrderBook` is ever copied, which a stored list iterator
was not.

Measured at **1.17x throughput**, with cancel p50 falling from 0.30 to 0.20 µs,
over nine interleaved paired rounds against the tagged `v1.0` build. The
prediction that cancels would gain most, and that add medians would not move at
all, both held. See Finding 4 in `benchmarks.md`.

### Complexity

P = distinct live price levels, k = orders at one price, t = trades produced.

| Operation | Cost |
|---|---|
| Add, resting | O(log P) |
| Add, matching | O(log P + t) |
| Cancel | O(log P) |
| Modify | O(log P + t) |
| Best bid / best ask / spread / mid | O(1) |
| Order count, contains | O(1) |
| Depth, d levels | O(d) |

No operation is O(number of orders). Nothing ever scans the book.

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

**1. 91 unit tests** (`tests/test_order_book.cpp`, `tests/test_matching_engine.cpp`, `tests/test_node_pool.cpp`).
Each isolates one rule, so a failure names the rule that broke: exact fills,
partial fills on both sides, multi-level sweeps, time priority within a level,
every order type, cancel and modify edge cases, validation, and the five
execution-report statuses. Eighteen of them cover the node arena on its own —
slot reuse, free-list ordering, unlinking from the head, tail, middle and
single-element cases, and 1,950 rounds of churn on one queue checking that
arrival order survives and the arena never grows past its high-water mark.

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
UndefinedBehaviorSanitizer and runs all 91 tests. This catches memory errors
the tests cannot see. It runs on Linux because the sanitizer runtimes are not
packaged for MSYS2.

**And the differential test was itself tested.** A deliberate bug was planted
in the reference engine — newest order wins ties instead of oldest, inverting
time priority — to confirm the test fails when it should. It caught it at seed
1, operation 46. An untested safety net is decoration.

## Performance

Single-threaded, on a 13th-gen Intel Core i5-1334U laptop, GCC 16.2 with -O3.
Workload: a 10,000-order warm-up book, then 1,000,000 operations at 60% passive
adds, 10% aggressive adds, 30% cancels, each timed individually.

| Operation | n | mean | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|
| passive add | 600,635 | 0.11 | ≤0.10 | 0.20 | 0.20 | 0.50 | 144.8 |
| aggressive add | 99,532 | 0.14 | ≤0.10 | 0.20 | 0.60 | 1.10 | 58.7 |
| cancel | 299,833 | 0.28 | 0.20 | 0.50 | 0.80 | 2.20 | 753.4 |

Microseconds. **About 4.7M operations/sec** for this run — the fastest of nine
in one session. Treat that absolute number with suspicion and the comparison
below with rather more confidence; the reason is two paragraphs down.

![Latency distribution](results/latency_hist.png)
![Latency percentiles](results/latency_percentiles.png)

**p50 for both add types is at the measurement floor.** Windows `steady_clock`
ticks about every 100 ns, so 0.10 means "at or below one tick", not "100 ns".
No change to the add path can be measured with this timer.

**Cancels were the slowest operation, and that was not predicted.** A cancel is
one hash lookup, one map find and an O(1) unlink; an add does a map insert, a
queue append and a hash insert. Cancels should have been faster. The histogram
showed it was not a few slow outliers: the whole cancel distribution was
shifted right, so every cancel was paying. The cause was locality — a cancel
jumps to a randomly chosen order, and under the original `std::list` those were
10,000+ separately allocated heap nodes.

**That diagnosis was then acted on and the prediction held.** Replacing the
per-order list nodes with one contiguous arena gave, best-of-nine against the
tagged `v1.0` build:

| Measure | `std::list` (v1.0) | node pool | change |
|---|---|---|---|
| throughput | 4,018,261/sec | 4,685,225/sec | **1.17x** |
| cancel p50 | 0.30 µs | 0.20 µs | **1.5x lower** |
| cancel mean | 0.32 µs | 0.28 µs | 1.14x lower |
| passive add mean | 0.14 µs | 0.11 µs | 1.27x lower |
| passive add p50 | 0.10 µs | 0.10 µs | unchanged |

Cancels gained most and add medians did not move, both as predicted. Add
*means* improved, which was not predicted — the tail shortened rather than the
median, because the arena stops paying per-order allocator stalls.

**Absolute numbers on this machine are not reliable.** The same binary and seed
measured between 0.95M and 3.62M ops/sec within twenty-five minutes — a factor
of 3.8 — because of the hybrid performance/efficiency cores, turbo behaviour
and thermal state. The 1.17x above is far inside that noise floor, so it rests
entirely on method: nine paired rounds, builds alternated so drift hits both
equally, best-of-N per configuration, and the pool winning 9 of 9. In one round
both configurations collapsed together and the ratio did not move, which is
what a real effect looks like under drift.

`benchmarks.md` has the full notes, including Finding 3 — an experiment where a
confounded method produced a convincing, entirely false 35% result, and the
rules adopted afterwards to stop it happening again.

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
- **Run-to-run variation reaches 3.8x** on this laptop, far larger than any
  remaining optimisation is worth. The 1.17x node-pool result survives only
  because it was measured as nine interleaved paired rounds; a single
  before/after pair on this machine proves nothing, and no absolute ops/sec
  figure here should be compared with one measured in another session.
- **Sanitizers do not link on MSYS2.** They run in CI on Linux instead.
- **The simulation has no separate liquidity-provider agent.** The three market
  makers quote at different distances from fair value, which covers the same
  role.

## Future work

- **An id-indexed array for the order index**, replacing the hash map. It
  needs a decision first: `OrderBook` currently accepts arbitrary order ids,
  and an array indexed by id is only safe if ids are dense. Expected to be
  worth less than the node pool was — likely small enough that nine rounds
  would not separate it from this machine's noise, which makes better
  measurement a prerequisite rather than a nicety.
- **A cycle-counter timer**, to measure below the 100 ns floor.
- **Better benchmarking** before either of the above — on this machine the
  noise exceeds the effect.
- **Threading**, which is a different project rather than an optimisation.
