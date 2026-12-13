#include "app.h"
#include "ui.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using Ui::Em;

namespace
{
const VType kTypes[] = {VType::U8, VType::U16, VType::U32, VType::S8, VType::S16, VType::S32, VType::F32};
const char *const kTypeNames[] = {"1 byte", "2 bytes", "4 bytes", "1 byte, signed", "2 bytes, signed", "4 bytes, signed",
                                  "Float"};
constexpr int kTypeCount = 7;
// Browse memory's side panel: each size once (a signed reading is in the tooltip).
const VType kInspect[] = {VType::U8, VType::U16, VType::U32, VType::F32};
const char *const kInspectNames[] = {"1 byte", "2 bytes", "4 bytes", "Float"};
const char *const kFindModes[] = {"Text", "Text (UTF-16)", "Hex bytes"};

int TypeIndex(VType t)
{
    for (int i = 0; i < kTypeCount; i++)
        if (kTypes[i] == t)
            return i;
    return 0;
}
const Cmp kFirstCmps[] = {Cmp::Exact, Cmp::Unknown, Cmp::Greater, Cmp::Less, Cmp::Between};
const Cmp kNextCmps[] = {Cmp::Exact,     Cmp::Changed,     Cmp::Unchanged,   Cmp::BitOn,   Cmp::BitOff, Cmp::Increased,
                         Cmp::Decreased, Cmp::IncreasedBy, Cmp::DecreasedBy, Cmp::Greater, Cmp::Less,   Cmp::Between};
constexpr int kNextCount = 12;
constexpr uint64_t kFlashMs = 1500;     // how long a change stays lit

bool NeedsA(Cmp c)
{
    return c == Cmp::Exact || c == Cmp::IncreasedBy || c == Cmp::DecreasedBy || c == Cmp::Greater || c == Cmp::Less ||
           c == Cmp::Between;
}

const char *TypeToken(VType t)
{
    switch (t)
    {
    case VType::U8: return "u8";
    case VType::U16: return "u16";
    case VType::U32: return "u32";
    case VType::F32: return "f32";
    case VType::S8: return "s8";
    case VType::S16: return "s16";
    case VType::S32: return "s32";
    }
    return "u8";
}

uint64_t Ms() { return GetTickCount64(); }

bool ReadTyped(const Azahar &az, uint32_t va, VType t, double &out)
{
    uint8_t b[4];
    if (!az.Read(va, b, VSize(t)))
        return false;
    out = Decode(t, b);
    return true;
}

std::string HexOf(VType t, double v)
{
    char b[24];
    if (t == VType::F32)
    {
        const float f = static_cast<float>(v);
        uint32_t raw;
        std::memcpy(&raw, &f, 4);
        snprintf(b, sizeof(b), "0x%08X", raw);
    }
    else
        snprintf(b, sizeof(b), VSize(t) == 1 ? "0x%02llX" : VSize(t) == 2 ? "0x%04llX" : "0x%08llX",
                 static_cast<unsigned long long>(static_cast<int64_t>(v)) & (VSize(t) == 1 ? 0xFFull : VSize(t) == 2 ? 0xFFFFull : 0xFFFFFFFFull));
    return b;
}

// The value's raw bits (a signed value's as stored).
uint64_t RawOf(VType t, double v)
{
    return static_cast<uint64_t>(static_cast<int64_t>(v)) & (VSize(t) == 1 ? 0xFFull : VSize(t) == 2 ? 0xFFFFull : 0xFFFFFFFFull);
}

// The bits that changed from a to b, shortly: "3 on, 0 off" (at most four, then "...").
std::string BitsChanged(uint64_t a, uint64_t b, int bits)
{
    std::string s;
    int shown = 0;
    for (int bit = 0; bit < bits; bit++)
    {
        const int was = (a >> bit) & 1, now = (b >> bit) & 1;
        if (was == now)
            continue;
        if (++shown > 4)
            return s + ", ...";
        if (!s.empty())
            s += ", ";
        s += std::to_string(bit) + (now ? " on" : " off");
    }
    return s;
}

// The bytes to look for: text as UTF-8 (plain ASCII for most games), as UTF-16, or hex digits in pairs
// (spaces allowed). Empty if it isn't one.
std::vector<uint8_t> FindPattern(int mode, const char *text)
{
    std::vector<uint8_t> out;
    if (mode == 0)
        out.assign(text, text + std::strlen(text));
    else if (mode == 1)
    {
        for (wchar_t c : Wide(text))
            out.push_back(static_cast<uint8_t>(c)), out.push_back(static_cast<uint8_t>(c >> 8));
    }
    else
    {
        std::string digits;
        for (const char *p = text; *p; p++)
            if (std::isxdigit(static_cast<unsigned char>(*p)))
                digits += *p;
            else if (*p != ' ' && *p != ',' && *p != '-')
                return {};
        if (digits.size() % 2)
            return {};
        for (size_t i = 0; i < digits.size(); i += 2)
            out.push_back(static_cast<uint8_t>(std::stoul(digits.substr(i, 2), nullptr, 16)));
    }
    return out;
}

// "bit 3 on, bit 0 off" for a byte that went from a to b.
std::string BitChanges(int a, int b)
{
    if (a < 0 || b < 0)
        return a < 0 ? "new byte (the file got longer)" : "gone (the file got shorter)";
    std::string s;
    for (int bit = 0; bit < 8; bit++)
    {
        const int was = (a >> bit) & 1, now = (b >> bit) & 1;
        if (was == now)
            continue;
        if (!s.empty())
            s += ", ";
        s += "bit " + std::to_string(bit) + (now ? " on" : " off");
    }
    return s;
}

// An ID for a definitions line from a name: letters and digits, upper case, "_" between words.
std::string IdFrom(const std::string &name)
{
    std::string id;
    for (char c : name)
    {
        if (std::isalnum(static_cast<unsigned char>(c)))
            id += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        else if (!id.empty() && id.back() != '_')
            id += '_';
        if (id.size() >= 31)
            break;
    }
    while (!id.empty() && id.back() == '_')
        id.pop_back();
    return id.empty() ? "MY_ACHIEVEMENT" : id;
}

// The text colour of a value that changed `ago` ms ago: gold, fading back to normal.
ImVec4 FlashColour(uint64_t changedAt, uint64_t now)
{
    if (changedAt == 0 || now - changedAt >= kFlashMs)
        return Ui::kText;
    const float t = static_cast<float>(now - changedAt) / kFlashMs;
    const ImVec4 a = Ui::kChanged, b = Ui::kText;
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f);
}

float Flash(uint64_t changedAt, uint64_t now)
{
    return changedAt == 0 || now - changedAt >= kFlashMs ? 0.0f : 1.0f - static_cast<float>(now - changedAt) / kFlashMs;
}

// A long path shortened from the left so its end shows.
std::string ShortPath(const std::string &path, size_t most)
{
    return path.size() <= most ? path : "..." + path.substr(path.size() - most);
}

// The two "value" boxes a comparison needs (none, one, or "from ... to ...").
void ValueInputs(Cmp c, char *a, size_t aSize, char *b, size_t bSize)
{
    if (NeedsA(c))
    {
        ImGui::SameLine(0, Em(1.0f));
        Ui::Label(c == Cmp::Between ? "From" : c == Cmp::IncreasedBy || c == Cmp::DecreasedBy ? "By" : "Value");
        ImGui::SetNextItemWidth(Em(7.5f));
        ImGui::InputText("##a", a, aSize);
    }
    if (c == Cmp::Between)
    {
        ImGui::SameLine();
        Ui::Label("to");
        ImGui::SetNextItemWidth(Em(7.5f));
        ImGui::InputText("##b", b, bSize);
    }
}

// A table that fills what's left of the page, but never less than `least` lines tall.
float TableHeight(float leastLines)
{
    return std::max(ImGui::GetContentRegionAvail().y, ImGui::GetFrameHeightWithSpacing() * leastLines);
}
} // namespace

// ------------------------------------------------------------------ the game and its watch list

std::vector<ScanRange> App::Ranges() const
{
    std::vector<ScanRange> r;
    if (m_rangeCode)
        r.push_back({0x00100000, 0x08000000});
    if (m_rangeHeap)
        r.push_back({0x08000000, 0x10000000});
    if (m_rangeOther)
        r.push_back({0x10000000, 0x14000000});
    if (m_rangeLinear)
        r.push_back({0x14000000, 0x1C000000});
    if (m_rangeOther)
        r.push_back({0x1C000000, 0x30000000});
    if (m_rangeLinear)
        r.push_back({0x30000000, 0x40000000});
    return r;
}

// The game's name from the emulator window's title ("Azahar 2124.1 | Ocarina of Time 3D").
std::string App::GameName() const
{
    const std::string t = m_az.WindowTitle();
    const size_t bar = t.rfind(" | ");
    return bar == std::string::npos ? std::string() : t.substr(bar + 3);
}

void App::Update()
{
    m_az.Update();
    m_scan.Poll();
    const uint64_t title = m_az.TitleId();
    if (title != m_title)
    {
        SaveWatches();
        m_title = title;
        LoadWatches();
        m_saves.SetGame(title, m_az.UserDir());
        snprintf(m_folderText, sizeof(m_folderText), "%s", Utf8(m_saves.Folder()).c_str());
        m_file = 0;
        m_verA = m_verB = -1;
        m_found.clear();
    }
    m_saves.Poll();
    m_pointers.Poll();

    // Watched values (following pointer chains), and when they last changed.
    const uint64_t now = Ms();
    if (m_az.State() == AzState::Ready)
        for (Watch &w : m_watches)
        {
            w.resolved = w.IsChain() ? ResolveChain(m_az, w.Chain(), w.at) : (w.at = w.va, true);
            // A frozen value, written back whenever the game changed it.
            if (w.frozen && w.resolved)
            {
                uint8_t there[4];
                if (m_az.Read(w.at, there, VSize(w.type)) && std::memcmp(there, w.frozenBytes, VSize(w.type)) != 0)
                    m_az.Write(w.at, w.frozenBytes, VSize(w.type));
            }
            double v;
            if (!w.resolved || !ReadTyped(m_az, w.at, w.type, v))
            {
                w.haveLast = false;
                continue;
            }
            if (w.haveLast && v != w.last)
                w.changedAt = now;
            w.last = v;
            w.haveLast = true;
        }
}

void App::AddWatch(uint32_t va, VType type, const std::string &name, const std::vector<uint32_t> &offsets)
{
    for (const Watch &w : m_watches)
        if (w.va == va && w.type == type && w.offsets == offsets)
            return;
    Watch w;
    w.va = va;
    w.offsets = offsets;
    w.type = type;
    w.name = !name.empty() ? name : offsets.empty() ? "Value at " + Hex32(va) : "Pointer to the value";
    m_watches.push_back(w);
    SaveWatches();
}

