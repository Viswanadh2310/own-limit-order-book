# Limit Order Book and Matching Engine

![CI](https://github.com/Viswanadh2310/own-limit-order-book/actions/workflows/ci.yml/badge.svg)

<!-- One or two sentences: what this is, what language/standard, and the single
     most interesting thing about it. Someone should know in five seconds
     whether to keep reading. -->

## Features

<!-- A bullet list. You have: limit/market/IOC/FOK orders, price-time priority,
     cancel and modify, multi-symbol matching engine, integer tick prices,
     input validation, market depth queries, a CLI, benchmarks, a market
     simulation. Say what each one means in a few words, not just the name. -->

## Build and run

<!-- Requirements (g++ with C++20, CMake 3.24+, Ninja, Python 3 for the plots),
     then the exact commands. You know these by heart now:
       cmake -S . -B build -G Ninja
       cmake --build build
       ./build/unit_tests
     Then one block each for the CLI, the benchmark and the simulation. -->

## Using the command-line tool

<!-- The five commands (ADD, CANCEL, MODIFY, BOOK, STATS) with their argument
     order, then the worked example from examples/orders.txt with its output.
     That example is your paper exercise, so it doubles as a correctness
     demonstration — say so. -->

## Project layout

<!-- A table or tree: what lives in include/, src/, tests/, bench/, sim/,
     analysis/, results/, examples/. One line each on what it is for. -->

## Design

### Data structures

<!-- A table: structure, what it holds, why that structure. Cover:
     - std::map<Price, Level> with greater<>/less<> comparators
     - std::list<RestingOrder> inside each level
     - std::unordered_map<OrderId, OrderLocation> as the index
     For each, say what it buys you and what it costs. The list-vs-deque
     decision is worth a sentence of its own. -->

### Complexity

<!-- A table: add, match, cancel, modify, best bid/ask, depth. Give the
     complexity and say what the terms mean (P = price levels, k = queue
     depth, t = trades). -->

### Why integer ticks

<!-- Short. The 0.1 + 0.2 problem, and what goes wrong in an order book
     specifically when two "equal" prices compare unequal. -->

### Why trades happen at the resting price

<!-- You reasoned this out on Day 1. The public-promise argument and what
     breaks if you use the aggressor's price instead. -->

### Why modify loses time priority

<!-- Short: it is implemented as cancel-then-re-add, and that is also what
     real exchanges do. Say why that is fair. -->

## Testing

<!-- Four layers, and what each one catches that the others do not:
     1. 73 unit tests
     2. the brute-force reference engine and the differential test
     3. the randomized invariant test
     4. the sanitizer build in CI
     Mention that you planted a bug in the reference engine to confirm the
     differential test actually fails when it should. That is the detail that
     separates "I wrote tests" from "I checked my tests work". -->

## Performance

<!-- The headline numbers, then the table from benchmarks.md. Then the two
     charts:
     ![Latency distribution](results/latency_hist.png)
     ![Latency percentiles](results/latency_percentiles.png)
     Then the cancel finding — predicted fastest, measured slowest, histogram
     explains why. Link to benchmarks.md for the full lab notes. Be explicit
     that absolute numbers vary 2.6x between runs on this laptop. -->

## Market simulation

<!-- What it models: three market makers at different spreads, inventory skew,
     noise traders. Then the charts:
     ![Price](results/sim_price.png)
     ![Spread](results/sim_spread.png)
     ![Depth](results/sim_depth.png)
     ![Order flow](results/sim_flow.png)
     Say what each one shows. The price chart is the headline: the book tracks
     fair value across a 80-tick move with the spread stable at ~4.5 ticks. -->

## Limitations

<!-- Be honest and specific. You have: single-threaded, in-memory only, no
     self-trade prevention, no stop or iceberg orders, no auctions or halts,
     synthetic data on one machine, p50 pinned at the 100 ns clock floor,
     sanitizers unavailable on MSYS2, no liquidity-provider agent in the
     simulation (makers cover the role). -->

## Future work

<!-- What you would do next and why. The node pool is the obvious one — your
     own benchmark predicts it helps cancels most. Also: a cycle-counter timer
     to get below the clock floor, price-indexed level arrays, threading. -->