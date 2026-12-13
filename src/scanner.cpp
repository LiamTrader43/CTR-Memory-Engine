#include "scanner.h"
#include "util.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

const char *VTypeName(VType t)
{
    switch (t)
    {
    case VType::U8: return "1 byte";
    case VType::U16: return "2 bytes";
    case VType::U32: return "4 bytes";
    case VType::F32: return "Float";
    case VType::S8: return "1 byte, signed";
    case VType::S16: return "2 bytes, signed";
    case VType::S32: return "4 bytes, signed";
    }
    return "";
}

const char *CmpName(Cmp c)
{
    switch (c)
    {
    case Cmp::Exact: return "Equals";
    case Cmp::Unknown: return "Unknown (compare later)";
    case Cmp::Changed: return "Changed";
    case Cmp::Unchanged: return "Unchanged";
    case Cmp::Increased: return "Went up";
    case Cmp::Decreased: return "Went down";
    case Cmp::IncreasedBy: return "Went up by";
    case Cmp::DecreasedBy: return "Went down by";
    case Cmp::Greater: return "Bigger than";
    case Cmp::Less: return "Smaller than";
    case Cmp::Between: return "Between";
    case Cmp::BitOn: return "A bit turned on";
    case Cmp::BitOff: return "A bit turned off";
    }
    return "";
}

double Decode(VType t, const uint8_t *p)
{
    switch (t)
    {
    case VType::U8: return p[0];
    case VType::U16: return static_cast<uint16_t>(p[0] | p[1] << 8);
    case VType::U32: {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }
    case VType::F32: {
        float f;
        std::memcpy(&f, p, 4);
        return f;
    }
    case VType::S8: return static_cast<int8_t>(p[0]);
    case VType::S16: return static_cast<int16_t>(p[0] | p[1] << 8);
    case VType::S32: {
        int32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }
    }
    return 0;
}

std::string FormatValue(VType t, double v)
{
    char b[48];
    if (t == VType::F32)
        snprintf(b, sizeof(b), "%.5g", v);
    else
        snprintf(b, sizeof(b), "%.0f", v);
    return b;
}

bool EncodeValue(VType t, const std::string &text, uint8_t *out, std::string *why)
{
    double v;
    if (!ParseNumber(text, v) || !std::isfinite(v))
    {
        if (why)
            *why = "That isn't a number.";
        return false;
    }
    if (t == VType::F32)
    {
        const float f = static_cast<float>(v);
        std::memcpy(out, &f, 4);
        return true;
    }
    const int bits = VSize(t) * 8;
    const double lowest = -std::ldexp(1.0, bits - 1), highest = std::ldexp(1.0, bits) - 1;
    if (v != std::floor(v) || v < lowest || v > highest)
    {
        if (why)
        {
            char b[96];
            snprintf(b, sizeof(b), "%s holds whole numbers from %.0f to %.0f.", VTypeName(t), lowest, highest);
            *why = b;
        }
        return false;
    }
    const uint64_t raw = static_cast<uint64_t>(v < 0 ? v + std::ldexp(1.0, bits) : v);
    for (int i = 0; i < VSize(t); i++)
        out[i] = static_cast<uint8_t>(raw >> (8 * i));
    return true;
}

namespace
{
uint32_t Raw(VType t, const uint8_t *p)
{
    switch (VSize(t))
    {
    case 1: return p[0];
    case 2: return static_cast<uint32_t>(p[0] | p[1] << 8);
    default: {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }
    }
}

struct Test
{
    VType type;
    Cmp cmp;
    double a, b;
    uint32_t mask, ai;      // a as a whole number of this size (so -1 means 0xFF for a byte)
    uint32_t sign;          // a signed type's sign bit (0: no sign)

    Test(VType t, Cmp c, double a_, double b_) : type(t), cmp(c), a(a_), b(b_)
    {
        mask = VSize(t) == 1 ? 0xFFu : VSize(t) == 2 ? 0xFFFFu : 0xFFFFFFFFu;
        ai = static_cast<uint32_t>(static_cast<int64_t>(std::llround(a))) & mask;
        sign = VSigned(t) ? (mask >> 1) + 1 : 0;
    }

    // The raw value as a number: sign-extended for a signed type.
    int64_t N(uint32_t r) const { return sign ? static_cast<int64_t>(r ^ sign) - static_cast<int64_t>(sign) : r; }

