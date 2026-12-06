#include "memsearch.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>

std::vector<uint32_t> FindBytes(const Azahar &az, const std::vector<ScanRange> &ranges, const uint8_t *pattern,
                                size_t length, size_t most)
{
    std::vector<uint32_t> found;
    if (length == 0)
        return found;
    const std::boyer_moore_horspool_searcher searcher(pattern, pattern + length);
    constexpr uint32_t kChunk = 4u << 20;
    std::vector<uint8_t> buffer;
    for (const ScanRange &r : ranges)
    {
        // Join neighbouring pages into stretches, then read them a chunk at a time, overlapping by
        // the pattern's length so nothing on a boundary is missed.
        std::vector<std::pair<uint32_t, uint32_t>> stretches;
        for (const MemRun &run : az.Runs(r.from, r.to))
        {
            if (!stretches.empty() && stretches.back().first + stretches.back().second == run.va)
                stretches.back().second += run.size;
            else
                stretches.push_back({run.va, run.size});
        }
        for (const auto &[va, size] : stretches)
        {
            for (uint64_t at = 0; at < size; at += kChunk)
            {
                const uint32_t bytes = static_cast<uint32_t>(std::min<uint64_t>(kChunk + length - 1, size - at));
                if (bytes < length)
                    break;
                buffer.resize(bytes);
                az.ReadRange(va + static_cast<uint32_t>(at), bytes, buffer.data(), nullptr);
                auto it = buffer.begin();
                while (true)
                {
                    it = std::search(it, buffer.end(), searcher);
                    if (it == buffer.end())
                        break;
                    const uint64_t pos = at + (it - buffer.begin());
                    if (pos < at + kChunk || at + kChunk >= size)     // the overlap belongs to the next chunk
                    {
                        found.push_back(va + static_cast<uint32_t>(pos));
                        if (found.size() >= most)
                            return found;
                    }
                    ++it;
                }
            }
        }
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    return found;
}

SaveInMemory FindSaveOffset(const Azahar &az, const std::vector<ScanRange> &ranges, const std::vector<uint8_t> &file,
                            uint32_t offset)
{
    SaveInMemory result;
    constexpr int kWindow = 32;
    // Stretches of the file near the offset first, then from its start.
    std::vector<int64_t> starts;
    for (int64_t d : {-40, 9, -80, 49, -160, 129, -320, 289})
        starts.push_back(static_cast<int64_t>(offset) + d);
    for (int64_t s = 0; s < 512; s += 64)
        starts.push_back(s);

    std::set<uint32_t> candidates;
    bool have = false;
    int tried = 0;
    for (int64_t start : starts)
    {
        if (start < 0 || start + kWindow > static_cast<int64_t>(file.size()))
            continue;
        const uint8_t *w = file.data() + start;
        std::set<uint8_t> distinct(w, w + kWindow);
        if (distinct.size() < 6)
            continue;   // mostly zeros or one repeated byte: would match all over memory
        tried++;
        const std::vector<uint32_t> hits = FindBytes(az, ranges, w, kWindow, 64);
        if (hits.empty())
        {
            if (tried >= 10)
                break;
            continue;
        }
        std::set<uint32_t> here;
        for (uint32_t h : hits)
            here.insert(static_cast<uint32_t>(h - start + offset));
        if (!have)
        {
            candidates = here;
            have = true;
            char b[160];
            snprintf(b, sizeof(b), "Found the file's bytes %lld-%lld in memory", static_cast<long long>(start),
                     static_cast<long long>(start + kWindow - 1));
            result.how = b;
        }
        else
        {
            // Keep the places a second stretch agrees with (when it agrees with any).
            std::set<uint32_t> both;
            for (uint32_t c : candidates)
                if (here.count(c))
                    both.insert(c);
            if (!both.empty())
                candidates = both;
        }
        if (candidates.size() == 1 || tried >= 4)
            break;
    }
    result.addresses.assign(candidates.begin(), candidates.end());
    if (!have)
        result.how = "This part of the file wasn't found in memory. The game may keep its save in another form "
                     "(compressed, or laid out differently), or not keep it in memory at all.";
    return result;
}
