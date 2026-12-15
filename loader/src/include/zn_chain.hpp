// Containers of the ZN hook chain manager (injector/zn_hook.cpp), in a header of their own so
// loader/test/zn_chain_host can check them against the libc++ containers they replace.
#pragma once

#include <cstring>
#include <type_traits>
#include <utility>
#include <vector>

namespace zn::hook {

// The chains by key, in key order as std::map kept them (reapUnmappedChains walks them in
// that order): a sorted singly linked list of heap entries. A process hooks a handful of
// targets, an entry never moves while it exists (callers hold `chain` references), and the
// list is only touched under its chain mutex, on hook and unhook. Keys compare with
// operator< alone, as in the map; the destructor frees what is left, as the map's did.
template <typename K, typename V>
class ChainMap {
public:
    struct Entry {
        K first;
        V second;
        Entry* next;
    };

    ChainMap() = default;
    ChainMap(const ChainMap&) = delete;
    ChainMap& operator=(const ChainMap&) = delete;
    ~ChainMap() {
        while (head_ != nullptr) erase(head_);
    }

    bool empty() const { return head_ == nullptr; }
    Entry* first() const { return head_; }

    Entry* find(const K& key) const {
        for (Entry* e = head_; e != nullptr && !(key < e->first); e = e->next) {
            if (!(e->first < key)) return e;
        }
        return nullptr;
    }

    // Adds key -> value unless an equivalent key is present (map::emplace).
    void emplace(const K& key, V&& value) {
        Entry** link = &head_;
        while (*link != nullptr && (*link)->first < key) link = &(*link)->next;
        if (*link != nullptr && !(key < (*link)->first)) return;
        *link = new Entry{key, std::move(value), *link};
    }

    // Removes `e` (an entry of this list); returns the entry that followed it.
    Entry* erase(Entry* e) {
        Entry** link = &head_;
        while (*link != e) link = &(*link)->next;
        Entry* next = e->next;
        *link = next;
        delete e;
        return next;
    }

private:
    Entry* head_ = nullptr;
};

// Chains keep the most recent hook at the front. Nodes are a few pointers, so a push_back
// and one memmove do what vector::insert(begin(), node) does, without an out-of-line
// insert instantiation per node type. Same order, same element values.
template <typename T>
void pushFront(std::vector<T>& v, const T& node) {
    static_assert(std::is_trivially_copyable_v<T>);
    v.push_back(node);
    if (v.size() > 1) {
        memmove(static_cast<void*>(v.data() + 1), v.data(), (v.size() - 1) * sizeof(T));
        v[0] = node;
    }
}

}  // namespace zn::hook
