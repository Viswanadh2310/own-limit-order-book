#pragma once
#include <cstddef>
#include <functional>  // std::greater, std::less
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "orderbook/level_mask.hpp"
#include "orderbook/node_pool.hpp"
#include "orderbook/types.hpp"

namespace ob {

// Everything resting at a single price, in arrival order (time priority).
//
// A resting order is a NodePool::Node, holding only an id and a remaining
// quantity. Note what is NOT stored per order: side, price and type. Side and
// price are implied by which map the level lives in and which key it sits
// under, and only Limit orders ever rest. Storing them twice means two things
// that can disagree.
struct Level {
    // An intrusive FIFO queue inside the book's shared NodePool. The Level
    // itself holds only two indices; the nodes live in one contiguous arena
    // alongside every other level's, so a cancel reaching a randomly chosen
    // order lands near its neighbours in memory instead of on a separately
    // allocated heap node.
    //
    // Indices stay valid across every push and unlink, which is what lets the
    // order index below store a position and cancel without searching the
    // queue -- the same guarantee std::list gave, at a quarter the pointer
    // chasing and half the link width (two uint32_t, not two pointers).
    //
    // Levels live in a flat array, one slot per price, so an empty Level is a
    // real object rather than an absent map entry. It must therefore be reset
    // when its last order leaves, or a stale totalQuantity would be inherited
    // by the next order to arrive at that price.
    NodeList queue;
    Quantity totalQuantity = 0;  // used by FOK's availability check and by bids()/asks()
};
// Where a resting order is, so a cancel can reach it in O(1).
//
// `position` is an index into the book's pool, not an iterator or a pointer.
// That makes an OrderBook safely copyable: a copied book's index refers to the
// copy's own nodes, where a copied list iterator would still point into the
// original.
struct OrderLocation {
    Side side;
    Price price;
    NodePool::Index position;
};
// One price level as seen from outside: a price and the total quantity
// resting there. Individual orders are not exposed — a market data feed
// publishes aggregate depth, not the identity of each resting order.
struct DepthLevel {
    Price price;
    Quantity quantity;
};

class OrderBook {
public:
    // Prices are a bounded range of integer ticks, so a price can index an
    // array directly instead of being looked up in a tree. Orders outside the
    // range are rejected by the same validation path that rejects a
    // non-positive price. Real venues impose price bands for their own
    // reasons; this is the same restriction, made explicit.
    static constexpr Price kMinPrice = 1;
    static constexpr Price kMaxPrice = 200000;
    static constexpr std::size_t kLevelCount =
        static_cast<std::size_t>(kMaxPrice - kMinPrice + 1);

    static bool priceInRange(Price p) { return p >= kMinPrice && p <= kMaxPrice; }

    // Matches `order` against the book, returns the trades it caused,
    // and rests whatever is left over.
    std::vector<Trade> addOrder(const Order& order);

    std::optional<Price> bestBid() const;
    std::optional<Price> bestAsk() const;
    std::optional<Price> spread() const;
    // Removes a resting order from the book.
    // Returns false if the id is unknown — never rested, already filled,
    // or already cancelled.
    bool cancelOrder(OrderId id);
    // Changes a resting order's price and/or quantity.
    // Implemented as cancel-then-re-add, so the order goes to the BACK of the
    // queue at its new price: modifying costs you your time priority.
    // A newQuantity of 0 just cancels. An unknown id does nothing.
    // The re-added order can cross and trade immediately, hence the trades.
    std::vector<Trade> modifyOrder(OrderId id, Price newPrice, Quantity newQuantity);
    // Is this order currently resting in the book?
    bool contains(OrderId id) const;

    // How many orders are resting, across both sides.
    std::size_t orderCount() const;

    // Midpoint between best bid and best ask; nullopt unless both exist.
    std::optional<Price> midPrice() const;
    // Pre-size the order index for an expected number of resting orders.
    // Optional: it only avoids rehashing, it changes no behaviour.
    void reserve(std::size_t expectedOrders);
    // The best `depth` price levels on each side, best first.
    // Returns fewer entries if the book is shallower than `depth`.
    std::vector<DepthLevel> bids(std::size_t depth) const;
    std::vector<DepthLevel> asks(std::size_t depth) const;

private:
    // The index mappings are the array equivalent of the old map comparators.
    // Bids count DOWN from the top of the range and asks count UP from the
    // bottom, so on both sides the best price is the LOWEST occupied index —
    // exactly what std::greater and std::less bought when these were maps, and
    // for the same reason: the matching loop never has to know which side it
    // is working on.
    static std::size_t bidIndex(Price p) {
        return static_cast<std::size_t>(kMaxPrice - p);
    }
    static std::size_t askIndex(Price p) {
        return static_cast<std::size_t>(p - kMinPrice);
    }
    static Price bidPrice(std::size_t i) {
        return kMaxPrice - static_cast<Price>(i);
    }
    static Price askPrice(std::size_t i) {
        return kMinPrice + static_cast<Price>(i);
    }

    // One slot per price on each side. Most are empty most of the time; the
    // masks are what stop that costing anything.
    std::vector<Level> bidLevels_ = std::vector<Level>(kLevelCount);
    std::vector<Level> askLevels_ = std::vector<Level>(kLevelCount);

    // Which slots are occupied. findFirst() is the best price, in three loads.
    LevelMask bidMask_{kLevelCount};
    LevelMask askMask_{kLevelCount};

    std::unordered_map<OrderId, OrderLocation> index_;
    // One arena behind every level on both sides.
    NodePool pool_;
};

}  // namespace ob