    bool operator()(uint32_t rv, uint32_t rp) const
    {
        switch (cmp)
        {
        case Cmp::Unknown: return true;
        case Cmp::Changed: return rv != rp;
        case Cmp::Unchanged: return rv == rp;
        case Cmp::BitOn: return (rv & ~rp & mask) != 0;
        case Cmp::BitOff: return (rp & ~rv & mask) != 0;
        default: break;
        }
        if (type == VType::F32)
        {
            float v, p;
            std::memcpy(&v, &rv, 4);
            std::memcpy(&p, &rp, 4);
            switch (cmp)
            {
            case Cmp::Exact: return std::fabs(v - a) < 0.5;
            case Cmp::Increased: return v > p;
            case Cmp::Decreased: return v < p;
            case Cmp::IncreasedBy: return std::fabs((v - p) - a) < 0.001 + std::fabs(a) * 0.001;
            case Cmp::DecreasedBy: return std::fabs((p - v) - a) < 0.001 + std::fabs(a) * 0.001;
            case Cmp::Greater: return v > a;
            case Cmp::Less: return v < a;
            case Cmp::Between: return v >= a && v <= b;
            default: return false;
            }
        }
        switch (cmp)
        {
        case Cmp::Exact: return rv == ai;
        case Cmp::Increased: return N(rv) > N(rp);
        case Cmp::Decreased: return N(rv) < N(rp);
        case Cmp::IncreasedBy: return ((rv - rp) & mask) == ai;
        case Cmp::DecreasedBy: return ((rp - rv) & mask) == ai;
        case Cmp::Greater: return static_cast<double>(N(rv)) > a;
        case Cmp::Less: return static_cast<double>(N(rv)) < a;
        case Cmp::Between: return static_cast<double>(N(rv)) >= a && static_cast<double>(N(rv)) <= b;
        default: return false;
        }
    }
};
} // namespace

Scanner::~Scanner()
{
    if (m_thread.joinable())
        m_thread.join();
}

float Scanner::Progress() const
{
    const uint64_t total = std::max<uint64_t>(1, m_progressTotal);
    return static_cast<float>(static_cast<double>(m_progressDone) / static_cast<double>(total));
}

void Scanner::Reset()
{
    if (m_busy)
        return;
    m_blocks.clear();
    m_listed.clear();
    m_round = 0;
    m_count = 0;
    m_message.clear();
    m_haveUndo = false;
    m_undoBlocks.clear();
    m_undoListed.clear();
}

void Scanner::Undo()
{
    if (!CanUndo())
        return;
    m_blocks = std::move(m_undoBlocks);
    m_listed = std::move(m_undoListed);
    m_round = m_undoRound;
    m_count = m_undoCount;
    m_message.clear();
    m_haveUndo = false;
    m_undoBlocks.clear();
    m_undoListed.clear();
}

void Scanner::First(const Azahar &az, const std::vector<ScanRange> &ranges, VType type, bool aligned, Cmp cmp, double a, double b)
{
    if (m_busy)
        return;
    Reset();
    m_type = type;
    m_aligned = aligned;
    Start(az, ranges, cmp, a, b, true);
}

void Scanner::Next(const Azahar &az, Cmp cmp, double a, double b)
{
    if (m_busy || m_round == 0)
        return;
    // A copy of this scan, to go back to (the next scan changes the blocks in place).
    m_undoBlocks = m_blocks;
    m_undoListed = m_listed;
    m_undoRound = m_round;
    m_undoCount = m_count;
    m_haveUndo = true;
    Start(az, {}, cmp, a, b, false);
}

void Scanner::Start(const Azahar &az, std::vector<ScanRange> ranges, Cmp cmp, double a, double b, bool first)
{
    if (m_thread.joinable())
        m_thread.join();
    m_newBlocks = std::move(m_blocks);
    m_blocks.clear();
    m_listed.clear();
    m_busy = true;
    m_done = false;
    m_progressDone = 0;
    m_progressTotal = 1;
    m_thread = std::thread(&Scanner::Work, this, &az, std::move(ranges), cmp, a, b, first);
}

