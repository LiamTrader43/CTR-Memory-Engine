#include "pointers.h"
#include "util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_set>

namespace
{
// Chains start in the game's static data: its program and fixed variables, which never move.
constexpr uint32_t kStaticFrom = 0x00100000, kStaticTo = 0x08000000;
// Where pointers are looked for: the game's own memory (static data, heap, linear memory).
const ScanRange kPointerRanges[] = {{0x00100000, 0x10000000}, {0x14000000, 0x1C000000}, {0x30000000, 0x40000000}};
constexpr size_t kMostNodes = 2000000;      // locations followed back, at most (bounds the memory used)
constexpr uint32_t kChunk = 4u << 20;

const char *const kStages[] = {"", "Reading the game's memory", "Following pointers back to static data"};
} // namespace

bool ResolveChain(const Azahar &az, const PointerChain &chain, uint32_t &address)
{
    uint32_t a = chain.base;
    for (uint32_t off : chain.offsets)
    {
        uint32_t p = 0;
        if (!az.Read(a, &p, 4) || p == 0)
            return false;
        a = p + off;
    }
    address = a;
    return true;
}

std::string FormatChain(const PointerChain &chain)
{
    std::string s = Hex32(chain.base);
    char off[24];
    for (uint32_t o : chain.offsets)
    {
        snprintf(off, sizeof(off), "] + 0x%X", o);
        s = "[" + s + off;
    }
    return s;
}

std::string ChainToken(const PointerChain &chain)
{
    std::string s = Hex32(chain.base);
    char off[24];
    for (uint32_t o : chain.offsets)
    {
        snprintf(off, sizeof(off), ">0x%X", o);
        s += off;
    }
    return s;
}

