#include <gtest/gtest.h>

#include <random>
#include <stdexcept>
#include <vector>

#include "orderbook/order_book.hpp"

TEST(OrderBook, EmptyBookHasNoPrices) {
    ob::OrderBook book;

    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_FALSE(book.bestAsk().has_value());
    EXPECT_FALSE(book.spread().has_value());
}
TEST(OrderBook, RestingOrdersSetBestPrices) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 30});

    ASSERT_TRUE(book.bestBid().has_value());
    ASSERT_TRUE(book.bestAsk().has_value());
    ASSERT_TRUE(book.spread().has_value());

    EXPECT_EQ(*book.bestBid(), 10100);
    EXPECT_EQ(*book.bestAsk(), 10200);
    EXPECT_EQ(*book.spread(), 100);
}
TEST(OrderBook, ExactFillLeavesBookEmpty) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buyId, 2u);
    EXPECT_EQ(trades[0].sellId, 1u);
    EXPECT_EQ(trades[0].price, 10100);
    EXPECT_EQ(trades[0].quantity, 50u);

    // Both orders fully filled, so nothing is left resting on either side.
    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_FALSE(book.bestAsk().has_value());
}

TEST(OrderBook, TradeHappensAtRestingPrice) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    // Buyer is willing to pay 10200, but the resting seller asked 10100.
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10200, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 10100);  // NOT 10200
}

TEST(OrderBook, IncomingOrderPartiallyFilledThenRests) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 30});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 30u);

    // 20 of the buy could not be filled, so it rests at its own price.
    EXPECT_FALSE(book.bestAsk().has_value());
    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10100);
}

TEST(OrderBook, RestingOrderPartiallyFilledAndStays) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 20u);

    // The seller still has 30 left, so the ask is still there.
    ASSERT_TRUE(book.bestAsk().has_value());
    EXPECT_EQ(*book.bestAsk(), 10100);
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, SweepAcrossTwoPriceLevels) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 20});

    // Buyer will pay up to 10200 and wants 30: takes all of the 10100 level,
    // then 10 from the 10200 level.
    auto trades = book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Limit, 10200, 30});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 10100);  // best level first
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_EQ(trades[1].price, 10200);  // then the next level, at ITS price
    EXPECT_EQ(trades[1].quantity, 10u);

    // 10 left resting at 10200 on the ask side.
    ASSERT_TRUE(book.bestAsk().has_value());
    EXPECT_EQ(*book.bestAsk(), 10200);
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, TimePriorityWithinALevel) {
    ob::OrderBook book;

    // Two sellers at the same price: 1 arrived first, so 1 trades first.
    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});

    auto trades = book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Limit, 10100, 30});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].sellId, 1u);  // first in, first filled
    EXPECT_EQ(trades[1].sellId, 2u);
    EXPECT_EQ(trades[1].quantity, 10u);
}

TEST(OrderBook, NoCrossMeansNoTrade) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(*book.bestBid(), 10100);
    EXPECT_EQ(*book.bestAsk(), 10200);
}
TEST(OrderBook, IncomingSellMatchesRestingBid) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buyId, 1u);   // resting order is the buyer
    EXPECT_EQ(trades[0].sellId, 2u);  // incoming order is the seller
    EXPECT_EQ(trades[0].price, 10100);
    EXPECT_EQ(trades[0].quantity, 50u);

    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_FALSE(book.bestAsk().has_value());
}

TEST(OrderBook, SellerGetsTheBetterRestingPrice) {
    ob::OrderBook book;

    // Buyer is bidding 10200. Seller would accept 10100 — and gets 10200,
    // because the resting order's price is the trade price.
    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10200, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].price, 10200);  // NOT 10100
}

TEST(OrderBook, SellSweepsDownThroughBidLevels) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10200, 20});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    // Seller wants 10100 or better for 30: takes the 10200 level first.
    auto trades = book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::Limit, 10100, 30});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 10200);  // best bid first
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_EQ(trades[1].price, 10100);
    EXPECT_EQ(trades[1].quantity, 10u);

    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10100);  // 10 left resting there
}

