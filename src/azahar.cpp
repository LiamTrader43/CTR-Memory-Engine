#include "azahar.h"
#include "util.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace
{
// Emulators that keep memory the same way (Azahar and the Citra family it comes from).
const wchar_t *const kExeNames[] = {
    L"azahar.exe", L"azahar-qt.exe", L"citra-qt.exe", L"citra.exe", L"lime3ds-gui.exe", L"lime3ds.exe", L"lime3ds-qt.exe",
};

constexpr uint64_t kChunk = 16ull << 20;           // how much of the emulator's memory to search at a time
constexpr uint64_t kTableBytes = 1ull << 23;       // the whole table: 1M entries of 8 bytes
constexpr uint64_t kFcramLeast = 64ull << 20;      // the emulated FCRAM is one big block

uint64_t Now() { return GetTickCount64(); }

bool ReadHost(HANDLE process, uint64_t address, void *out, size_t size)
{
    SIZE_T got = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address), out, size, &got) && got == size;
}

struct HostRegion
{
    uint64_t base, size;
};

std::vector<HostRegion> ReadableRegions(HANDLE process)
{
    std::vector<HostRegion> out;
    MEMORY_BASIC_INFORMATION mbi;
    uint64_t address = 0;
    while (VirtualQueryEx(process, reinterpret_cast<LPCVOID>(address), &mbi, sizeof(mbi)) == sizeof(mbi))
    {
        const DWORD protect = mbi.Protect & 0xFF;
        const bool readable = protect == PAGE_READONLY || protect == PAGE_READWRITE || protect == PAGE_WRITECOPY ||
                              protect == PAGE_EXECUTE_READ || protect == PAGE_EXECUTE_READWRITE ||
                              protect == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && readable && !(mbi.Protect & PAGE_GUARD) &&
            (mbi.Type == MEM_PRIVATE || mbi.Type == MEM_MAPPED))
            out.push_back({reinterpret_cast<uint64_t>(mbi.BaseAddress), static_cast<uint64_t>(mbi.RegionSize)});
        const uint64_t next = reinterpret_cast<uint64_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= address || next >= 0x7FFFFFFFFFFFull)
            break;
        address = next;
    }
    return out;
}

// Is a table at `table` (in the emulator's memory) the running game's? Entries 0x000-0x0FF empty,
// entry 0x100 = `code`, entry 0x8000 (the heap) mapped, both pointing into FCRAM.
bool LooksLikeTable(HANDLE process, uint64_t table, uint64_t code, const std::vector<HostRegion> &fcram)
{
    std::vector<uint64_t> low(0x101);
    if (!ReadHost(process, table, low.data(), low.size() * 8))
        return false;
    for (int i = 0; i < 0x100; i++)
        if (low[i] != 0)
            return false;
    if (low[0x100] != code)
        return false;
    uint64_t heap = 0;
    if (!ReadHost(process, table + 0x8000 * 8, &heap, 8) || heap == 0)
        return false;
    for (const HostRegion &r : fcram)
        if (heap >= r.base && heap < r.base + r.size)
            return true;
    return false;
}

// Looks through the emulator's memory for page tables shaped like a game's: their addresses.
std::vector<uint64_t> SearchTables(HANDLE process)
{
    const std::vector<HostRegion> regions = ReadableRegions(process);
    std::vector<HostRegion> fcram;
    for (const HostRegion &r : regions)
        if (r.size >= kFcramLeast)
            fcram.push_back(r);
    auto inFcram = [&](uint64_t p) {
        for (const HostRegion &r : fcram)
            if (p >= r.base && p < r.base + r.size)
                return true;
        return false;
    };

    std::vector<uint64_t> buffer(kChunk / 8 + 1);
    std::vector<uint64_t> tables;
    for (const HostRegion &r : regions)
    {
        if (r.size < kTableBytes)
            continue;
        for (uint64_t offset = 0; offset < r.size; offset += kChunk)
        {
            const uint64_t bytes = std::min<uint64_t>(kChunk + 8, r.size - offset) & ~7ull;
            if (bytes < 16 || !ReadHost(process, r.base + offset, buffer.data(), bytes))
                continue;
            const size_t count = bytes / 8;
            for (size_t i = 0; i + 1 < count; i++)
            {
                const uint64_t v = buffer[i];
                if (v == 0 || buffer[i + 1] != v + 0x1000 || (i > 0 && buffer[i - 1] != 0))
                    continue;
                const uint64_t entry = r.base + offset + i * 8;
                if (entry < r.base + 0x800 || !inFcram(v))
                    continue;
                if (LooksLikeTable(process, entry - 0x800, v, fcram))
                    tables.push_back(entry - 0x800);
            }
        }
    }
    return tables;
}

