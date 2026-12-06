#include "orderbook/order_book.hpp"

#include <algorithm>
#include <stdexcept>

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
// A Market order ignores its price and takes whatever the book offers.
bool ignoresPrice(OrderType type) {
    return type == OrderType::Market;
}

// Only a Limit order parks its unfilled remainder in the book.
// Market and IOC discard theirs; FOK is handled separately later.
bool restsRemainder(OrderType type) {
    return type == OrderType::Limit;
}
// How much quantity is available to an incoming order at its limit price?
// Read-only: it inspects the book without changing anything, which is what
// lets FOK decide before it commits. Templated on the map type because bids_
// and asks_ have different comparators and are therefore different types.
template <typename BookSide>
Quantity availableQuantity(const BookSide& side, Side incomingSide, Price limit, Quantity needed) {
    Quantity available = 0;

    for (const auto& [price, level] : side) {
        if (!crosses(incomingSide, limit, price))
            break;  // no further level can cross

        available += level.totalQuantity;

        if (available >= needed)
            return available;
    }

    return available;
}

}  // namespace

std::vector<Trade> OrderBook::addOrder(const Order& order) {
    // 1. Quantity must be positive.
    if (order.quantity <= 0)
        throw std::invalid_argument("addOrder: quantity must be positive");

    // 2. Price must be positive unless it is a Market order.
    if (!ignoresPrice(order.type) && order.price <= 0)
        throw std::invalid_argument("addOrder: price must be positive");

    // 3. Order ID must not already exist.
    if (contains(order.id))
        throw std::invalid_argument("addOrder: duplicate order id");

    // FOK: check before touching anything. If the whole order cannot be
    // filled right now, it is killed — no trades, book unchanged.
    if (order.type == OrderType::FOK) {
        const Quantity available =
            (order.side == Side::Buy)
                ? availableQuantity(asks_, order.side, order.price, order.quantity)
                : availableQuantity(bids_, order.side, order.price, order.quantity);

        if (available < order.quantity)
            return {};  // killed
    }
    std::vector<Trade> trades;
    Quantity remaining = order.quantity;

    // The book we match AGAINST is the opposite side of the incoming order.
    if (order.side == Side::Buy) {
        // If this order will cross at all, it may produce several trades.
        // Reserving once avoids the vector growing 1, 2, 4, 8 during a sweep.
        if (!asks_.empty() &&
            (ignoresPrice(order.type) || crosses(order.side, order.price, asks_.begin()->first))) {
            trades.reserve(8);
        }

        // Walk the asks from best (lowest) outward, trading while we can.
        while (remaining > 0 && !asks_.empty()) {
            auto it = asks_.begin();

            if (!ignoresPrice(order.type) && !crosses(order.side, order.price, it->first))
                break;

            Level& level = it->second;
            const Price tradePrice = it->first;

            // Fill order by order within this level, front first (time priority).
            while (remaining > 0 && !level.queue.empty()) {
                // The head of the queue is the oldest order at this price.
                const NodePool::Index frontIdx = level.queue.head;
                auto& front = pool_[frontIdx];
                // Read the id out before any chance of the node being freed.
                const OrderId frontId = front.id;

                Quantity qty = std::min(remaining, front.quantity);

                trades.push_back({order.id, frontId, tradePrice, qty});

                remaining -= qty;
                front.quantity -= qty;
                level.totalQuantity -= qty;

                if (front.quantity == 0) {
                    index_.erase(frontId);
                    level.queue.unlink(pool_, frontIdx);
                }
            }

            if (level.queue.empty())
                asks_.erase(it);
        }

    } else {
        if (!bids_.empty() &&
            (ignoresPrice(order.type) || crosses(order.side, order.price, bids_.begin()->first))) {
            trades.reserve(8);
        }

        // Sell: match against bids (highest price first).
        while (remaining > 0 && !bids_.empty()) {
            auto it = bids_.begin();

            if (!ignoresPrice(order.type) && !crosses(order.side, order.price, it->first))
                break;

            Level& level = it->second;
            const Price tradePrice = it->first;

            while (remaining > 0 && !level.queue.empty()) {
                const NodePool::Index frontIdx = level.queue.head;
                auto& front = pool_[frontIdx];
                const OrderId frontId = front.id;

                Quantity qty = std::min(remaining, front.quantity);

                // Incoming order is the SELLER here, so the ids swap.
                trades.push_back({frontId, order.id, tradePrice, qty});

                remaining -= qty;
                front.quantity -= qty;
                level.totalQuantity -= qty;

                if (front.quantity == 0) {
                    index_.erase(frontId);
                    level.queue.unlink(pool_, frontIdx);
                }
            }

            if (level.queue.empty())
                bids_.erase(it);
        }
    }

    // Whatever didn't trade rests in the book.
    if (remaining > 0 && restsRemainder(order.type)) {
        if (order.side == Side::Buy) {
            Level& level = bids_[order.price];
            const auto pos = level.queue.pushBack(pool_, order.id, remaining);
            index_[order.id] = {order.side, order.price, pos};
            level.totalQuantity += remaining;
        } else {
            Level& level = asks_[order.price];
            const auto pos = level.queue.pushBack(pool_, order.id, remaining);
            index_[order.id] = {order.side, order.price, pos};
            level.totalQuantity += remaining;
        }
    }

    return trades;
}
bool OrderBook::cancelOrder(OrderId id) {
    auto indexIt = index_.find(id);
    if (indexIt == index_.end())
        return false;  // unknown order

    const OrderLocation& loc = indexIt->second;

    // Pick the map this order lives in, then find its price level.
    if (loc.side == Side::Buy) {
        auto levelIt = bids_.find(loc.price);
        Level& level = levelIt->second;

        // 1. Subtract the order's remaining quantity
        level.totalQuantity -= pool_[loc.position].quantity;

        // 2. Unlink the order using its stored pool index, and free the slot
        level.queue.unlink(pool_, loc.position);

        // 3. Remove the price level if its queue is empty
        if (level.queue.empty())
            bids_.erase(levelIt);

    } else {
        auto levelIt = asks_.find(loc.price);
        Level& level = levelIt->second;

        // 1. Subtract the order's remaining quantity
        level.totalQuantity -= pool_[loc.position].quantity;

        // 2. Unlink the order using its stored pool index, and free the slot
        level.queue.unlink(pool_, loc.position);

        // 3. Remove the price level if its queue is empty
        if (level.queue.empty())
            asks_.erase(levelIt);
    }

    // Remove the order from the index
    index_.erase(indexIt);

    return true;
}
std::vector<Trade> OrderBook::modifyOrder(OrderId id, Price newPrice, Quantity newQuantity) {
    auto indexIt = index_.find(id);
    if (indexIt == index_.end())
        return {};  // unknown order: nothing to modify

    // Read what we need BEFORE cancelling — cancelOrder erases this entry,
    // which would leave `indexIt` dangling.
    const Side side = indexIt->second.side;
    if (newPrice <= 0)
        throw std::invalid_argument("modifyOrder: price must be positive");
    // Cancel the existing order
    cancelOrder(id);

    // If new quantity is zero, modification is just cancellation
    if (newQuantity == 0)
        return {};

    // Construct the modified order
    Order newOrder{id, side, OrderType::Limit, newPrice, newQuantity};

    // Re-add the modified order and return any trades generated
    return addOrder(newOrder);
}
std::optional<Price> OrderBook::bestBid() const {
    if (bids_.empty())
        return std::nullopt;
    // begin() is the highest bid, thanks to std::greater. ->first is the key (the price).
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::bestAsk() const {
    if (asks_.empty())
        return std::nullopt;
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
bool OrderBook::contains(OrderId id) const {
    return index_.count(id) > 0;
}

std::size_t OrderBook::orderCount() const {
    return index_.size();
}
// Midpoint between the best bid and best ask, in ticks.
//
// Integer division truncates: a bid of 10100 and an ask of 10101 gives 10100,
// not 10100.5. This is deliberate — the whole book is integer ticks to avoid
// floating point entirely, and returning a Price keeps this consistent with
// bestBid(), bestAsk() and spread(). Callers needing the exact midpoint of an
// odd spread should compute it themselves from bestBid() and bestAsk().
std::optional<Price> OrderBook::midPrice() const {
    auto bid = bestBid();
    auto ask = bestAsk();

    if (!bid || !ask) {
        return std::nullopt;
    }

    return (*bid + *ask) / 2;
}
void OrderBook::reserve(std::size_t expectedOrders) {
    index_.reserve(expectedOrders);
    // Size the arena too, so the timed path never reallocates it mid-run.
    pool_.reserve(expectedOrders);
}
std::vector<DepthLevel> OrderBook::bids(std::size_t depth) const {
    std::vector<DepthLevel> out;
    out.reserve(std::min(depth, bids_.size()));

    for (const auto& [price, level] : bids_) {
        if (out.size() >= depth)
            break;
        out.push_back({price, level.totalQuantity});
    }

    return out;
}

std::vector<DepthLevel> OrderBook::asks(std::size_t depth) const {
    std::vector<DepthLevel> out;
    out.reserve(std::min(depth, asks_.size()));

    for (const auto& [price, level] : asks_) {
        if (out.size() >= depth)
            break;
        out.push_back({price, level.totalQuantity});
    }

    return out;
}
}  // namespace ob