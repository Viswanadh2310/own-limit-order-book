#include "orderbook/matching_engine.hpp"

#include <stdexcept>

namespace ob {

ExecutionReport MatchingEngine::submit(const OrderRequest& request) {
    const OrderId id = nextId_++;  // every request consumes an id, valid or not

    OrderBook& book = books_[request.symbol];  // creates the book on first use

    const Order order{id, request.side, request.type, request.price, request.quantity};

    std::vector<Trade> trades;
    try {
        trades = book.addOrder(order);
    } catch (const std::invalid_argument& e) {
        // books_[symbol] may have just created this book. If it is empty,
        // the rejected order is the only reason it exists, so remove it.
        if (book.orderCount() == 0)
            books_.erase(request.symbol);
        return ExecutionReport{id, Status::Rejected, 0, request.quantity, {}, e.what()};
    }

    // Sum what actually traded.
    Quantity filled = 0;
    for (const auto& t : trades) filled += t.quantity;

    const bool isLive = book.contains(id);

    Status status;

    if (filled == request.quantity) {
        status = Status::Filled;
    } else if (isLive) {
        if (filled == 0)
            status = Status::Resting;
        else
            status = Status::PartiallyFilled;
    } else {
        status = Status::Cancelled;
    }

    if (isLive) {
        symbolOf_[id] = request.symbol;
    }
    for (const auto& t : trades) {
        if (!book.contains(t.buyId))
            symbolOf_.erase(t.buyId);

        if (!book.contains(t.sellId))
            symbolOf_.erase(t.sellId);
    }
    tradeCount_ += trades.size();
    for (const auto& t : trades)
        for (const auto& cb : callbacks_) cb(t);

    return ExecutionReport{id, status, filled, request.quantity - filled, trades, ""};
}

void MatchingEngine::onTrade(std::function<void(const Trade&)> callback) {
    callbacks_.push_back(std::move(callback));
}

const OrderBook* MatchingEngine::book(const std::string& symbol) const {
    auto it = books_.find(symbol);
    return it == books_.end() ? nullptr : &it->second;
}
bool MatchingEngine::cancel(OrderId id) {
    auto it = symbolOf_.find(id);
    if (it == symbolOf_.end())
        return false;

    // Find the corresponding book.
    auto bookIt = books_.find(it->second);
    if (bookIt == books_.end())
        return false;

    // Cancel the order and remove its symbol mapping.
    bool cancelled = bookIt->second.cancelOrder(id);
    symbolOf_.erase(it);

    return cancelled;
}
ExecutionReport MatchingEngine::modify(OrderId id, Price newPrice, Quantity newQuantity) {
    auto it = symbolOf_.find(id);
    if (it == symbolOf_.end())
        return ExecutionReport{id, Status::Rejected, 0, 0, {}, "unknown order id"};

    const std::string symbol = it->second;
    OrderBook& book = books_[symbol];

    std::vector<Trade> trades;
    try {
        trades = book.modifyOrder(id, newPrice, newQuantity);
    } catch (const std::invalid_argument& e) {
        return ExecutionReport{id, Status::Rejected, 0, newQuantity, {}, e.what()};
    }

    // Calculate the total filled quantity.
    Quantity filled = 0;
    for (const auto& t : trades) filled += t.quantity;

    // Check whether the modified order is still in the book.
    const bool isLive = book.contains(id);

    // Determine the order status.
    Status status;

    if (newQuantity == 0) {
        status = Status::Cancelled;
    } else if (filled == newQuantity) {
        status = Status::Filled;
    } else if (isLive) {
        if (filled == 0)
            status = Status::Resting;
        else
            status = Status::PartiallyFilled;
    } else {
        status = Status::Cancelled;
    }

    // Update symbolOf_.
    if (isLive) {
        symbolOf_[id] = symbol;
    }

    else {
        symbolOf_.erase(id);
    }
    for (const auto& t : trades) {
        if (!book.contains(t.buyId))
            symbolOf_.erase(t.buyId);

        if (!book.contains(t.sellId))
            symbolOf_.erase(t.sellId);
    }

    // Notify trade callbacks.
    tradeCount_ += trades.size();
    for (const auto& t : trades)
        for (const auto& cb : callbacks_) cb(t);

    return ExecutionReport{id, status, filled, newQuantity - filled, trades, ""};
}
EngineStats MatchingEngine::stats() const {
    EngineStats result;

    // Total number of orders submitted so far.
    result.ordersSubmitted = nextId_ - 1;

    // Total number of trades executed.
    result.tradeCount = tradeCount_;

    // Number of symbols (order books).
    result.symbolCount = books_.size();

    // Count all currently resting orders across every book.
    result.restingOrders = 0;

    for (const auto& [symbol, book] : books_) {
        result.restingOrders += book.orderCount();
    }

    return result;
}
}  // namespace ob