std::wstring Lower(std::wstring s)
{
    for (wchar_t &c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}
} // namespace

Azahar::~Azahar() { Detach(); }

std::string Azahar::StatusText() const
{
    switch (m_state)
    {
    case AzState::NoEmulator: return "Azahar isn't running. Start it and load your game.";
    case AzState::CantOpen: return "Found Azahar, but Windows wouldn't let this tool read it.";
    case AzState::NoGame: return "Azahar is running. Start a game in it.";
    case AzState::Searching: return "Looking for the game's memory...";
    case AzState::Ready:
        return m_unsure ? "Reading the game's memory (two possible games' memory were found; restart Azahar if values look wrong)."
                                 : "Reading the game's memory.";
    }
    return "";
}

std::string Azahar::WindowTitle() const { return m_windowTitle; }

void Azahar::FindProcess()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    std::wstring name;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && pid == 0; ok = Process32NextW(snap, &pe))
    {
        const std::wstring exe = Lower(pe.szExeFile);
        for (const wchar_t *candidate : kExeNames)
            if (exe == candidate)
            {
                pid = pe.th32ProcessID;
                name = exe;
                break;
            }
    }
    CloseHandle(snap);
    if (pid == 0)
    {
        m_state = AzState::NoEmulator;
        return;
    }

    // For writing too (changing values), else only for reading.
    constexpr DWORD kRead = PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE;
    HANDLE process = OpenProcess(kRead | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    m_canWrite = process != nullptr;
    if (!process)
        process = OpenProcess(kRead, FALSE, pid);
    if (!process)
    {
        m_state = AzState::CantOpen;
        return;
    }
    m_process = process;
    m_pid = pid;
    m_exeName = name;
    FILETIME created{}, exited{}, kernel{}, user{};
    m_started = GetProcessTimes(process, &created, &exited, &kernel, &user)
                    ? (static_cast<uint64_t>(created.dwHighDateTime) << 32 | created.dwLowDateTime)
                    : 0;

    // Its user folder: "user" next to the exe for a portable copy, else %APPDATA%\<emulator>.
    wchar_t path[MAX_PATH * 2];
    DWORD length = static_cast<DWORD>(std::size(path));
    fs::path exeDir;
    if (QueryFullProcessImageNameW(process, 0, path, &length))
        exeDir = fs::path(path).parent_path();
    std::wstring app = L"Azahar";
    if (name.rfind(L"citra", 0) == 0)
        app = L"Citra";
    else if (name.rfind(L"lime3ds", 0) == 0)
        app = L"Lime3DS";
    std::error_code ec;
    if (!exeDir.empty() && fs::is_directory(exeDir / L"user", ec))
        m_userDir = (exeDir / L"user").wstring();
    else
    {
        wchar_t appData[MAX_PATH * 2];
        const DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, static_cast<DWORD>(std::size(appData)));
        m_userDir = n ? (fs::path(appData) / app).wstring() : L"";
    }

    // Its log, which names the running game: the newest *_log.txt in <user>\log.
    m_logPath.clear();
    m_logPos = 0;
    fs::file_time_type newest{};
    for (const auto &e : fs::directory_iterator(fs::path(m_userDir) / L"log", ec))
    {
        const std::wstring file = Lower(e.path().filename().wstring());
        if (file.size() > 8 && file.compare(file.size() - 8, 8, L"_log.txt") == 0)
        {
            const auto t = e.last_write_time(ec);
            if (m_logPath.empty() || t > newest)
            {
                newest = t;
                m_logPath = e.path().wstring();
            }
        }
    }
    m_state = AzState::NoGame;
}

