// Differential test for the ZN hook chain containers (loader/src/include/zn_chain.hpp):
// ChainMap against the std::map it replaced, pushFront against vector::insert(begin()).
// Random operation sequences, the same calls on both; after every step the contents must be
// equal in iteration order, and every lookup must agree. Keys of both shapes zn_hook uses: a
// plain address, and the PLT key (dev, inode, offset, header, symbol) with its operator<.
#include <sys/types.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <tuple>
#include <vector>

#include "zn_chain.hpp"

using zn::hook::ChainMap;
using zn::hook::pushFront;

static int g_fail = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            ++g_fail;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
        }                                                                \
    } while (0)

struct PltKey {  // zn_hook.cpp's key
    dev_t dev = 0;
    ino_t inode = 0;
    uintptr_t header_offset = 0;
    uintptr_t header = 0;
    std::string symbol;
    bool operator<(const PltKey& o) const {
        return std::tie(dev, inode, header_offset, header, symbol) <
               std::tie(o.dev, o.inode, o.header_offset, o.header, o.symbol);
    }
    bool operator==(const PltKey& o) const { return !(*this < o) && !(o < *this); }
};

struct Node {  // shaped like PltNode
    void* handler;
    void* code;
    void* data;
    bool operator==(const Node& o) const { return handler == o.handler && code == o.code && data == o.data; }
};

struct Chain {  // a move-only-ish value with a vector, like PltChain / InlineChain
    int id = 0;
    std::vector<Node> nodes;
};

template <typename K>
static bool same(const ChainMap<K, Chain>& a, const std::map<K, Chain>& b) {
    auto it = b.begin();
    for (auto* e = a.first(); e != nullptr; e = e->next, ++it) {
        if (it == b.end() || !(e->first == it->first) || e->second.id != it->second.id ||
            !(e->second.nodes == it->second.nodes))
            return false;
    }
    return it == b.end();
}

template <typename K, typename Gen>
static void run(const char* name, Gen key, uint32_t seed, int steps) {
    std::mt19937 rng(seed);
    ChainMap<K, Chain> a;
    std::map<K, Chain> b;
    int next_id = 1, ops = 0;
    for (int s = 0; s < steps; ++s) {
        const K k = key(rng);
        switch (rng() % 6) {
        case 0:
        case 1: {  // emplace (also of a present key: no change, as map::emplace)
            Chain ca, cb;
            ca.id = cb.id = next_id++;
            ca.nodes = cb.nodes = {Node{reinterpret_cast<void*>(uintptr_t(ca.id)), nullptr, nullptr}};
            a.emplace(k, std::move(ca));
            b.emplace(k, std::move(cb));
            break;
        }
        case 2: {  // find, and push a node to the front of the found chain
            auto* e = a.find(k);
            auto it = b.find(k);
            CHECK((e == nullptr) == (it == b.end()));
            if (e != nullptr && it != b.end()) {
                CHECK(e->first == it->first && e->second.id == it->second.id);
                Node n{reinterpret_cast<void*>(uintptr_t(next_id++)), &e->second, nullptr};
                pushFront(e->second.nodes, n);
                it->second.nodes.insert(it->second.nodes.begin(), n);
            }
            break;
        }
        case 3: {  // erase the found entry
            auto* e = a.find(k);
            auto it = b.find(k);
            CHECK((e == nullptr) == (it == b.end()));
            if (e != nullptr) a.erase(e);
            if (it != b.end()) b.erase(it);
            break;
        }
        case 4: {  // erase while walking (reapUnmappedChains): drop every entry with odd id
            auto* e = a.first();
            while (e != nullptr) e = (e->second.id & 1) ? a.erase(e) : e->next;
            for (auto it = b.begin(); it != b.end();) it = (it->second.id & 1) ? b.erase(it) : std::next(it);
            break;
        }
        case 5: {  // a node's address is stable while it exists
            auto* e = a.find(k);
            if (e != nullptr) {
                Chain* before = &e->second;
                Chain c;
                c.id = next_id++;
                a.emplace(key(rng), std::move(c));
                CHECK(a.find(k) == e && &e->second == before);
                // keep b in step: replay the same emplace there is not possible (key drawn
                // above), so remove the extra entry again from a by comparing against b
                for (auto* x = a.first(); x != nullptr;) {
                    x = b.count(x->first) ? x->next : a.erase(x);
                }
            }
            break;
        }
        }
        CHECK(a.empty() == b.empty());
        CHECK(same(a, b));
        ++ops;
        if (g_fail) break;
    }
    printf("%-10s seed=%u ops=%d size_at_end=%zu %s\n", name, seed, ops, b.size(), g_fail ? "FAIL" : "ok");
}

int main() {
    // pushFront == insert(begin()) for every length 0..40.
    {
        std::vector<Node> a, b;
        for (uintptr_t i = 0; i < 40; ++i) {
            Node n{reinterpret_cast<void*>(i), reinterpret_cast<void*>(i * 3), nullptr};
            pushFront(a, n);
            b.insert(b.begin(), n);
            CHECK(a == b);
        }
        printf("pushFront  40 lengths %s\n", g_fail ? "FAIL" : "ok");
    }
    // Addresses: few distinct keys, so finds hit and emplaces collide.
    for (uint32_t seed : {1u, 2u, 3u, 4u})
        run<uintptr_t>("address", [](std::mt19937& r) { return uintptr_t(0x7000 + 16 * (r() % 24)); }, seed, 4000);
    // PLT keys: every field takes part in the order, symbols share prefixes.
    static const char* const kSyms[] = {"open", "open64", "openat", "read", "", "close", "o"};
    for (uint32_t seed : {5u, 6u, 7u, 8u})
        run<PltKey>("plt_key",
                    [](std::mt19937& r) {
                        PltKey k;
                        k.dev = r() % 2;
                        k.inode = 10 + r() % 3;
                        k.header_offset = (r() % 2) * 0x1000;
                        k.header = 0x7000 + (r() % 2) * 0x10000;
                        k.symbol = kSyms[r() % 7];
                        return k;
                    },
                    seed, 4000);
    // The destructor frees whatever is left (ASan's leak check sees it otherwise).
    {
        ChainMap<uintptr_t, Chain> m;
        for (uintptr_t i = 0; i < 50; ++i) m.emplace(i * 7 % 50, Chain{int(i), {Node{}}});
    }
    printf("zn_chain_host: %s\n", g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}
