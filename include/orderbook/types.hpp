#pragma once

#include <cstdint>

namespace ob {

// Prices are stored as integer ticks (e.g. 10100 = $101.00), never as double.
using OrderId = std::uint64_t;
using Price = std::int64_t;
using Quantity = std::uint64_t;

enum class Side { Buy, Sell };

enum class OrderType { Limit, Market, IOC, FOK };

struct Order {
    OrderId id{};
    Side side{Side::Buy};
    OrderType type{OrderType::Limit};
    Price price{};        // ignored for Market orders
    Quantity quantity{};  // remaining quantity
};

struct Trade {
    OrderId buyId{};
    OrderId sellId{};
    Price price{};  // always the resting order's price
    Quantity quantity{};
};

}  // namespace ob