void Scanner::Work(const Azahar *az, std::vector<ScanRange> ranges, Cmp cmp, double a, double b, bool first)
{
    const int size = VSize(m_type);
    const uint32_t step = m_aligned ? static_cast<uint32_t>(size) : 1;
    const Test test(m_type, cmp, a, b);
    std::vector<Block> blocks = std::move(m_newBlocks);
    std::vector<uint32_t> blockSizes;

    if (first)
    {
        // One block per stretch of mapped memory (neighbouring pages joined, wherever they are in
        // the emulator's memory).
        blocks.clear();
        for (const ScanRange &r : ranges)
            for (const MemRun &run : az->Runs(r.from, r.to))
            {
                if (!blocks.empty() && blocks.back().va + blockSizes.back() == run.va)
                    blockSizes.back() += run.size;
                else
                {
                    blocks.push_back({});
                    blocks.back().va = run.va;
                    blockSizes.push_back(run.size);
                }
            }
    }
    else
        for (const Block &blk : blocks)
            blockSizes.push_back(static_cast<uint32_t>(blk.data.size()));

    uint64_t total = 0;
    for (uint32_t s : blockSizes)
        total += s;
    m_progressTotal = std::max<uint64_t>(1, total);

    bool readAnything = false;
    std::vector<uint8_t> now, pageOk;
    for (size_t i = 0; i < blocks.size(); i++)
    {
        Block &blk = blocks[i];
        const uint32_t bytes = blockSizes[i];
        now.resize(bytes);
        if (az->ReadRange(blk.va, bytes, now.data(), &pageOk) > 0)
            readAnything = true;
        const uint64_t positions = bytes >= static_cast<uint32_t>(size) ? (bytes - size) / step + 1 : 0;
        auto pageFine = [&](uint64_t off) { return pageOk[off >> 12] && pageOk[(off + size - 1) >> 12]; };

        uint64_t count = 0;
        if (first)
        {
            blk.bits.assign((positions + 63) / 64, 0);
            for (uint64_t pos = 0; pos < positions; pos++)
            {
                const uint64_t off = pos * step;
                if (pageFine(off) && test(Raw(m_type, &now[off]), 0))
                {
                    blk.bits[pos >> 6] |= 1ull << (pos & 63);
                    count++;
                }
            }
        }
        else
        {
            for (size_t w = 0; w < blk.bits.size(); w++)
            {
                uint64_t word = blk.bits[w];
                while (word)
                {
                    const int bit = std::countr_zero(word);
                    word &= word - 1;
                    const uint64_t pos = w * 64 + bit;
                    const uint64_t off = pos * step;
                    if (pageFine(off) && test(Raw(m_type, &now[off]), Raw(m_type, &blk.data[off])))
                        count++;
                    else
                        blk.bits[w] &= ~(1ull << bit);
                }
            }
        }
        blk.count = count;
        blk.data.swap(now);
        m_progressDone += bytes;
    }

    // Blocks with nothing left are never looked at again.
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [](const Block &blk) { return blk.count == 0; }),
                 blocks.end());
    for (Block &blk : blocks)
        blk.data.shrink_to_fit();
    m_newOk = readAnything;
    m_newMessage = readAnything ? "" : "Nothing could be read. Is a game running in Azahar?";
    m_newBlocks = std::move(blocks);
    m_done = true;
}

void Scanner::Poll()
{
    if (!m_busy || !m_done)
        return;
    m_thread.join();
    m_blocks = std::move(m_newBlocks);
    m_newBlocks.clear();
    m_round++;
    m_count = 0;
    for (const Block &blk : m_blocks)
        m_count += blk.count;
    m_message = m_newMessage;
    m_listed.clear();
    if (m_count <= kListMost)
    {
        const uint32_t step = m_aligned ? static_cast<uint32_t>(VSize(m_type)) : 1;
        m_listed.reserve(static_cast<size_t>(m_count));
        for (const Block &blk : m_blocks)
            for (size_t w = 0; w < blk.bits.size(); w++)
                for (uint64_t word = blk.bits[w]; word; word &= word - 1)
                    m_listed.push_back(blk.va + static_cast<uint32_t>((w * 64 + std::countr_zero(word)) * step));
    }
    m_busy = false;
}

bool Scanner::LastValue(uint32_t va, double &out) const
{
    if (m_busy || m_blocks.empty())
        return false;
    auto it = std::upper_bound(m_blocks.begin(), m_blocks.end(), va, [](uint32_t v, const Block &b) { return v < b.va; });
    if (it == m_blocks.begin())
        return false;
    --it;
    const uint64_t off = va - it->va;
    if (off + VSize(m_type) > it->data.size())
        return false;
    out = Decode(m_type, &it->data[off]);
    return true;
}
