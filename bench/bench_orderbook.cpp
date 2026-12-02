#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "orderbook/order_book.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using Nanos = std::chrono::nanoseconds;

// Stops the optimiser deleting work whose result is never used.
volatile std::size_t sink = 0;

struct Stats {
    double p50, p99, p999, max, opsPerSec;
};

Stats summarize(std::vector<long long>& latencies, double totalSeconds) {
    std::sort(latencies.begin(), latencies.end());
    const std::size_t n = latencies.size();

    auto pct = [&](double q) {
        return latencies[static_cast<std::size_t>(q * static_cast<double>(n))] / 1000.0;
    };

    return Stats{
        pct(0.50), pct(0.99), pct(0.999),
        static_cast<double>(latencies.back()) / 1000.0,
        static_cast<double>(n) / totalSeconds
    };
}

void report(const char* name, const Stats& s) {
    std::printf("%-28s  P50 %6.2f  P99 %6.2f  P99.9 %7.2f  max %8.2f us   %9.0f ops/sec\n",
                name, s.p50, s.p99, s.p999, s.max, s.opsPerSec);
}
void buildAddOnly(std::vector<ob::Order>& orders, std::size_t n) {
    orders.clear();
    orders.reserve(n);

    for (std::size_t i = 0; i < n; ++i) {
        ob::Side side;
        ob::Price price;

        if (i % 2 == 0) {
            // Buy prices: 10000–10999
            side = ob::Side::Buy;
            price = 10000 + (i % 1000);
        } else {
            // Sell prices: 12000–12999
            side = ob::Side::Sell;
            price = 12000 + (i % 1000);
        }

        orders.push_back({
            static_cast<ob::OrderId>(i + 1),
            side,
            ob::OrderType::Limit,
            price,
            static_cast<ob::Quantity>(1 + (i % 10))
        });
    }
}
void buildSweep(std::vector<ob::Order>& orders, std::size_t n) {
    orders.clear();
    orders.reserve(n);

    const std::size_t restingCount = n * 9 / 10;

    // First: add resting sell orders.
    for (std::size_t i = 0; i < restingCount; ++i) {
        orders.push_back({
            static_cast<ob::OrderId>(i + 1),
            ob::Side::Sell,
            ob::OrderType::Limit,
            static_cast<ob::Price>(10000 + (i % 1000)),
            1000
        });
    }

    // Next: incoming Market Buy orders consume the resting sells.
    for (std::size_t i = restingCount; i < n; ++i) {
        orders.push_back({
            static_cast<ob::OrderId>(i + 1),
            ob::Side::Buy,
            ob::OrderType::Market,
            0,       // Market orders ignore price.
            5000
        });
    }
}

Stats runWorkload(const std::vector<ob::Order>& orders, std::size_t warmup) {
    ob::OrderBook book;
    book.reserve(orders.size());  
    std::vector<long long> latencies;
    latencies.reserve(orders.size());

    // Warm up: caches, branch predictors, allocator — untimed.
    for (std::size_t i = 0; i < warmup && i < orders.size(); ++i)
        sink += book.addOrder(orders[i]).size();

    const auto start = Clock::now();
    for (std::size_t i = warmup; i < orders.size(); ++i) {
        const auto t1 = Clock::now();
        const auto trades = book.addOrder(orders[i]);
        const auto t2 = Clock::now();

        sink += trades.size();
        latencies.push_back(std::chrono::duration_cast<Nanos>(t2 - t1).count());
    }
    const auto end = Clock::now();

    return summarize(latencies, std::chrono::duration<double>(end - start).count());
}

}  // namespace

int main() {
    constexpr std::size_t kOps = 200000;
    constexpr std::size_t kWarmup = 5000;

    std::vector<ob::Order> orders;

    buildAddOnly(orders, kOps);
    if (!orders.empty()) report("add-only (no matching)", runWorkload(orders, kWarmup));

    orders.clear();
    buildSweep(orders, kOps);
    if (!orders.empty()) report("sweeping orders", runWorkload(orders, kWarmup));

    std::printf("\n(sink = %zu, ignore)\n", static_cast<std::size_t>(sink));
    return 0;
}