void App::FindPointersTo(uint32_t va, VType type)
{
    snprintf(m_ptrTarget, sizeof(m_ptrTarget), "%08X", va);
    m_ptrType = TypeIndex(type);
    m_page = Page::Pointers;
}

void App::ShowInMemory(uint32_t va)
{
    m_viewAddr = va & ~0xFu;
    snprintf(m_viewText, sizeof(m_viewText), "%08X", m_viewAddr);
    m_selected = static_cast<int>(va - m_viewAddr);
    m_page = Page::Memory;
}

void App::LoadWatches()
{
    m_watches.clear();
    if (m_title == 0)
        return;
    std::ifstream f(fs::path(ProgramDir()) / L"watch" / (Wide(TitleHex(m_title)) + L".txt"));
    std::string line;
    while (std::getline(f, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream in(line);
        std::string addr, type;
        in >> addr >> type;
        std::string name;
        std::getline(in, name);
        name.erase(0, name.find_first_not_of(" \t"));
        PointerChain chain;     // "0x00587958", or a chain "0x006673C8>0x1E70"
        if (!ParseChainToken(addr, chain))
            continue;
        Watch w;
        w.va = chain.base;
        w.offsets = chain.offsets;
        w.type = type == "u16" ? VType::U16 : type == "u32" ? VType::U32 : type == "f32" ? VType::F32
                 : type == "s8" ? VType::S8 : type == "s16" ? VType::S16 : type == "s32" ? VType::S32 : VType::U8;
        w.name = name;
        m_watches.push_back(w);
    }
}

void App::SaveWatches()
{
    if (m_title == 0 || m_title == ~0ull)
        return;
    std::error_code ec;
    const fs::path dir = fs::path(ProgramDir()) / L"watch";
    fs::create_directories(dir, ec);
    std::ofstream f(dir / (Wide(TitleHex(m_title)) + L".txt"));
    f << "# CTR Memory Engine watch list for " << TitleHex(m_title)
      << ": address (or pointer chain base>offset>...), size, name\n";
    for (const Watch &w : m_watches)
        f << ChainToken(w.Chain()) << ' ' << TypeToken(w.type) << ' ' << w.name << '\n';
}

void App::RunTest()
{
    if (!test.active)
        return;
    const bool ready = m_az.State() == AzState::Ready && m_az.TitleId() && m_title == m_az.TitleId();
    if (!test.waitForGame)
    {
        m_page = test.tab == 2 ? Page::Memory : test.tab == 3 ? Page::Saves : test.tab == 4 ? Page::Guide
                 : test.tab == 5 ? Page::Pointers : Page::Search;
        m_testFrames++;
        return;
    }
    if (!ready)
        return;
    if (!m_testStarted)
    {
        m_testStarted = true;
        for (size_t i = 0; i < test.watches.size(); i++)
            AddWatch(test.watches[i].first, test.watches[i].second, i < test.watchNames.size() ? test.watchNames[i] : "");
        for (const TestPlan::Set &s : test.sets)
        {
            uint8_t bytes[4];
            std::string why;
            if (EncodeValue(s.type, s.value, bytes, &why))
                WriteValue(s.va, s.type, bytes);
            else
                Note(why, true);
        }
        Update();
        for (int n : test.freeze)
            if (n >= 0 && n < static_cast<int>(m_watches.size()))
                Freeze(m_watches[n], true);
        if (test.memory)
            ShowInMemory(test.memory);
        if (test.line >= 0 && test.line < static_cast<int>(m_watches.size()))
        {
            OpenLine(test.line);
            if (!test.lineId.empty())
                snprintf(m_lineId, sizeof(m_lineId), "%s", test.lineId.c_str());
            if (!test.lineName.empty())
                snprintf(m_lineName, sizeof(m_lineName), "%s", test.lineName.c_str());
            if (!test.lineDesc.empty())
                snprintf(m_lineDesc, sizeof(m_lineDesc), "%s", test.lineDesc.c_str());
            if (!test.lineValue.empty())
                snprintf(m_lineValue, sizeof(m_lineValue), "%s", test.lineValue.c_str());
            m_lineCmp = test.lineBit ? 2 : test.lineAtLeast ? 1 : 0;
        }
        if (test.scan)
            m_scan.First(m_az, Ranges(), test.scanType, true, test.scanUnknown ? Cmp::Unknown : Cmp::Exact, test.scanValue, 0);
        if (test.pointers)
        {
            FindPointersTo(test.pointers, VType::U8);
            m_ptrLevels = test.pointerLevels - 1;
            m_pointers.Start(m_az, test.pointers, test.pointerLevels, 0x2000);
        }
        m_page = test.tab == 2 ? Page::Memory : test.tab == 3 ? Page::Saves : test.tab == 4 ? Page::Guide
                 : test.tab == 5 ? Page::Pointers : Page::Search;
        if (!test.findText.empty())
        {
            m_findMode = test.findMode;
            snprintf(m_findText, sizeof(m_findText), "%s", test.findText.c_str());
            StartFind();
        }
    }
    // A next scan, a little after the first (the game moves on meanwhile).
    if (!test.next.empty() && !m_testNextDone && m_scan.Started() && !m_scan.Busy() && m_testFrames >= 20)
    {
        const std::string &n = test.next;
        const Cmp c = n == "unchanged" ? Cmp::Unchanged : n == "bitson" ? Cmp::BitOn : n == "bitsoff" ? Cmp::BitOff
                      : n == "up" ? Cmp::Increased : n == "down" ? Cmp::Decreased : Cmp::Changed;
        m_scan.Next(m_az, c, 0, 0);
        m_nextCmp = static_cast<int>(std::find(std::begin(kNextCmps), std::end(kNextCmps), c) - std::begin(kNextCmps));
        m_testNextDone = true;
        m_testFrames = 0;
        return;
    }
    if (!m_scan.Busy() && !m_pointers.Busy() && !m_findJob.valid())
        m_testFrames++;
}

// ------------------------------------------------------------------ the frame

void App::Frame()
{
    Update();
    RunTest();
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("CTR Memory Engine", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);

    Header();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, Ui::kSidebar);
    ImGui::BeginChild("sidebar", ImVec2(Em(12.5f), 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    Sidebar();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::SameLine(0, 0);

    // The page, then a bar to drag, then the watch list.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Em(1.2f), Em(0.9f)));
    ImGui::BeginChild("content", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    const float avail = ImGui::GetContentRegionAvail().y;
    const float bar = Em(0.9f);
    if (m_watchHeight <= 0)
        m_watchHeight = avail * 0.34f;
    m_watchHeight = std::clamp(m_watchHeight, Em(7.0f), std::max(Em(7.0f), avail - Em(12.0f)));

    ImGui::BeginChild("page", ImVec2(0, avail - m_watchHeight - bar));
    switch (m_page)
    {
    case Page::Search: SearchPage(); break;
    case Page::Saves: SavesPage(); break;
    case Page::Memory: MemoryPage(); break;
    case Page::Pointers: PointersPage(); break;
    case Page::Guide: GuidePage(); break;
    }
    ImGui::EndChild();

    ImGui::InvisibleButton("drag", ImVec2(-1, bar));
    const bool dragging = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    if (dragging)
        m_watchHeight -= ImGui::GetIO().MouseDelta.y;
    if (dragging || hovered)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float y = (a.y + b.y) * 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, y), ImVec2(b.x, y),
                                            Ui::Col(dragging || hovered ? Ui::kAccent : Ui::kLine), dragging ? 2.0f : 1.0f);
    }

    ImGui::BeginChild("watch", ImVec2(0, 0));
    WatchPanel();
    ImGui::EndChild();
    ImGui::EndChild();

    LinePopup();
    ImGui::End();
}

void App::Header()
{
    const float h = Em(3.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Ui::kSidebar);
    ImGui::BeginChild("header", ImVec2(0, h), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    const float w = ImGui::GetWindowWidth();
    dl->AddLine(ImVec2(p.x, p.y + h - 1), ImVec2(p.x + w, p.y + h - 1), Ui::Col(Ui::kLine));

    // Logo and name.
    const float s = Em(1.75f);
    const ImVec2 logo(p.x + Em(1.0f), p.y + (h - s) * 0.5f);
    dl->AddRectFilled(logo, ImVec2(logo.x + s, logo.y + s), Ui::Col(Ui::kAccent), Em(0.45f));
    const ImVec2 iconSize = ImGui::CalcTextSize(ICON_CHIP);
    dl->AddText(ImVec2(logo.x + (s - iconSize.x) * 0.5f, logo.y + (s - iconSize.y) * 0.5f), Ui::Col(Ui::kAccentText), ICON_CHIP);
    ImGui::PushFont(Ui::fonts.bold, Ui::kBodySize * 1.15f);
    dl->AddText(ImVec2(logo.x + s + Em(0.6f), p.y + (h - ImGui::GetFontSize()) * 0.5f), Ui::Col(Ui::kText), "CTR Memory Engine");
    ImGui::PopFont();

    // The connection, from the right: title ID, game, state.
    const AzState st = m_az.State();
    const char *state = "";
    ImVec4 colour = Ui::kBad;
    switch (st)
    {
    case AzState::Ready: state = "Connected"; colour = Ui::kGood; break;
    case AzState::Searching: state = "Finding the game's memory"; colour = Ui::kAccent; break;
    case AzState::NoGame: state = "Start a game in Azahar"; colour = Ui::kWarn; break;
    case AzState::NoEmulator: state = "Azahar isn't running"; colour = Ui::kBad; break;
    case AzState::CantOpen: state = "Can't read Azahar"; colour = Ui::kBad; break;
    }
    const float y = p.y + (h - ImGui::GetFontSize()) * 0.5f;
    float x = p.x + w - Em(1.2f);
    if (m_az.TitleId())
    {
        const std::string id = TitleHex(m_az.TitleId());
        ImGui::PushFont(Ui::fonts.mono, 0.0f);
        const float tw = ImGui::CalcTextSize(id.c_str()).x;
        x -= tw;
        dl->AddText(ImVec2(x, y + 1), Ui::Col(Ui::kDim), id.c_str());
        ImGui::PopFont();
        x -= Em(1.0f);
    }
    const std::string game = GameName();
    if (!game.empty() && st != AzState::NoEmulator)
    {
        const std::string text = std::string(ICON_GAME "  ") + game;
        ImGui::PushFont(Ui::fonts.bold, 0.0f);
        const float gw = ImGui::CalcTextSize(text.c_str()).x;
        x -= gw;
        dl->AddText(ImVec2(x, y), Ui::Col(Ui::kText), text.c_str());
        ImGui::PopFont();
        x -= Em(1.0f);
    }
    const float pillW = ImGui::CalcTextSize(state).x + Em(0.7f) * 2 + Em(0.9f);
    ImGui::SetCursorScreenPos(ImVec2(x - pillW, p.y + (h - ImGui::GetFontSize() - Em(0.5f)) * 0.5f));
    Ui::Pill(state, colour, true);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", m_az.StatusText().c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void App::Sidebar()
{
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, Em(0.25f)));
    ImGui::Dummy(ImVec2(0, Em(0.3f)));
    if (Ui::NavItem(ICON_SEARCH, "Search memory", m_page == Page::Search))
        m_page = Page::Search;
    if (Ui::NavItem(ICON_SAVE, "Compare saves", m_page == Page::Saves))
        m_page = Page::Saves;
    if (Ui::NavItem(ICON_CHIP, "Browse memory", m_page == Page::Memory))
        m_page = Page::Memory;
    if (Ui::NavItem(ICON_LINK, "Find pointers", m_page == Page::Pointers))
        m_page = Page::Pointers;
    if (Ui::NavItem(ICON_HELP, "Guide", m_page == Page::Guide))
        m_page = Page::Guide;
    ImGui::PopStyleVar();

    // At the bottom: what the tool does and doesn't do.
    const float bottom = ImGui::GetWindowHeight() - Em(5.2f);
    if (ImGui::GetCursorPosY() < bottom)
        ImGui::SetCursorPosY(bottom);
    ImGui::PushTextWrapPos(ImGui::GetWindowWidth() - Em(0.9f));
    ImGui::TextColored(Ui::kDim, "Reads and changes a game running in Azahar.");
    ImGui::PopTextWrapPos();
    ImGui::TextColored(ImVec4(0.40f, 0.43f, 0.50f, 1.0f), "Version 0.1.0");
}

