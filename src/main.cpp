#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "orderbook/matching_engine.hpp"

namespace {

const char* statusName(ob::Status s) {
    switch (s) {
        case ob::Status::Resting:
            return "RESTING";
        case ob::Status::PartiallyFilled:
            return "PARTIALLY_FILLED";
        case ob::Status::Filled:
            return "FILLED";
        case ob::Status::Cancelled:
            return "CANCELLED";
        case ob::Status::Rejected:
            return "REJECTED";
    }
    return "UNKNOWN";
}

void printReport(const ob::ExecutionReport& r) {
    std::cout << "ORDER " << r.id << ' ' << statusName(r.status) << " filled=" << r.filledQuantity
              << " remaining=" << r.remainingQuantity;
    if (!r.reason.empty())
        std::cout << " reason=" << r.reason;
    std::cout << '\n';

    for (const auto& t : r.trades)
        std::cout << "TRADE buy=" << t.buyId << " sell=" << t.sellId << " qty=" << t.quantity
                  << " price=" << t.price << '\n';
}

// Parse BUY/SELL into Side.
bool parseSide(const std::string& token, ob::Side& out) {
    if (token == "BUY") {
        out = ob::Side::Buy;
        return true;
    } else if (token == "SELL") {
        out = ob::Side::Sell;
        return true;
    }

    return false;
}

// Parse LIMIT/MARKET/IOC/FOK into OrderType.
bool parseType(const std::string& token, ob::OrderType& out) {
    if (token == "LIMIT") {
        out = ob::OrderType::Limit;
    } else if (token == "MARKET") {
        out = ob::OrderType::Market;
    } else if (token == "IOC") {
        out = ob::OrderType::IOC;
    } else if (token == "FOK") {
        out = ob::OrderType::FOK;
    } else {
        return false;
    }

    return true;
}

void printBook(const ob::MatchingEngine& engine, const std::string& symbol) {
    const ob::OrderBook* book = engine.book(symbol);
    if (book == nullptr) {
        std::cout << "BOOK " << symbol << " (no such symbol)\n";
        return;
    }

    std::cout << "BOOK " << symbol << '\n';
    std::cout << "  ASKS:\n";
    const auto asks = book->asks(10);
    for (auto it = asks.rbegin(); it != asks.rend(); ++it)
        std::cout << "    " << it->price << " x " << it->quantity << '\n';

    std::cout << "  BIDS:\n";
    for (const auto& level : book->bids(10))
        std::cout << "    " << level.price << " x " << level.quantity << '\n';
}

}  // namespace

int main(int argc, char* argv[]) {
    ob::MatchingEngine engine;
    std::string line;
    int lineNo = 0;

    std::ifstream file;
    if (argc > 1) {
        file.open(argv[1]);

        if (!file.is_open()) {
            std::cerr << "Error: could not open file: " << argv[1] << '\n';
            return 1;
        }
    }

    std::istream& input = (argc > 1) ? file : std::cin;

    while (std::getline(input, line)) {
        ++lineNo;
        std::istringstream in(line);
        std::string command;

        if (!(in >> command))
            continue;
        if (command[0] == '#')
            continue;

        if (command == "ADD") {
            std::string symbol, sideToken, typeToken;
            ob::Quantity quantity;
            ob::Price price;

            if (!(in >> symbol >> sideToken >> typeToken >> quantity >> price)) {
                std::cout << "ERROR line " << lineNo << ": bad ADD\n";
                continue;
            }

            ob::Side side;
            ob::OrderType type;

            if (!parseSide(sideToken, side) || !parseType(typeToken, type)) {
                std::cout << "ERROR line " << lineNo << ": bad ADD\n";
                continue;
            }

            ob::OrderRequest request{symbol, side, type, price, quantity};

            printReport(engine.submit(request));

        } else if (command == "CANCEL") {
            ob::OrderId id;
            if (!(in >> id)) {
                std::cout << "ERROR line " << lineNo << ": bad CANCEL\n";
                continue;
            }

            std::cout << "CANCEL " << id << (engine.cancel(id) ? " OK\n" : " FAILED\n");

        } else if (command == "MODIFY") {
            ob::OrderId id;
            ob::Price price;
            ob::Quantity qty;

            if (!(in >> id >> price >> qty)) {
                std::cout << "ERROR line " << lineNo << ": bad MODIFY\n";
                continue;
            }

            printReport(engine.modify(id, price, qty));

        } else if (command == "BOOK") {
            std::string symbol;
            if (!(in >> symbol)) {
                std::cout << "ERROR line " << lineNo << ": bad BOOK\n";
                continue;
            }

            printBook(engine, symbol);

        } else if (command == "STATS") {
            const auto s = engine.stats();
            std::cout << "STATS orders=" << s.ordersSubmitted << " trades=" << s.tradeCount
                      << " symbols=" << s.symbolCount << " resting=" << s.restingOrders << '\n';

        } else {
            std::cout << "ERROR line " << lineNo << ": unknown command " << command << '\n';
        }
    }

    return 0;
}