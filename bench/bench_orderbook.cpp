#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "orderbook/order_book.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using Nanos = std::chrono::nanoseconds;

volatile std::size_t sink = 0;

struct Stats {
    std::size_t count;
    double mean, p50, p90, p99, p999, max;
};

Stats summarize(std::vector<long long>& lat) {
    if (lat.empty())
        return Stats{0, 0, 0, 0, 0, 0, 0};
    std::sort(lat.begin(), lat.end());
    const std::size_t n = lat.size();

    double total = 0;
    for (long long v : lat) total += static_cast<double>(v);

    auto pct = [&](double q) {
        auto i = static_cast<std::size_t>(q * static_cast<double>(n));
        if (i >= n)
            i = n - 1;
        return lat[i] / 1000.0;
    };

    return Stats{
        n,          (total / static_cast<double>(n)) / 1000.0, pct(0.50), pct(0.90), pct(0.99),
        pct(0.999), static_cast<double>(lat.back()) / 1000.0};
}

void report(const char* name, const Stats& s) {
    std::printf(
        "%-18s n=%8zu  mean %6.2f  p50 %6.2f  p90 %6.2f  p99 %7.2f  p99.9 %8.2f  max %9.2f us\n",
        name, s.count, s.mean, s.p50, s.p90, s.p99, s.p999, s.max);
}
void writeSummary(const std::string& path, const std::vector<std::pair<std::string, Stats>>& rows) {
    std::ofstream out(path);
    if (!out) {
        std::printf("could not write %s\n", path.c_str());
        return;
    }

    out << "operation,count,mean_us,p50_us,p90_us,p99_us,p999_us,max_us\n";
    for (const auto& [name, s] : rows)
        out << name << ',' << s.count << ',' << s.mean << ',' << s.p50 << ',' << s.p90 << ','
            << s.p99 << ',' << s.p999 << ',' << s.max << '\n';
}
// One row per operation type: the percentile table, as data rather than text.
void writeHistogram(const std::string& path,
                    const std::vector<std::pair<std::string, std::vector<long long>>>& data) {
    std::ofstream out(path);
    if (!out) {
        std::printf("could not write %s\n", path.c_str());
        return;
    }

    out << "operation,bucket_start_ns,bucket_end_ns,count\n";

    for (const auto& [name, lat] : data) {
        if (lat.empty())
            continue;

        // Find maximum latency in nanoseconds.
        const long long maxNs = lat.back();

        // Index into the sorted latency vector.
        std::size_t i = 0;

        // Start with a 100 ns bucket.
        long long bucketStart = 0;
        long long bucketEnd = 100;

        // Double bucket boundaries each time.
        while (bucketStart <= maxNs && i < lat.size()) {
            std::size_t count = 0;

            // Each latency is visited only once.
            while (i < lat.size() && lat[i] < bucketEnd) {
                ++count;
                ++i;
            }

            // Write only non-empty buckets.
            if (count > 0) {
                out << name << ',' << bucketStart << ',' << bucketEnd << ',' << count << '\n';
            }

            bucketStart = bucketEnd;
            bucketEnd *= 2;
        }
    }
}

constexpr ob::Price kMid = 10000;

// ---------------------------------------------------------------------------
// Workload
//
// Every operation is generated UP FRONT, before any timer starts. That is the
// whole point of the rewrite: the previous version drew random numbers, called
// bestBid()/bestAsk() and pushed to a latency vector inside the timed region,
// so the reported throughput was charging the engine for the harness.
//
// Because generation cannot consult the book, an operation is labelled by
// INTENT rather than outcome: a "passive add" is priced away from the mid and
// is expected to rest, an "aggressive add" is priced through it and is
// expected to trade. A few passive adds will cross anyway when the book has
// moved. That is honest and reproducible; the previous version clamped prices
// against the live book to guarantee the label, at the cost of two extra book
// queries inside the measurement.
// ---------------------------------------------------------------------------

enum class OpKind { PassiveAdd, AggressiveAdd, Cancel };

struct Op {
    OpKind kind;
    ob::Order order;       // adds
    ob::OrderId cancelId;  // cancels
};

struct Workload {
    std::vector<ob::Order> warmup;
    std::vector<Op> ops;
};

