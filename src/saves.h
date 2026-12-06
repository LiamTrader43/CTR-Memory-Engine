// Save files: the game's save folder in the emulator, watched while the tool runs. Every time a
// file there changes (the game saved), a copy is kept, in memory and in history\<TitleID>\ next to
// the program, so versions can be compared later, even after closing the tool.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct SaveVersion
{
    std::string when;               // "2026-12-05 14:30:12"
    std::vector<uint8_t> data;
};

struct SaveFileHistory
{
    std::wstring rel;               // path inside the save folder, e.g. 00000001\save00.bin
    std::vector<SaveVersion> versions;
    uint64_t seenSize = 0;
    int64_t seenTime = 0;
};

class SaveWatcher
{
public:
    // Finds this game's save folder in the emulator's user folder and loads the copies kept so far.
    void SetGame(uint64_t titleId, const std::wstring &userDir);
    void SetFolder(const std::wstring &folder);    // a folder picked by hand instead
    void Poll();                                   // call often; looks at the folder once a second

    uint64_t TitleId() const { return m_titleId; }
    const std::wstring &Folder() const { return m_folder; }
    bool FolderFound() const { return m_found; }
    std::vector<SaveFileHistory> &Files() { return m_files; }
    const std::string &Message() const { return m_message; }

private:
    void LoadHistory();
    std::wstring HistoryDir() const;
    SaveFileHistory &FileFor(const std::wstring &rel);

    uint64_t m_titleId = 0;
    std::wstring m_folder;
    bool m_found = false;
    std::vector<SaveFileHistory> m_files;
    std::string m_message;
    uint64_t m_lastPoll = 0;
};

// The offsets where two versions of a file differ (bytes past the end of the shorter one count).
std::vector<uint32_t> DiffBytes(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b);
