#pragma once
#include <new>
#include <stddef.h>
#include <stdint.h>

namespace ikp
{
    // Default hash for integer and enum keys (splitmix64 finalizer).
    // For other key types pass a custom Hash with: size_t operator()(const Key &) const.
    template <class Key>
    struct Hasher
    {
        size_t operator()(const Key &key) const
        {
            uint64_t x = static_cast<uint64_t>(key);
            x ^= x >> 30;
            x *= UINT64_C(0xbf58476d1ce4e5b9);
            x ^= x >> 27;
            x *= UINT64_C(0x94d049bb133111eb);
            x ^= x >> 31;
            return static_cast<size_t>(x);
        }
    };

    // Generic hash map with separate chaining (no STL).
    // Key must be copyable and comparable with ==, Value must be copyable.
    // Capacity doubles when the load factor reaches 3/4.
    // Not synchronized: callers protect shared instances with their own lock.
    // Pointers returned by find stay valid across rehash, until erase/clear/destruction.
    template <class Key, class Value, class Hash = Hasher<Key>>
    class HashMap
    {
        struct Entry
        {
            Key key;
            Value value;
            Entry *next;
            Entry(const Key &k, const Value &v, Entry *n) : key(k), value(v), next(n)
            {
            }
        };
        Entry **buckets_ = nullptr;
        size_t capacity_ = 0;
        size_t size_ = 0;
        Hash hash_;

        size_t bucket(const Key &key, size_t capacity) const
        {
            return hash_(key) % capacity;
        }
        // Moves every entry into a new bucket array. Entries are relinked, not copied.
        bool rehash(size_t capacity)
        {
            Entry **next = new (std::nothrow) Entry *[capacity]();
            if (!next)
                return false;
            for (size_t i = 0; i < capacity_; ++i)
            {
                Entry *entry = buckets_[i];
                while (entry)
                {
                    Entry *following = entry->next;
                    size_t index = bucket(entry->key, capacity);
                    entry->next = next[index];
                    next[index] = entry;
                    entry = following;
                }
            }
            delete[] buckets_;
            buckets_ = next;
            capacity_ = capacity;
            return true;
        }

    public:
        HashMap() = default;
        ~HashMap()
        {
            clear();
            delete[] buckets_;
        }
        HashMap(const HashMap &) = delete;
        HashMap &operator=(const HashMap &) = delete;

        // Returns a pointer to the stored value, or nullptr if the key is absent. O(1) average.
        Value *find(const Key &key)
        {
            if (!capacity_)
                return nullptr;
            for (Entry *e = buckets_[bucket(key, capacity_)]; e; e = e->next)
                if (e->key == key)
                    return &e->value;
            return nullptr;
        }
        const Value *find(const Key &key) const
        {
            return const_cast<HashMap *>(this)->find(key);
        }
        // Inserts a copy of value. Returns false for a duplicate key or allocation failure.
        bool insert(const Key &key, const Value &value)
        {
            if (find(key))
                return false;
            if (!capacity_ && !rehash(16))
                return false;
            if (size_ >= capacity_ - capacity_ / 4)
            {
                if (capacity_ > SIZE_MAX / 2 || !rehash(capacity_ * 2))
                    return false;
            }
            size_t index = bucket(key, capacity_);
            Entry *entry = new (std::nothrow) Entry(key, value, buckets_[index]);
            if (!entry)
                return false;
            buckets_[index] = entry;
            ++size_;
            return true;
        }
        // Removes the key. Returns false if it was not present.
        bool erase(const Key &key)
        {
            if (!capacity_)
                return false;
            Entry **link = &buckets_[bucket(key, capacity_)];
            while (*link)
            {
                Entry *entry = *link;
                if (entry->key == key)
                {
                    *link = entry->next;
                    delete entry;
                    --size_;
                    return true;
                }
                link = &entry->next;
            }
            return false;
        }
        // Removes all entries. The bucket array is kept for reuse.
        void clear()
        {
            for (size_t i = 0; i < capacity_; ++i)
            {
                while (buckets_[i])
                {
                    Entry *entry = buckets_[i];
                    buckets_[i] = entry->next;
                    delete entry;
                }
            }
            size_ = 0;
        }
        // Number of stored entries.
        size_t size() const
        {
            return size_;
        }
        // Calls visitor(key, value) for every entry, in unspecified order.
        // The visitor must not insert into or erase from this map.
        template <class Visitor>
        void for_each(Visitor visitor) const
        {
            for (size_t i = 0; i < capacity_; ++i)
                for (Entry *e = buckets_[i]; e; e = e->next)
                    visitor(static_cast<const Key &>(e->key), static_cast<const Value &>(e->value));
        }
    };
} // namespace ikp
