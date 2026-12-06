// The app: one window with tabs (Search, Watch, Memory, Save files, Help).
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

struct ImFont;

struct Watch
{
    std::string name;
    uint32_t va = 0;
    VType type = VType::U8;
    double last = 0;
    bool haveLast = false;
    uint64_t changedAt = 0;
};

// For screenshots and tests (main's --shot): what to show once the game's memory is readable.
struct TestPlan
{
    bool active = false;
    int tab = 0;                        // 0 Search, 1 Watch list, 2 Memory, 3 Save files, 4 Help
    uint32_t memory = 0;                // an address to show in the Memory tab
    bool scan = false;                  // run a first scan for scanValue
    VType scanType = VType::U32;
    double scanValue = 0;
    std::vector<std::pair<uint32_t, VType>> watches;
    int line = -1;                      // open the line maker for this watch
    int find = -1;                      // Save files: find this offset of the newer copy in memory
};

class App
{
public:
    void Frame();               // updates and draws one frame
    ImFont *mono = nullptr;     // set by main(): a fixed-width font for hex
    TestPlan test;
    bool TestDone() const { return m_testFrames > 40; }
    std::string TestState() const
    {
        return Utf8(m_az.UserDir()) + " log " + Utf8(m_az.LogPath()) + " " + m_az.StatusText() + " title " + std::to_string(m_az.TitleId()) + " / " + std::to_string(m_title) +
               " started " + std::to_string(m_testStarted) + " frames " + std::to_string(m_testFrames);
    }

private:
    void RunTest();
    int m_testFrames = 0;
    bool m_testStarted = false;

    void Update();
    void StatusBar();
    void SearchTab();
    void WatchTab();
    void MemoryTab();
    void SavesTab();
    void HelpTab();
    void LinePopup();
    void OpenLine(int watch);

    void AddWatch(uint32_t va, VType type, const std::string &name);
    void LoadWatches();
    void SaveWatches();
    void ShowInMemory(uint32_t va);
    std::vector<ScanRange> Ranges() const;

    Azahar m_az;
    Scanner m_scan;
    SaveWatcher m_saves;
    uint64_t m_title = ~0ull;

    // Search
    int m_type = 0;
    bool m_aligned = true;
    bool m_rangeCode = true, m_rangeHeap = true, m_rangeLinear = true, m_rangeOther = false;
    int m_firstCmp = 0, m_nextCmp = 1;
    char m_valueA[64] = "", m_valueB[64] = "";
    std::string m_searchError;

    // Watch
    std::vector<Watch> m_watches;
    char m_addAddress[32] = "", m_addName[64] = "";
    int m_addType = 0;

    // Memory
    uint32_t m_viewAddr = 0x00100000;
    char m_viewText[32] = "00100000";
    int m_selected = -1;
    uint8_t m_viewPrev[256] = {};
    uint64_t m_viewChanged[256] = {};
    uint32_t m_viewPrevAddr = 0;
    int m_requestTab = -1;          // a tab to switch to on the next frame

    // Save files
    int m_file = 0, m_verA = -1, m_verB = -1;
    char m_folderText[520] = "";
    std::map<uint32_t, SaveInMemory> m_found;   // file offset -> where it is in memory
    int m_foundFile = -1, m_foundVer = -1;

    // The definitions-line maker
    bool m_lineOpen = false;
    int m_lineWatch = -1;
    char m_lineId[48] = "", m_lineName[96] = "", m_lineDesc[192] = "", m_lineValue[32] = "";
    int m_linePoints = 10, m_lineCmp = 0;
};
