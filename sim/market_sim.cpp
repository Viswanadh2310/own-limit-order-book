#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>
#include <vector>

#include "orderbook/matching_engine.hpp"

namespace {

constexpr ob::Price kInitialFairValue = 10000;
constexpr int kSteps = 20000;

struct MarketMaker {
    int halfSpread;
    ob::Quantity quoteSize;
    long long inventory = 0;
    ob::OrderId bidId = 0;
    ob::OrderId askId = 0;
};

}  // namespace

int main() {
    ob::MatchingEngine engine;
    std::mt19937 rng(7);

    std::normal_distribution<double> fairValueNoise(0.0, 1.5);

    std::uniform_int_distribution<int> arrivalDist(0, 99);
    std::uniform_int_distribution<int> sideDist(0, 1);
    std::uniform_int_distribution<int> noiseQty(20, 80);
    std::uniform_int_distribution<int> typeDist(0, 99);

    std::vector<MarketMaker> makers{
        {2, 50},
        {5, 80},
        {9, 120}
    };

    std::ofstream tradeCsv("results/sim_trades.csv");

    if (!tradeCsv) {
        std::printf("Could not open results/sim_trades.csv\n");
        return 1;
    }

    tradeCsv << "step,fair_value,buy_id,sell_id,price,quantity,aggressor\n";

    int currentStep = 0;
    double currentFairValue = kInitialFairValue;
    char aggressorSide = '-';

    // Fills against a maker's RESTING quotes.
    // Fills of a quote on submission are credited from its execution report.
    engine.onTrade(
        [&makers, &tradeCsv, &currentStep, &currentFairValue,
         &aggressorSide](const ob::Trade& t) {

            for (auto& m : makers) {
                if (m.bidId != 0 && t.buyId == m.bidId)
                    m.inventory += static_cast<long long>(t.quantity);

                if (m.askId != 0 && t.sellId == m.askId)
                    m.inventory -= static_cast<long long>(t.quantity);
            }

            tradeCsv << currentStep << ','
                     << currentFairValue << ','
                     << t.buyId << ','
                     << t.sellId << ','
                     << t.price << ','
                     << t.quantity << ','
                     << aggressorSide << '\n';
        }
    );

    double fairValue = kInitialFairValue;

    std::ofstream bookCsv("results/sim_book.csv");

    if (!bookCsv) {
        std::printf("Could not open results/sim_book.csv\n");
        return 1;
    }

    bookCsv << "step,fair_value,best_bid,best_ask,mid,spread,bid_depth,ask_depth\n";

    for (int step = 0; step < kSteps; ++step) {

        fairValue += fairValueNoise(rng);

        currentStep = step;
        currentFairValue = fairValue;

        // ===== Market makers =====

        for (auto& m : makers) {

            if (m.bidId) {
                engine.cancel(m.bidId);
                m.bidId = 0;
            }

            if (m.askId) {
                engine.cancel(m.askId);
                m.askId = 0;
            }

            const double skew = 0.01 * static_cast<double>(m.inventory);

            ob::Price bidPrice = static_cast<ob::Price>(
                std::llround(fairValue - m.halfSpread - skew));

            ob::Price askPrice = static_cast<ob::Price>(
                std::llround(fairValue + m.halfSpread - skew));

            if (bidPrice >= askPrice)
                bidPrice = askPrice - 1;

            // Submit maker's bid.
            aggressorSide = 'B';

            const auto bidReport = engine.submit(
                ob::OrderRequest{
                    "SIM", ob::Side::Buy, ob::OrderType::Limit,
                    bidPrice, m.quoteSize
                });

            aggressorSide = '-';

            m.inventory += static_cast<long long>(bidReport.filledQuantity);

            m.bidId = (bidReport.status == ob::Status::Resting ||
                       bidReport.status == ob::Status::PartiallyFilled)
                          ? bidReport.id : 0;

            // Submit maker's ask.
            aggressorSide = 'S';

            const auto askReport = engine.submit(
                ob::OrderRequest{
                    "SIM", ob::Side::Sell, ob::OrderType::Limit,
                    askPrice, m.quoteSize
                });

            aggressorSide = '-';

            m.inventory -= static_cast<long long>(askReport.filledQuantity);

            m.askId = (askReport.status == ob::Status::Resting ||
                       askReport.status == ob::Status::PartiallyFilled)
                          ? askReport.id : 0;
        }

        // ===== Noise traders =====

        if (arrivalDist(rng) < 50) {

            const ob::Side side =
                sideDist(rng) == 0 ? ob::Side::Buy : ob::Side::Sell;

            const ob::Quantity quantity =
                static_cast<ob::Quantity>(noiseQty(rng));

            const ob::OrderType type =
                typeDist(rng) < 70
                    ? ob::OrderType::Market
                    : ob::OrderType::IOC;

            // Market ignores its price; IOC will not trade worse than fair value.
            const ob::Price price = (type == ob::OrderType::IOC)
                ? static_cast<ob::Price>(std::llround(fairValue))
                : 0;

            aggressorSide = (side == ob::Side::Buy) ? 'B' : 'S';

            engine.submit(
                ob::OrderRequest{"SIM", side, type, price, quantity});

            aggressorSide = '-';
        }

        // ===== Book CSV row =====

        const ob::OrderBook* book = engine.book("SIM");

        if (book) {

            const auto bestBid = book->bestBid();
            const auto bestAsk = book->bestAsk();
            const auto mid = book->midPrice();
            const auto spread = book->spread();

            // Get quantity at the best bid and best ask levels.
            const auto bidLevels = book->bids(1);
            const auto askLevels = book->asks(1);

            const ob::Quantity bidDepth =
                bidLevels.empty() ? 0 : bidLevels[0].quantity;

            const ob::Quantity askDepth =
                askLevels.empty() ? 0 : askLevels[0].quantity;

            bookCsv << step << ','
                    << fairValue << ',';

            if (bestBid)
                bookCsv << *bestBid;

            bookCsv << ',';

            if (bestAsk)
                bookCsv << *bestAsk;

            bookCsv << ',';

            if (mid)
                bookCsv << *mid;

            bookCsv << ',';

            if (spread)
                bookCsv << *spread;

            bookCsv << ','
                    << bidDepth << ','
                    << askDepth << '\n';
        }
    }

    return 0;
}