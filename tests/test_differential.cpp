#include <gtest/gtest.h>

#include <random>
#include <vector>

#include "orderbook/order_book.hpp"
#include "reference_book.hpp"

namespace {

// Compare two trade lists element by element, with a message naming the
// operation number so a failure can be traced back to the input sequence.
void expectSameTrades(const std::vector<ob::Trade>& real, const std::vector<ob::Trade>& reference,
                      int op) {
    ASSERT_EQ(real.size(), reference.size()) << "trade count differs at op " << op;

    for (std::size_t k = 0; k < real.size(); ++k) {
        EXPECT_EQ(real[k].buyId, reference[k].buyId)
            << "buyId differs, op " << op << " trade " << k;
        EXPECT_EQ(real[k].sellId, reference[k].sellId)
            << "sellId differs, op " << op << " trade " << k;
        EXPECT_EQ(real[k].price, reference[k].price)
            << "price differs, op " << op << " trade " << k;
        EXPECT_EQ(real[k].quantity, reference[k].quantity)
            << "quantity differs, op " << op << " trade " << k;
    }
}

}  // namespace

TEST(Differential, EnginesAgreeOnRandomSequences) {
    for (unsigned seed = 1; seed <= 200; ++seed) {
        ob::OrderBook real;
        ref::ReferenceBook reference;

        std::mt19937 rng(seed);
        std::uniform_int_distribution<int> priceDist(9900, 10100);
        std::uniform_int_distribution<int> qtyDist(1, 50);
        std::uniform_int_distribution<int> actionDist(0, 99);
        std::uniform_int_distribution<int> typeDist(0, 99);

        std::vector<ob::OrderId> seen;
        ob::OrderId nextId = 1;

        for (int op = 0; op < 300; ++op) {
            if (actionDist(rng) < 80 || seen.empty()) {
                const int t = typeDist(rng);
                const ob::OrderType type = t < 70   ? ob::OrderType::Limit
                                           : t < 80 ? ob::OrderType::Market
                                           : t < 90 ? ob::OrderType::IOC
                                                    : ob::OrderType::FOK;

                const ob::Order o{nextId++, (rng() % 2) ? ob::Side::Buy : ob::Side::Sell, type,
                                  priceDist(rng), static_cast<ob::Quantity>(qtyDist(rng))};

                const auto a = real.addOrder(o);
                const auto b = reference.addOrder(o);

                ASSERT_NO_FATAL_FAILURE(expectSameTrades(a, b, op))
                    << "seed " << seed << ", op " << op;

                seen.push_back(o.id);

            } else {
                const ob::OrderId id = seen[rng() % seen.size()];

                const bool a = real.cancelOrder(id);
                const bool b = reference.cancelOrder(id);

                EXPECT_EQ(a, b) << "cancel disagreement: seed " << seed << ", op " << op << ", id "
                                << id;
            }
        }
    }
}