void App::ConnectionNotice()
{
    switch (m_az.State())
    {
    case AzState::Ready: return;
    case AzState::Searching:
        Ui::Notice(ICON_REFRESH, Ui::kAccent, "Finding the game's memory. This takes a moment after a game starts.");
        break;
    case AzState::NoGame: Ui::Notice(ICON_GAME, Ui::kWarn, "Azahar is running. Start a game in it and this connects by itself."); break;
    case AzState::NoEmulator:
        Ui::Notice(ICON_WARN, Ui::kWarn, "Azahar isn't running. Start it and load your game; this connects by itself.");
        break;
    case AzState::CantOpen:
        Ui::Notice(ICON_WARN, Ui::kBad,
                   "Windows wouldn't let this read Azahar. Run both the same way: neither, or both as administrator.");
        break;
    }
    ImGui::Dummy(ImVec2(0, Em(0.3f)));
}

// ------------------------------------------------------------------ Search memory

void App::SearchPage()
{
    Ui::Title(ICON_SEARCH, "Search memory",
              "Find a number the game keeps, like lives, coins or a counter: search for it, change it in the game, "
              "and search again until only a few addresses are left.");
    ConnectionNotice();
    const bool ready = m_az.State() == AzState::Ready;

    if (m_scan.Busy())
    {
        Ui::BeginCard("busy");
        Ui::Heading("Searching...");
        ImGui::ProgressBar(m_scan.Progress(), ImVec2(-1, Em(0.6f)), "");
        Ui::EndCard();
        return;
    }

    auto parse = [&](Cmp c, double &a, double &b) {
        a = b = 0;
        if (NeedsA(c) && !ParseNumber(m_valueA, a))
        {
            m_searchError = "Type a number, like 5, or 0x1F for hex.";
            return false;
        }
        if (c == Cmp::Between && !ParseNumber(m_valueB, b))
        {
            m_searchError = "Type the second number too.";
            return false;
        }
        m_searchError.clear();
        return true;
    };

    Ui::BeginCard("query");
    if (!m_scan.Started())
    {
        const char *names[5];
        for (int i = 0; i < 5; i++)
            names[i] = CmpName(kFirstCmps[i]);
        Ui::Label("Find");
        ImGui::SetNextItemWidth(Em(13.0f));
        ImGui::Combo("##first", &m_firstCmp, names, 5);
        ImGui::SameLine(0, Em(1.0f));
        Ui::Label("Size");
        ImGui::SetNextItemWidth(Em(9.5f));
        ImGui::Combo("##size", &m_type, kTypeNames, kTypeCount);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Signed: for numbers that can go below zero (-1 is stored as 255 in 1 byte).");
        ValueInputs(kFirstCmps[m_firstCmp], m_valueA, sizeof(m_valueA), m_valueB, sizeof(m_valueB));
        ImGui::SameLine(0, Em(1.0f));
        ImGui::BeginDisabled(!ready);
        if (Ui::PrimaryButton(ICON_SEARCH "   First scan"))
        {
            double a, b;
            if (parse(kFirstCmps[m_firstCmp], a, b))
                m_scan.First(m_az, Ranges(), kTypes[m_type], m_aligned, kFirstCmps[m_firstCmp], a, b);
        }
        ImGui::EndDisabled();

        ImGui::Dummy(ImVec2(0, Em(0.1f)));
        Ui::Label("Look in");
        Ui::Toggle("Code and static data", &m_rangeCode);
        ImGui::SameLine(0, Em(0.4f));
        Ui::Toggle("Heap", &m_rangeHeap);
        ImGui::SameLine(0, Em(0.4f));
        Ui::Toggle("Linear memory", &m_rangeLinear);
        ImGui::SameLine(0, Em(0.4f));
        Ui::Toggle("Other", &m_rangeOther);
        ImGui::SameLine(0, Em(0.5f));
        Ui::HelpMarker("Code and static data (from 0x00100000): the game's program and its fixed variables; values here "
                       "stay put. Heap (0x08000000) and linear memory (0x14000000, 0x30000000): memory the game asks "
                       "for while it runs; most game data is here. Other: shared and system memory.");
        ImGui::SameLine(0, Em(2.0f));
        Ui::Toggle("Aligned only", &m_aligned);
        ImGui::SameLine(0, Em(0.5f));
        Ui::HelpMarker("Values almost always sit at an address divisible by their size. Turn this off to also find the "
                       "rare ones that don't; scans take longer and find more.");
    }
    else
    {
        char status[96];
        snprintf(status, sizeof(status), "Scan %d  \xC2\xB7  %llu left  \xC2\xB7  %s", m_scan.Round(),
                 static_cast<unsigned long long>(m_scan.Count()), VTypeName(m_scan.Type()));
        Ui::Pill(status, Ui::kAccent, false);
        ImGui::Dummy(ImVec2(0, Em(0.1f)));
        const char *names[kNextCount];
        for (int i = 0; i < kNextCount; i++)
            names[i] = CmpName(kNextCmps[i]);
        Ui::Label("Keep the ones that");
        ImGui::SetNextItemWidth(Em(11.0f));
        ImGui::Combo("##next", &m_nextCmp, names, kNextCount);
        ValueInputs(kNextCmps[m_nextCmp], m_valueA, sizeof(m_valueA), m_valueB, sizeof(m_valueB));
        ImGui::SameLine(0, Em(1.0f));
        ImGui::BeginDisabled(!ready);
        if (Ui::PrimaryButton(ICON_SEARCH "   Next scan"))
        {
            double a, b;
            if (parse(kNextCmps[m_nextCmp], a, b))
                m_scan.Next(m_az, kNextCmps[m_nextCmp], a, b);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_scan.CanUndo());
        if (ImGui::Button(ICON_UNDO "   Undo"))
            m_scan.Undo();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Go back to before the last scan (one step)");
        ImGui::SameLine();
        if (ImGui::Button(ICON_REFRESH "   Start over"))
            m_scan.Reset();
        Ui::Hint("Change the value in the game between scans. \"Changed\", \"Went up\" and the others compare with "
                 "the last scan. For a flag, \"A bit turned on\" keeps the bytes where one did.");
    }
    if (!m_searchError.empty())
        ImGui::TextColored(Ui::kBad, ICON_WARN "  %s", m_searchError.c_str());
    if (!m_scan.Message().empty())
        ImGui::TextColored(Ui::kBad, ICON_WARN "  %s", m_scan.Message().c_str());
    Ui::EndCard();

    if (!m_scan.Started())
        return;
    ImGui::Dummy(ImVec2(0, Em(0.3f)));
    if (m_scan.Count() == 0)
    {
        Ui::Notice(ICON_INFO, Ui::kWarn, "Nothing is left. Start over and try another size, or \"Unknown\".");
        return;
    }
    if (m_scan.Listed().empty())
    {
        char text[200];
        snprintf(text, sizeof(text), "%llu addresses match: too many to list. Change the value in the game and scan "
                 "again to narrow them down.", static_cast<unsigned long long>(m_scan.Count()));
        Ui::Notice(ICON_INFO, Ui::kAccent, text);
        return;
    }

    const VType t = m_scan.Type();
    if (ImGui::BeginTable("results", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_PadOuterX,
                          ImVec2(0, TableHeight(6))))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, Em(8.0f));
        ImGui::TableSetupColumn("Value now", ImGuiTableColumnFlags_WidthFixed, Em(8.0f));
        ImGui::TableSetupColumn("At the last scan", ImGuiTableColumnFlags_WidthFixed, Em(8.0f));
        ImGui::TableSetupColumn("Hex", ImGuiTableColumnFlags_WidthFixed, Em(7.0f));
        ImGui::TableSetupColumn("Bits changed", ImGuiTableColumnFlags_WidthFixed, Em(9.0f));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(m_scan.Listed().size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++)
            {
                const uint32_t va = m_scan.Listed()[i];
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::PushFont(Ui::fonts.mono, 0.0f);
                if (ImGui::Selectable(Hex32(va).c_str(), false,
                                      ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick |
                                          ImGuiSelectableFlags_AllowOverlap) &&
                    ImGui::IsMouseDoubleClicked(0))
                    ShowInMemory(va);
                ImGui::PopFont();
                double cur = 0, last = 0;
                const bool haveNow = ReadTyped(m_az, va, t, cur);
                const bool haveLast = m_scan.LastValue(va, last);
                ImGui::TableSetColumnIndex(1);
                EditableValue(va, t, haveNow, cur, haveLast && cur != last ? Ui::kChanged : Ui::kText);
                ImGui::TableSetColumnIndex(2);
                if (haveLast)
                    Ui::TextMono(FormatValue(t, last).c_str(), &Ui::kDim);
                ImGui::TableSetColumnIndex(3);
                if (haveNow)
                    Ui::TextMono(HexOf(t, cur).c_str(), &Ui::kDim);
                ImGui::TableSetColumnIndex(4);
                if (haveNow && haveLast && cur != last && t != VType::F32)
                {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(Ui::kDim, "%s", BitsChanged(RawOf(t, last), RawOf(t, cur), VSize(t) * 8).c_str());
                }
                ImGui::TableSetColumnIndex(5);
                if (Ui::IconButton("w", ICON_EYE, "Add to the watch list"))
                    AddWatch(va, t, "");
                ImGui::SameLine();
                if (Ui::IconButton("m", ICON_CHIP, "Show in Browse memory (or double-click the row)"))
                    ShowInMemory(va);
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
}

