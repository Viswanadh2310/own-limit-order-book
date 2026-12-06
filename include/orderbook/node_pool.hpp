#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <stdexcept>
#include <limits>

#include "orderbook/types.hpp"

namespace ob {

// A contiguous arena of linked-list nodes shared by every price level.
class NodePool {
public:
    using Index = std::uint32_t;

    static constexpr Index NIL = 0xFFFFFFFFu;

    struct Node {
        OrderId id{};
        Quantity quantity{};
        Index prev{NIL};
        Index next{NIL};
    };

    // Reserve memory upfront.
    void reserve(std::size_t n) {
        nodes_.reserve(n);
    }

    Node& operator[](Index i) {
        return nodes_[i];
    }

    const Node& operator[](Index i) const {
        return nodes_[i];
    }

    std::size_t slotCount() const {
        return nodes_.size();
    }

    // Allocate a new node or reuse a freed slot.
    Index allocate(OrderId id, Quantity quantity) {
        Index idx;

        if (freeHead_ != NIL) {
            // Reuse a slot from the free list.
            idx = freeHead_;
            freeHead_ = nodes_[idx].next;
        }
        else {
            // Create a new slot.
            if (nodes_.size() >= NIL) {
                throw std::length_error("NodePool index capacity exceeded");
            }

            idx = static_cast<Index>(nodes_.size());
            nodes_.push_back(Node{});
        }

        // Initialize the allocated node.
        nodes_[idx].id = id;
        nodes_[idx].quantity = quantity;
        nodes_[idx].prev = NIL;
        nodes_[idx].next = NIL;

        return idx;
    }

    // Return a node to the free list.
    void free(Index i) {
        if (i >= nodes_.size()) {
            throw std::out_of_range("Invalid NodePool index");
        }

        nodes_[i].prev = NIL;
        nodes_[i].next = freeHead_;

        freeHead_ = i;
    }

private:
    std::vector<Node> nodes_;
    Index freeHead_{NIL};
};


// FIFO linked list backed by NodePool.
struct NodeList {
    NodePool::Index head{NodePool::NIL};
    NodePool::Index tail{NodePool::NIL};

    bool empty() const {
        return head == NodePool::NIL;
    }

    // Allocate a node and append it to the back.
    NodePool::Index pushBack(
        NodePool& pool,
        OrderId id,
        Quantity quantity
    ) {
        NodePool::Index idx = pool.allocate(id, quantity);

        // New node goes after the current tail.
        pool[idx].prev = tail;
        pool[idx].next = NodePool::NIL;

        if (empty()) {
            // First node in the list.
            head = idx;
        }
        else {
            // Connect previous tail to new node.
            pool[tail].next = idx;
        }

        // Update tail.
        tail = idx;

        return idx;
    }

    // Remove node i and return its slot to the pool.
    void unlink(NodePool& pool, NodePool::Index i) {
        NodePool::Index p = pool[i].prev;
        NodePool::Index n = pool[i].next;

        // Update previous node or head.
        if (p != NodePool::NIL) {
            pool[p].next = n;
        }
        else {
            head = n;
        }

        // Update next node or tail.
        if (n != NodePool::NIL) {
            pool[n].prev = p;
        }
        else {
            tail = p;
        }

        // Return the removed node to the pool.
        pool.free(i);
    }
};

}  // namespace ob