TEST(OrderBook, SellDoesNotCrossWhenBidTooLow) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(*book.bestBid(), 10100);
    EXPECT_EQ(*book.bestAsk(), 10200);
}
TEST(OrderBook, CancelUnknownIdReturnsFalse) {
    ob::OrderBook book;
    EXPECT_FALSE(book.cancelOrder(999));
}

TEST(OrderBook, CancelRemovesRestingOrder) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    ASSERT_TRUE(book.bestBid().has_value());

    EXPECT_TRUE(book.cancelOrder(1));

    // Last order at that price, so the level goes too.
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, CancellingTwiceReturnsFalseTheSecondTime) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_TRUE(book.cancelOrder(1));
    EXPECT_FALSE(book.cancelOrder(1));
}

TEST(OrderBook, CancellingAFilledOrderReturnsFalse) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    // Order 1 was fully filled, so it is no longer in the book.

    EXPECT_FALSE(book.cancelOrder(1));
}

TEST(OrderBook, CancelFromMiddleKeepsFifoOrderOfTheRest) {
    ob::OrderBook book;

    // Three sellers at the same price, in this arrival order.
    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});
    book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});

    ASSERT_TRUE(book.cancelOrder(2));  // remove the middle one

    // A buyer takes all 20 that remain: should meet 1 first, then 3.
    auto trades = book.addOrder(ob::Order{4, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].sellId, 1u);
    EXPECT_EQ(trades[1].sellId, 3u);
}

TEST(OrderBook, CancelOnlyRemovesTheNamedOrderAtThatPrice) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 10});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 10});

    ASSERT_TRUE(book.cancelOrder(1));

    // Order 2 is still there, so the level survives.
    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10100);

    auto trades = book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buyId, 2u);
}

TEST(OrderBook, CancelledQuantityIsNotAvailableToMatch) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    ASSERT_TRUE(book.cancelOrder(1));

    // Nothing left to trade with, so the buy just rests.
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(*book.bestBid(), 10100);
}
TEST(OrderBook, ModifyUnknownIdDoesNothing) {
    ob::OrderBook book;

    auto trades = book.modifyOrder(999, 10100, 50);
    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, ModifyToZeroQuantityCancels) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    auto trades = book.modifyOrder(1, 10100, 0);

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());  // gone entirely
    EXPECT_FALSE(book.cancelOrder(1));         // and not in the index
}

TEST(OrderBook, ModifyQuantityKeepsThePrice) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    auto trades = book.modifyOrder(1, 10100, 20);

    EXPECT_TRUE(trades.empty());
    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10100);

    // Only 20 available now, so a seller of 50 trades 20 and rests 30.
    auto t = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    ASSERT_EQ(t.size(), 1u);
    EXPECT_EQ(t[0].quantity, 20u);
}

TEST(OrderBook, ModifyLosesTimePriority) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});

    // Order 1 modifies at the SAME price: it goes to the back, behind 2.
    book.modifyOrder(1, 10100, 10);

    auto trades = book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].sellId, 2u);  // 2 is now first
    EXPECT_EQ(trades[1].sellId, 1u);
}

TEST(OrderBook, ModifyToACrossingPriceTradesImmediately) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    // No cross yet: bid 10100, ask 10200.

    // The buyer raises to 10200, which now crosses the resting ask.
    auto trades = book.modifyOrder(2, 10200, 50);

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].buyId, 2u);
    EXPECT_EQ(trades[0].sellId, 1u);
    EXPECT_EQ(trades[0].price, 10200);

    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_FALSE(book.bestAsk().has_value());
}

