// The app: a header with the connection, a side bar with the ways to find an address (Search
// memory, Compare saves, Browse memory, Guide), and the watch list under them, always in view.
#pragma once
#include "azahar.h"
#include "memsearch.h"
#include "saves.h"
#include "scanner.h"
#include "util.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct Watch
{
    std::string name;
    uint32_t va = 0;
    VType type = VType::U8;
    double last = 0;
    bool haveLast = false;
    uint64_t changedAt = 0;
};

enum class Page
{
    Search,
    Saves,
    Memory,
    Guide,
};

// For screenshots and tests (main's --shot): what to show once the game's memory is readable.
struct TestPlan
{
    bool active = false;
    int tab = 0;                        // 0 Search, 1 Search (the watch list is always shown), 2 Memory, 3 Saves, 4 Guide
    uint32_t memory = 0;                // an address to show in Browse memory
    bool scan = false;                  // run a first scan for scanValue
    VType scanType = VType::U32;
    double scanValue = 0;
    std::vector<std::pair<uint32_t, VType>> watches;
    std::vector<std::string> watchNames;          // --wname: the name of the watch before it
    std::string lineId, lineName, lineDesc, lineValue;   // fill the line maker in
    bool lineAtLeast = false;
    int line = -1;                      // open the line maker for this watch
    int find = -1;                      // Compare saves: find this offset of the newer copy in memory
    bool waitForGame = true;            // false: take the shot without a game (the empty states)
};

class App
{
public:
    void Frame();               // updates and draws one frame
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
    void GuidePage();
    void WatchPanel();
    void AddPopup();
    void LinePopup();
    void ConnectionNotice();

    void OpenLine(int watch);
    void AddWatch(uint32_t va, VType type, const std::string &name);
    void LoadWatches();
    void SaveWatches();
    void ShowInMemory(uint32_t va);
    std::vector<ScanRange> Ranges() const;
    std::string GameName() const;

    Azahar m_az;
    Scanner m_scan;
    SaveWatcher m_saves;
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

    // Compare saves
    int m_file = 0, m_verA = -1, m_verB = -1;
    char m_folderText[520] = "";
    bool m_editFolder = false;
    std::map<uint32_t, SaveInMemory> m_found;   // file offset -> where it is in memory
    int m_foundFile = -1, m_foundVer = -1;

    // The definitions-line maker
    bool m_lineOpen = false;
    int m_lineWatch = -1;
    char m_lineId[48] = "", m_lineName[96] = "", m_lineDesc[192] = "", m_lineValue[32] = "";
    int m_linePoints = 10, m_lineCmp = 0;
};