void Azahar::Detach()
{
    if (m_search.joinable())
        m_search.join();
    m_searching = false;
    m_searchDone = false;
    if (m_process)
        CloseHandle(static_cast<HANDLE>(m_process));
    m_process = nullptr;
    m_canWrite = false;
    m_pid = 0;
    m_titleId = 0;
    m_logTitle = 0;
    m_windowTitle.clear();
    m_tableAddr = 0;
    std::lock_guard<std::mutex> lock(m_tableMutex);
    m_table.reset();
}

// The running game's title ID. Azahar writes user\config\custom\<TitleID>.ini each time a game
// starts, so the newest one written since Azahar started is the running game's. Its log names the
// game too ("... config file for title <id>", "Program ID: <id>"), but the log is only written out
// now and then, so it's the fallback.
void Azahar::ReadLog()
{
    // The log: what it has gained since last time.
    if (!m_logPath.empty())
    {
        HANDLE file = CreateFileW(m_logPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE)
        {
            LARGE_INTEGER size{};
            GetFileSizeEx(file, &size);
            if (static_cast<uint64_t>(size.QuadPart) < m_logPos)
                m_logPos = 0;   // a new log
            const uint64_t todo = static_cast<uint64_t>(size.QuadPart) - m_logPos;
            if (todo > 0 && todo < (64u << 20))
            {
                std::string text(static_cast<size_t>(todo), '\0');
                LARGE_INTEGER at;
                at.QuadPart = static_cast<LONGLONG>(m_logPos);
                DWORD got = 0;
                if (SetFilePointerEx(file, at, nullptr, FILE_BEGIN) &&
                    ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr))
                {
                    text.resize(got);
                    const size_t lastLine = text.rfind('\n');
                    if (lastLine != std::string::npos)
                    {
                        text.resize(lastLine + 1);
                        m_logPos += text.size();
                        for (const char *key : {"Program ID: ", "config file for title "})
                        {
                            const std::string k = key;
                            for (size_t p = text.find(k); p != std::string::npos; p = text.find(k, p + 1))
                            {
                                const uint64_t id = std::strtoull(text.substr(p + k.size(), 16).c_str(), nullptr, 16);
                                if (id != 0)
                                    m_logTitle = id;
                            }
                        }
                    }
                }
            }
            CloseHandle(file);
        }
    }

    // The per-game settings file written at the game's start.
    uint64_t iniTitle = 0;
    int64_t newest = 0;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(fs::path(m_userDir) / L"config" / L"custom", ec))
    {
        const std::wstring name = e.path().filename().wstring();
        if (name.size() != 20 || Lower(name.substr(16)) != L".ini")
            continue;
        const int64_t t = e.last_write_time(ec).time_since_epoch().count();   // FILETIME ticks on Windows
        if (ec || t + 20000000 < static_cast<int64_t>(m_started) || t <= newest)
            continue;
        const uint64_t id = std::wcstoull(name.substr(0, 16).c_str(), nullptr, 16);
        if (id)
        {
            iniTitle = id;
            newest = t;
        }
    }

    const uint64_t id = iniTitle ? iniTitle : m_logTitle;
    if (id != 0 && id != m_titleId)
    {
        m_titleId = id;
        m_tableAddr = 0;    // a new game: its page table is somewhere else
        m_lastSearch = 0;
        std::lock_guard<std::mutex> lock(m_tableMutex);
        m_table.reset();
    }
}

namespace
{
struct WindowSearch
{
    DWORD pid;
    std::wstring title;
};

BOOL CALLBACK FindWindowOf(HWND hwnd, LPARAM param)
{
    auto *search = reinterpret_cast<WindowSearch *>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search->pid || !IsWindowVisible(hwnd))
        return TRUE;
    wchar_t text[512];
    const int n = GetWindowTextW(hwnd, text, static_cast<int>(std::size(text)));
    if (n > static_cast<int>(search->title.size()))
        search->title.assign(text, n);
    return TRUE;
}
} // namespace

bool Azahar::ReadTable()
{
    auto table = std::make_shared<std::vector<uint64_t>>(kPages);
    if (!ReadHost(static_cast<HANDLE>(m_process), m_tableAddr, table->data(), kPages * 8))
        return false;
    for (int i = 0; i < 0x100; i++)
        if ((*table)[i] != 0)
            return false;
    if ((*table)[0x100] == 0)
        return false;
    std::lock_guard<std::mutex> lock(m_tableMutex);
    m_table = std::move(table);
    return true;
}

