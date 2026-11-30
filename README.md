# own-limit-order-book

A limit order book and matching engine in C++20, built from scratch.

## Build and test

```bash
cmake -S . -B build
cmake --build build -j
./build/unit_tests
```

## Layout

| Folder | Purpose |
|---|---|
| `include/orderbook/` | Public headers |
| `src/` | Library sources and CLI |
| `tests/` | GoogleTest unit tests |
| `bench/` | Latency benchmarks |
| `sim/` | Market simulation |
| `analysis/` | Python plotting scripts |
| `results/` | Benchmark and simulation output |
| `examples/` | Example command files |
