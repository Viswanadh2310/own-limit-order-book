#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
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
    if (lat.empty()) return Stats{0, 0, 0, 0, 0, 0, 0};
    std::sort(lat.begin(), lat.end());
    const std::size_t n = lat.size();

    double total = 0;
    for (long long v : lat) total += static_cast<double>(v);

    auto pct = [&](double q) {
        auto i = static_cast<std::size_t>(q * static_cast<double>(n));
        if (i >= n) i = n - 1;
        return lat[i] / 1000.0;
    };

    return Stats{n, (total / static_cast<double>(n)) / 1000.0,
                 pct(0.50), pct(0.90), pct(0.99), pct(0.999),
                 static_cast<double>(lat.back()) / 1000.0};
}

void report(const char* name, const Stats& s) {
    std::printf("%-18s n=%8zu  mean %6.2f  p50 %6.2f  p90 %6.2f  p99 %7.2f  p99.9 %8.2f  max %9.2f us\n",
                name, s.count, s.mean, s.p50, s.p90, s.p99, s.p999, s.max);
}

constexpr ob::Price kMid = 10000;

}  // namespace

int main() {
    constexpr std::size_t kWarmupOrders = 10000;
    constexpr std::size_t kOperations   = 1000000;

    ob::OrderBook book;
    book.reserve(kWarmupOrders + kOperations);

    std::mt19937 rng(42);
    std::uniform_int_distribution<int> actionDist(0, 99);
    std::uniform_int_distribution<int> qtyDist(1, 100);
    std::uniform_int_distribution<int> passiveOffset(1, 50);    // ticks away from mid
    std::uniform_int_distribution<int> aggressiveOffset(0, 10); // crosses the spread

    std::vector<ob::OrderId> live;     // ids we believe are resting
    live.reserve(kWarmupOrders + kOperations);
    ob::OrderId nextId = 1;

    for (std::size_t i = 0; i < kWarmupOrders; ++i) {
        const ob::OrderId id = nextId++;

        const ob::Side side = (i % 2 == 0)
            ? ob::Side::Buy
            : ob::Side::Sell;

        const int offset = passiveOffset(rng);

        const ob::Price price = (side == ob::Side::Buy)
            ? kMid - offset
            : kMid + offset;

        ob::Order o{
            id, side, ob::OrderType::Limit,
            price, static_cast<ob::Quantity>(qtyDist(rng))
        };

        book.addOrder(o);
        live.push_back(id);
    }

    std::vector<long long> latPassive, latAggressive, latCancel;
    latPassive.reserve(kOperations);
    latAggressive.reserve(kOperations);
    latCancel.reserve(kOperations);

    const auto start = Clock::now();

    for (std::size_t i = 0; i < kOperations; ++i) {
        const int action = actionDist(rng);

        if (action < 60 || live.empty()) {
                        const ob::OrderId id = nextId++;

            const ob::Side side = (i % 2 == 0)
                ? ob::Side::Buy
                : ob::Side::Sell;

            const int offset = passiveOffset(rng);

            ob::Price price;

            if (side == ob::Side::Buy) {
                price = kMid - offset;

                auto ask = book.bestAsk();
                if (ask)
                    price = std::min(price, *ask - 1);
            }
            else {
                price = kMid + offset;

                auto bid = book.bestBid();
                if (bid)
                    price = std::max(price, *bid + 1);
            }

            ob::Order o{
                id, side, ob::OrderType::Limit,
                price, static_cast<ob::Quantity>(qtyDist(rng))
            };

            const auto t1 = Clock::now();
            sink += book.addOrder(o).size();
            const auto t2 = Clock::now();

            latPassive.push_back(
                std::chrono::duration_cast<Nanos>(t2 - t1).count()
            );

            live.push_back(id);

        } else if (action < 70) {
                        ob::Side side;

            auto ask = book.bestAsk();
            auto bid = book.bestBid();

            if (ask && bid) {
                side = (rng() % 2 == 0)
                    ? ob::Side::Buy
                    : ob::Side::Sell;
            }
            else if (ask) {
                side = ob::Side::Buy;
            }
            else if (bid) {
                side = ob::Side::Sell;
            }
            else {
                // Neither side exists, so place a passive order instead.
                const ob::OrderId id = nextId++;
                side = ob::Side::Buy;

                ob::Order o{
                    id, side, ob::OrderType::Limit,
                    kMid - passiveOffset(rng),
                    static_cast<ob::Quantity>(qtyDist(rng))
                };

                const auto t1 = Clock::now();
                sink += book.addOrder(o).size();
                const auto t2 = Clock::now();

                latPassive.push_back(
                    std::chrono::duration_cast<Nanos>(t2 - t1).count()
                );

                live.push_back(id);
                continue;
            }

            const int offset = aggressiveOffset(rng);

            const ob::Price price = (side == ob::Side::Buy)
                ? *ask + offset
                : *bid - offset;

            const ob::OrderId id = nextId++;

            ob::Order o{
                id, side, ob::OrderType::Limit,
                price, static_cast<ob::Quantity>(qtyDist(rng))
            };

            const auto t1 = Clock::now();
            sink += book.addOrder(o).size();
            const auto t2 = Clock::now();

            latAggressive.push_back(
                std::chrono::duration_cast<Nanos>(t2 - t1).count()
            );

            // Aggressive orders may leave a resting remainder.
            if (book.contains(id))
                live.push_back(id);

        } else {
                        const std::size_t k = rng() % live.size();

            const ob::OrderId id = live[k];

            // O(1) removal using swap-with-back.
            live[k] = live.back();
            live.pop_back();

            const auto t1 = Clock::now();
            const bool cancelled = book.cancelOrder(id);
            const auto t2 = Clock::now();

            latCancel.push_back(
                std::chrono::duration_cast<Nanos>(t2 - t1).count()
            );

            sink += cancelled;
        }
    }

    const auto end = Clock::now();
    const double seconds = std::chrono::duration<double>(end - start).count();

    report("passive add", summarize(latPassive));
    report("aggressive add", summarize(latAggressive));
    report("cancel", summarize(latCancel));
    std::printf("\ntotal %zu ops in %.3f s  =  %.0f ops/sec\n",
                kOperations, seconds, kOperations / seconds);
    std::printf("(sink = %zu, ignore)\n", static_cast<std::size_t>(sink));

    return 0;
}