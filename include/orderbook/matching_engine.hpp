#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "orderbook/order_book.hpp"
#include "orderbook/types.hpp"

namespace ob {

// What the caller asks for. No id: the engine assigns that.
struct OrderRequest {
    std::string symbol;
    Side        side;
    OrderType   type;
    Price       price;
    Quantity    quantity;
};

enum class Status {
    Resting,          // nothing filled, the whole order rests in the book
    PartiallyFilled,  // some filled, the remainder rests
    Filled,           // fully filled, nothing rests
    Cancelled,        // killed without resting: FOK killed, or IOC/Market remainder dropped
    Rejected          // invalid, nothing happened
};

// What the caller gets back.
struct ExecutionReport {
    OrderId            id;
    Status             status;
    Quantity           filledQuantity;
    Quantity           remainingQuantity;
    std::vector<Trade> trades;
    std::string        reason;   // only set when status is Rejected
};
struct EngineStats {
    OrderId     ordersSubmitted;   // ids assigned so far
    std::size_t tradeCount;
    std::size_t symbolCount;
    std::size_t restingOrders;     // across all books
};

class MatchingEngine {
public:
    ExecutionReport submit(const OrderRequest& request);
    bool            cancel(OrderId id);
    ExecutionReport modify(OrderId id, Price newPrice, Quantity newQuantity);

    // Called once per trade, in the order trades occur.
    void onTrade(std::function<void(const Trade&)> callback);

    const OrderBook* book(const std::string& symbol) const;
    EngineStats stats() const;

private:
    std::unordered_map<std::string, OrderBook> books_;
    std::unordered_map<OrderId, std::string>   symbolOf_;   // which book holds each live order
    std::vector<std::function<void(const Trade&)>> callbacks_;
    OrderId nextId_ = 1;
    std::size_t tradeCount_ = 0;
};

}  // namespace ob