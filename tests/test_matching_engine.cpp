#include <gtest/gtest.h>

#include <vector>

#include "orderbook/matching_engine.hpp"

TEST(MatchingEngine, AssignsIdsInSequence) {
    ob::MatchingEngine engine;

    const auto a = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    const auto b = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10000, 50});
    const auto c = engine.submit({"MSFT", ob::Side::Sell, ob::OrderType::Limit, 20000, 10});

    EXPECT_EQ(a.id, 1u);
    EXPECT_EQ(b.id, 2u);
    EXPECT_EQ(c.id, 3u);  // ids are global, not per symbol
}

TEST(MatchingEngine, RestingOrderReportsResting) {
    ob::MatchingEngine engine;

    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_EQ(r.status, ob::Status::Resting);
    EXPECT_EQ(r.filledQuantity, 0u);
    EXPECT_EQ(r.remainingQuantity, 50u);
    EXPECT_TRUE(r.trades.empty());
}

TEST(MatchingEngine, FullFillReportsFilled) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_EQ(r.status, ob::Status::Filled);
    EXPECT_EQ(r.filledQuantity, 50u);
    EXPECT_EQ(r.remainingQuantity, 0u);
    ASSERT_EQ(r.trades.size(), 1u);
}

TEST(MatchingEngine, PartialFillThatRestsReportsPartiallyFilled) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_EQ(r.status, ob::Status::PartiallyFilled);
    EXPECT_EQ(r.filledQuantity, 20u);
    EXPECT_EQ(r.remainingQuantity, 30u);
}

TEST(MatchingEngine, IocRemainderReportsCancelled) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::IOC, 10100, 50});

    // Partly filled but nothing is still working, so Cancelled, not PartiallyFilled.
    EXPECT_EQ(r.status, ob::Status::Cancelled);
    EXPECT_EQ(r.filledQuantity, 20u);
    EXPECT_EQ(r.remainingQuantity, 30u);
}

TEST(MatchingEngine, KilledFokReportsCancelled) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::FOK, 10100, 50});

    EXPECT_EQ(r.status, ob::Status::Cancelled);
    EXPECT_EQ(r.filledQuantity, 0u);
}

TEST(MatchingEngine, InvalidOrderIsRejectedWithAReason) {
    ob::MatchingEngine engine;

    const auto r = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 0});

    EXPECT_EQ(r.status, ob::Status::Rejected);
    EXPECT_FALSE(r.reason.empty());
    EXPECT_EQ(r.id, 1u);  // a rejected order still consumed an id
}

TEST(MatchingEngine, SymbolsDoNotMatchAgainstEachOther) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    const auto r = engine.submit({"MSFT", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    // Same price, opposite sides, different symbols: no trade.
    EXPECT_EQ(r.status, ob::Status::Resting);
    EXPECT_TRUE(r.trades.empty());
}

TEST(MatchingEngine, CancelFindsTheRightSymbolsBook) {
    ob::MatchingEngine engine;

    const auto a = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    const auto m = engine.submit({"MSFT", ob::Side::Buy, ob::OrderType::Limit, 20000, 50});

    EXPECT_TRUE(engine.cancel(m.id));
    EXPECT_FALSE(engine.cancel(m.id));  // already gone
    EXPECT_TRUE(engine.cancel(a.id));   // the other book is untouched
}

TEST(MatchingEngine, CancelOfAnUnknownIdReturnsFalse) {
    ob::MatchingEngine engine;
    EXPECT_FALSE(engine.cancel(999));
}

TEST(MatchingEngine, TradeCallbackFiresForEveryTrade) {
    ob::MatchingEngine engine;

    std::vector<ob::Trade> seen;
    engine.onTrade([&seen](const ob::Trade& t) { seen.push_back(t); });

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10200, 20});
    engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10200, 30});

    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0].price, 10100);
    EXPECT_EQ(seen[1].price, 10200);
}

TEST(MatchingEngine, ModifyOfAnUnknownIdIsRejected) {
    ob::MatchingEngine engine;

    const auto r = engine.modify(999, 10100, 50);
    EXPECT_EQ(r.status, ob::Status::Rejected);
}

TEST(MatchingEngine, ModifyToACrossingPriceTrades) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10200, 50});
    const auto b = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    const auto r = engine.modify(b.id, 10200, 50);

    EXPECT_EQ(r.status, ob::Status::Filled);
    EXPECT_EQ(r.filledQuantity, 50u);
}
TEST(MatchingEngine, ModifyToZeroQuantityCancelsTheOrder) {
    ob::MatchingEngine engine;

    const auto a = engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    const auto r = engine.modify(a.id, 10100, 0);

    EXPECT_EQ(r.status, ob::Status::Cancelled);  // what does it actually say?
    EXPECT_FALSE(engine.cancel(a.id));           // and is it really gone?
}
TEST(MatchingEngine, PassivelyFilledOrderIsForgotten) {
    ob::MatchingEngine engine;

    const auto a = engine.submit({"AAPL", ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    // Order `a` was filled by someone else's order, so it no longer exists.

    const auto r = engine.modify(a.id, 10200, 50);
    EXPECT_EQ(r.status, ob::Status::Rejected);

    EXPECT_FALSE(engine.cancel(a.id));
}
TEST(MatchingEngine, ARejectedOrderDoesNotCreateABook) {
    ob::MatchingEngine engine;

    engine.submit({"AAPL", ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    // Invalid quantity: this order is rejected, so TYPO should never exist.
    const auto r = engine.submit({"TYPO", ob::Side::Buy, ob::OrderType::Limit, 10100, 0});
    ASSERT_EQ(r.status, ob::Status::Rejected);

    EXPECT_EQ(engine.stats().symbolCount, 1u);
    EXPECT_EQ(engine.book("TYPO"), nullptr);
}
