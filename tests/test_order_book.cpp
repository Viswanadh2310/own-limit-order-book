#include <gtest/gtest.h>

#include "orderbook/order_book.hpp"

TEST(OrderBook, EmptyBookHasNoPrices) {
    ob::OrderBook book;

    EXPECT_FALSE(book.bestBid().has_value());
    EXPECT_FALSE(book.bestAsk().has_value());
    EXPECT_FALSE(book.spread().has_value());
}
TEST(OrderBook, RestingOrdersSetBestPrices) {
    ob::OrderBook book;

    book.addOrder(ob::Order{1, ob::Side::Buy,  ob::OrderType::Limit, 10100, 50});
    book.addOrder(ob::Order{2, ob::Side::Sell, ob::OrderType::Limit, 10200, 30});

    ASSERT_TRUE(book.bestBid().has_value());
    ASSERT_TRUE(book.bestAsk().has_value());
    ASSERT_TRUE(book.spread().has_value());

    EXPECT_EQ(*book.bestBid(), 10100);
    EXPECT_EQ(*book.bestAsk(), 10200);
    EXPECT_EQ(*book.spread(), 100);
}