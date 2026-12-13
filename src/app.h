// The app: a header with the connection, a side bar with the ways to find an address (Search
// memory, Compare saves, Browse memory, Find pointers, Guide), and the watch list under them,
// always in view.
#pragma once
#include "azahar.h"
#include "memsearch.h"
#include "pointers.h"
#include "saves.h"
#include "scanner.h"
#include "util.h"

#include "imgui.h"

#include <cstdint>
#include <future>
#include <map>
#include <string>
#include <vector>

struct Watch
{
    std::string name;
    uint32_t va = 0;                    // the address, or a pointer chain's base
    std::vector<uint32_t> offsets;      // a pointer chain's offsets (empty: a plain address)
    VType type = VType::U8;
    uint32_t at = 0;                    // where it is now (a chain's end)
    bool resolved = false;
    double last = 0;
    bool haveLast = false;
    uint64_t changedAt = 0;
    bool frozen = false;                // kept at frozenBytes: written back whenever the game changes it
    uint8_t frozenBytes[4] = {};

    bool IsChain() const { return !offsets.empty(); }
    PointerChain Chain() const { return PointerChain{va, offsets}; }
};

enum class Page
{
    Search,
    Saves,
    Memory,
    Pointers,
    Guide,
};

// For screenshots and tests (main's --shot): what to show once the game's memory is readable.
struct TestPlan
{
    bool active = false;
    int tab = 0;                        // 0 Search, 1 Search (the watch list is always shown), 2 Memory, 3 Saves, 4 Guide, 5 Pointers
    uint32_t memory = 0;                // an address to show in Browse memory
    bool scan = false;                  // run a first scan for scanValue
    VType scanType = VType::U32;
    double scanValue = 0;
    bool scanUnknown = false;           // --scan <type> unknown: a first scan for everything
    std::vector<std::pair<uint32_t, VType>> watches;
    std::vector<std::string> watchNames;          // --wname: the name of the watch before it
    std::string lineId, lineName, lineDesc, lineValue;   // fill the line maker in
    bool lineAtLeast = false;
    bool lineBit = false;               // --linebit: "has bit" (the value is the bit's number)
    int line = -1;                      // open the line maker for this watch
    int find = -1;                      // Compare saves: find this offset of the newer copy in memory
    std::string next;                   // --next: a next scan after the first (changed, unchanged, bitson, bitsoff, up, down)
    std::string findText;               // --findtext: Browse memory's find (text; --findmode 1 UTF-16, 2 hex bytes)
    int findMode = 0;
    uint32_t pointers = 0;              // Find pointers: scan for chains to this address
    int pointerLevels = 2;
    bool waitForGame = true;            // false: take the shot without a game (the empty states)
    struct Set
    {
        uint32_t va;
        VType type;
        std::string value;
    };
    std::vector<Set> sets;              // --set: values to write once the game is there
    std::vector<int> freeze;            // --freeze: watches to freeze
    int edit = -1;                      // --edit: open the value box of this watch
};

class App
{
public:
    void Frame();               // updates and draws one frame
    void Tick() { Update(); }   // updates without drawing (the window is minimized: frozen values still hold)
    TestPlan test;
    bool TestDone() const { return m_testFrames > 40; }
    std::string TestState() const
    {
        return m_az.StatusText() + " title " + TitleHex(m_az.TitleId()) + " started " + std::to_string(m_testStarted) +
               " frames " + std::to_string(m_testFrames);
    }

private:
    void Update();
    void RunTest();
    void Header();
    void Sidebar();
    void SearchPage();
    void SavesPage();
    void MemoryPage();
    void PointersPage();
    void GuidePage();
    void WatchPanel();
    void AddPopup();
    void LinePopup();
    void ConnectionNotice();

    void OpenLine(int watch);
    bool EditableValue(uint32_t va, VType t, bool have, double value, const ImVec4 &colour, const char *more = nullptr,
                       bool open = false);
    bool WriteValue(uint32_t va, VType t, const uint8_t *bytes);
    void Freeze(Watch &w, bool on);
    void Note(const std::string &text, bool bad);
    void AddWatch(uint32_t va, VType type, const std::string &name, const std::vector<uint32_t> &offsets = {});
    void LoadWatches();
    void SaveWatches();
    void ShowInMemory(uint32_t va);
    void StartFind();
    void PollFind();
    void FindPointersTo(uint32_t va, VType type);
    std::vector<ScanRange> Ranges() const;
    std::string GameName() const;

    Azahar m_az;
    Scanner m_scan;
    SaveWatcher m_saves;
    PointerScanner m_pointers;
    uint64_t m_title = ~0ull;
    Page m_page = Page::Search;
    float m_watchHeight = 0;            // the watch list's height (0 = not set yet)
    int m_testFrames = 0;
    bool m_testStarted = false;

    // Search
    int m_type = 0;
    bool m_aligned = true;
    bool m_rangeCode = true, m_rangeHeap = true, m_rangeLinear = true, m_rangeOther = false;
    int m_firstCmp = 0, m_nextCmp = 1;
    char m_valueA[64] = "", m_valueB[64] = "";
    std::string m_searchError;

    // Changing values: the value box open (its ImGui ID, 0: none), and what the last change did.
    unsigned int m_editId = 0;
    char m_editText[48] = "";
    bool m_editFocus = false;
    std::string m_note;
    bool m_noteBad = false;
    uint64_t m_noteAt = 0;
    bool m_testEdited = false;

    // Watch list
    std::vector<Watch> m_watches;
    char m_addAddress[32] = "", m_addName[64] = "";
    int m_addType = 0;
    bool m_addOpen = false;

    // Browse memory
    uint32_t m_viewAddr = 0x00100000;
    char m_viewText[32] = "00100000";
    int m_selected = -1;
    uint8_t m_viewPrev[256] = {};
    uint64_t m_viewChanged[256] = {};
    uint32_t m_viewPrevAddr = 0;
    // ... its find: text, UTF-16 text or hex bytes, run on a thread; the matches, and the one shown.
    int m_findMode = 0;
    char m_findText[128] = "";
    std::string m_findNote;
    std::vector<uint32_t> m_findHits;
    uint32_t m_findLength = 0;
    int m_findAt = -1;
    std::future<std::vector<uint32_t>> m_findJob;
    bool m_testNextDone = false;

    // Compare saves
    int m_file = 0, m_verA = -1, m_verB = -1;
    char m_folderText[520] = "";
    bool m_editFolder = false;
    std::map<uint32_t, SaveInMemory> m_found;   // file offset -> where it is in memory
    int m_foundFile = -1, m_foundVer = -1;

    // Find pointers
    char m_ptrTarget[32] = "";
    int m_ptrLevels = 1;                // index: 1 to 4 levels
    int m_ptrOffset = 2;                // index into the largest-offset choices
    int m_ptrType = 0;                  // the value's size (for showing it, and watching a chain)
    char m_ptrNewAddress[32] = "", m_ptrValue[32] = "";
    std::string m_ptrNote;              // what the last narrowing did

    // The definitions-line maker
    bool m_lineOpen = false;
    int m_lineWatch = -1;
    char m_lineId[48] = "", m_lineName[96] = "", m_lineDesc[192] = "", m_lineValue[32] = "";
    int m_linePoints = 10, m_lineCmp = 0;
};
