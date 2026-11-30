#include "orderbook/order_book.hpp"

namespace ob {

namespace {

// Does an incoming order at `incoming` cross a resting order at `resting`?
// Anonymous namespace = visible only inside this file, so the compiler can
// inline it freely and it never collides with a name elsewhere.
bool crosses(Side incomingSide, Price incoming, Price resting) {
    if (incomingSide == Side::Buy) {
        return incoming >= resting;
    } else {
        return incoming <= resting;
    }
}

}   

std::vector<Trade> OrderBook::addOrder(const Order& order) {
    std::vector<Trade> trades;
    Quantity remaining = order.quantity;

    // The book we match AGAINST is the opposite side of the incoming order.
    if (order.side == Side::Buy) {

        // Walk the asks from best (lowest) outward, trading while we can.
        while (remaining > 0 && !asks_.empty()) {
            auto it = asks_.begin();

            // Check whether prices cross
            if (!crosses(order.side, order.price, it->first)) break;

            Level& level = it->second;
            const Price tradePrice = it->first;

            // Fill order by order within this level, front first (time priority).
            while (remaining > 0 && !level.queue.empty()) {
                RestingOrder& front = level.queue.front();

                // (1) Calculate quantity to trade
                Quantity qty = std::min(remaining, front.quantity);

                // (2) Record the trade
                trades.push_back({order.id, front.id, tradePrice, qty});

                // (3) Update quantities
                remaining -= qty;
                front.quantity -= qty;
                level.totalQuantity -= qty;

                if (front.quantity == 0)
                    level.queue.pop_front();
            }

            // Remove empty price level
            if (level.queue.empty())
                asks_.erase(it);
        }

    } else {
        // Sell: same shape, against bids_.
        // We'll implement this separately.
    }

    // Whatever didn't trade rests in the book.
    if (remaining > 0) {
        if (order.side == Side::Buy) {
            Level& level = bids_[order.price];
            level.queue.push_back({order.id, remaining});
            level.totalQuantity += remaining;
        } else {
            Level& level = asks_[order.price];
            level.queue.push_back({order.id, remaining});
            level.totalQuantity += remaining;
        }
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

