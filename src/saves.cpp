#include "saves.h"
#include "util.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace
{
std::wstring LowerW(std::wstring s)
{
    for (wchar_t &c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}

// The child folder of `dir` whose name matches `name` ignoring case, or an empty path.
fs::path ChildNoCase(const fs::path &dir, const std::wstring &name)
{
    std::error_code ec;
    const std::wstring want = LowerW(name);
    for (const auto &e : fs::directory_iterator(dir, ec))
        if (e.is_directory(ec) && LowerW(e.path().filename().wstring()) == want)
            return e.path();
    return {};
}

// <user>\sdmc\Nintendo 3DS\<id0>\<id1>\title\<high>\<low>\data: where Azahar keeps a game's save
// (installed games and game cards alike).
fs::path FindSaveFolder(const std::wstring &userDir, uint64_t titleId)
{
    if (userDir.empty() || titleId == 0)
        return {};
    wchar_t high[16], low[16];
    swprintf(high, 16, L"%08x", static_cast<unsigned>(titleId >> 32));
    swprintf(low, 16, L"%08x", static_cast<unsigned>(titleId & 0xFFFFFFFF));
    std::error_code ec;
    const fs::path root = fs::path(userDir) / L"sdmc" / L"Nintendo 3DS";
    for (const auto &id0 : fs::directory_iterator(root, ec))
    {
        if (!id0.is_directory(ec))
            continue;
        for (const auto &id1 : fs::directory_iterator(id0.path(), ec))
        {
            if (!id1.is_directory(ec))
                continue;
            fs::path p = ChildNoCase(id1.path() / L"title", high);
            if (p.empty())
                continue;
            p = ChildNoCase(p, low);
            if (p.empty())
                continue;
            p = ChildNoCase(p, L"data");
            if (!p.empty())
                return p;
        }
    }
    return {};
}

std::string Stamp(bool forFile)
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[32];
    strftime(b, sizeof(b), forFile ? "%Y-%m-%d_%H-%M-%S" : "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

bool ReadWhole(const fs::path &path, std::vector<uint8_t> &out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size < 0 || size > (256 << 20))
        return false;
    f.seekg(0);
    out.resize(static_cast<size_t>(size));
    f.read(reinterpret_cast<char *>(out.data()), size);
    return static_cast<bool>(f) || size == 0;
}

// A file's path inside the save folder, as one folder name for the history ("\" -> "__").
std::wstring Flat(const std::wstring &rel)
{
    std::wstring out;
    for (wchar_t c : rel)
    {
        if (c == L'\\' || c == L'/')
            out += L"__";
        else
            out += c;
    }
    return out;
}

std::wstring Unflat(const std::wstring &flat)
{
    std::wstring out;
    for (size_t i = 0; i < flat.size(); i++)
    {
        if (flat[i] == L'_' && i + 1 < flat.size() && flat[i + 1] == L'_')
        {
            out += L'\\';
            i++;
        }
        else
            out += flat[i];
    }
    return out;
}
} // namespace

std::wstring SaveWatcher::HistoryDir() const
{
    return (fs::path(ProgramDir()) / L"history" / Wide(TitleHex(m_titleId))).wstring();
}

SaveFileHistory &SaveWatcher::FileFor(const std::wstring &rel)
{
    for (SaveFileHistory &f : m_files)
        if (LowerW(f.rel) == LowerW(rel))
            return f;
    m_files.push_back({});
    m_files.back().rel = rel;
    std::sort(m_files.begin(), m_files.end(), [](const SaveFileHistory &a, const SaveFileHistory &b) { return a.rel < b.rel; });
    for (SaveFileHistory &f : m_files)
        if (f.rel == rel)
            return f;
    return m_files.back();
}

void SaveWatcher::SetGame(uint64_t titleId, const std::wstring &userDir)
{
    m_titleId = titleId;
    m_files.clear();
    const fs::path folder = FindSaveFolder(userDir, titleId);
    m_folder = folder.wstring();
    m_found = !folder.empty();
    m_message = m_found ? "" : "No save folder for this game yet: save in the game once, or type the folder in.";
    LoadHistory();
    m_lastPoll = 0;
}

void SaveWatcher::SetFolder(const std::wstring &folder)
{
    std::error_code ec;
    m_folder = folder;
    m_found = fs::is_directory(folder, ec);
    m_message = m_found ? "" : "That folder doesn't exist.";
    m_lastPoll = 0;
}

void SaveWatcher::LoadHistory()
{
    std::error_code ec;
    for (const auto &dir : fs::directory_iterator(HistoryDir(), ec))
    {
        if (!dir.is_directory(ec))
            continue;
        std::vector<fs::path> copies;
        for (const auto &e : fs::directory_iterator(dir.path(), ec))
            if (e.is_regular_file(ec) && e.path().extension() == L".bin")
                copies.push_back(e.path());
        std::sort(copies.begin(), copies.end());
        if (copies.empty())
            continue;
        SaveFileHistory &file = FileFor(Unflat(dir.path().filename().wstring()));
        for (const fs::path &p : copies)
        {
            SaveVersion v;
            if (!ReadWhole(p, v.data))
                continue;
            std::string name = Utf8(p.stem().wstring());     // 2026-12-05_14-30-12[_2]
            if (name.size() >= 19)
            {
                name[10] = ' ';
                name[13] = ':';
                name[16] = ':';
            }
            v.when = name;
            file.versions.push_back(std::move(v));
        }
    }
}

void SaveWatcher::Poll()
{
    const uint64_t now = GetTickCount64();
    if (!m_found || now - m_lastPoll < 1000)
        return;
    m_lastPoll = now;
    std::error_code ec;
    const fs::path root(m_folder);
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (!it->is_regular_file(ec))
            continue;
        const uint64_t size = it->file_size(ec);
        const int64_t time = it->last_write_time(ec).time_since_epoch().count();
        const std::wstring rel = fs::relative(it->path(), root, ec).wstring();
        SaveFileHistory &file = FileFor(rel);
        if (file.seenSize == size && file.seenTime == time && !file.versions.empty())
            continue;
        SaveVersion v;
        if (!ReadWhole(it->path(), v.data) || v.data.size() != size)
            continue;       // being written: try again next time
        file.seenSize = size;
        file.seenTime = time;
        if (!file.versions.empty() && file.versions.back().data == v.data)
            continue;
        v.when = Stamp(false);
        // Keep it on disk too.
        const fs::path dir = fs::path(HistoryDir()) / Flat(rel);
        fs::create_directories(dir, ec);
        std::wstring name = Wide(Stamp(true));
        fs::path out = dir / (name + L".bin");
        for (int n = 2; fs::exists(out, ec); n++)
            out = dir / (name + L"_" + std::to_wstring(n) + L".bin");
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(v.data.data()), static_cast<std::streamsize>(v.data.size()));
        file.versions.push_back(std::move(v));
    }
}

std::vector<uint32_t> DiffBytes(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    std::vector<uint32_t> out;
    const size_t n = std::max(a.size(), b.size());
    for (size_t i = 0; i < n; i++)
    {
        const int x = i < a.size() ? a[i] : -1;
        const int y = i < b.size() ? b[i] : -1;
        if (x != y)
            out.push_back(static_cast<uint32_t>(i));
    }
    return out;
}
