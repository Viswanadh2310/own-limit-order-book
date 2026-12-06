#include <gtest/gtest.h>

#include <set>
#include <vector>

#include "orderbook/node_pool.hpp"

using ob::NodePool;

namespace {

TEST(NodePool, StartsEmpty) {
    NodePool pool;
    EXPECT_EQ(pool.slotCount(), 0u);
}

TEST(NodePool, AllocateReturnsDistinctSlots) {
    NodePool pool;
    std::set<NodePool::Index> seen;
    for (int i = 0; i < 100; ++i) {
        seen.insert(pool.allocate(static_cast<ob::OrderId>(i), 10));
    }
    EXPECT_EQ(seen.size(), 100u);
    EXPECT_EQ(pool.slotCount(), 100u);
}

TEST(NodePool, AllocateStoresIdAndQuantityAndClearsLinks) {
    NodePool pool;
    const auto i = pool.allocate(42, 500);
    EXPECT_EQ(pool[i].id, 42u);
    EXPECT_EQ(pool[i].quantity, 500u);
    EXPECT_EQ(pool[i].prev, NodePool::NIL);
    EXPECT_EQ(pool[i].next, NodePool::NIL);
}

TEST(NodePool, FreedSlotIsReusedWithoutGrowingTheArena) {
    NodePool pool;
    const auto a = pool.allocate(1, 10);
    const auto b = pool.allocate(2, 20);
    const auto c = pool.allocate(3, 30);
    ASSERT_EQ(pool.slotCount(), 3u);

    pool.free(b);
    const auto d = pool.allocate(4, 40);

    EXPECT_EQ(d, b) << "the freed slot should be handed out again";
    EXPECT_EQ(pool.slotCount(), 3u) << "reuse must not grow the arena";
    EXPECT_EQ(pool[d].id, 4u);
    EXPECT_EQ(pool[d].quantity, 40u);

    // The untouched neighbours must be unharmed.
    EXPECT_EQ(pool[a].id, 1u);
    EXPECT_EQ(pool[c].id, 3u);
}

TEST(NodePool, FreeListIsLastInFirstOut) {
    NodePool pool;
    const auto a = pool.allocate(1, 10);
    const auto b = pool.allocate(2, 20);

    pool.free(a);
    pool.free(b);

    EXPECT_EQ(pool.allocate(3, 30), b) << "most recently freed comes back first";
    EXPECT_EQ(pool.allocate(4, 40), a);
    EXPECT_EQ(pool.slotCount(), 2u);
}

TEST(NodePool, ChurnNeverGrowsBeyondTheHighWaterMark) {
    NodePool pool;
    NodePool::Index live[8];
    for (int i = 0; i < 8; ++i) {
        live[i] = pool.allocate(static_cast<ob::OrderId>(i), 1);
    }
    ASSERT_EQ(pool.slotCount(), 8u);

    // Free and re-allocate every slot many times over.
    for (int round = 0; round < 1000; ++round) {
        const int slot = round % 8;
        pool.free(live[slot]);
        live[slot] = pool.allocate(static_cast<ob::OrderId>(round), 1);
    }

    EXPECT_EQ(pool.slotCount(), 8u)
        << "8 live orders should never need more than 8 slots";
}

TEST(NodePool, ReserveDoesNotCreateSlots) {
    NodePool pool;
    pool.reserve(1000);
    EXPECT_EQ(pool.slotCount(), 0u);
    EXPECT_EQ(pool.allocate(1, 10), 0u);
}

}  // namespace

// ---------------------------------------------------------------------------
// NodeList
// ---------------------------------------------------------------------------

using ob::NodeList;