// ------------------------------------------------------------------ Compare saves

void App::SavesPage()
{
    Ui::Title(ICON_SAVE, "Compare saves",
              "While this is open, it keeps a copy of the game's save every time the game saves. Do one thing in the "
              "game between two saves, then compare them: the bytes that changed show where the game records it.");
    ConnectionNotice();

    Ui::BeginCard("folder");
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Ui::kDim, ICON_FOLDER);
    ImGui::SameLine();
    if (!m_editFolder)
    {
        // Azahar's save folders differ only past "\title\" (its other folder names are all zeros).
        const std::string folder = Utf8(m_saves.Folder());
        const size_t title = folder.find("\\title\\");
        const std::string shown = folder.empty() ? "No save folder yet"
                                  : title != std::string::npos ? "Azahar's save folder  ...\\" + folder.substr(title + 1)
                                                               : ShortPath(folder, 90);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(folder.empty() ? Ui::kDim : Ui::kText, "%s", shown.c_str());
        if (!folder.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", folder.c_str());
        ImGui::SameLine(ImGui::GetContentRegionMax().x - Em(6.5f));
        if (ImGui::Button(ICON_EDIT "  Change", ImVec2(Em(6.5f), 0)))
        {
            snprintf(m_folderText, sizeof(m_folderText), "%s", folder.c_str());
            m_editFolder = true;
        }
    }
    else
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - Em(11.0f));
        ImGui::InputText("##folder", m_folderText, sizeof(m_folderText));
        ImGui::SameLine();
        if (Ui::PrimaryButton("Use", ImVec2(Em(4.5f), 0)))
        {
            m_saves.SetFolder(Wide(m_folderText));
            m_editFolder = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(Em(5.0f), 0)))
            m_editFolder = false;
    }
    if (!m_saves.Message().empty())
        ImGui::TextColored(Ui::kWarn, ICON_WARN "  %s", m_saves.Message().c_str());
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    std::vector<SaveFileHistory> &files = m_saves.Files();
    if (files.empty())
    {
        Ui::Notice(ICON_HISTORY, Ui::kAccent,
                   "No copies yet. Save in the game to keep the first one, then do one thing and save again.");
        return;
    }
    m_file = std::clamp(m_file, 0, static_cast<int>(files.size()) - 1);
    SaveFileHistory &file = files[m_file];
    const int n = static_cast<int>(file.versions.size());
    if (m_verB < 0 || m_verB >= n)
        m_verB = n - 1;
    if (m_verA < 0 || m_verA >= n)
        m_verA = std::max(0, n - 2);

    auto copyLabel = [&](int i) {
        char b[96];
        snprintf(b, sizeof(b), "%s  (%zu bytes)", file.versions[i].when.c_str(), file.versions[i].data.size());
        return std::string(b);
    };
    auto pickCopy = [&](const char *id, int &which) {
        ImGui::SetNextItemWidth(Em(15.0f));
        if (ImGui::BeginCombo(id, file.versions[which].when.c_str()))
        {
            for (int i = n - 1; i >= 0; i--)
                if (ImGui::Selectable(copyLabel(i).c_str(), which == i))
                    which = i;
            ImGui::EndCombo();
        }
    };

    Ui::BeginCard("pick");
    Ui::Label("File", Em(4.0f));
    ImGui::SetNextItemWidth(Em(16.0f));
    char fileLabel[300];
    snprintf(fileLabel, sizeof(fileLabel), "%s  (%d cop%s)", Utf8(file.rel).c_str(), n, n == 1 ? "y" : "ies");
    if (ImGui::BeginCombo("##file", fileLabel))
    {
        for (int i = 0; i < static_cast<int>(files.size()); i++)
        {
            char label[300];
            snprintf(label, sizeof(label), "%s  (%zu cop%s)##f%d", Utf8(files[i].rel).c_str(), files[i].versions.size(),
                     files[i].versions.size() == 1 ? "y" : "ies", i);
            if (ImGui::Selectable(label, m_file == i))
            {
                m_file = i;
                m_verA = m_verB = -1;
            }
        }
        ImGui::EndCombo();
    }
    if (n >= 2)
    {
        Ui::Label("Before", Em(4.0f));
        pickCopy("##before", m_verA);
        ImGui::SameLine();
        ImGui::TextColored(Ui::kDim, ICON_RIGHT);
        ImGui::SameLine();
        Ui::Label("After");
        pickCopy("##after", m_verB);
    }
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));
    if (n < 2)
    {
        Ui::Notice(ICON_HISTORY, Ui::kAccent, "Only one copy of this file so far. Do something in the game and save again.");
        return;
    }

    const std::vector<uint8_t> &a = file.versions[m_verA].data;
    const std::vector<uint8_t> &b = file.versions[m_verB].data;
    if (m_foundFile != m_file || m_foundVer != m_verB)
    {
        m_found.clear();
        m_foundFile = m_file;
        m_foundVer = m_verB;
    }
    const std::vector<uint32_t> diff = DiffBytes(a, b);
    if (diff.empty())
    {
        Ui::Notice(ICON_CHECK, Ui::kGood, "These two copies are the same.");
        return;
    }
    if (test.active && test.find >= 0 && !m_found.count(static_cast<uint32_t>(test.find)) && m_az.State() == AzState::Ready)
        m_found[static_cast<uint32_t>(test.find)] = FindSaveOffset(m_az, Ranges(), b, static_cast<uint32_t>(test.find));

    char count[64];
    snprintf(count, sizeof(count), "%zu byte%s changed", diff.size(), diff.size() == 1 ? "" : "s");
    Ui::Pill(count, Ui::kAccent, false);
    ImGui::SameLine(0, Em(1.0f));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Ui::kDim, "\"Find in memory\" gives the 3DS address of a byte, which changes as you play.");
    ImGui::Dummy(ImVec2(0, Em(0.2f)));

    if (ImGui::BeginTable("diffs", 5,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_PadOuterX,
                          ImVec2(0, TableHeight(6))))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, Em(6.0f));
        ImGui::TableSetupColumn("Before", ImGuiTableColumnFlags_WidthFixed, Em(5.5f));
        ImGui::TableSetupColumn("After", ImGuiTableColumnFlags_WidthFixed, Em(5.5f));
        ImGui::TableSetupColumn("What changed", ImGuiTableColumnFlags_WidthFixed, Em(13.0f));
        ImGui::TableSetupColumn("In memory", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(diff.size()));
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++)
            {
                const uint32_t off = diff[r];
                const int x = off < a.size() ? a[off] : -1;
                const int y = off < b.size() ? b[off] : -1;
                char text[48];
                ImGui::PushID(r);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                snprintf(text, sizeof(text), "0x%X", off);
                Ui::TextMono(text);
                ImGui::TableSetColumnIndex(1);
                if (x >= 0)
                {
                    snprintf(text, sizeof(text), "%02X  %3d", x, x);
                    Ui::TextMono(text, &Ui::kDim);
                }
                ImGui::TableSetColumnIndex(2);
                if (y >= 0)
                {
                    snprintf(text, sizeof(text), "%02X  %3d", y, y);
                    Ui::TextMono(text, &Ui::kChanged);
                }
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(BitChanges(x, y).c_str());
                ImGui::TableSetColumnIndex(4);
                auto it = m_found.find(off);
                if (it == m_found.end())
                {
                    ImGui::BeginDisabled(m_az.State() != AzState::Ready || y < 0);
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Em(0.5f), Em(0.15f)));
                    if (ImGui::Button(ICON_SEARCH "  Find in memory"))
                        m_found[off] = FindSaveOffset(m_az, Ranges(), b, off);
                    ImGui::PopStyleVar();
                    ImGui::EndDisabled();
                }
                else if (it->second.addresses.empty())
                {
                    ImGui::TextColored(Ui::kWarn, ICON_WARN "  Not in memory");
                    ImGui::SameLine();
                    Ui::HelpMarker(it->second.how.c_str());
                }
                else
                {
                    for (size_t k = 0; k < it->second.addresses.size() && k < 3; k++)
                    {
                        const uint32_t va = it->second.addresses[k];
                        ImGui::PushID(static_cast<int>(k));
                        if (k)
                            ImGui::SameLine(0, Em(1.0f));
                        uint8_t live = 0;
                        const bool haveLive = m_az.Read(va, &live, 1);
                        snprintf(text, sizeof(text), "%s = %s", Hex32(va).c_str(), haveLive ? std::to_string(live).c_str() : "?");
                        Ui::TextMono(text, &Ui::kText);
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%s", it->second.how.c_str());
                        ImGui::SameLine();
                        if (Ui::IconButton("w", ICON_EYE, "Add to the watch list"))
                        {
                            char name[48];
                            snprintf(name, sizeof(name), "Save offset 0x%X", off);
                            AddWatch(va, VType::U8, name);
                        }
                        ImGui::PopID();
                    }
                    if (it->second.addresses.size() > 3)
                    {
                        ImGui::SameLine();
                        ImGui::TextColored(Ui::kDim, "+%zu more", it->second.addresses.size() - 3);
                    }
                }
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
}

// ------------------------------------------------------------------ Browse memory

