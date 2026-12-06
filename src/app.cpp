#include "app.h"
#include "util.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace
{
const ImVec4 kGood(0.45f, 0.85f, 0.45f, 1.0f);
const ImVec4 kWarn(0.95f, 0.75f, 0.30f, 1.0f);
const ImVec4 kBad(0.95f, 0.45f, 0.40f, 1.0f);
const ImVec4 kFlash(1.0f, 0.85f, 0.25f, 1.0f);
const ImVec4 kDim(0.6f, 0.6f, 0.65f, 1.0f);

const VType kTypes[] = {VType::U8, VType::U16, VType::U32, VType::F32};
const char *const kTypeNames[] = {"1 byte", "2 bytes", "4 bytes", "Float"};
const Cmp kFirstCmps[] = {Cmp::Exact, Cmp::Unknown, Cmp::Greater, Cmp::Less, Cmp::Between};
const Cmp kNextCmps[] = {Cmp::Exact,       Cmp::Changed,     Cmp::Unchanged, Cmp::Increased, Cmp::Decreased,
                         Cmp::IncreasedBy, Cmp::DecreasedBy, Cmp::Greater,   Cmp::Less,      Cmp::Between};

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
    }
    return "u8";
}

int TypeIndex(VType t)
{
    for (int i = 0; i < 4; i++)
        if (kTypes[i] == t)
            return i;
    return 0;
}

uint64_t Ms() { return GetTickCount64(); }

// A label before the next widget (ImGui puts them after). Call it before SetNextItemWidth.
void Label(const char *text)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine();
}

// The same for the line maker's form: the widgets start in one column.
void FormLabel(const char *text)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine(170);
}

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
        snprintf(b, sizeof(b), t == VType::U8 ? "0x%02X" : t == VType::U16 ? "0x%04X" : "0x%08X",
                 static_cast<unsigned>(v));
    return b;
}

// "Bit 3 on, bit 0 off" for a byte that went from a to b.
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
} // namespace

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

    // Watch values, and when they last changed.
    const uint64_t now = Ms();
    if (m_az.State() == AzState::Ready)
        for (Watch &w : m_watches)
        {
            double v;
            if (!ReadTyped(m_az, w.va, w.type, v))
                continue;
            if (w.haveLast && v != w.last)
                w.changedAt = now;
            w.last = v;
            w.haveLast = true;
        }
}

void App::RunTest()
{
    if (!test.active || m_az.State() != AzState::Ready || !m_az.TitleId() || m_title != m_az.TitleId())
        return;
    if (!m_testStarted)
    {
        m_testStarted = true;
        for (const auto &[va, type] : test.watches)
            AddWatch(va, type, "");
        if (test.memory)
            ShowInMemory(test.memory);
        if (test.line >= 0 && test.line < static_cast<int>(m_watches.size()))
            OpenLine(test.line);
        if (test.scan)
            m_scan.First(m_az, Ranges(), test.scanType, true, Cmp::Exact, test.scanValue, 0);
        m_requestTab = test.tab;
    }
    if (!m_scan.Busy())
        m_testFrames++;
}

