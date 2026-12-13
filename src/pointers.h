// Finding pointer chains to an address: things the game creates while it runs move every time it
// starts, but a chain of pointers from the game's static data (which never moves) finds them again:
// [[base] + o1] + o2 ... = the address.
//
// The scan reads the game's memory once, lists every 4-byte value that points into it, and works
// backwards from the address: which locations hold a value up to `maxOffset` below it, which hold a
// value up to `maxOffset` below those, and so on, up to `maxLevels`. A location in the static data
// (0x00100000-0x08000000) ends a chain. Runs on its own thread.
#pragma once
#include "azahar.h"
#include "scanner.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

struct PointerChain
{
    uint32_t base = 0;                  // a static address holding the first pointer
    std::vector<uint32_t> offsets;      // added after each pointer, in order
};

// Follows a chain in the game's memory now. False if a pointer on the way can't be read.
bool ResolveChain(const Azahar &az, const PointerChain &chain, uint32_t &address);
// "[[0x006673C8] + 0x10] + 0x1E70"
std::string FormatChain(const PointerChain &chain);
// The same as written in a watch list file: "0x006673C8>0x10>0x1E70".
std::string ChainToken(const PointerChain &chain);
bool ParseChainToken(const std::string &token, PointerChain &chain);
// The condition for a definitions line: "I:0xX006673c8_I:0xX000010_0xH001e70".
std::string ChainCondition(const PointerChain &chain, VType type);
// The same with rcheevos' size prefix given ("0xH", "0xP" for bit 3...) and `extra` added to the last offset.
std::string ChainCondition(const PointerChain &chain, const char *size, uint32_t extra);

class PointerScanner
{
public:
    static constexpr size_t kMostResults = 5000;

    ~PointerScanner();
    void Start(const Azahar &az, uint32_t target, int maxLevels, uint32_t maxOffset);
    void Poll();                                    // call every frame: takes a finished scan's results
    bool Busy() const { return m_busy; }
    float Progress() const;
    const char *Stage() const;

    bool Done() const { return m_done; }            // a scan has finished (results may be empty)
    uint32_t Target() const { return m_target; }
    const std::vector<PointerChain> &Results() const { return m_results; }
    bool Capped() const { return m_capped; }        // more were found than are kept
    const std::string &Message() const { return m_message; }

    // Narrowing down, e.g. after restarting the game: keep the chains that now lead to `address`,
    // or that now read `value`. Returns how many are left.
    size_t KeepLeadingTo(const Azahar &az, uint32_t address);
    size_t KeepReading(const Azahar &az, VType type, double value);
    void Clear();

private:
    void Work(const Azahar *az, uint32_t target, int maxLevels, uint32_t maxOffset);

    std::thread m_thread;
    std::atomic<bool> m_busy{false}, m_finished{false};
    std::atomic<int> m_stage{0};
    std::atomic<uint64_t> m_progressDone{0}, m_progressTotal{1};
    bool m_done = false, m_capped = false, m_newCapped = false;
    uint32_t m_target = 0;
    std::vector<PointerChain> m_results, m_newResults;
    std::string m_message, m_newMessage;
};
