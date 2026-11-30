#include "orderbook/order_book.hpp"

namespace ob {

std::vector<Trade> OrderBook::addOrder(const Order& order) {
    std::vector<Trade> trades;

    if (order.side == Side::Buy) {
        Level& level = bids_[order.price];

       
        level.queue.push_back({order.id, order.quantity});

        level.totalQuantity += order.quantity;

    } else {
        Level& level = asks_[order.price];

        level.queue.push_back({order.id, order.quantity});

        level.totalQuantity += order.quantity;
    }

    return trades;
}

std::optional<Price> OrderBook::bestBid() const {
    if (bids_.empty()) return std::nullopt;
    // begin() is the highest bid, thanks to std::greater. ->first is the key (the price).
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::bestAsk() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

std::optional<Price> OrderBook::spread() const {
    auto bid = bestBid();
    auto ask = bestAsk();

    if (!bid || !ask) {
        return std::nullopt;
    }

    return *ask - *bid;
}

}

