#ifndef ROOMSYNC_STRUCTURES_HPP
#define ROOMSYNC_STRUCTURES_HPP

#include <cstddef>
#include <list>
#include <string>
#include <utility>
#include <vector>

namespace roomsync {

// Separate chaining with a 75% load threshold. Lookup/insert are expected O(1)
// for short identifiers (plus O(key length) to hash), worst-case O(n).
template<class Value>
class ChainedTable {
    using Bucket = std::list<std::pair<std::string, Value>>;
    std::vector<Bucket> buckets_;
    std::size_t size_ = 0;

    static std::size_t hash(const std::string& key) {
        std::size_t value = 2166136261u;
        for (unsigned char byte : key) {
            value = (value ^ byte) * 16777619u;
        }
        return value;
    }

    void grow() {
        std::vector<Bucket> next(buckets_.size() * 2);
        for (auto& bucket : buckets_) {
            while (!bucket.empty()) {
                auto& destination = next[hash(bucket.front().first) % next.size()];
                destination.splice(destination.end(), bucket, bucket.begin());
            }
        }
        buckets_.swap(next);
    }

public:
    explicit ChainedTable(std::size_t buckets = 8) : buckets_(buckets < 2 ? 2 : buckets) {}

    const Value* find(const std::string& key) const {
        for (const auto& entry : buckets_[hash(key) % buckets_.size()]) {
            if (entry.first == key) return &entry.second;
        }
        return nullptr;
    }

    Value& operator[](const std::string& key) {
        if (const auto* found = find(key)) return *const_cast<Value*>(found);
        if ((size_ + 1) * 4 > buckets_.size() * 3) grow();
        auto& bucket = buckets_[hash(key) % buckets_.size()];
        bucket.emplace_back(key, Value{});
        ++size_;
        return bucket.back().second;
    }
};

// Array-backed binary heap. Sift up/down take O(log n), and empty() is O(1).
template<class Value, class HigherPriority>
class BinaryHeap {
    std::vector<Value> entries_;
    HigherPriority higher_;

public:
    explicit BinaryHeap(HigherPriority higher) : higher_(higher) {}
    bool empty() const { return entries_.empty(); }

    void push(const Value& entry) {
        entries_.push_back(entry);
        auto index = entries_.size() - 1;
        while (index > 0) {
            const auto parent = (index - 1) / 2;
            if (!higher_(entries_[index], entries_[parent])) break;
            std::swap(entries_[index], entries_[parent]);
            index = parent;
        }
    }

    // Call when the heap is nonempty.
    Value pop() {
        auto result = std::move(entries_.front());
        if (entries_.size() == 1) {
            entries_.pop_back();
            return result;
        }
        entries_.front() = std::move(entries_.back());
        entries_.pop_back();
        std::size_t index = 0;
        while (index * 2 + 1 < entries_.size()) {
            auto child = index * 2 + 1;
            if (child + 1 < entries_.size() && higher_(entries_[child + 1], entries_[child])) ++child;
            if (!higher_(entries_[child], entries_[index])) break;
            std::swap(entries_[index], entries_[child]);
            index = child;
        }
        return result;
    }
};

} // namespace roomsync
#endif
