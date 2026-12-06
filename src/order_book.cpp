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
// lets FOK decide before it commits. Walks occupied levels best-first, which
// the index mapping guarantees is simply ascending index order.
template <typename PriceOf>
Quantity availableQuantity(const std::vector<Level>& levels, const LevelMask& mask,
                           PriceOf priceOf, Side incomingSide, Price limit, Quantity needed) {
    Quantity available = 0;

    for (std::size_t i = mask.findFirst(); i != LevelMask::npos; i = mask.findNext(i + 1)) {
        if (!crosses(incomingSide, limit, priceOf(i)))
            break;  // no further level can cross

        available += levels[i].totalQuantity;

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
    if (!ignoresPrice(order.type)) {
        if (order.price <= 0)
            throw std::invalid_argument("addOrder: price must be positive");
        if (!priceInRange(order.price))
            throw std::invalid_argument("addOrder: price outside the book's range");
    }

    // 3. Order ID must not already exist.
    if (contains(order.id))
        throw std::invalid_argument("addOrder: duplicate order id");

    // FOK: check before touching anything. If the whole order cannot be
    // filled right now, it is killed — no trades, book unchanged.
    if (order.type == OrderType::FOK) {
        const Quantity available =
            (order.side == Side::Buy)
                ? availableQuantity(askLevels_, askMask_, askPrice, order.side,
                                    order.price, order.quantity)
                : availableQuantity(bidLevels_, bidMask_, bidPrice, order.side,
                                    order.price, order.quantity);

        if (available < order.quantity)
            return {};  // killed
    }
    std::vector<Trade> trades;
    Quantity remaining = order.quantity;

    // The book we match AGAINST is the opposite side of the incoming order.
    if (order.side == Side::Buy) {
        // If this order will cross at all, it may produce several trades.
        // Reserving once avoids the vector growing 1, 2, 4, 8 during a sweep.
        {
            const std::size_t best = askMask_.findFirst();
            if (best != LevelMask::npos &&
                (ignoresPrice(order.type) || crosses(order.side, order.price, askPrice(best)))) {
                trades.reserve(8);
            }
        }

        // Walk the asks from best (lowest) outward, trading while we can.
        // The lowest occupied index IS the best ask, by construction.
        while (remaining > 0) {
            const std::size_t i = askMask_.findFirst();
            if (i == LevelMask::npos)
                break;

            const Price tradePrice = askPrice(i);

            if (!ignoresPrice(order.type) && !crosses(order.side, order.price, tradePrice))
                break;

            Level& level = askLevels_[i];

            // Fill order by order within this level, front first (time priority).
            while (remaining > 0 && !level.queue.empty()) {
                const NodePool::Index frontIdx = level.queue.head;
                auto& front = pool_[frontIdx];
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

            if (level.queue.empty()) {
                // The slot stays in the array, so it has to be reset by hand.
                level.totalQuantity = 0;
                askMask_.clear(i);
            }
        }

    } else {
        {
            const std::size_t best = bidMask_.findFirst();
            if (best != LevelMask::npos &&
                (ignoresPrice(order.type) || crosses(order.side, order.price, bidPrice(best)))) {
                trades.reserve(8);
            }
        }

        // Sell: match against bids (highest price first, lowest index first).
        while (remaining > 0) {
            const std::size_t i = bidMask_.findFirst();
            if (i == LevelMask::npos)
                break;

            const Price tradePrice = bidPrice(i);

            if (!ignoresPrice(order.type) && !crosses(order.side, order.price, tradePrice))
                break;

            Level& level = bidLevels_[i];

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

            if (level.queue.empty()) {
                level.totalQuantity = 0;
                bidMask_.clear(i);
            }
        }
    }

    // Whatever didn't trade rests in the book.
    if (remaining > 0 && restsRemainder(order.type)) {
        if (order.side == Side::Buy) {
            const std::size_t i = bidIndex(order.price);
            Level& level = bidLevels_[i];
            const auto pos = level.queue.pushBack(pool_, order.id, remaining);
            index_[order.id] = {order.side, order.price, pos};
            level.totalQuantity += remaining;
            bidMask_.set(i);
        } else {
            const std::size_t i = askIndex(order.price);
            Level& level = askLevels_[i];
            const auto pos = level.queue.pushBack(pool_, order.id, remaining);
            index_[order.id] = {order.side, order.price, pos};
            level.totalQuantity += remaining;
            askMask_.set(i);
        }
    }

    return trades;
}
bool OrderBook::cancelOrder(OrderId id) {
    auto indexIt = index_.find(id);
    if (indexIt == index_.end())
        return false;  // unknown order

    const OrderLocation& loc = indexIt->second;

    // Pick the side this order lives on, then index straight to its level.
    const std::size_t i =
        (loc.side == Side::Buy) ? bidIndex(loc.price) : askIndex(loc.price);
    Level& level = (loc.side == Side::Buy) ? bidLevels_[i] : askLevels_[i];

    // 1. Subtract the order's remaining quantity
    level.totalQuantity -= pool_[loc.position].quantity;

    // 2. Unlink the order using its stored pool index, and free the slot
    level.queue.unlink(pool_, loc.position);

    // 3. Mark the price level empty if that was its last order. The slot is
    //    not destroyed, so the running total has to be cleared explicitly or
    //    the next order at this price would inherit it.
    if (level.queue.empty()) {
        level.totalQuantity = 0;
        if (loc.side == Side::Buy) {
            bidMask_.clear(i);
        } else {
            askMask_.clear(i);
        }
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
    if (!priceInRange(newPrice))
        throw std::invalid_argument("modifyOrder: price outside the book's range");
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
    // Lowest occupied index is the HIGHEST bid price: that is what the bid
    // index mapping is for.
    const std::size_t i = bidMask_.findFirst();
    if (i == LevelMask::npos)
        return std::nullopt;
    return bidPrice(i);
}

std::optional<Price> OrderBook::bestAsk() const {
    const std::size_t i = askMask_.findFirst();
    if (i == LevelMask::npos)
        return std::nullopt;
    return askPrice(i);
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
    out.reserve(depth);

    for (std::size_t i = bidMask_.findFirst();
         i != LevelMask::npos && out.size() < depth;
         i = bidMask_.findNext(i + 1)) {
        out.push_back({bidPrice(i), bidLevels_[i].totalQuantity});
    }

    return out;
}

std::vector<DepthLevel> OrderBook::asks(std::size_t depth) const {
    std::vector<DepthLevel> out;
    out.reserve(depth);

    for (std::size_t i = askMask_.findFirst();
         i != LevelMask::npos && out.size() < depth;
         i = askMask_.findNext(i + 1)) {
        out.push_back({askPrice(i), askLevels_[i].totalQuantity});
    }

    return out;
}
}  // namespace ob