Workload generate(std::size_t warmupOrders, std::size_t operations, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> actionDist(0, 99);
    std::uniform_int_distribution<int> qtyDist(1, 100);
    std::uniform_int_distribution<int> passiveOffset(1, 50);     // ticks away from mid
    std::uniform_int_distribution<int> aggressiveOffset(0, 10);  // through the mid

    Workload w;
    w.warmup.reserve(warmupOrders);
    w.ops.reserve(operations);

    std::vector<ob::OrderId> live;  // ids expected to be resting
    live.reserve(warmupOrders + operations);

    ob::OrderId nextId = 1;

    for (std::size_t i = 0; i < warmupOrders; ++i) {
        const ob::OrderId id = nextId++;
        const ob::Side side = (i % 2 == 0) ? ob::Side::Buy : ob::Side::Sell;
        const int offset = passiveOffset(rng);
        const ob::Price price = (side == ob::Side::Buy) ? kMid - offset : kMid + offset;

        w.warmup.push_back({id, side, ob::OrderType::Limit, price,
                            static_cast<ob::Quantity>(qtyDist(rng))});
        live.push_back(id);
    }

    for (std::size_t i = 0; i < operations; ++i) {
        const int action = actionDist(rng);
        const ob::Side side = (i % 2 == 0) ? ob::Side::Buy : ob::Side::Sell;

        if (action < 60 || live.empty()) {
            const ob::OrderId id = nextId++;
            const int offset = passiveOffset(rng);
            const ob::Price price = (side == ob::Side::Buy) ? kMid - offset : kMid + offset;

            w.ops.push_back({OpKind::PassiveAdd,
                             {id, side, ob::OrderType::Limit, price,
                              static_cast<ob::Quantity>(qtyDist(rng))},
                             0});
            live.push_back(id);
        } else if (action < 70) {
            const ob::OrderId id = nextId++;
            const int offset = aggressiveOffset(rng);
            // Priced through the mid, so it meets resting orders on the far side.
            const ob::Price price = (side == ob::Side::Buy) ? kMid + offset : kMid - offset;

            w.ops.push_back({OpKind::AggressiveAdd,
                             {id, side, ob::OrderType::Limit, price,
                              static_cast<ob::Quantity>(qtyDist(rng))},
                             0});
        } else {
            // Cancel an id we have not cancelled before. Swap-and-pop so each
            // id is chosen at most once; some will already have been filled,
            // which is realistic -- a cancel racing a fill is a real event.
            std::uniform_int_distribution<std::size_t> pick(0, live.size() - 1);
            const std::size_t k = pick(rng);
            const ob::OrderId id = live[k];
            live[k] = live.back();
            live.pop_back();

            w.ops.push_back({OpKind::Cancel, {}, id});
        }
    }

    return w;
}

inline std::size_t runOp(ob::OrderBook& book, const Op& op) {
    switch (op.kind) {
        case OpKind::PassiveAdd:
        case OpKind::AggressiveAdd:
            return book.addOrder(op.order).size();
        case OpKind::Cancel:
            return book.cancelOrder(op.cancelId) ? 1u : 0u;
    }
    return 0;
}

void warmUp(ob::OrderBook& book, const Workload& w, std::size_t capacity) {
    book.reserve(capacity);
    for (const ob::Order& o : w.warmup) sink += book.addOrder(o).size();
}

}  // namespace

int main() {
    constexpr std::size_t kWarmupOrders = 10000;
    constexpr std::size_t kOperations = 1000000;

    const Workload w = generate(kWarmupOrders, kOperations, 42);

    // ---- Pass 1: throughput ------------------------------------------------
    // One timer around a bare loop. No random numbers, no book queries, no
    // vector writes, no per-operation clock calls inside the measurement.
    double seconds = 0;
    {
        ob::OrderBook book;
        warmUp(book, w, kWarmupOrders + kOperations);

        std::size_t trades = 0;
        const auto start = Clock::now();
        for (const Op& op : w.ops) trades += runOp(book, op);
        const auto end = Clock::now();

        seconds = std::chrono::duration<double>(end - start).count();
        sink += trades;
    }

    // ---- Pass 2: latency ---------------------------------------------------
    // Fresh book, identical operations, a timer around each one. The clock
    // calls inflate every sample here by roughly their own cost, which is why
    // throughput is taken from pass 1 and never from the sum of these.
    std::vector<long long> latPassive, latAggressive, latCancel;
    latPassive.reserve(kOperations);
    latAggressive.reserve(kOperations);
    latCancel.reserve(kOperations);
    {
        ob::OrderBook book;
        warmUp(book, w, kWarmupOrders + kOperations);

        for (const Op& op : w.ops) {
            const auto t1 = Clock::now();
            const std::size_t r = runOp(book, op);
            const auto t2 = Clock::now();

            sink += r;
            const long long ns = std::chrono::duration_cast<Nanos>(t2 - t1).count();

            switch (op.kind) {
                case OpKind::PassiveAdd: latPassive.push_back(ns); break;
                case OpKind::AggressiveAdd: latAggressive.push_back(ns); break;
                case OpKind::Cancel: latCancel.push_back(ns); break;
            }
        }
    }

    // ---- Report ------------------------------------------------------------
    const Stats sPassive = summarize(latPassive);
    const Stats sAggressive = summarize(latAggressive);
    const Stats sCancel = summarize(latCancel);

    report("passive add", sPassive);
    report("aggressive add", sAggressive);
    report("cancel", sCancel);

    std::printf("\nthroughput (pass 1, untimed loop): %zu ops in %.3f s  =  %.0f ops/sec\n",
                kOperations, seconds, static_cast<double>(kOperations) / seconds);
    std::printf("latencies above come from pass 2 and include ~2 clock reads each\n");
    std::printf("(sink = %zu, ignore)\n", sink);

    writeSummary("results/bench_summary.csv", {{"passive_add", sPassive},
                                               {"aggressive_add", sAggressive},
                                               {"cancel", sCancel}});
    writeHistogram("results/latency_hist.csv", {{"passive_add", latPassive},
                                                {"aggressive_add", latAggressive},
                                                {"cancel", latCancel}});
    return 0;
}