TEST(OrderBook, ModifyMovesTheOrderToTheNewPriceLevel) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    book.modifyOrder(1, 10000, 50);

    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10000);  // old level gone, new one created
}
TEST(OrderBook, MarketOrderOnEmptyBookDoesNothing) {
    ob::OrderBook book;

    auto trades = book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Market, 0, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());  // never rests
    EXPECT_FALSE(book.bestAsk().has_value());
}

TEST(OrderBook, MarketOrderIgnoresPriceAndSweeps) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 99999, 20});

    // Price 0 would never cross a limit order, but Market ignores it entirely.
    auto trades = book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Market, 0, 40});

    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].price, 10100);
    EXPECT_EQ(trades[1].price, 99999);  // took the terrible price too
    EXPECT_FALSE(book.bestAsk().has_value());
}

TEST(OrderBook, MarketOrderRemainderIsDiscarded) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Market, 0, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_FALSE(book.bestBid().has_value());  // the other 30 vanish
}

TEST(OrderBook, IocFillsWhatItCanThenDiscardsTheRest) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::IOC, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_FALSE(book.bestBid().has_value());  // remainder does not rest
}

TEST(OrderBook, IocRespectsItsLimitPrice) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});

    // Unlike Market, IOC will not pay above its limit.
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::IOC, 10100, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestAsk(), 10200);  // untouched
}

TEST(OrderBook, IocSellWorksTheSameWay) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::IOC, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_FALSE(book.bestAsk().has_value());
}
TEST(OrderBook, FokKilledWhenNotEnoughQuantity) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});

    // Wants 50, only 20 available: killed entirely.
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::FOK, 10100, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());  // never rests
    ASSERT_TRUE(book.bestAsk().has_value());
    EXPECT_EQ(*book.bestAsk(), 10100);  // seller untouched

    // The resting order still has all 20 — nothing was partially taken.
    auto t = book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});
    ASSERT_EQ(t.size(), 1u);
    EXPECT_EQ(t[0].quantity, 20u);
}

TEST(OrderBook, FokFillsWhenExactlyEnough) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::FOK, 10100, 50});

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].quantity, 50u);
    EXPECT_FALSE(book.bestAsk().has_value());
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, FokFillsAcrossSeveralLevels) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 20});
    book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::Limit, 10300, 20});

    // Needs 50 within a limit of 10200: only 40 is available there. Killed.
    auto killed = book.addOrder(ob::Order{4, ob::Side::Buy, ob::OrderType::FOK, 10200, 50});
    EXPECT_TRUE(killed.empty());

    // Raise the limit to 10300 and 60 is available: fills across all three.
    auto trades = book.addOrder(ob::Order{5, ob::Side::Buy, ob::OrderType::FOK, 10300, 50});
    ASSERT_EQ(trades.size(), 3u);
    EXPECT_EQ(trades[0].price, 10100);
    EXPECT_EQ(trades[1].price, 10200);
    EXPECT_EQ(trades[2].price, 10300);
    EXPECT_EQ(trades[2].quantity, 10u);  // only 10 of the last level taken

    EXPECT_EQ(*book.bestAsk(), 10300);  // 10 left there
}

TEST(OrderBook, FokRespectsItsLimitPrice) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});

    // Plenty of quantity exists, but not at a price this buyer will pay.
    auto trades = book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::FOK, 10100, 50});

    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(*book.bestAsk(), 10200);
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, FokOnEmptyBookIsKilled) {
    ob::OrderBook book;

    auto trades = book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::FOK, 10100, 50});
    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book.bestBid().has_value());
}

TEST(OrderBook, FokSellWorksTheSameWay) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    auto killed = book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::FOK, 10100, 50});
    EXPECT_TRUE(killed.empty());
    EXPECT_EQ(*book.bestBid(), 10100);

    auto trades = book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::FOK, 10100, 20});
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_FALSE(book.bestBid().has_value());
}
TEST(OrderBook, ContainsAndOrderCountTrackTheBook) {
    ob::OrderBook book;

    EXPECT_EQ(book.orderCount(), 0u);
    EXPECT_FALSE(book.contains(1));

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 50});

    EXPECT_EQ(book.orderCount(), 2u);
    EXPECT_TRUE(book.contains(1));
    EXPECT_TRUE(book.contains(2));

    book.cancelOrder(1);
    EXPECT_EQ(book.orderCount(), 1u);
    EXPECT_FALSE(book.contains(1));
}

