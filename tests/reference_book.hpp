#pragma once

#include <algorithm>
#include <vector>

#include "orderbook/types.hpp"

namespace ref {

// A deliberately slow order book, for checking the real one against.
// Everything resting — both sides — lives in one vector, in arrival order.
// Every operation scans the whole thing. No index, no maps, no cleverness.
struct RefOrder {
    ob::OrderId id;
    ob::Side side;
    ob::Price price;
    ob::Quantity quantity;
};

class ReferenceBook {
public:
    std::vector<ob::Trade> addOrder(const ob::Order& order);
    bool cancelOrder(ob::OrderId id);

private:
    // Index of the best opposite-side order for `o`, or -1 if none.
    // Price priority: for a Buy, the cheapest seller; for a Sell, the most
    // generous buyer.
    //
    // Time priority falls out of the scan without an explicit tie-break: we
    // walk forward from index 0 (the vector stays in arrival order) and only
    // replace `best` on a STRICTLY better price, so an equal price leaves the
    // earlier order in place. Using <= or >= here silently inverts time
    // priority — verified by planting that bug and watching the differential
    // test fail at seed 1, op 46.

    int findBest(const ob::Order& o) const;

    std::vector<RefOrder> book_;
};
inline int ReferenceBook::findBest(const ob::Order& o) const {
    int best = -1;

    for (int i = 0; i < static_cast<int>(book_.size()); ++i) {
        if (book_[i].side == o.side)
            continue;

        if (best == -1) {
            best = i;
            continue;
        }

        if (o.side == ob::Side::Buy) {
            if (book_[i].price < book_[best].price)
                best = i;
        } else {
            if (book_[i].price > book_[best].price)
                best = i;
        }
    }

    return best;
}
inline std::vector<ob::Trade> ReferenceBook::addOrder(const ob::Order& order) {
    std::vector<ob::Trade> trades;
    ob::Quantity remaining = order.quantity;

    const bool isMarket = (order.type == ob::OrderType::Market);

    // FOK: count everything reachable before touching anything.
    if (order.type == ob::OrderType::FOK) {
        ob::Quantity available = 0;
        for (const auto& r : book_) {
            if (r.side == order.side)
                continue;
            const bool ok =
                (order.side == ob::Side::Buy) ? (order.price >= r.price) : (order.price <= r.price);
            if (ok)
                available += r.quantity;
        }
        if (available < order.quantity)
            return trades;
    }

    while (remaining > 0) {
        const int best = findBest(order);
        if (best == -1)
            break;

        if (!isMarket) {
            const bool crosses = (order.side == ob::Side::Buy) ? (order.price >= book_[best].price)
                                                               : (order.price <= book_[best].price);
            if (!crosses)
                break;
        }

        const ob::Quantity qty = std::min(remaining, book_[best].quantity);
        const ob::Price tradePrice = book_[best].price;

        if (order.side == ob::Side::Buy)
            trades.push_back({order.id, book_[best].id, tradePrice, qty});
        else
            trades.push_back({book_[best].id, order.id, tradePrice, qty});

        remaining -= qty;
        book_[best].quantity -= qty;

        if (book_[best].quantity == 0)
            book_.erase(book_.begin() + best);  // keeps arrival order
    }

    // Only Limit orders rest.
    if (remaining > 0 && order.type == ob::OrderType::Limit)
        book_.push_back({order.id, order.side, order.price, remaining});

    return trades;
}

inline bool ReferenceBook::cancelOrder(ob::OrderId id) {
    for (auto it = book_.begin(); it != book_.end(); ++it) {
        if (it->id == id) {
            book_.erase(it);
            return true;
        }
    }
    return false;
}

}  // namespace ref