void Azahar::StartSearch()
{
    if (m_search.joinable())
        m_search.join();
    m_searching = true;
    m_searchDone = false;
    m_searchTitle = m_titleId;
    HANDLE process = static_cast<HANDLE>(m_process);
    m_search = std::thread([this, process] {
        m_candidates = SearchTables(process);
        m_searchDone = true;
    });
}

void Azahar::Update()
{
    const uint64_t now = Now();
    if (!m_process)
    {
        if (now - m_lastFind >= 1000 || m_lastFind == 0)
        {
            m_lastFind = now;
            FindProcess();
        }
        if (!m_process)
            return;
    }
    if (WaitForSingleObject(static_cast<HANDLE>(m_process), 0) != WAIT_TIMEOUT)
    {
        Detach();
        m_state = AzState::NoEmulator;
        return;
    }
    if (now - m_lastLog >= 1000)
    {
        m_lastLog = now;
        ReadLog();
        WindowSearch search{m_pid, L""};
        EnumWindows(FindWindowOf, reinterpret_cast<LPARAM>(&search));
        m_windowTitle = Utf8(search.title);
    }
    if (m_searchDone)
    {
        m_search.join();
        m_searchDone = false;
        m_searching = false;
        m_lastSearch = now;
        // (Nothing if the game changed while it searched.)
        m_tableAddr = m_searchTitle == m_titleId ? ChooseTable() : 0;
        if (m_tableAddr && !ReadTable())
            m_tableAddr = 0;
    }
    if (m_tableAddr && now - m_lastTable >= 500)
    {
        m_lastTable = now;
        if (!ReadTable())
        {
            m_tableAddr = 0;    // the game stopped, or another one started
            std::lock_guard<std::mutex> lock(m_tableMutex);
            m_table.reset();
        }
    }
    if (!m_tableAddr && !m_searching && now - m_lastSearch >= 3000)
        StartSearch();
    m_state = m_tableAddr ? AzState::Ready : m_searching ? AzState::Searching : AzState::NoGame;
}

std::shared_ptr<const std::vector<uint64_t>> Azahar::Table() const
{
    std::lock_guard<std::mutex> lock(m_tableMutex);
    return m_table;
}

size_t Azahar::ReadRange(uint32_t va, size_t size, uint8_t *out, std::vector<uint8_t> *pageOk) const
{
    const auto table = Table();
    const uint64_t end = static_cast<uint64_t>(va) + size;
    const uint32_t firstPage = va >> 12;
    const uint32_t pageCount = size ? static_cast<uint32_t>(((end - 1) >> 12) - firstPage + 1) : 0;
    if (pageOk)
        pageOk->assign(pageCount, 0);
    std::memset(out, 0, size);
    if (!table || !m_process || size == 0)
        return 0;

    size_t done = 0;
    uint64_t at = va;
    while (at < end)
    {
        const uint32_t page = static_cast<uint32_t>(at >> 12);
        const uint64_t host = page < kPages ? (*table)[page] : 0;
        uint64_t stop = std::min<uint64_t>(end, (static_cast<uint64_t>(page) + 1) << 12);
        if (host == 0)
        {
            at = stop;
            continue;
        }
        // Take in the following pages while they follow on in the emulator's memory too.
        uint32_t lastPage = page;
        while (stop < end && lastPage + 1 < kPages && (*table)[lastPage + 1] == (*table)[lastPage] + 0x1000)
        {
            lastPage++;
            stop = std::min<uint64_t>(end, (static_cast<uint64_t>(lastPage) + 1) << 12);
        }
        const uint64_t from = host + (at & 0xFFF);
        uint8_t *dest = out + (at - va);
        if (ReadHost(static_cast<HANDLE>(m_process), from, dest, static_cast<size_t>(stop - at)))
        {
            done += static_cast<size_t>(stop - at);
            if (pageOk)
                for (uint32_t p = page; p <= lastPage; p++)
                    (*pageOk)[p - firstPage] = 1;
        }
        else
        {
            // One page at a time, so one bad page doesn't lose the rest.
            for (uint32_t p = page; p <= lastPage; p++)
            {
                const uint64_t a = std::max<uint64_t>(at, static_cast<uint64_t>(p) << 12);
                const uint64_t b = std::min<uint64_t>(stop, (static_cast<uint64_t>(p) + 1) << 12);
                if (ReadHost(static_cast<HANDLE>(m_process), (*table)[p] + (a & 0xFFF), out + (a - va), static_cast<size_t>(b - a)))
                {
                    done += static_cast<size_t>(b - a);
                    if (pageOk)
                        (*pageOk)[p - firstPage] = 1;
                }
                else
                    std::memset(out + (a - va), 0, static_cast<size_t>(b - a));
            }
        }
        at = stop;
    }
    return done;
}

