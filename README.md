# Limit Order Book and Matching Engine

![CI](https://github.com/Viswanadh2310/own-limit-order-book/actions/workflows/ci.yml/badge.svg)

<!-- ===== YOUR TURN (1): one or two sentences =====
     What this is, what language/standard, and the single most interesting
     thing about it. Someone should know in five seconds whether to keep
     reading. Something like: a single-threaded limit order book and matching
     engine in C++20, checked against an independently written brute-force
     engine across 60,000 random operations. Say it in your own words. -->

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
| `std::list<RestingOrder>` inside each level | the FIFO queue at one price | `push_back` to join, `pop_front` to fill, `erase(it)` O(1) from anywhere. |
| `Level::totalQuantity` | running sum of the queue | FOK's availability check and the depth queries read one number instead of walking the queue. |
| `std::unordered_map<OrderId, OrderLocation>` | id → {side, price, list iterator} | O(1) lookup. Cancel reaches the order directly instead of searching its level. |

The comparator is the trick: because bids sort descending and asks ascending,
`begin()` means "most aggressive resting order" on both sides, so the matching
loop does not need to know which side it is on.

<!-- ===== YOUR TURN (2): why a list and not a deque? =====
     Two or three sentences. The key fact is that the index stores an iterator
     into the queue, and list iterators stay valid when other elements are
     added or removed while deque iterators do not. Mention the cost you
     measured: cancels are your slowest operation, and the histogram shows the
     whole distribution shifted right, consistent with cache misses jumping to
     scattered heap nodes. -->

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

<!-- ===== YOUR TURN (3): three or four sentences =====
     The 0.1 + 0.2 = 0.30000000000000004 problem, and specifically what breaks
     in an order book: two "equal" prices that compare unequal mean a buyer and
     seller who should trade don't, and the same price can end up as two
     different levels. Say why signed int64 for Price and unsigned for
     Quantity. -->

### Why trades happen at the resting order's price

<!-- ===== YOUR TURN (4): three or four sentences =====
     You reasoned this out on Day 1. The resting order advertised its price to
     the whole market and was there first; the incoming order accepted those
     terms. Its own limit is a ceiling, not an offer. Say what would break if
     the aggressor's price were used instead — nobody would safely post a
     resting order, so the book would thin out and spreads would widen. -->

### Why modify loses time priority

<!-- ===== YOUR TURN (5): two or three sentences =====
     It is implemented as cancel-then-re-add, so the order joins the back of
     the queue at its new price. Say why that is fair, and that it is what real
     exchanges do. -->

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
adds, 10% aggressive adds, 30% cancels, each timed individually.

| Operation | n | mean | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|
| passive add | 600,635 | 0.18 | ≤0.10 | 0.30 | 0.60 | 1.80 | 757.5 |
| aggressive add | 99,532 | 0.23 | ≤0.10 | 0.40 | 1.20 | 2.60 | 459.9 |
| cancel | 299,833 | 0.51 | 0.50 | 0.80 | 1.40 | 4.70 | 384.7 |

Microseconds. **About 2.8M operations/sec** (roughly 1.95M orders/sec, the rest
being cancels) for the run that produced these figures; re-measured a few days
later at 3.16M with identical code.

![Latency distribution](results/latency_hist.png)
![Latency percentiles](results/latency_percentiles.png)

**p50 for both add types is at the measurement floor.** Windows `steady_clock`
ticks about every 100 ns, so 0.10 means "at or below one tick", not "100 ns".

**Cancels are the slowest operation, and that was not predicted.** A cancel is
one hash lookup, one map find and an O(1) list erase; an add does a map insert,
a list insert and a hash insert. Cancels should have been faster. The histogram
shows why it is not a few slow outliers: the whole cancel distribution is
shifted right, peaking at 400-800 ns against 100-200 ns for passive adds. Every
cancel pays. The likely cause is locality — a cancel jumps to a randomly chosen
order among 10,000+ separately allocated list nodes, the worst case for a
linked list.

**Absolute numbers on this machine are not reliable.** The same binary and seed
measured between 0.95M and 3.62M ops/sec within twenty-five minutes — a factor
of 3.8 — because of the hybrid performance/efficiency cores, turbo behaviour
and thermal state. Only ratios measured in the same session, with the two
builds interleaved, mean anything. See `benchmarks.md` for the full notes,
including an experiment where a confounded method produced a convincing but
entirely false result.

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
- **Run-to-run variation reaches 3.8x** on this laptop, which is larger than
  the remaining optimisations are worth. Any future speedup would need better
  measurement before it could be claimed.
- **Sanitizers do not link on MSYS2.** They run in CI on Linux instead.
- **The simulation has no separate liquidity-provider agent.** The three market
  makers quote at different distances from fair value, which covers the same
  role.

## Future work

- **A node pool for the level queues.** Replace `std::list` with one
  preallocated vector of nodes linked by integer indices. The benchmark
  predicts this helps cancels most, since it targets exactly the locality
  problem the histogram shows. Measured at about 1.23x on comparable hardware.
- **An id-indexed array for the order index**, replacing the hash map. Worth
  about 1.38x elsewhere, but it needs a decision first: `OrderBook` currently
  accepts arbitrary order ids, and an array indexed by id is only safe if ids
  are dense.
- **A cycle-counter timer**, to measure below the 100 ns floor.
- **Better benchmarking** before either of the above — on this machine the
  noise exceeds the effect.
- **Threading**, which is a different project rather than an optimisation.