void App::Frame()
{
    Update();
    RunTest();
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("CTR Memory Engine", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    StatusBar();
    ImGui::Separator();
    if (ImGui::BeginTabBar("tabs"))
    {
        const char *const names[] = {"Search", "Watch list", "Memory", "Save files", "Help"};
        for (int i = 0; i < 5; i++)
        {
            if (!ImGui::BeginTabItem(names[i], nullptr, m_requestTab == i ? ImGuiTabItemFlags_SetSelected : 0))
                continue;
            switch (i)
            {
            case 0: SearchTab(); break;
            case 1: WatchTab(); break;
            case 2: MemoryTab(); break;
            case 3: SavesTab(); break;
            case 4: HelpTab(); break;
            }
            ImGui::EndTabItem();
        }
        m_requestTab = -1;
        ImGui::EndTabBar();
    }
    LinePopup();
    ImGui::End();
}

void App::StatusBar()
{
    const AzState s = m_az.State();
    const ImVec4 colour = s == AzState::Ready ? kGood : s == AzState::Searching || s == AzState::NoGame ? kWarn : kBad;
    ImGui::TextColored(colour, "%s", s == AzState::Ready ? "Connected" : s == AzState::Searching ? "Looking" : "Not connected");
    ImGui::SameLine();
    ImGui::TextUnformatted(m_az.StatusText().c_str());
    if (m_az.Pid())
    {
        std::string game = m_az.WindowTitle();
        if (m_az.TitleId())
            game += (game.empty() ? "" : "  ") + std::string("(title ID ") + TitleHex(m_az.TitleId()) + ")";
        ImGui::TextColored(kDim, "%s", game.empty() ? "Game: unknown" : game.c_str());
    }
}

void App::SearchTab()
{
    const bool ready = m_az.State() == AzState::Ready;
    if (m_scan.Busy())
    {
        ImGui::TextUnformatted("Searching...");
        ImGui::ProgressBar(m_scan.Progress(), ImVec2(-1, 0));
        return;
    }

    auto valueInputs = [&](Cmp c) {
        if (NeedsA(c))
        {
            Label(c == Cmp::Between ? "From" : "Value");
            ImGui::SetNextItemWidth(160);
            ImGui::InputText("##a", m_valueA, sizeof(m_valueA));
        }
        if (c == Cmp::Between)
        {
            ImGui::SameLine();
            Label("to");
            ImGui::SetNextItemWidth(160);
            ImGui::InputText("##b", m_valueB, sizeof(m_valueB));
        }
    };
    auto parseValues = [&](Cmp c, double &a, double &b) {
        a = b = 0;
        if (NeedsA(c) && !ParseNumber(m_valueA, a))
        {
            m_searchError = "Type a number (like 5, or 0x1F for hex).";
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

    if (!m_scan.Started())
    {
        ImGui::TextWrapped("Look for a number the game keeps: lives, coins, a counter. Search for its value now, change it "
                           "in the game, then search again for the new value until only a few addresses are left. For "
                           "something you can't see, start with \"Unknown\" and then use Changed / Unchanged.");
        ImGui::Spacing();
        Label("Value size");
        ImGui::SetNextItemWidth(160);
        ImGui::Combo("##size", &m_type, kTypeNames, 4);
        ImGui::SameLine();
        ImGui::Checkbox("Aligned only (faster; almost every value is)", &m_aligned);
        ImGui::TextUnformatted("Where to look:");
        ImGui::Checkbox("Code and static data", &m_rangeCode);
        ImGui::SameLine();
        ImGui::Checkbox("Heap", &m_rangeHeap);
        ImGui::SameLine();
        ImGui::Checkbox("Linear memory", &m_rangeLinear);
        ImGui::SameLine();
        ImGui::Checkbox("Other", &m_rangeOther);
        const char *names[5];
        for (int i = 0; i < 5; i++)
            names[i] = CmpName(kFirstCmps[i]);
        Label("Search for");
        ImGui::SetNextItemWidth(220);
        ImGui::Combo("##first", &m_firstCmp, names, 5);
        valueInputs(kFirstCmps[m_firstCmp]);
        ImGui::BeginDisabled(!ready);
        if (ImGui::Button("First scan"))
        {
            double a, b;
            if (parseValues(kFirstCmps[m_firstCmp], a, b))
                m_scan.First(m_az, Ranges(), kTypes[m_type], m_aligned, kFirstCmps[m_firstCmp], a, b);
        }
        ImGui::EndDisabled();
        if (!ready)
            ImGui::TextColored(kWarn, "Start a game in Azahar first.");
    }
    else
    {
        ImGui::Text("Scan %d: %llu address%s left (%s values).", m_scan.Round(), static_cast<unsigned long long>(m_scan.Count()),
                    m_scan.Count() == 1 ? "" : "es", VTypeName(m_scan.Type()));
        const char *names[10];
        for (int i = 0; i < 10; i++)
            names[i] = CmpName(kNextCmps[i]);
        Label("Keep the ones that");
        ImGui::SetNextItemWidth(220);
        ImGui::Combo("##next", &m_nextCmp, names, 10);
        valueInputs(kNextCmps[m_nextCmp]);
        ImGui::BeginDisabled(!ready);
        if (ImGui::Button("Next scan"))
        {
            double a, b;
            if (parseValues(kNextCmps[m_nextCmp], a, b))
                m_scan.Next(m_az, kNextCmps[m_nextCmp], a, b);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Start over"))
            m_scan.Reset();
        ImGui::TextColored(kDim, "\"Changed\" etc. compare with the last scan. Change the value in the game between scans.");
    }
    if (!m_searchError.empty())
        ImGui::TextColored(kBad, "%s", m_searchError.c_str());
    if (!m_scan.Message().empty())
        ImGui::TextColored(kBad, "%s", m_scan.Message().c_str());

    if (!m_scan.Started())
        return;
    ImGui::Separator();
    if (m_scan.Listed().empty() && m_scan.Count() > 0)
    {
        ImGui::TextWrapped("Too many to list (%llu). Change the value in the game and scan again to narrow them down.",
                           static_cast<unsigned long long>(m_scan.Count()));
        return;
    }
    const VType t = m_scan.Type();
    if (ImGui::BeginTable("results", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, ImGui::GetContentRegionAvail().y)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed, 140);
        ImGui::TableSetupColumn("At the last scan", ImGuiTableColumnFlags_WidthFixed, 140);
        ImGui::TableSetupColumn("Hex now", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("");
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
                if (mono)
                    ImGui::PushFont(mono, 0.0f);
                ImGui::TextUnformatted(Hex32(va).c_str());
                if (mono)
                    ImGui::PopFont();
                double now = 0, last = 0;
                const bool haveNow = ReadTyped(m_az, va, t, now);
                const bool haveLast = m_scan.LastValue(va, last);
                ImGui::TableSetColumnIndex(1);
                if (haveNow)
                    ImGui::TextColored(haveLast && now != last ? kFlash : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s",
                                       FormatValue(t, now).c_str());
                else
                    ImGui::TextColored(kDim, "unreadable");
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(haveLast ? FormatValue(t, last).c_str() : "");
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(haveNow ? HexOf(t, now).c_str() : "");
                ImGui::TableSetColumnIndex(4);
                if (ImGui::SmallButton("Watch"))
                    AddWatch(va, t, "");
                ImGui::SameLine();
                if (ImGui::SmallButton("Memory"))
                    ShowInMemory(va);
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
}

void App::AddWatch(uint32_t va, VType type, const std::string &name)
{
    for (const Watch &w : m_watches)
        if (w.va == va && w.type == type)
            return;
    Watch w;
    w.va = va;
    w.type = type;
    w.name = name.empty() ? "Value at " + Hex32(va) : name;
    m_watches.push_back(w);
    SaveWatches();
}

void App::ShowInMemory(uint32_t va)
{
    m_viewAddr = va & ~0xFu;
    snprintf(m_viewText, sizeof(m_viewText), "%08X", m_viewAddr);
    m_selected = static_cast<int>(va - m_viewAddr);
    m_requestTab = 2;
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
        double a;
        if (!ParseNumber(addr, a))
            continue;
        Watch w;
        w.va = static_cast<uint32_t>(a);
        w.type = type == "u16" ? VType::U16 : type == "u32" ? VType::U32 : type == "f32" ? VType::F32 : VType::U8;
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
    f << "# CTR Memory Engine watch list for " << TitleHex(m_title) << ": address, size, name\n";
    for (const Watch &w : m_watches)
        f << Hex32(w.va) << ' ' << TypeToken(w.type) << ' ' << w.name << '\n';
}

void App::WatchTab()
{
    ImGui::TextWrapped("Addresses you're keeping an eye on. Values that just changed light up. Use \"Line\" to turn one "
                       "into a line for the game's definitions.txt. The list is kept per game.");
    Label("Address");
    ImGui::SetNextItemWidth(130);
    ImGui::InputText("##addaddress", m_addAddress, sizeof(m_addAddress), ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::SameLine();
    Label("Size");
    ImGui::SetNextItemWidth(110);
    ImGui::Combo("##addtype", &m_addType, kTypeNames, 4);
    ImGui::SameLine();
    Label("Name");
    ImGui::SetNextItemWidth(220);
    ImGui::InputText("##addname", m_addName, sizeof(m_addName));
    ImGui::SameLine();
    if (ImGui::Button("Add"))
    {
        double a;
        if (ParseNumber(m_addAddress, a, true))
        {
            AddWatch(static_cast<uint32_t>(a), kTypes[m_addType], m_addName);
            m_addAddress[0] = m_addName[0] = '\0';
        }
    }
    ImGui::Spacing();

    int remove = -1;
    const uint64_t now = Ms();
    if (ImGui::BeginTable("watches", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, ImGui::GetContentRegionAvail().y)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 80);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 130);
        ImGui::TableSetupColumn("Hex", ImGuiTableColumnFlags_WidthFixed, 110);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 190);
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(m_watches.size()); i++)
        {
            Watch &w = m_watches[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            char name[96];
            snprintf(name, sizeof(name), "%s", w.name.c_str());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##name", name, sizeof(name)))
                w.name = name;
            if (ImGui::IsItemDeactivatedAfterEdit())
                SaveWatches();
            ImGui::TableSetColumnIndex(1);
            if (mono)
                ImGui::PushFont(mono, 0.0f);
            ImGui::TextUnformatted(Hex32(w.va).c_str());
            if (mono)
                ImGui::PopFont();
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(VTypeName(w.type));
            ImGui::TableSetColumnIndex(3);
            const bool recent = w.changedAt && now - w.changedAt < 1500;
            if (w.haveLast)
                ImGui::TextColored(recent ? kFlash : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s",
                                   FormatValue(w.type, w.last).c_str());
            else
                ImGui::TextColored(kDim, "unreadable");
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(w.haveLast ? HexOf(w.type, w.last).c_str() : "");
            ImGui::TableSetColumnIndex(5);
            if (ImGui::SmallButton("Line"))
                OpenLine(i);
            ImGui::SameLine();
            if (ImGui::SmallButton("Memory"))
                ShowInMemory(w.va);
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove"))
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
    if (m_lineOpen)
    {
        ImGui::OpenPopup("Make a definitions line");
        m_lineOpen = false;
    }
    ImGui::SetNextWindowSize(ImVec2(760, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Make a definitions line", nullptr))
        return;
    if (m_lineWatch < 0 || m_lineWatch >= static_cast<int>(m_watches.size()))
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const Watch &w = m_watches[m_lineWatch];
    ImGui::Text("%s, %s at %s", w.name.c_str(), VTypeName(w.type), Hex32(w.va).c_str());
    ImGui::Spacing();
    FormLabel("ID (A-Z, 0-9, _)");
    ImGui::InputText("##id", m_lineId, sizeof(m_lineId), ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank);
    FormLabel("Name");
    ImGui::InputText("##lname", m_lineName, sizeof(m_lineName));
    FormLabel("Description");
    ImGui::InputText("##ldesc", m_lineDesc, sizeof(m_lineDesc));
    FormLabel("Points");
    ImGui::SetNextItemWidth(120);
    ImGui::InputInt("##points", &m_linePoints);
    m_linePoints = std::clamp(m_linePoints, 0, 1000);
    const char *cmps[] = {"is exactly", "is at least"};
    FormLabel("Unlocks when it");
    ImGui::SetNextItemWidth(160);
    ImGui::Combo("##cmp", &m_lineCmp, cmps, 2);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::InputText("##lvalue", m_lineValue, sizeof(m_lineValue));

    std::string line, problem;
    double value = 0;
    if (w.type == VType::F32)
        problem = "Simple lines read whole numbers, not floats. A float needs an rc: condition line (see the guide).";
    else if (!ParseNumber(m_lineValue, value) || value < 0 || value != std::floor(value))
        problem = "The value has to be a whole number, 0 or more.";
    else if (value > (w.type == VType::U8 ? 255.0 : w.type == VType::U16 ? 65535.0 : 4294967295.0))
        problem = "That value doesn't fit in this size.";
    else if (m_lineId[0] == '\0')
        problem = "Give it an ID.";
    else
    {
        char b[600];
        snprintf(b, sizeof(b), "%s %s %d %s%.0f %s | %s | %d", m_lineId, Hex32(w.va).c_str(), VSize(w.type),
                 m_lineCmp == 1 ? ">=" : "", value, m_lineName[0] ? m_lineName : m_lineId, m_lineDesc, m_linePoints);
        line = b;
    }
    ImGui::Spacing();
    if (!problem.empty())
        ImGui::TextColored(kWarn, "%s", problem.c_str());
    else
    {
        ImGui::TextUnformatted("Add this line to the game's definitions.txt:");
        if (mono)
            ImGui::PushFont(mono, 0.0f);
        char copy[600];
        snprintf(copy, sizeof(copy), "%s", line.c_str());
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##line", copy, sizeof(copy), ImGuiInputTextFlags_ReadOnly);
        if (mono)
            ImGui::PopFont();
        if (ImGui::Button("Copy"))
            ImGui::SetClipboardText(line.c_str());
        ImGui::SameLine();
    }
    if (ImGui::Button("Close"))
        ImGui::CloseCurrentPopup();
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("Before sharing it, check it can't unlock by itself: on the title screen, with a new save, or after "
                       "loading another save file. The guide explains how.");
    ImGui::PopStyleColor();
    ImGui::EndPopup();
}

void App::MemoryTab()
{
    Label("Address");
    ImGui::SetNextItemWidth(130);
    if (ImGui::InputText("##viewaddress", m_viewText, sizeof(m_viewText),
                         ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue))
    {
        double a;
        if (ParseNumber(m_viewText, a, true))
            m_viewAddr = static_cast<uint32_t>(a) & ~0xFu;
    }
    ImGui::SameLine();
    if (ImGui::Button("Go"))
    {
        double a;
        if (ParseNumber(m_viewText, a, true))
            m_viewAddr = static_cast<uint32_t>(a) & ~0xFu;
    }
    ImGui::SameLine();
    if (ImGui::Button("- 0x100"))
        m_viewAddr -= 0x100;
    ImGui::SameLine();
    if (ImGui::Button("+ 0x100"))
        m_viewAddr += 0x100;
    ImGui::SameLine();
    if (ImGui::Button("- 0x1000"))
        m_viewAddr -= 0x1000;
    ImGui::SameLine();
    if (ImGui::Button("+ 0x1000"))
        m_viewAddr += 0x1000;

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

    if (mono)
        ImGui::PushFont(mono, 0.0f);
    const float cell = ImGui::CalcTextSize("00").x + 6;
    for (int row = 0; row < 16; row++)
    {
        const uint32_t rowAddr = m_viewAddr + row * 16;
        ImGui::TextColored(kDim, "%08X", rowAddr);
        for (int col = 0; col < 16; col++)
        {
            const int i = row * 16 + col;
            ImGui::SameLine(0, col == 8 ? 14.0f : 4.0f);
            if (bytes[i] != m_viewPrev[i])
                m_viewChanged[i] = now;
            m_viewPrev[i] = bytes[i];
            char label[16];
            if (okAt(i))
                snprintf(label, sizeof(label), "%02X##b%d", bytes[i], i);
            else
                snprintf(label, sizeof(label), "??##b%d", i);
            const bool recent = m_viewChanged[i] && now - m_viewChanged[i] < 1000;
            if (recent)
                ImGui::PushStyleColor(ImGuiCol_Text, kFlash);
            else if (!okAt(i) || bytes[i] == 0)
                ImGui::PushStyleColor(ImGuiCol_Text, kDim);
            else
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
            if (ImGui::Selectable(label, m_selected == i, 0, ImVec2(cell - 6, 0)))
                m_selected = i;
            ImGui::PopStyleColor();
        }
        ImGui::SameLine(0, 16.0f);
        char text[17];
        for (int col = 0; col < 16; col++)
        {
            const uint8_t c = bytes[row * 16 + col];
            text[col] = c >= 32 && c < 127 ? static_cast<char>(c) : '.';
        }
        text[16] = '\0';
        ImGui::TextColored(kDim, "%s", text);
    }
    if (mono)
        ImGui::PopFont();

    ImGui::Separator();
    if (m_selected < 0 || m_selected >= 256)
    {
        ImGui::TextColored(kDim, "Click a byte to see the values that start there.");
        return;
    }
    const uint32_t va = m_viewAddr + m_selected;
    ImGui::Text("At %s:", Hex32(va).c_str());
    uint8_t b[4];
    const bool ok = m_az.Read(va, b, 4);
    if (!ok)
    {
        ImGui::TextColored(kDim, "Not readable (nothing of the game is at this address).");
        return;
    }
    uint16_t u16;
    uint32_t u32;
    float f;
    std::memcpy(&u16, b, 2);
    std::memcpy(&u32, b, 4);
    std::memcpy(&f, b, 4);
    ImGui::Text("1 byte: %u (signed %d)    2 bytes: %u (signed %d)    4 bytes: %u (signed %d)    float: %.6g", b[0],
                static_cast<int8_t>(b[0]), u16, static_cast<int16_t>(u16), u32, static_cast<int32_t>(u32), f);
    ImGui::Text("Bits of the byte (7..0): %d%d%d%d %d%d%d%d", (b[0] >> 7) & 1, (b[0] >> 6) & 1, (b[0] >> 5) & 1,
                (b[0] >> 4) & 1, (b[0] >> 3) & 1, (b[0] >> 2) & 1, (b[0] >> 1) & 1, b[0] & 1);
    ImGui::TextUnformatted("Watch it as:");
    for (int i = 0; i < 4; i++)
    {
        ImGui::SameLine();
        if (ImGui::SmallButton(kTypeNames[i]))
            AddWatch(va, kTypes[i], "");
    }
}

void App::SavesTab()
{
    ImGui::TextWrapped("While this tool runs, it keeps a copy of the game's save every time the game saves. Do one "
                       "thing in the game, save, and compare the two copies: the bytes that changed show where the "
                       "game records it. \"Find in memory\" then looks for the save's copy in RAM and gives the 3DS "
                       "address, which updates as you play (the file only changes when you save).");
    ImGui::SetNextItemWidth(-200);
    ImGui::InputText("##folder", m_folderText, sizeof(m_folderText));
    ImGui::SameLine();
    if (ImGui::Button("Use this folder"))
        m_saves.SetFolder(Wide(m_folderText));
    if (!m_saves.Message().empty())
        ImGui::TextColored(kWarn, "%s", m_saves.Message().c_str());

    std::vector<SaveFileHistory> &files = m_saves.Files();
    if (files.empty())
    {
        ImGui::TextColored(kDim, "No save files seen yet.");
        return;
    }
    m_file = std::clamp(m_file, 0, static_cast<int>(files.size()) - 1);

    ImGui::BeginChild("files", ImVec2(330, 0), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Files");
    for (int i = 0; i < static_cast<int>(files.size()); i++)
    {
        char label[300];
        snprintf(label, sizeof(label), "%s  (%d cop%s)##f%d", Utf8(files[i].rel).c_str(),
                 static_cast<int>(files[i].versions.size()), files[i].versions.size() == 1 ? "y" : "ies", i);
        if (ImGui::Selectable(label, m_file == i))
        {
            m_file = i;
            m_verA = m_verB = -1;
        }
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Copies, newest first");
    ImGui::TextColored(kDim, "Before  After");
    SaveFileHistory &file = files[m_file];
    const int n = static_cast<int>(file.versions.size());
    if (m_verB < 0 || m_verB >= n)
        m_verB = n - 1;
    if (m_verA < 0 || m_verA >= n)
        m_verA = std::max(0, n - 2);
    for (int i = n - 1; i >= 0; i--)
    {
        ImGui::PushID(i);
        ImGui::RadioButton("##a", &m_verA, i);
        ImGui::SameLine();
        ImGui::RadioButton("##b", &m_verB, i);
        ImGui::SameLine();
        ImGui::Text("%s  %zu bytes", file.versions[i].when.c_str(), file.versions[i].data.size());
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("diff", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (n < 2)
    {
        ImGui::TextWrapped("Only one copy so far. Do something in the game and save again to get a second one.");
        ImGui::EndChild();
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
    ImGui::Text("Before: %s    After: %s    %zu byte%s changed", file.versions[m_verA].when.c_str(),
                file.versions[m_verB].when.c_str(), diff.size(), diff.size() == 1 ? "" : "s");
    if (diff.empty())
    {
        ImGui::EndChild();
        return;
    }
    if (test.active && test.find >= 0 && !m_found.count(static_cast<uint32_t>(test.find)) && m_az.State() == AzState::Ready)
        m_found[static_cast<uint32_t>(test.find)] = FindSaveOffset(m_az, Ranges(), b, static_cast<uint32_t>(test.find));
    if (ImGui::BeginTable("diffs", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, ImGui::GetContentRegionAvail().y)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, 90);
        ImGui::TableSetupColumn("Before", ImGuiTableColumnFlags_WidthFixed, 80);
        ImGui::TableSetupColumn("After", ImGuiTableColumnFlags_WidthFixed, 80);
        ImGui::TableSetupColumn("What changed", ImGuiTableColumnFlags_WidthFixed, 200);
        ImGui::TableSetupColumn("In memory");
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(diff.size()));
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++)
            {
                const uint32_t off = diff[r];
                const int x = off < a.size() ? a[off] : -1;
                const int y = off < b.size() ? b[off] : -1;
                ImGui::PushID(r);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                if (mono)
                    ImGui::PushFont(mono, 0.0f);
                ImGui::Text("0x%X", off);
                ImGui::TableSetColumnIndex(1);
                if (x >= 0)
                    ImGui::Text("%02X (%d)", x, x);
                ImGui::TableSetColumnIndex(2);
                if (y >= 0)
                    ImGui::Text("%02X (%d)", y, y);
                if (mono)
                    ImGui::PopFont();
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(BitChanges(x, y).c_str());
                ImGui::TableSetColumnIndex(4);
                auto it = m_found.find(off);
                if (it == m_found.end())
                {
                    ImGui::BeginDisabled(m_az.State() != AzState::Ready || y < 0);
                    if (ImGui::SmallButton("Find in memory"))
                        m_found[off] = FindSaveOffset(m_az, Ranges(), b, off);
                    ImGui::EndDisabled();
                }
                else if (it->second.addresses.empty())
                {
                    ImGui::TextColored(kWarn, "not found");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", it->second.how.c_str());
                }
                else
                {
                    for (size_t k = 0; k < it->second.addresses.size() && k < 4; k++)
                    {
                        const uint32_t va = it->second.addresses[k];
                        ImGui::PushID(static_cast<int>(k));
                        if (k)
                            ImGui::SameLine();
                        uint8_t live = 0;
                        const bool haveLive = m_az.Read(va, &live, 1);
                        ImGui::Text("%s = %s", Hex32(va).c_str(), haveLive ? std::to_string(live).c_str() : "?");
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%s", it->second.how.c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Watch"))
                            AddWatch(va, VType::U8, "Save offset 0x" + [&] {
                                char h[16];
                                snprintf(h, sizeof(h), "%X", off);
                                return std::string(h);
                            }());
                        ImGui::PopID();
                    }
                    if (it->second.addresses.size() > 4)
                    {
                        ImGui::SameLine();
                        ImGui::TextColored(kDim, "+%zu more", it->second.addresses.size() - 4);
                    }
                }
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void App::HelpTab()
{
    ImGui::TextWrapped(
        "CTR Memory Engine looks inside a game running in the Azahar emulator and shows its memory by the addresses "
        "the 3DS uses, the same ones the 3DS Achievements tracker reads. Keep Azahar open with your game running; this "
        "tool only reads its memory and never changes the game.");
    ImGui::Spacing();
    ImGui::TextColored(kFlash, "Finding a number you can see (lives, coins, a counter)");
    ImGui::TextWrapped(
        "1. Search: pick the value size (try 1 byte for small numbers, 2 or 4 for bigger ones), choose \"Equals\", "
        "type the number and press First scan.\n"
        "2. Change the number in the game, type the new value and press Next scan. Repeat until a few addresses are "
        "left.\n"
        "3. Press Watch on the ones left and check they follow the game.");
    ImGui::Spacing();
    ImGui::TextColored(kFlash, "Finding something you can't see (a flag, a boss beaten)");
    ImGui::TextWrapped(
        "Start with \"Unknown (compare later)\" (1 byte), then alternate: do the thing and scan \"Changed\", wait "
        "or do something unrelated and scan \"Unchanged\". Or use the Save files tab: game saves usually record "
        "exactly these things.");
    ImGui::Spacing();
    ImGui::TextColored(kFlash, "Using the save file");
    ImGui::TextWrapped(
        "Leave this tool running while you play. Save, do the thing, save again, then compare the two copies in the "
        "Save files tab. \"Find in memory\" turns a changed byte into a 3DS address you can watch live.");
    ImGui::Spacing();
    ImGui::TextColored(kFlash, "Making it an achievement");
    ImGui::TextWrapped(
        "In the Watch list, \"Line\" writes a line for the game's definitions.txt. Then check it on your 3DS with "
        "3DS Achievements, and make sure it can't unlock by itself (title screen, a new save, another save file). "
        "The full guide is docs/finding-addresses.md in the 3DS Achievements repository.");
    ImGui::Spacing();
    ImGui::TextColored(kFlash, "Good to know");
    ImGui::TextWrapped(
        "Some addresses move each time the game starts (things the game creates while it runs). Restart the game "
        "and check your address still holds the value. Values in the save, and the game's static data (Code and "
        "static data), usually stay put.");
}