bool ParseChainToken(const std::string &token, PointerChain &chain)
{
    chain = PointerChain();
    size_t start = 0;
    bool first = true;
    while (start <= token.size())
    {
        const size_t end = token.find('>', start);
        const std::string part = token.substr(start, end == std::string::npos ? std::string::npos : end - start);
        double v = 0;
        if (!ParseNumber(part, v) || v < 0 || v > 4294967295.0)
            return false;
        if (first)
            chain.base = static_cast<uint32_t>(v);
        else
            chain.offsets.push_back(static_cast<uint32_t>(v));
        first = false;
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return !first;
}

std::string ChainCondition(const PointerChain &chain, VType type)
{
    return ChainCondition(chain, VSize(type) == 1 ? "0xH" : VSize(type) == 2 ? "0x" : "0xX", 0);
}

std::string ChainCondition(const PointerChain &chain, const char *size, uint32_t extra)
{
    // rcheevos: I: adds the value read to the next address; 0xH 8-bit, 0x 16-bit, 0xX 32-bit.
    char b[48];
    snprintf(b, sizeof(b), "I:0xX%08x", chain.base);
    std::string s = b;
    for (size_t i = 0; i + 1 < chain.offsets.size(); i++)
    {
        snprintf(b, sizeof(b), "_I:0xX%06x", chain.offsets[i]);
        s += b;
    }
    snprintf(b, sizeof(b), "_%s%06x", size, (chain.offsets.empty() ? 0u : chain.offsets.back()) + extra);
    return s + b;
}

PointerScanner::~PointerScanner()
{
    if (m_thread.joinable())
        m_thread.join();
}

float PointerScanner::Progress() const
{
    return static_cast<float>(static_cast<double>(m_progressDone) / static_cast<double>(std::max<uint64_t>(1, m_progressTotal)));
}

const char *PointerScanner::Stage() const { return kStages[std::clamp(m_stage.load(), 0, 2)]; }

void PointerScanner::Start(const Azahar &az, uint32_t target, int maxLevels, uint32_t maxOffset)
{
    if (m_busy)
        return;
    if (m_thread.joinable())
        m_thread.join();
    m_target = target;
    m_done = false;
    m_results.clear();
    m_message.clear();
    m_busy = true;
    m_finished = false;
    m_progressDone = 0;
    m_progressTotal = 1;
    m_thread = std::thread(&PointerScanner::Work, this, &az, target, std::clamp(maxLevels, 1, 6), maxOffset);
}

void PointerScanner::Work(const Azahar *az, uint32_t target, int maxLevels, uint32_t maxOffset)
{
    // 1. Every aligned 4-byte value that points into the game's memory, as (value << 32 | location),
    //    sorted, so "which locations point just below this address" is a binary search.
    m_stage = 1;
    std::vector<uint8_t> mapped(Azahar::kPages, 0);
    std::vector<MemRun> runs;
    uint64_t total = 0;
    for (const ScanRange &r : kPointerRanges)
        for (const MemRun &run : az->Runs(r.from, r.to))
        {
            runs.push_back(run);
            total += run.size;
            for (uint32_t p = run.va >> 12; p < (run.va + run.size) >> 12; p++)
                mapped[p] = 1;
        }
    m_progressTotal = std::max<uint64_t>(1, total);

    std::vector<uint64_t> pointers;
    pointers.reserve(1u << 20);
    std::vector<uint8_t> buffer, pageOk;
    for (const MemRun &run : runs)
        for (uint32_t at = 0; at < run.size; at += kChunk)
        {
            const uint32_t bytes = std::min(kChunk, run.size - at);
            const uint32_t va = run.va + at;
            buffer.resize(bytes);
            az->ReadRange(va, bytes, buffer.data(), &pageOk);
            for (uint32_t i = 0; i + 4 <= bytes; i += 4)
            {
                if (!pageOk[i >> 12])
                    continue;
                uint32_t v;
                std::memcpy(&v, &buffer[i], 4);
                if (v >= 0x00100000 && v < 0x40000000 && mapped[v >> 12])
                    pointers.push_back(static_cast<uint64_t>(v) << 32 | (va + i));
            }
            m_progressDone += bytes;
        }
    std::sort(pointers.begin(), pointers.end());

    // 2. Backwards from the target, a level at a time.
    m_stage = 2;
    m_progressDone = 0;
    m_progressTotal = static_cast<uint64_t>(maxLevels);
    struct Node
    {
        uint32_t addr;      // a location (the target for the first)
        int32_t parent;     // the node this location's pointer leads to
        uint32_t offset;    // [addr] + offset = parent's addr
    };
    std::vector<Node> nodes{{target, -1, 0}};
    std::vector<int32_t> frontier{0}, next;
    std::unordered_set<uint32_t> seen{target};
    std::vector<PointerChain> results;
    bool capped = false;
    for (int level = 1; level <= maxLevels && !frontier.empty(); level++)
    {
        next.clear();
        for (const int32_t ni : frontier)
        {
            const uint32_t a = nodes[ni].addr;
            const uint64_t lo = static_cast<uint64_t>(a >= maxOffset ? a - maxOffset : 0) << 32;
            const uint64_t hi = static_cast<uint64_t>(a) << 32 | 0xFFFFFFFFull;
            for (auto it = std::lower_bound(pointers.begin(), pointers.end(), lo); it != pointers.end() && *it <= hi; ++it)
            {
                const uint32_t value = static_cast<uint32_t>(*it >> 32);
                const uint32_t location = static_cast<uint32_t>(*it);
                const uint32_t off = a - value;
                if (location >= kStaticFrom && location < kStaticTo)
                {
                    if (results.size() >= kMostResults)
                    {
                        capped = true;
                        continue;
                    }
                    PointerChain chain;
                    chain.base = location;
                    chain.offsets.push_back(off);
                    for (int32_t k = ni; nodes[k].parent != -1; k = nodes[k].parent)
                        chain.offsets.push_back(nodes[k].offset);
                    results.push_back(std::move(chain));
                }
                else if (level < maxLevels && nodes.size() < kMostNodes && seen.insert(location).second)
                {
                    nodes.push_back({location, ni, off});
                    next.push_back(static_cast<int32_t>(nodes.size() - 1));
                }
            }
        }
        frontier.swap(next);
        m_progressDone = static_cast<uint64_t>(level);
    }

    // Shortest chains first, then the smallest offsets.
    std::stable_sort(results.begin(), results.end(), [](const PointerChain &x, const PointerChain &y) {
        if (x.offsets.size() != y.offsets.size())
            return x.offsets.size() < y.offsets.size();
        uint64_t sx = 0, sy = 0;
        for (uint32_t o : x.offsets)
            sx += o;
        for (uint32_t o : y.offsets)
            sy += o;
        return sx < sy;
    });
    m_newResults = std::move(results);
    m_newCapped = capped;
    m_newMessage = pointers.empty() ? "Nothing could be read. Is a game running in Azahar?" : "";
    m_finished = true;
}

void PointerScanner::Poll()
{
    if (!m_busy || !m_finished)
        return;
    m_thread.join();
    m_results = std::move(m_newResults);
    m_newResults.clear();
    m_capped = m_newCapped;
    m_message = m_newMessage;
    m_done = true;
    m_busy = false;
    m_stage = 0;
}

size_t PointerScanner::KeepLeadingTo(const Azahar &az, uint32_t address)
{
    m_results.erase(std::remove_if(m_results.begin(), m_results.end(),
                                   [&](const PointerChain &c) {
                                       uint32_t a;
                                       return !ResolveChain(az, c, a) || a != address;
                                   }),
                    m_results.end());
    m_target = address;
    return m_results.size();
}

size_t PointerScanner::KeepReading(const Azahar &az, VType type, double value)
{
    m_results.erase(std::remove_if(m_results.begin(), m_results.end(),
                                   [&](const PointerChain &c) {
                                       uint32_t a;
                                       uint8_t b[4];
                                       if (!ResolveChain(az, c, a) || !az.Read(a, b, VSize(type)))
                                           return true;
                                       const double v = Decode(type, b);
                                       return type == VType::F32 ? !(v > value - 0.5 && v < value + 0.5) : v != value;
                                   }),
                    m_results.end());
    return m_results.size();
}

void PointerScanner::Clear()
{
    if (m_busy)
        return;
    m_results.clear();
    m_done = false;
    m_capped = false;
    m_message.clear();
}