namespace {

// Walk the list head-to-tail and collect the ids, checking the backward links
// agree with the forward ones as it goes.
std::vector<ob::OrderId> idsForward(const NodePool& pool, const NodeList& list) {
    std::vector<ob::OrderId> ids;
    auto prev = NodePool::NIL;
    for (auto i = list.head; i != NodePool::NIL; i = pool[i].next) {
        EXPECT_EQ(pool[i].prev, prev) << "backward link disagrees with forward";
        ids.push_back(pool[i].id);
        prev = i;
    }
    EXPECT_EQ(prev, list.tail) << "tail is not the last node reached";
    return ids;
}

TEST(NodeList, StartsEmpty) {
    NodeList list;
    EXPECT_TRUE(list.empty());
    EXPECT_EQ(list.head, NodePool::NIL);
    EXPECT_EQ(list.tail, NodePool::NIL);
}

TEST(NodeList, PushBackKeepsArrivalOrder) {
    NodePool pool;
    NodeList list;
    list.pushBack(pool, 1, 10);
    list.pushBack(pool, 2, 20);
    list.pushBack(pool, 3, 30);

    EXPECT_FALSE(list.empty());
    EXPECT_EQ(idsForward(pool, list), (std::vector<ob::OrderId>{1, 2, 3}));
}

TEST(NodeList, SingleElementListIsBothHeadAndTail) {
    NodePool pool;
    NodeList list;
    const auto i = list.pushBack(pool, 7, 70);
    EXPECT_EQ(list.head, i);
    EXPECT_EQ(list.tail, i);
    EXPECT_EQ(pool[i].prev, NodePool::NIL);
    EXPECT_EQ(pool[i].next, NodePool::NIL);
}

TEST(NodeList, UnlinkFromTheMiddle) {
    NodePool pool;
    NodeList list;
    list.pushBack(pool, 1, 10);
    const auto b = list.pushBack(pool, 2, 20);
    list.pushBack(pool, 3, 30);

    list.unlink(pool, b);

    EXPECT_EQ(idsForward(pool, list), (std::vector<ob::OrderId>{1, 3}));
}

TEST(NodeList, UnlinkTheHead) {
    NodePool pool;
    NodeList list;
    const auto a = list.pushBack(pool, 1, 10);
    list.pushBack(pool, 2, 20);
    list.pushBack(pool, 3, 30);

    list.unlink(pool, a);

    EXPECT_EQ(idsForward(pool, list), (std::vector<ob::OrderId>{2, 3}));
    EXPECT_EQ(pool[list.head].prev, NodePool::NIL);
}

TEST(NodeList, UnlinkTheTail) {
    NodePool pool;
    NodeList list;
    list.pushBack(pool, 1, 10);
    list.pushBack(pool, 2, 20);
    const auto c = list.pushBack(pool, 3, 30);

    list.unlink(pool, c);

    EXPECT_EQ(idsForward(pool, list), (std::vector<ob::OrderId>{1, 2}));
    EXPECT_EQ(pool[list.tail].next, NodePool::NIL);
}

TEST(NodeList, UnlinkTheOnlyElementEmptiesTheList) {
    NodePool pool;
    NodeList list;
    const auto a = list.pushBack(pool, 1, 10);

    list.unlink(pool, a);

    EXPECT_TRUE(list.empty());
    EXPECT_EQ(list.head, NodePool::NIL);
    EXPECT_EQ(list.tail, NodePool::NIL);
}

TEST(NodeList, EmptiedListCanBeRefilled) {
    NodePool pool;
    NodeList list;
    const auto a = list.pushBack(pool, 1, 10);
    list.unlink(pool, a);

    list.pushBack(pool, 2, 20);
    list.pushBack(pool, 3, 30);

    EXPECT_EQ(idsForward(pool, list), (std::vector<ob::OrderId>{2, 3}));
    EXPECT_EQ(pool.slotCount(), 2u) << "the freed slot should have been reused";
}

TEST(NodeList, TwoListsShareOnePoolWithoutInterfering) {
    NodePool pool;
    NodeList bids;
    NodeList asks;

    bids.pushBack(pool, 1, 10);
    asks.pushBack(pool, 100, 10);
    bids.pushBack(pool, 2, 20);
    asks.pushBack(pool, 200, 20);
    const auto b3 = bids.pushBack(pool, 3, 30);
    asks.pushBack(pool, 300, 30);

    bids.unlink(pool, b3);

    EXPECT_EQ(idsForward(pool, bids), (std::vector<ob::OrderId>{1, 2}));
    EXPECT_EQ(idsForward(pool, asks), (std::vector<ob::OrderId>{100, 200, 300}));
}

TEST(NodeList, GrowthPastTheInitialCapacityKeepsLinksIntact) {
    // pushBack allocates before it links. If a reference into the vector were
    // held across that allocation, this is where it would go wrong: the vector
    // reallocates many times over 5,000 pushes.
    NodePool pool;
    NodeList list;
    std::vector<ob::OrderId> expected;
    for (ob::OrderId id = 1; id <= 5000; ++id) {
        list.pushBack(pool, id, id);
        expected.push_back(id);
    }
    EXPECT_EQ(idsForward(pool, list), expected);
}

TEST(NodeList, ChurnPreservesOrderAndReusesSlots) {
    NodePool pool;
    NodeList list;
    std::vector<NodePool::Index> live;
    std::vector<ob::OrderId> expected;

    for (ob::OrderId id = 1; id <= 50; ++id) {
        live.push_back(list.pushBack(pool, id, 1));
        expected.push_back(id);
    }

    // Repeatedly take from the front and add to the back, as a busy price
    // level does all day.
    for (ob::OrderId id = 51; id <= 2000; ++id) {
        list.unlink(pool, live.front());
        live.erase(live.begin());
        expected.erase(expected.begin());

        live.push_back(list.pushBack(pool, id, 1));
        expected.push_back(id);
    }

    EXPECT_EQ(idsForward(pool, list), expected);
    EXPECT_EQ(pool.slotCount(), 50u) << "50 live nodes should need 50 slots";
}

}  // namespace