void App::MemoryPage()
{
    Ui::Title(ICON_CHIP, "Browse memory",
              "The game's memory at any 3DS address. Bytes light up when they change; click one to see the values "
              "that start there, and click a value or a bit to change it in the game.");
    ConnectionNotice();

    auto go = [&] {
        double a;
        if (ParseNumber(m_viewText, a, true))
            m_viewAddr = static_cast<uint32_t>(a) & ~0xFu;
    };
    auto move = [&](int64_t by) {
        m_viewAddr = static_cast<uint32_t>(static_cast<int64_t>(m_viewAddr) + by);
        snprintf(m_viewText, sizeof(m_viewText), "%08X", m_viewAddr);
    };
    Ui::Label("Address");
    ImGui::SetNextItemWidth(Em(7.5f));
    ImGui::PushFont(Ui::fonts.mono, 0.0f);
    const bool entered = ImGui::InputText("##viewaddress", m_viewText, sizeof(m_viewText),
                                          ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    if (entered)
        go();
    ImGui::SameLine();
    if (Ui::PrimaryButton("Go"))
        go();
    ImGui::SameLine(0, Em(1.5f));
    if (ImGui::Button(ICON_LEFT ICON_LEFT "  0x1000"))
        move(-0x1000);
    ImGui::SameLine();
    if (ImGui::Button(ICON_LEFT "  0x100"))
        move(-0x100);
    ImGui::SameLine();
    if (ImGui::Button("0x100  " ICON_RIGHT))
        move(0x100);
    ImGui::SameLine();
    if (ImGui::Button("0x1000  " ICON_RIGHT ICON_RIGHT))
        move(0x1000);

    // Find text or bytes anywhere in the game's memory; the matches are stepped through here.
    PollFind();
    Ui::Label("Find");
    ImGui::SetNextItemWidth(Em(9.0f));
    ImGui::Combo("##findmode", &m_findMode, kFindModes, 3);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(Em(16.0f));
    ImGui::PushFont(Ui::fonts.mono, 0.0f);
    const bool findEnter = ImGui::InputTextWithHint("##findtext", m_findMode == 2 ? "5A 45 4C 44 41" : "ZELDA", m_findText,
                                                    sizeof(m_findText), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    ImGui::SameLine();
    const bool finding = m_findJob.valid();
    ImGui::BeginDisabled(finding || m_az.State() != AzState::Ready);
    if (ImGui::Button(ICON_SEARCH "   Find") || (findEnter && !finding))
        StartFind();
    ImGui::EndDisabled();
    if (!m_findHits.empty())
    {
        auto show = [&](int i) {
            m_findAt = (i + static_cast<int>(m_findHits.size())) % static_cast<int>(m_findHits.size());
            const uint32_t at = m_findHits[m_findAt];
            m_viewAddr = at & ~0xFu;
            snprintf(m_viewText, sizeof(m_viewText), "%08X", m_viewAddr);
            m_selected = static_cast<int>(at - m_viewAddr);
        };
        ImGui::SameLine();
        if (Ui::IconButton("prev", ICON_LEFT, "The match before"))
            show(m_findAt - 1);
        ImGui::SameLine();
        if (Ui::IconButton("next", ICON_RIGHT, "The next match"))
            show(m_findAt + 1);
    }
    if (finding || !m_findNote.empty())
    {
        ImGui::SameLine(0, Em(0.8f));
        ImGui::AlignTextToFramePadding();
        if (finding)
            ImGui::TextColored(Ui::kDim, "Looking through the game's memory...");
        else if (!m_findHits.empty())
            ImGui::TextColored(Ui::kDim, "%d of %s", m_findAt + 1, m_findNote.c_str());
        else
            ImGui::TextColored(Ui::kWarn, "%s", m_findNote.c_str());
    }
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    uint8_t bytes[256];
    std::vector<uint8_t> pageOk;
    m_az.ReadRange(m_viewAddr, sizeof(bytes), bytes, &pageOk);
    const uint64_t now = Ms();
    if (m_viewPrevAddr != m_viewAddr)
    {
        std::memcpy(m_viewPrev, bytes, sizeof(bytes));
        std::fill(std::begin(m_viewChanged), std::end(m_viewChanged), 0);
        m_viewPrevAddr = m_viewAddr;
    }
    auto okAt = [&](int i) { return pageOk[((m_viewAddr + i) >> 12) - (m_viewAddr >> 12)] != 0; };

    // The bytes, in a card on the left.
    const float inspectorW = Em(14.5f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Ui::kCard);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Em(0.9f), Em(0.75f)));
    ImGui::BeginChild("grid", ImVec2(ImGui::GetContentRegionAvail().x - inspectorW - Em(0.8f), 0),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushFont(Ui::fonts.mono, 0.0f);
    const float cell = ImGui::CalcTextSize("00").x;
    const float gap = Em(0.32f);
    // Column numbers.
    ImGui::TextColored(ImVec4(0, 0, 0, 0), "00000000");
    for (int col = 0; col < 16; col++)
    {
        ImGui::SameLine(0, col == 0 ? Em(0.9f) : col == 8 ? gap * 2.5f : gap);
        char h[4];
        snprintf(h, sizeof(h), "%02X", col);
        ImGui::TextColored(ImVec4(0.40f, 0.43f, 0.50f, 1.0f), "%s", h);
    }
    for (int row = 0; row < 16; row++)
    {
        ImGui::TextColored(Ui::kDim, "%08X", m_viewAddr + row * 16);
        for (int col = 0; col < 16; col++)
        {
            const int i = row * 16 + col;
            ImGui::SameLine(0, col == 0 ? Em(0.9f) : col == 8 ? gap * 2.5f : gap);
            if (bytes[i] != m_viewPrev[i])
                m_viewChanged[i] = now;
            m_viewPrev[i] = bytes[i];
            char label[16];
            if (okAt(i))
                snprintf(label, sizeof(label), "%02X##b%d", bytes[i], i);
            else
                snprintf(label, sizeof(label), "??##b%d", i);
            ImVec4 colour = FlashColour(m_viewChanged[i], now);
            if (colour.x == Ui::kText.x && (!okAt(i) || bytes[i] == 0))
                colour = ImVec4(0.36f, 0.39f, 0.46f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(1.0f, 0.82f, 0.40f, 0.30f));
            if (ImGui::Selectable(label, m_selected == i, 0, ImVec2(cell, 0)))
                m_selected = i;
            ImGui::PopStyleColor(2);
            if (m_findAt >= 0 && m_findAt < static_cast<int>(m_findHits.size()) &&
                m_viewAddr + i - m_findHits[m_findAt] < m_findLength)
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                    Ui::Col(Ui::kAccent, 0.85f), Em(0.15f));
        }
        ImGui::SameLine(0, Em(0.9f));
        char text[17];
        for (int col = 0; col < 16; col++)
        {
            const uint8_t c = bytes[row * 16 + col];
            text[col] = c >= 32 && c < 127 ? static_cast<char>(c) : '.';
        }
        text[16] = '\0';
        ImGui::TextColored(ImVec4(0.45f, 0.48f, 0.55f, 1.0f), "%s", text);
    }
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::SameLine(0, Em(0.8f));

    // The selected byte, in a card on the right.
    ImGui::BeginChild("inspector", ImVec2(inspectorW, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (m_selected < 0 || m_selected >= 256)
    {
        Ui::Heading("Nothing selected");
        Ui::Hint("Click a byte to see the values that start there, and to watch it.");
    }
    else
    {
        const uint32_t va = m_viewAddr + m_selected;
        Ui::Heading("Selected");
        ImGui::SameLine();
        Ui::TextMono(Hex32(va).c_str(), &Ui::kAccent);
        uint8_t b[4];
        if (!m_az.Read(va, b, 4))
            Ui::Hint("Nothing of the game is at this address.");
        else
        {
            uint16_t u16;
            uint32_t u32;
            float f;
            std::memcpy(&u16, b, 2);
            std::memcpy(&u32, b, 4);
            std::memcpy(&f, b, 4);
            char values[4][48];
            snprintf(values[0], sizeof(values[0]), "%u", b[0]);
            snprintf(values[1], sizeof(values[1]), "%u", u16);
            snprintf(values[2], sizeof(values[2]), "%u", u32);
            snprintf(values[3], sizeof(values[3]), "%.4g", f);
            char signedText[4][48];
            snprintf(signedText[0], sizeof(signedText[0]), "signed %d", static_cast<int8_t>(b[0]));
            snprintf(signedText[1], sizeof(signedText[1]), "signed %d", static_cast<int16_t>(u16));
            snprintf(signedText[2], sizeof(signedText[2]), "signed %d", static_cast<int32_t>(u32));
            signedText[3][0] = 0;
            if (ImGui::BeginTable("values", 3, ImGuiTableFlags_SizingFixedFit))
            {
                ImGui::TableSetupColumn("type", ImGuiTableColumnFlags_WidthFixed, Em(4.5f));
                ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("watch", ImGuiTableColumnFlags_WidthFixed, Em(2.2f));
                for (int i = 0; i < 4; i++)
                {
                    ImGui::PushID(i);
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(Ui::kDim, "%s", kInspectNames[i]);
                    ImGui::TableSetColumnIndex(1);
                    (void)values;
                    EditableValue(va, kInspect[i], true, Decode(kInspect[i], b), Ui::kText,
                                  signedText[i][0] ? signedText[i] : nullptr);
                    ImGui::TableSetColumnIndex(2);
                    char tip[48];
                    snprintf(tip, sizeof(tip), "Watch it as %s", kInspectNames[i]);
                    if (Ui::IconButton("w", ICON_EYE, tip))
                        AddWatch(va, kInspect[i], "");
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            // The byte's bits, 7 to 0: a click turns one on or off in the game.
            ImGui::Dummy(ImVec2(0, Em(0.2f)));
            ImGui::TextColored(Ui::kDim, m_az.CanWrite() ? "Bits 7 to 0 (click one to flip it)" : "Bits 7 to 0");
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float box = Em(1.15f), space = Em(0.25f);
            ImDrawList *dl = ImGui::GetWindowDrawList();
            for (int bit = 7; bit >= 0; bit--)
            {
                const int k = 7 - bit;
                const ImVec2 p(at.x + k * (box + space) + (k >= 4 ? space : 0), at.y);
                const bool on = (b[0] >> bit) & 1;
                ImGui::SetCursorScreenPos(p);
                ImGui::PushID(bit);
                ImGui::BeginDisabled(!m_az.CanWrite());
                const bool flip = ImGui::InvisibleButton("bit", ImVec2(box, box));
                ImGui::EndDisabled();
                const bool hover = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hover && m_az.CanWrite())
                    ImGui::SetTooltip("Bit %d: click to turn it %s in the game", bit, on ? "off" : "on");
                if (flip)
                {
                    const uint8_t flipped = static_cast<uint8_t>(b[0] ^ (1u << bit));
                    WriteValue(va, VType::U8, &flipped);
                }
                dl->AddRectFilled(p, ImVec2(p.x + box, p.y + box), Ui::Col(on ? Ui::kAccent : ImVec4(0.2f, 0.22f, 0.27f, 1.0f)),
                                  Em(0.25f));
                if (hover && m_az.CanWrite())
                    dl->AddRect(p, ImVec2(p.x + box, p.y + box), Ui::Col(Ui::kText, 0.8f), Em(0.25f));
                const char *digit = on ? "1" : "0";
                const ImVec2 ds = ImGui::CalcTextSize(digit);
                dl->AddText(ImVec2(p.x + (box - ds.x) * 0.5f, p.y + (box - ds.y) * 0.5f),
                            Ui::Col(on ? Ui::kAccentText : Ui::kDim), digit);
            }
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(8 * (box + space) + space, box));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void App::StartFind()
{
    const std::vector<uint8_t> pattern = FindPattern(m_findMode, m_findText);
    m_findHits.clear();
    m_findAt = -1;
    if (pattern.empty())
    {
        m_findNote = m_findMode == 2 ? "Type bytes as hex digits in pairs, like 5A 45 4C." : "Type something to find.";
        return;
    }
    m_findNote.clear();
    m_findLength = static_cast<uint32_t>(pattern.size());
    const Azahar *az = &m_az;
    m_findJob = std::async(std::launch::async, [az, pattern] {
        return FindBytes(*az, {{0x00100000, 0x40000000}}, pattern.data(), pattern.size(), 1000);
    });
}

void App::PollFind()
{
    if (!m_findJob.valid() || m_findJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    m_findHits = m_findJob.get();
    if (m_findHits.empty())
    {
        m_findNote = "Not found.";
        return;
    }
    char note[64];
    snprintf(note, sizeof(note), "%zu%s found", m_findHits.size(), m_findHits.size() >= 1000 ? " (the first)" : "");
    m_findNote = note;
    m_findAt = 0;
    m_viewAddr = m_findHits[0] & ~0xFu;
    snprintf(m_viewText, sizeof(m_viewText), "%08X", m_viewAddr);
    m_selected = static_cast<int>(m_findHits[0] - m_viewAddr);
}

// ------------------------------------------------------------------ Find pointers

namespace
{
const uint32_t kOffsetChoices[] = {0x400, 0x1000, 0x2000, 0x4000, 0x10000};
const char *const kOffsetNames[] = {"0x400", "0x1000", "0x2000", "0x4000", "0x10000"};
const char *const kLevelNames[] = {"1", "2", "3", "4"};
} // namespace

void App::PointersPage()
{
    Ui::Title(ICON_LINK, "Find pointers",
              "Things the game creates while it runs can be at another address every time it starts. A chain of "
              "pointers from the game's static data finds them again, so an achievement keeps working.");
    ConnectionNotice();
    const bool ready = m_az.State() == AzState::Ready;

    if (m_pointers.Busy())
    {
        Ui::BeginCard("pbusy");
        Ui::Heading(m_pointers.Stage());
        ImGui::ProgressBar(m_pointers.Progress(), ImVec2(-1, Em(0.6f)), "");
        Ui::EndCard();
        return;
    }

    Ui::BeginCard("ptarget");
    Ui::Label("Address", Em(4.8f));
    ImGui::SetNextItemWidth(Em(7.5f));
    ImGui::PushFont(Ui::fonts.mono, 0.0f);
    ImGui::InputTextWithHint("##ptarget", "0871E944", m_ptrTarget, sizeof(m_ptrTarget), ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(Em(13.0f));
    if (ImGui::BeginCombo("##pickwatch", "From the watch list"))
    {
        if (m_watches.empty())
            ImGui::TextColored(Ui::kDim, "The watch list is empty");
        for (size_t i = 0; i < m_watches.size(); i++)
        {
            const Watch &w = m_watches[i];
            if (!w.resolved)
                continue;
            char label[160];
            snprintf(label, sizeof(label), "%s  (%s)##pw%zu", w.name.c_str(), Hex32(w.at).c_str(), i);
            if (ImGui::Selectable(label))
                FindPointersTo(w.at, w.type);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, Em(1.0f));
    Ui::Label("Size");
    ImGui::SetNextItemWidth(Em(6.5f));
    ImGui::Combo("##ptype", &m_ptrType, kTypeNames, kTypeCount);

    Ui::Label("Levels", Em(4.8f));
    ImGui::SetNextItemWidth(Em(4.5f));
    ImGui::Combo("##plevels", &m_ptrLevels, kLevelNames, 4);
    ImGui::SameLine(0, Em(1.0f));
    Ui::Label("Largest offset");
    ImGui::SetNextItemWidth(Em(6.5f));
    ImGui::Combo("##poffset", &m_ptrOffset, kOffsetNames, 5);
    ImGui::SameLine(0, Em(0.5f));
    Ui::HelpMarker("Levels: how many pointers a chain may go through. Largest offset: how far past where a pointer "
                   "points the value may be. More of either finds more chains, but takes longer and finds more that "
                   "don't last. 2 levels and 0x2000 are a good start.");
    ImGui::SameLine(0, Em(1.5f));
    double target = 0;
    const bool valid = ParseNumber(m_ptrTarget, target, true) && target >= 0x00100000 && target < 0x40000000;
    ImGui::BeginDisabled(!ready || !valid);
    if (Ui::PrimaryButton(ICON_LINK "   Find pointer chains"))
    {
        m_pointers.Start(m_az, static_cast<uint32_t>(target), m_ptrLevels + 1, kOffsetChoices[m_ptrOffset]);
        m_ptrNote.clear();
    }
    ImGui::EndDisabled();
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    if (!m_pointers.Done())
    {
        Ui::BeginCard("phow");
        Ui::Heading("How it works");
        Ui::Step(1, "Find the value's address now, with Search memory or with Find in memory in Compare saves. The "
                    "link button in the watch list brings a watched address here.");
        Ui::Step(2, "Find pointer chains to it.");
        Ui::Step(3, "Restart the game (or load another save), find the value's new address the same way, and keep "
                    "the chains that lead there. Repeat until a few are left.");
        Ui::Step(4, "Watch one. The watch list follows the chain, and { } makes a definitions line that does too.");
        Ui::EndCard();
        return;
    }
    if (!m_pointers.Message().empty())
    {
        Ui::Notice(ICON_WARN, Ui::kBad, m_pointers.Message().c_str());
        return;
    }

    const std::vector<PointerChain> &chains = m_pointers.Results();
    char summary[160];
    snprintf(summary, sizeof(summary), "%zu chain%s to %s", chains.size(), chains.size() == 1 ? "" : "s",
             Hex32(m_pointers.Target()).c_str());
    Ui::Pill(summary, Ui::kAccent, false);
    if (m_pointers.Capped())
    {
        ImGui::SameLine(0, Em(1.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kDim, "(the first %zu: narrow them down, or use fewer levels)", PointerScanner::kMostResults);
    }
    if (!m_ptrNote.empty())
    {
        ImGui::SameLine(0, Em(1.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kGood, ICON_CHECK "  %s", m_ptrNote.c_str());
    }
    ImGui::Dummy(ImVec2(0, Em(0.2f)));
    if (chains.empty())
    {
        Ui::Notice(ICON_INFO, Ui::kWarn,
                   "No chains lead there. Try more levels or a larger offset. A value in the game's static data "
                   "(below 0x08000000) doesn't need one: its address doesn't move.");
        return;
    }

    // Narrowing down, on one line so the chains keep the room.
    Ui::BeginCard("pnarrow");
    ImGui::AlignTextToFramePadding();
    Ui::Heading("Narrow down");
    ImGui::SameLine(0, Em(0.4f));
    Ui::HelpMarker("Restart the game (or load another save), find the value again, then keep the chains that still "
                   "lead to its new address, or that read its value. Repeat until a few are left.");
    ImGui::SameLine(0, Em(1.2f));
    ImGui::SetNextItemWidth(Em(7.0f));
    ImGui::PushFont(Ui::fonts.mono, 0.0f);
    ImGui::InputTextWithHint("##pnew", "new address", m_ptrNewAddress, sizeof(m_ptrNewAddress), ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::PopFont();
    ImGui::SameLine();
    double newAddress = 0;
    ImGui::BeginDisabled(!ready || !ParseNumber(m_ptrNewAddress, newAddress, true));
    if (ImGui::Button("Keep those leading here"))
    {
        const size_t before = chains.size();
        const size_t left = m_pointers.KeepLeadingTo(m_az, static_cast<uint32_t>(newAddress));
        m_ptrNote = std::to_string(before - left) + " dropped, " + std::to_string(left) + " left";
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0, Em(1.2f));
    Ui::Label("or");
    ImGui::SetNextItemWidth(Em(6.0f));
    ImGui::InputTextWithHint("##pvalue", "value", m_ptrValue, sizeof(m_ptrValue));
    ImGui::SameLine();
    double value = 0;
    ImGui::BeginDisabled(!ready || !ParseNumber(m_ptrValue, value));
    char keepLabel[64];
    snprintf(keepLabel, sizeof(keepLabel), "Keep those reading it (%s)", kTypeNames[m_ptrType]);
    if (ImGui::Button(keepLabel))
    {
        const size_t before = chains.size();
        const size_t left = m_pointers.KeepReading(m_az, kTypes[m_ptrType], value);
        m_ptrNote = std::to_string(before - left) + " dropped, " + std::to_string(left) + " left";
    }
    ImGui::EndDisabled();
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    const VType t = kTypes[m_ptrType];
    if (ImGui::BeginTable("chains", 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_PadOuterX,
                          ImVec2(0, TableHeight(6))))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Pointer chain", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Leads to now", ImGuiTableColumnFlags_WidthFixed, Em(8.0f));
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, Em(7.0f));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Em(2.4f));
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(chains.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++)
            {
                const PointerChain &c = chains[i];
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                Ui::TextMono(FormatChain(c).c_str());
                uint32_t at = 0;
                const bool ok = ResolveChain(m_az, c, at);
                ImGui::TableSetColumnIndex(1);
                if (ok)
                {
                    const ImVec4 colour = at == m_pointers.Target() ? Ui::kText : Ui::kWarn;
                    Ui::TextMono(Hex32(at).c_str(), &colour);
                    if (at != m_pointers.Target() && ImGui::IsItemHovered())
                        ImGui::SetTooltip("This chain leads somewhere else now.");
                }
                else
                    ImGui::TextColored(Ui::kDim, "broken");
                ImGui::TableSetColumnIndex(2);
                double v = 0;
                if (ok && ReadTyped(m_az, at, t, v))
                    Ui::TextMono(FormatValue(t, v).c_str());
                ImGui::TableSetColumnIndex(3);
                if (Ui::IconButton("w", ICON_EYE, "Add this chain to the watch list"))
                    AddWatch(c.base, t, "", c.offsets);
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
}

// ------------------------------------------------------------------ Guide

void App::GuidePage()
{
    Ui::Title(ICON_HELP, "Guide",
              "CTR Memory Engine reads the memory of a game running in Azahar and shows it by the addresses the 3DS "
              "uses: the same ones the 3DS Achievements tracker reads. It changes the game's memory only when you "
              "change a value.");
    const float width = std::min(ImGui::GetContentRegionAvail().x, Em(50.0f));
    ImGui::BeginChild("guide", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);

    Ui::BeginCard("see");
    Ui::Heading(ICON_SEARCH "   Find a number you can see");
    Ui::Hint("Lives, coins, a counter, a timer.");
    Ui::Step(1, "In Search memory, choose Equals, type the number you see, and press First scan. Try 1 byte for small "
                "numbers, 2 or 4 bytes for bigger ones.");
    Ui::Step(2, "Change the number in the game, type the new value and press Next scan. Repeat until a few addresses "
                "are left.");
    Ui::Step(3, "Press the eye on them to watch them, and check they follow the game.");
    Ui::Hint("A number that can go below zero needs a signed size. To find text, like a name, use Find in Browse "
             "memory.");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("hidden");
    Ui::Heading(ICON_EYE "   Find something you can't see");
    Ui::Hint("A flag, a boss beaten, a door opened.");
    Ui::Step(1, "Start with Find: Unknown (compare later), 1 byte.");
    Ui::Step(2, "Do the thing, then keep the ones that Changed (for a flag, \"A bit turned on\"). Wait or do "
                "something unrelated, then keep the ones that are Unchanged. Repeat; Undo steps back if a scan went "
                "wrong.");
    Ui::Step(3, "Or use the save: games usually record exactly these things (below).");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("saves");
    Ui::Heading(ICON_SAVE "   Use the save file");
    Ui::Step(1, "Leave this open while you play, and save in the game.");
    Ui::Step(2, "Do the thing, then save again.");
    Ui::Step(3, "In Compare saves, pick the two copies. The bytes that changed show where the game records it.");
    Ui::Step(4, "Find in memory gives that byte's 3DS address, which changes as you play, not only when you save.");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("change");
    Ui::Heading(ICON_EDIT "   Test what an address does");
    Ui::Hint("Change it and watch the game: the quickest way to be sure an address is the right one.");
    Ui::Step(1, "Click a value in the watch list, a search result or Browse memory, type a new one and press Enter. "
                "The game uses it straight away. In Browse memory, click a bit to flip it.");
    Ui::Step(2, "Press the lock on a watched value to freeze it: it's written back whenever the game changes it. "
                "Keep a counter from running out, or hold a flag on to see what it opens.");
    Ui::Step(3, "Press the lock again to let it go.");
    Ui::Hint("A save made after a change keeps it, so back up the save first. Changing the game's code (rather than "
             "its data) may not take effect: Azahar translates code before it runs it.");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("moves");
    Ui::Heading(ICON_LINK "   When the address moves");
    Ui::Hint("Things the game creates while it runs can be somewhere else after a restart. Check by restarting the "
             "game: if your address no longer holds the value, find a pointer to it.");
    Ui::Step(1, "Press the link button on the address in the watch list, then Find pointer chains.");
    Ui::Step(2, "Restart the game, find the value's new address again, and keep the chains that lead there.");
    Ui::Step(3, "Watch a chain that's left. Its { } line follows the pointers, so the achievement finds the value "
                "wherever the game puts it.");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("line");
    Ui::Heading(ICON_CODE "   Turn it into an achievement");
    Ui::Step(1, "In the watch list, press { } on the address to write a line for the game's definitions.txt.");
    Ui::Step(2, "Try it on your 3DS with 3DS Achievements.");
    Ui::Step(3, "Make sure it can't unlock by itself: on the title screen, with a new save, or after loading another "
                "save file. docs/finding-addresses.md in the 3DS Achievements repository explains more.");
    Ui::EndCard();
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    Ui::BeginCard("know");
    Ui::Heading(ICON_INFO "   Good to know");
    Ui::Hint("Some addresses move every time the game starts: things the game creates while it runs. Restart the "
             "game and check your address still holds the value. The save, and the game's static data (Code and "
             "static data), usually stay put.");
    Ui::EndCard();
    ImGui::EndChild();
}

// ------------------------------------------------------------------ the watch list

void App::WatchPanel()
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Ui::kAccent, ICON_EYE);
    ImGui::SameLine();
    Ui::Heading("Watch list");
    ImGui::SameLine();
    ImGui::TextColored(Ui::kDim, "%zu", m_watches.size());
    // What the last change of a value did (for a few seconds).
    if (!m_note.empty() && Ms() - m_noteAt < 6000)
    {
        ImGui::SameLine(0, Em(1.2f));
        ImGui::TextColored(m_noteBad ? Ui::kBad : Ui::kGood, "%s  %s", m_noteBad ? ICON_WARN : ICON_CHECK, m_note.c_str());
    }
    else if (m_az.State() == AzState::Ready && !m_az.CanWrite())
    {
        ImGui::SameLine(0, Em(1.2f));
        ImGui::TextColored(Ui::kDim, "Values can't be changed: Windows only lets this program read Azahar.");
    }
    ImGui::SameLine(ImGui::GetContentRegionMax().x - Em(8.5f));
    if (ImGui::Button(ICON_ADD "   Add address", ImVec2(Em(8.5f), 0)))
        ImGui::OpenPopup("add");
    AddPopup();

    if (m_watches.empty())
    {
        ImGui::Dummy(ImVec2(0, Em(0.2f)));
        Ui::Hint("Nothing here yet. Press the eye on a search result, a changed save byte or a byte in Browse "
                 "memory, or add an address yourself. Click a value to change it in the game, or press the lock to "
                 "freeze it.");
        return;
    }

    int remove = -1;
    const uint64_t now = Ms();
    if (ImGui::BeginTable("watches", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_PadOuterX,
                          ImVec2(0, ImGui::GetContentRegionAvail().y)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, Em(12.5f));
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, Em(4.6f));
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, Em(6.6f));
        ImGui::TableSetupColumn("Hex", ImGuiTableColumnFlags_WidthFixed, Em(6.0f));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Em(11.6f));
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(m_watches.size()); i++)
        {
            Watch &w = m_watches[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            const float flash = Flash(w.changedAt, now);
            if (flash > 0)
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, Ui::Col(Ui::kAccent, 0.10f * flash));
            else if (w.frozen)
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, Ui::Col(Ui::kFrozen, 0.07f));
            ImGui::TableSetColumnIndex(0);
            char name[96];
            snprintf(name, sizeof(name), "%s", w.name.c_str());
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##name", name, sizeof(name)))
                w.name = name;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
                ImGui::SetTooltip("Click to rename");
            if (ImGui::IsItemDeactivatedAfterEdit())
                SaveWatches();
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            if (w.IsChain())
            {
                Ui::TextMono(FormatChain(w.Chain()).c_str(), &Ui::kAccent);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("A pointer chain: it finds the value wherever the game puts it.\nNow at %s",
                                      w.resolved ? Hex32(w.at).c_str() : "(a pointer on the way can't be read)");
            }
            else
                Ui::TextMono(Hex32(w.va).c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            // (A signed size shortly, with a plus-minus sign, so the names keep their room.)
            static const char *const kShort[] = {"1 byte", "2 bytes", "4 bytes", "Float",
                                                 "1 byte \xC2\xB1", "2 bytes \xC2\xB1", "4 bytes \xC2\xB1"};
            ImGui::TextColored(Ui::kDim, "%s", kShort[static_cast<int>(w.type)]);
            if (VSigned(w.type) && ImGui::IsItemHovered())
                ImGui::SetTooltip("%s: it can go below zero", VTypeName(w.type));
            ImGui::TableSetColumnIndex(3);
            const bool openEdit = test.edit == i && !m_testEdited && w.haveLast;
            m_testEdited |= openEdit;
            EditableValue(w.at, w.type, w.haveLast && w.resolved, w.last,
                          w.frozen ? Ui::kFrozen : FlashColour(w.changedAt, now), w.frozen ? "It's frozen at this value." : nullptr,
                          openEdit);
            ImGui::TableSetColumnIndex(4);
            ImGui::AlignTextToFramePadding();
            if (w.haveLast)
                Ui::TextMono(HexOf(w.type, w.last).c_str(), &Ui::kDim);
            ImGui::TableSetColumnIndex(5);
            ImGui::BeginDisabled(!m_az.CanWrite() || (!w.frozen && !(w.haveLast && w.resolved)));
            ImGui::PushStyleColor(ImGuiCol_Text, w.frozen ? Ui::kFrozen : Ui::kText);
            if (Ui::IconButton("f", w.frozen ? ICON_LOCK : ICON_UNLOCK,
                               w.frozen ? "Frozen: written back whenever the game changes it. Click to let it go."
                                        : "Freeze it at this value: written back whenever the game changes it"))
                Freeze(w, !w.frozen);
            ImGui::PopStyleColor();
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (Ui::IconButton("l", ICON_CODE, "Make a line for definitions.txt"))
                OpenLine(i);
            ImGui::SameLine();
            if (Ui::IconButton("m", ICON_CHIP, "Show in Browse memory"))
                ShowInMemory(w.resolved ? w.at : w.va);
            ImGui::SameLine();
            ImGui::BeginDisabled(!w.resolved);
            if (Ui::IconButton("p", ICON_LINK, "Find pointers to it, so it can be found after the game restarts"))
                FindPointersTo(w.at, w.type);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (Ui::IconButton("r", ICON_TRASH, "Remove from the watch list"))
                remove = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (remove >= 0)
    {
        m_watches.erase(m_watches.begin() + remove);
        SaveWatches();
    }
}

// A value the game can be given: shown as text; a click on it opens a box, and Enter writes what's typed
// (Esc, or clicking elsewhere, leaves it as it was). Not changeable while it can't be read, or while
// Windows only lets us read the emulator. `more`: a line for its tooltip. `open`: open the box now.
bool App::EditableValue(uint32_t va, VType t, bool have, double value, const ImVec4 &colour, const char *more, bool open)
{
    ImGui::PushID("value");
    const ImGuiID id = ImGui::GetID("box");
    const bool canEdit = have && m_az.CanWrite();
    bool wrote = false;
    if (open && canEdit)
    {
        m_editId = id;
        snprintf(m_editText, sizeof(m_editText), "%s", FormatValue(t, value).c_str());
        m_editFocus = true;
    }
    if (m_editId == id && canEdit)
    {
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (m_editFocus)
        {
            ImGui::SetKeyboardFocusHere();
            m_editFocus = false;
        }
        ImGui::PushFont(Ui::fonts.mono, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, Ui::kAccent);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        const bool enter = ImGui::InputText("##box", m_editText, sizeof(m_editText),
                                            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Enter: change it in the game   Esc: leave it");
        if (enter)
        {
            uint8_t bytes[4];
            std::string why;
            if (!EncodeValue(t, m_editText, bytes, &why))
            {
                Note(why, true);
                m_editFocus = true;     // (still open, to fix it)
            }
            else
            {
                wrote = WriteValue(va, t, bytes);
                m_editId = 0;
            }
        }
        else if (ImGui::IsItemDeactivated())
            m_editId = 0;
    }
    else
    {
        // The value, and over its cell a button to open the box.
        const ImVec2 cell = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        if (have)
            Ui::TextMono(FormatValue(t, value).c_str(), &colour);
        else
            ImGui::TextColored(Ui::kDim, "unreadable");
        if (canEdit)
        {
            ImGui::SetCursorScreenPos(cell);
            if (ImGui::InvisibleButton("##open", ImVec2(width, ImGui::GetFrameHeight())))
            {
                m_editId = id;
                snprintf(m_editText, sizeof(m_editText), "%s", FormatValue(t, value).c_str());
                m_editFocus = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                    Ui::Col(Ui::kAccent, 0.55f), Em(0.25f));
                if (more)
                    ImGui::SetTooltip("Click to change it in the game\n%s", more);
                else
                    ImGui::SetTooltip("Click to change it in the game");
            }
        }
        else if (have && more && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", more);
    }
    ImGui::PopID();
    return wrote;
}

// Writes a value into the game. A frozen value it overlaps keeps the new bytes, or it would put back
// what was there.
bool App::WriteValue(uint32_t va, VType t, const uint8_t *bytes)
{
    const int n = VSize(t);
    if (!m_az.Write(va, bytes, n))
    {
        Note("Couldn't change " + Hex32(va) +
                 (m_az.CanWrite() ? ": nothing of the game is there." : ": Windows only lets this program read Azahar."),
             true);
        return false;
    }
    for (Watch &w : m_watches)
        if (w.frozen && w.resolved)
            for (int k = 0; k < n; k++)
                if (va + k >= w.at && va + k < w.at + VSize(w.type))
                    w.frozenBytes[va + k - w.at] = bytes[k];
    Note("Set " + Hex32(va) + " to " + FormatValue(t, Decode(t, bytes)) + " (" + HexOf(t, Decode(t, bytes)) + ")", false);
    return true;
}

void App::Freeze(Watch &w, bool on)
{
    if (!on)
    {
        w.frozen = false;
        Note("Let go of " + w.name + ": the game can change it again.", false);
        return;
    }
    uint8_t bytes[4];
    if (!w.resolved || !m_az.Read(w.at, bytes, VSize(w.type)))
    {
        Note("Can't freeze " + w.name + ": it can't be read.", true);
        return;
    }
    std::memcpy(w.frozenBytes, bytes, VSize(w.type));
    w.frozen = true;
    Note("Froze " + w.name + " at " + FormatValue(w.type, Decode(w.type, bytes)) + ".", false);
}

void App::Note(const std::string &text, bool bad)
{
    m_note = text;
    m_noteBad = bad;
    m_noteAt = Ms();
}

void App::AddPopup()
{
    ImGui::SetNextWindowSize(ImVec2(Em(22.0f), 0));
    if (!ImGui::BeginPopup("add"))
        return;
    Ui::Heading("Add an address");
    ImGui::Dummy(ImVec2(0, Em(0.2f)));
    if (ImGui::BeginTable("addform", 2))
    {
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, Em(5.0f));
        ImGui::TableSetupColumn("field", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kDim, "Address");
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1);
        ImGui::PushFont(Ui::fonts.mono, 0.0f);
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##addaddress", "0x0058799A", m_addAddress, sizeof(m_addAddress),
                                 ImGuiInputTextFlags_CharsHexadecimal);
        ImGui::PopFont();
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kDim, "Size");
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##addtype", &m_addType, kTypeNames, kTypeCount);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kDim, "Name");
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##addname", "optional", m_addName, sizeof(m_addName));
        ImGui::EndTable();
    }
    ImGui::Dummy(ImVec2(0, Em(0.2f)));
    double a = 0;
    const bool valid = ParseNumber(m_addAddress, a, true);
    ImGui::BeginDisabled(!valid);
    if (Ui::PrimaryButton(ICON_ADD "   Add"))
    {
        AddWatch(static_cast<uint32_t>(a), kTypes[m_addType], m_addName);
        m_addAddress[0] = m_addName[0] = '\0';
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel"))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ------------------------------------------------------------------ the definitions-line maker

void App::OpenLine(int i)
{
    const Watch &w = m_watches[i];
    m_lineWatch = i;
    m_lineOpen = true;
    const std::string base = w.name.rfind("Value at ", 0) == 0 || w.name.rfind("Save offset", 0) == 0 ? "" : w.name;
    snprintf(m_lineId, sizeof(m_lineId), "%s", IdFrom(base).c_str());
    snprintf(m_lineName, sizeof(m_lineName), "%s", base.c_str());
    m_lineDesc[0] = 0;
    snprintf(m_lineValue, sizeof(m_lineValue), "%s", w.haveLast ? FormatValue(w.type, w.last).c_str() : "1");
}

void App::LinePopup()
{
    static uint64_t copiedAt = 0;
    if (m_lineOpen)
    {
        ImGui::OpenPopup("Make a definitions line");
        m_lineOpen = false;
        copiedAt = 0;
    }
    ImGui::SetNextWindowSize(ImVec2(Em(44.0f), 0), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Em(1.2f), Em(1.0f)));
    const bool open = ImGui::BeginPopupModal("Make a definitions line", nullptr, ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if (!open)
        return;
    if (m_lineWatch < 0 || m_lineWatch >= static_cast<int>(m_watches.size()))
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const Watch &w = m_watches[m_lineWatch];
    ImGui::PushFont(Ui::fonts.bold, Ui::kBodySize * 1.2f);
    ImGui::TextColored(Ui::kAccent, ICON_CODE);
    ImGui::SameLine();
    ImGui::TextUnformatted("Make a definitions line");
    ImGui::PopFont();
    ImGui::TextColored(Ui::kDim, "%s  \xC2\xB7  %s at %s", w.name.c_str(), VTypeName(w.type),
                       w.IsChain() ? FormatChain(w.Chain()).c_str() : Hex32(w.va).c_str());
    ImGui::Dummy(ImVec2(0, Em(0.3f)));

    if (ImGui::BeginTable("lineform", 2))
    {
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, Em(8.0f));
        ImGui::TableSetupColumn("field", ImGuiTableColumnFlags_WidthStretch);
        auto row = [](const char *label) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(Ui::kDim, "%s", label);
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-1);
        };
        row("ID");
        ImGui::PushFont(Ui::fonts.mono, 0.0f);
        ImGui::InputText("##id", m_lineId, sizeof(m_lineId), ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank);
        ImGui::PopFont();
        row("Name");
        ImGui::InputTextWithHint("##lname", "What the player sees", m_lineName, sizeof(m_lineName));
        row("Description");
        ImGui::InputTextWithHint("##ldesc", "What to do to earn it", m_lineDesc, sizeof(m_lineDesc));
        row("Points");
        ImGui::SetNextItemWidth(Em(8.0f));
        ImGui::InputInt("##points", &m_linePoints);
        m_linePoints = std::clamp(m_linePoints, 0, 1000);
        row("Unlocks when it");
        const char *cmps[] = {"is exactly", "is at least", "has bit"};
        ImGui::SetNextItemWidth(Em(9.0f));
        ImGui::Combo("##cmp", &m_lineCmp, cmps, 3);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(Em(8.0f));
        ImGui::InputTextWithHint("##lvalue", m_lineCmp == 2 ? "0 to 7" : "", m_lineValue, sizeof(m_lineValue));
        if (m_lineCmp == 2)
        {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(Ui::kDim, "on");
        }
        ImGui::EndTable();
    }

    std::string line, problem;
    double value = 0;
    const int bits = VSize(w.type) * 8;
    const double lowest = VSigned(w.type) ? -std::ldexp(1.0, bits - 1) : 0.0;
    const double highest = std::ldexp(1.0, VSigned(w.type) ? bits - 1 : bits) - 1;
    if (w.type == VType::F32)
        problem = "Simple lines read whole numbers, not floats. A float needs an rc: condition line (see the guide).";
    else if (m_lineCmp == 2 && (!ParseNumber(m_lineValue, value) || value < 0 || value != std::floor(value) || value >= bits))
        problem = "Type the bit's number, from 0 to " + std::to_string(bits - 1) + ".";
    else if (m_lineCmp != 2 && (!ParseNumber(m_lineValue, value) || value != std::floor(value)))
        problem = "The value has to be a whole number.";
    else if (m_lineCmp == 1 && VSigned(w.type))
        problem = "Lines compare values without their sign, so \"is at least\" can't work for a signed value. Use \"is "
                  "exactly\", or watch it unsigned if it never goes below 0.";
    else if (m_lineCmp != 2 && (value < lowest || value > highest))
        problem = value < 0 && !VSigned(w.type) ? "The value has to be 0 or more (or watch it as signed)."
                                                : "That value doesn't fit in this size.";
    else if (m_lineId[0] == '\0')
        problem = "Give it an ID.";
    else if (m_lineCmp == 2)
    {
        // A bit: rcheevos' 0xM to 0xT read bits 0 to 7 of a byte; bit n of a bigger value is in byte n / 8.
        const int bit = static_cast<int>(value);
        const char size[4] = {'0', 'x', static_cast<char>('M' + bit % 8), 0};
        char b[700];
        if (w.IsChain())
            snprintf(b, sizeof(b), "%s rc:%s=1 %s | %s | %d", m_lineId, ChainCondition(w.Chain(), size, bit / 8).c_str(),
                     m_lineName[0] ? m_lineName : m_lineId, m_lineDesc, m_linePoints);
        else
            snprintf(b, sizeof(b), "%s rc:%s%08x=1 %s | %s | %d", m_lineId, size, w.va + bit / 8,
                     m_lineName[0] ? m_lineName : m_lineId, m_lineDesc, m_linePoints);
        line = b;
    }
    else
    {
        if (value < 0)
            value += std::ldexp(1.0, bits);     // a signed value as it's stored (lines compare without the sign)
        char b[700];
        if (w.IsChain())    // a condition line: rc:I:<base>_..._<size><last offset><compare><value>
            snprintf(b, sizeof(b), "%s rc:%s%s%.0f %s | %s | %d", m_lineId, ChainCondition(w.Chain(), w.type).c_str(),
                     m_lineCmp == 1 ? ">=" : "=", value, m_lineName[0] ? m_lineName : m_lineId, m_lineDesc, m_linePoints);
        else
            snprintf(b, sizeof(b), "%s %s %d %s%.0f %s | %s | %d", m_lineId, Hex32(w.va).c_str(), VSize(w.type),
                     m_lineCmp == 1 ? ">=" : "", value, m_lineName[0] ? m_lineName : m_lineId, m_lineDesc, m_linePoints);
        line = b;
    }
    ImGui::Dummy(ImVec2(0, Em(0.4f)));
    if (!problem.empty())
        Ui::Notice(ICON_WARN, Ui::kWarn, problem.c_str());
    else
    {
        Ui::Heading("Add this line to the game's definitions.txt");
        char copy[600];
        snprintf(copy, sizeof(copy), "%s", line.c_str());
        ImGui::PushFont(Ui::fonts.mono, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.08f, 0.09f, 0.11f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, Ui::kAccent);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##line", copy, sizeof(copy), ImGuiInputTextFlags_ReadOnly);
        ImGui::PopStyleColor(2);
        ImGui::PopFont();
    }
    ImGui::Dummy(ImVec2(0, Em(0.3f)));
    ImGui::BeginDisabled(!problem.empty());
    if (Ui::PrimaryButton(ICON_COPY "   Copy"))
    {
        ImGui::SetClipboardText(line.c_str());
        copiedAt = Ms();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Close"))
        ImGui::CloseCurrentPopup();
    if (copiedAt && Ms() - copiedAt < 2000)
    {
        ImGui::SameLine(0, Em(1.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Ui::kGood, ICON_CHECK "  Copied");
    }
    ImGui::Dummy(ImVec2(0, Em(0.2f)));
    Ui::Hint("Before sharing it, check it can't unlock by itself: on the title screen, with a new save, or after "
             "loading another save file.");
    ImGui::EndPopup();
}