TEST(OrderBook, FilledOrdersLeaveTheIndex) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    // Both fully filled, so neither rests.
    EXPECT_EQ(book.orderCount(), 0u);
    EXPECT_FALSE(book.contains(1));
    EXPECT_FALSE(book.contains(2));
}

TEST(OrderBook, MarketAndIocOrdersNeverEnterTheIndex) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::IOC, 10100, 50});

    EXPECT_FALSE(book.contains(2));
    EXPECT_EQ(book.orderCount(), 0u);  // seller filled, IOC remainder discarded
}

TEST(OrderBook, MidPriceNeedsBothSides) {
    ob::OrderBook book;

    EXPECT_FALSE(book.midPrice().has_value());

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    EXPECT_FALSE(book.midPrice().has_value());  // one side only

    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10300, 50});
    ASSERT_TRUE(book.midPrice().has_value());
    EXPECT_EQ(*book.midPrice(), 10200);
}
TEST(OrderBook, ZeroQuantityThrows) {
    ob::OrderBook book;

    EXPECT_THROW(book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 0}),
                 std::invalid_argument);
}

TEST(OrderBook, NonPositivePriceThrowsForLimitOrders) {
    ob::OrderBook book;

    EXPECT_THROW(book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 0, 50}),
                 std::invalid_argument);
    EXPECT_THROW(book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, -5, 50}),
                 std::invalid_argument);
}

TEST(OrderBook, MarketOrdersAreExemptFromThePriceCheck) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 20});

    // Price 0 is fine here: a Market order ignores it.
    EXPECT_NO_THROW(book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Market, 0, 20}));
}

TEST(OrderBook, DuplicateIdThrows) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    EXPECT_THROW(book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10200, 50}),
                 std::invalid_argument);
}

TEST(OrderBook, IdIsReusableOnceTheOrderHasLeftTheBook) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});
    book.cancelOrder(1);

    // The id is free again: the check is about orders resting now, not history.
    EXPECT_NO_THROW(book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50}));
}