bool Azahar::Read(uint32_t va, void *out, size_t size) const
{
    return ReadRange(va, size, static_cast<uint8_t *>(out), nullptr) == size;
}

bool Azahar::Write(uint32_t va, const void *data, size_t size) const
{
    const auto table = Table();
    const uint64_t end = static_cast<uint64_t>(va) + size;
    if (!table || !m_process || !m_canWrite || size == 0 || end > static_cast<uint64_t>(kPages) << 12)
        return false;
    for (uint64_t p = va >> 12; p <= (end - 1) >> 12; p++)
        if ((*table)[p] == 0)
            return false;
    const uint8_t *from = static_cast<const uint8_t *>(data);
    for (uint64_t at = va; at < end;)
    {
        // A page at a time: pages that follow each other in the game's memory needn't in the emulator's.
        const uint64_t stop = std::min<uint64_t>(end, ((at >> 12) + 1) << 12);
        const uint64_t host = (*table)[at >> 12] + (at & 0xFFF);
        SIZE_T put = 0;
        if (!WriteProcessMemory(static_cast<HANDLE>(m_process), reinterpret_cast<LPVOID>(host), from + (at - va),
                                static_cast<SIZE_T>(stop - at), &put) ||
            put != stop - at)
            return false;
        at = stop;
    }
    return true;
}

bool Azahar::Mapped(uint32_t va) const
{
    const auto table = Table();
    return table && (va >> 12) < kPages && (*table)[va >> 12] != 0;
}

std::vector<MemRun> Azahar::Runs(uint32_t from, uint32_t to) const
{
    std::vector<MemRun> runs;
    const auto table = Table();
    if (!table)
        return runs;
    const uint32_t first = from >> 12;
    const uint32_t last = std::min<uint32_t>(kPages, (static_cast<uint64_t>(to) + 0xFFF) >> 12);
    for (uint32_t p = first; p < last; p++)
    {
        const uint64_t host = (*table)[p];
        if (host == 0)
            continue;
        if (!runs.empty() && runs.back().va + runs.back().size == (p << 12) &&
            runs.back().host + runs.back().size == host)
            runs.back().size += kPageSize;
        else
            runs.push_back({p << 12, kPageSize, host});
    }
    return runs;
}

bool Azahar::ReadTableAt(uint64_t address, std::vector<uint64_t> &out) const
{
    out.assign(kPages, 0);
    return m_process && ReadHost(static_cast<HANDLE>(m_process), address, out.data(), kPages * 8);
}

// Of the tables found, the game's. Other programs the emulator runs can have tables of the same
// shape (seen with New Super Mario Bros. 2: one with a heap but no linear memory), but a game
// keeps most of its data in linear memory (0x14000000 or 0x30000000), so the table mapping the
// most of it wins. m_unsure if a second one maps a fair share too.
uint64_t Azahar::ChooseTable()
{
    m_unsure = false;
    if (m_candidates.size() <= 1)
        return m_candidates.empty() ? 0 : m_candidates.front();
    std::vector<uint64_t> t;
    uint64_t best = 0;
    int bestScore = -1, secondScore = -1;
    for (uint64_t c : m_candidates)
    {
        if (!ReadTableAt(c, t))
            continue;
        int linear = 0;
        for (uint32_t i = 0x14000; i < 0x1C000; i++)
            linear += t[i] != 0;
        for (uint32_t i = 0x30000; i < 0x38000; i++)
            linear += t[i] != 0;
        if (linear > bestScore)
        {
            secondScore = bestScore;
            bestScore = linear;
            best = c;
        }
        else if (linear > secondScore)
            secondScore = linear;
    }
    m_unsure = secondScore > 0 && secondScore * 4 > bestScore;
    return best;
}
