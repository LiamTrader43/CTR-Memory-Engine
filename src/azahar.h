// The running Azahar emulator (or another Citra-family emulator), read (and, when asked, written) from outside.
//
// Azahar keeps, for the running game, a page table: one pointer into its own memory for every
// 4 KB page of the 3DS's address space (null where nothing is mapped). Once that table is found,
// any 3DS address can be read: entry (address >> 12) gives the page, plus (address & 0xFFF).
// The table is found by its shape: entries 0x000-0x0FF (below 0x00100000) are empty, entry 0x100
// is the game's code (which Azahar loads into consecutive pages), and entry 0x8000 is the heap at
// 0x08000000. It moves between game starts, so it is looked for again when the game changes.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// A stretch of mapped 3DS memory whose pages also follow each other in Azahar's memory.
struct MemRun
{
    uint32_t va;        // 3DS address of the first byte
    uint32_t size;      // bytes, a multiple of 4 KB
    uint64_t host;      // Azahar's address of the first byte
};

enum class AzState
{
    NoEmulator,         // no Azahar running
    CantOpen,           // found, but Windows refused to let us read it
    NoGame,             // Azahar is running, no game's memory found (yet)
    Searching,          // looking for the game's page table
    Ready,              // the game's memory can be read
};

class Azahar
{
public:
    static constexpr uint32_t kPageSize = 0x1000;
    static constexpr uint32_t kPages = 0x40000;     // the table entries we use: addresses below 0x40000000

    Azahar() = default;
    ~Azahar();
    Azahar(const Azahar &) = delete;
    Azahar &operator=(const Azahar &) = delete;

    // Call often (every frame): finds the emulator and the game, keeps the page table current.
    // The slow search for the table runs on its own thread.
    void Update();

    AzState State() const { return m_state; }
    std::string StatusText() const;
    uint32_t Pid() const { return m_pid; }
    uint64_t TitleId() const { return m_titleId; }          // from the emulator's log; 0 if unknown
    std::string WindowTitle() const;                        // the emulator window's title (UTF-8)
    std::wstring UserDir() const { return m_userDir; }      // e.g. <exe dir>\user or %APPDATA%\Azahar
    std::wstring LogPath() const { return m_logPath; }      // the log the title ID is read from

    // Reads 3DS memory. Read() is true only if every byte was readable.
    bool Read(uint32_t va, void *out, size_t size) const;
    template <typename T> bool ReadValue(uint32_t va, T &out) const { return Read(va, &out, sizeof(T)); }
    // Reads [va, va + size). Unreadable pages read as zeros; pageOk (optional) gets one entry per
    // 4 KB page touched, 1 = read. Returns the number of bytes read.
    size_t ReadRange(uint32_t va, size_t size, uint8_t *out, std::vector<uint8_t> *pageOk) const;
    bool Mapped(uint32_t va) const;
    // Writes 3DS memory, as the game would: the emulator runs the game against the same memory. Only if
    // every page [va, va + size) touches is mapped (else nothing is written); false if Windows refused.
    bool Write(uint32_t va, const void *data, size_t size) const;
    // Windows let us write the emulator's memory (it may only let us read it).
    bool CanWrite() const { return m_canWrite; }
    // Mapped stretches of memory within [from, to).
    std::vector<MemRun> Runs(uint32_t from, uint32_t to) const;

    // The page tables the last search found (the first is used), and the one in use.
    const std::vector<uint64_t> &Candidates() const { return m_candidates; }
    uint64_t TableAddress() const { return m_tableAddr; }
    // A table's first kPages entries, read straight from the emulator (for checking candidates).
    bool ReadTableAt(uint64_t address, std::vector<uint64_t> &out) const;

private:
    void FindProcess();
    void Detach();
    void ReadLog();
    bool ReadTable();
    void StartSearch();
    uint64_t ChooseTable();
    std::shared_ptr<const std::vector<uint64_t>> Table() const;

    void *m_process = nullptr;       // HANDLE
    bool m_canWrite = false;         // opened for writing too
    uint32_t m_pid = 0;
    std::wstring m_exeName;          // lower case
    std::wstring m_userDir;
    std::wstring m_logPath;
    uint64_t m_logPos = 0;
    uint64_t m_titleId = 0;
    uint64_t m_logTitle = 0;         // the last title the log named
    uint64_t m_started = 0;          // when the emulator started (FILETIME ticks)
    uint64_t m_searchTitle = 0;      // the title a running search is for
    std::string m_windowTitle;
    AzState m_state = AzState::NoEmulator;

    uint64_t m_tableAddr = 0;        // Azahar's address of the page table
    mutable std::mutex m_tableMutex;
    std::shared_ptr<const std::vector<uint64_t>> m_table;   // a copy of its first kPages entries

    std::thread m_search;
    std::atomic<bool> m_searching{false};
    std::atomic<bool> m_searchDone{false};
    std::vector<uint64_t> m_candidates;     // written by the search thread before m_searchDone
    bool m_unsure = false;                  // two candidates looked like games

    uint64_t m_lastFind = 0, m_lastLog = 0, m_lastTable = 0, m_lastSearch = 0;
};