TEST(OrderBook, AThrownOrderLeavesTheBookUnchanged) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});

    EXPECT_THROW(book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 0}),
                 std::invalid_argument);

    EXPECT_EQ(book.orderCount(), 1u);
    EXPECT_EQ(*book.bestAsk(), 10100);
}
TEST(OrderBook, RandomOperationsNeverCrossTheBook) {
    ob::OrderBook book;

    std::mt19937 rng(12345);  // fixed seed: a failure is reproducible
    std::uniform_int_distribution<int> priceDist(9900, 10300);
    std::uniform_int_distribution<int> qtyDist(1, 100);
    std::uniform_int_distribution<int> actionDist(0, 99);
    std::uniform_int_distribution<int> typeDist(0, 9);

    std::vector<ob::OrderId> live;  // ids we believe are resting
    ob::OrderId nextId = 1;

    for (int i = 0; i < 20000; ++i) {
        const int action = actionDist(rng);

        if (action < 70 || live.empty()) {
            // Add an order. Mostly Limit, occasionally one of the others.
            const int t = typeDist(rng);
            ob::OrderType type = t < 7   ? ob::OrderType::Limit
                                 : t < 8 ? ob::OrderType::Market
                                 : t < 9 ? ob::OrderType::IOC
                                         : ob::OrderType::FOK;

            ob::Order o{nextId++, (rng() % 2) ? ob::Side::Buy : ob::Side::Sell, type,
                        priceDist(rng), static_cast<ob::Quantity>(qtyDist(rng))};

            book.addOrder(o);
            if (book.contains(o.id))
                live.push_back(o.id);

        } else if (action < 85) {
            // Cancel a random id we think is live.
            const std::size_t k = rng() % live.size();
            book.cancelOrder(live[k]);
            live.erase(live.begin() + static_cast<long>(k));

        } else {
            // Modify a random id we think is live.
            const std::size_t k = rng() % live.size();
            const ob::OrderId id = live[k];
            live.erase(live.begin() + static_cast<long>(k));

            book.modifyOrder(id, priceDist(rng), static_cast<ob::Quantity>(qtyDist(rng)));
            if (book.contains(id))
                live.push_back(id);
        }

        // THE INVARIANT: if both sides exist, the book must not be crossed.
        // A bid at or above the ask means two orders that should have matched
        // are both sitting in the book — the engine failed to match them.
        auto bid = book.bestBid();
        auto ask = book.bestAsk();
        if (bid && ask) {
            ASSERT_LT(*bid, *ask) << "crossed book at iteration " << i;
        }
    }

    // Sanity: the index and the book agree about how many orders exist.
    EXPECT_LE(book.orderCount(), live.size());
}
TEST(OrderBook, ModifyToAnInvalidPriceLeavesTheOrderIntact) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10100, 50});

    // An invalid modify must be rejected without destroying the order.
    EXPECT_THROW(book.modifyOrder(1, 0, 50), std::invalid_argument);

    EXPECT_TRUE(book.contains(1));
    ASSERT_TRUE(book.bestBid().has_value());
    EXPECT_EQ(*book.bestBid(), 10100);
}
TEST(OrderBook, DepthOnAnEmptyBookIsEmpty) {
    ob::OrderBook book;

    EXPECT_TRUE(book.bids(5).empty());
    EXPECT_TRUE(book.asks(5).empty());
}

TEST(OrderBook, DepthReportsLevelsBestFirst) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy, ob::OrderType::Limit, 10000, 10});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10200, 20});
    book.addOrder(ob::Order{3, ob::Side::Buy, ob::OrderType::Limit, 10100, 30});

    const auto d = book.bids(5);
    ASSERT_EQ(d.size(), 3u);

    // Highest bid first.
    EXPECT_EQ(d[0].price, 10200);
    EXPECT_EQ(d[1].price, 10100);
    EXPECT_EQ(d[2].price, 10000);
}

TEST(OrderBook, DepthAggregatesQuantityAtEachLevel) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 10});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10100, 25});
    book.addOrder(ob::Order{3, ob::Side::Sell, ob::OrderType::Limit, 10200, 40});

    const auto d = book.asks(5);
    ASSERT_EQ(d.size(), 2u);  // two price levels, three orders

    EXPECT_EQ(d[0].price, 10100);
    EXPECT_EQ(d[0].quantity, 35u);  // 10 + 25 aggregated
    EXPECT_EQ(d[1].price, 10200);
    EXPECT_EQ(d[1].quantity, 40u);
}

TEST(OrderBook, DepthRespectsTheRequestedLimit) {
    ob::OrderBook book;

    for (int i = 0; i < 10; ++i)
        book.addOrder(ob::Order{static_cast<ob::OrderId>(i + 1), ob::Side::Buy,
                                ob::OrderType::Limit, 10000 + i, 5});

    EXPECT_EQ(book.bids(3).size(), 3u);
    EXPECT_EQ(book.bids(100).size(), 10u);  // fewer levels than asked for
    EXPECT_TRUE(book.bids(0).empty());
}

TEST(OrderBook, DepthFollowsPartialFills) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Sell, ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Buy, ob::OrderType::Limit, 10100, 20});

    const auto d = book.asks(5);
    ASSERT_EQ(d.size(), 1u);
    EXPECT_EQ(d[0].quantity, 30u);  // 50 - 20 traded
}
