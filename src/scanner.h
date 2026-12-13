// Searching the game's memory for a value, Cheat Engine style: a first scan over chosen parts of
// memory, then next scans that keep only the addresses whose value did what you asked (changed,
// went up, equals 5...). Each scan keeps a copy of the memory it looked at, to compare the next
// one with. Scans run on their own thread.
#pragma once
#include "azahar.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

// Value types: whole numbers without a sign, floats, and whole numbers with one (the signed ones were
// added later, so they come last: watch files and indexes keep their meaning).
enum class VType { U8, U16, U32, F32, S8, S16, S32 };
inline int VSize(VType t)
{
    return t == VType::U8 || t == VType::S8 ? 1 : t == VType::U16 || t == VType::S16 ? 2 : 4;
}
inline bool VSigned(VType t) { return t == VType::S8 || t == VType::S16 || t == VType::S32; }
const char *VTypeName(VType t);
// Reads a value of this type (little-endian) as a double; also used to show values.
double Decode(VType t, const uint8_t *p);
std::string FormatValue(VType t, double v);
// The value typed in `text` as this type's little-endian bytes (VSize(t) of them), for writing it.
// Whole numbers for the integer types, from the signed type's lowest to the largest unsigned one (so
// -1 as 1 byte is 0xFF); 0x... is hex. False, with why, if it isn't one.
bool EncodeValue(VType t, const std::string &text, uint8_t *out, std::string *why);

enum class Cmp
{
    Exact,          // = a
    Unknown,        // first scan only: everything (compare later)
    Changed,
    Unchanged,
    Increased,
    Decreased,
    IncreasedBy,    // went up by a
    DecreasedBy,    // went down by a
    Greater,        // > a
    Less,           // < a
    Between,        // a <= value <= b
    BitOn,          // next scans: a bit went from 0 to 1 (flags often share a byte)
    BitOff,         // ... from 1 to 0
};
const char *CmpName(Cmp c);

struct ScanRange
{
    uint32_t from, to;
};

class Scanner
{
public:
    static constexpr uint64_t kListMost = 100000;   // results listed one by one up to this many

    ~Scanner();

    void First(const Azahar &az, const std::vector<ScanRange> &ranges, VType type, bool aligned, Cmp cmp, double a, double b);
    void Next(const Azahar &az, Cmp cmp, double a, double b);
    void Reset();
    void Poll();                                // call every frame: finishes a scan that ended
    // Goes back to before the last next scan (one step: what it kept is a copy of the scan before).
    bool CanUndo() const { return m_haveUndo && !m_busy; }
    void Undo();

    bool Busy() const { return m_busy; }
    float Progress() const;
    bool Started() const { return m_round > 0; }
    int Round() const { return m_round; }
    uint64_t Count() const { return m_count; }
    VType Type() const { return m_type; }
    const std::string &Message() const { return m_message; }
    const std::vector<uint32_t> &Listed() const { return m_listed; }   // empty when Count() > kListMost
    bool LastValue(uint32_t va, double &out) const;                    // the value at the last scan

private:
    struct Block
    {
        uint32_t va = 0;
        std::vector<uint8_t> data;      // the memory at the last scan
        std::vector<uint64_t> bits;     // one bit per position still in the running
        uint64_t count = 0;
    };

    void Start(const Azahar &az, std::vector<ScanRange> ranges, Cmp cmp, double a, double b, bool first);
    void Work(const Azahar *az, std::vector<ScanRange> ranges, Cmp cmp, double a, double b, bool first);

    std::vector<Block> m_blocks;
    VType m_type = VType::U8;
    bool m_aligned = true;
    int m_round = 0;
    uint64_t m_count = 0;
    std::vector<uint32_t> m_listed;
    std::string m_message;

    // The scan before the last next scan, for Undo().
    bool m_haveUndo = false;
    std::vector<Block> m_undoBlocks;
    int m_undoRound = 0;
    uint64_t m_undoCount = 0;
    std::vector<uint32_t> m_undoListed;

    std::thread m_thread;
    std::atomic<bool> m_busy{false};
    std::atomic<bool> m_done{false};
    std::atomic<uint64_t> m_progressDone{0};
    std::atomic<uint64_t> m_progressTotal{1};
    // Results of the thread, taken over in Poll().
    std::vector<Block> m_newBlocks;
    std::string m_newMessage;
    bool m_newOk = false;
};
