#include "ui.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace Ui
{
const ImVec4 kAccent(1.00f, 0.82f, 0.40f, 1.0f);       // 255,209,102
const ImVec4 kAccentHover(1.00f, 0.87f, 0.52f, 1.0f);
const ImVec4 kAccentText(0.09f, 0.09f, 0.11f, 1.0f);
const ImVec4 kGood(0.42f, 0.84f, 0.55f, 1.0f);
const ImVec4 kWarn(0.98f, 0.70f, 0.32f, 1.0f);
const ImVec4 kBad(0.96f, 0.45f, 0.42f, 1.0f);
const ImVec4 kDim(0.56f, 0.59f, 0.66f, 1.0f);
const ImVec4 kText(0.90f, 0.91f, 0.94f, 1.0f);
const ImVec4 kChanged(1.00f, 0.82f, 0.40f, 1.0f);
const ImVec4 kCard(0.115f, 0.127f, 0.157f, 1.0f);
const ImVec4 kCardHover(0.14f, 0.155f, 0.19f, 1.0f);
const ImVec4 kSidebar(0.078f, 0.086f, 0.106f, 1.0f);
const ImVec4 kLine(0.19f, 0.21f, 0.25f, 1.0f);
const ImVec4 kFrozen(0.49f, 0.78f, 1.00f, 1.0f);    // a frozen value (125,199,255)

FontSet fonts;

namespace
{
std::vector<ImVec4> s_cardBars;     // BeginCard's bar colours, alpha 0 = none

std::string FontPath(const char *file)
{
    wchar_t dir[MAX_PATH];
    if (!GetWindowsDirectoryW(dir, MAX_PATH))
        return {};
    const std::filesystem::path p = std::filesystem::path(dir) / L"Fonts" / file;
    std::error_code ec;
    return std::filesystem::exists(p, ec) ? p.string() : std::string();
}

ImVec4 Rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }
} // namespace

ImU32 Col(const ImVec4 &c, float alpha) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

float Em(float n) { return ImGui::GetFontSize() * n; }

void Load(float scale)
{
    ImGuiIO &io = ImGui::GetIO();
    std::string icons = FontPath("SegoeIcons.ttf");
    if (icons.empty())
        icons = FontPath("segmdl2.ttf");
    static const ImWchar kIconRanges[] = {0xE700, 0xF8FF, 0};

    auto withIcons = [&](const char *file) {
        const std::string path = FontPath(file);
        ImFont *f = path.empty() ? nullptr : io.Fonts->AddFontFromFileTTF(path.c_str(), kBodySize);
        if (!f)
            f = io.Fonts->AddFontDefault();
        if (!icons.empty())
        {
            ImFontConfig cfg;
            cfg.MergeMode = true;
            cfg.PixelSnapH = true;
            cfg.GlyphOffset = ImVec2(0.0f, 2.0f);
            io.Fonts->AddFontFromFileTTF(icons.c_str(), kBodySize - 1.0f, &cfg, kIconRanges);
        }
        return f;
    };
    fonts.body = withIcons("segoeui.ttf");
    fonts.bold = withIcons("seguisb.ttf");
    std::string mono = FontPath("CascadiaMono.ttf");
    if (mono.empty())
        mono = FontPath("consola.ttf");
    fonts.mono = mono.empty() ? fonts.body : io.Fonts->AddFontFromFileTTF(mono.c_str(), kBodySize - 1.5f);

    ImGuiStyle &s = ImGui::GetStyle();
    s = ImGuiStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowPadding = ImVec2(14, 12);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(10, 8);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.CellPadding = ImVec2(8, 5);
    s.ScrollbarSize = 12;
    s.GrabMinSize = 10;
    s.WindowRounding = 0;
    s.ChildRounding = 10;
    s.FrameRounding = 6;
    s.PopupRounding = 10;
    s.ScrollbarRounding = 6;
    s.GrabRounding = 6;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    s.PopupBorderSize = 1;
    s.FrameBorderSize = 0;
    s.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    s.SeparatorTextBorderSize = 1;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kDim;
    c[ImGuiCol_WindowBg] = Rgb(17, 19, 24);
    c[ImGuiCol_ChildBg] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = Rgb(30, 33, 41);
    c[ImGuiCol_Border] = kLine;
    c[ImGuiCol_BorderShadow] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = Rgb(36, 40, 50);
    c[ImGuiCol_FrameBgHovered] = Rgb(44, 49, 61);
    c[ImGuiCol_FrameBgActive] = Rgb(52, 58, 72);
    c[ImGuiCol_TitleBg] = Rgb(24, 27, 34);
    c[ImGuiCol_TitleBgActive] = Rgb(30, 33, 41);
    c[ImGuiCol_ScrollbarBg] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = Rgb(56, 62, 76);
    c[ImGuiCol_ScrollbarGrabHovered] = Rgb(70, 77, 94);
    c[ImGuiCol_ScrollbarGrabActive] = Rgb(86, 94, 114);
    c[ImGuiCol_CheckMark] = kAccent;
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_Button] = Rgb(40, 45, 56);
    c[ImGuiCol_ButtonHovered] = Rgb(52, 58, 72);
    c[ImGuiCol_ButtonActive] = Rgb(62, 69, 86);
    c[ImGuiCol_Header] = Rgb(44, 49, 61);
    c[ImGuiCol_HeaderHovered] = Rgb(48, 54, 67);
    c[ImGuiCol_HeaderActive] = Rgb(56, 62, 78);
    c[ImGuiCol_Separator] = kLine;
    c[ImGuiCol_SeparatorHovered] = kAccent;
    c[ImGuiCol_SeparatorActive] = kAccentHover;
    c[ImGuiCol_ResizeGrip] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripActive] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_TableHeaderBg] = Rgb(30, 33, 41);
    c[ImGuiCol_TableBorderStrong] = kLine;
    c[ImGuiCol_TableBorderLight] = Rgb(34, 38, 47);
    c[ImGuiCol_TableRowBg] = Rgb(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = Rgb(255, 255, 255, 0.022f);
    c[ImGuiCol_TextSelectedBg] = Rgb(255, 209, 102, 0.28f);
    c[ImGuiCol_PlotHistogram] = kAccent;
    c[ImGuiCol_ModalWindowDimBg] = Rgb(0, 0, 0, 0.55f);
    c[ImGuiCol_NavCursor] = kAccent;

    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;
}

void Title(const char *icon, const char *title, const char *subtitle)
{
    ImGui::PushFont(fonts.bold, kBodySize * 1.35f);
    ImGui::TextColored(kAccent, "%s", icon);
    ImGui::SameLine(0, Em(0.5f));
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (subtitle && *subtitle)
        Hint(subtitle);
    ImGui::Dummy(ImVec2(0, Em(0.2f)));
}

void Heading(const char *text)
{
    ImGui::PushFont(fonts.bold, 0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

void Hint(const char *text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void TextMono(const char *text, const ImVec4 *colour)
{
    ImGui::PushFont(fonts.mono, 0.0f);
    if (colour)
        ImGui::TextColored(*colour, "%s", text);
    else
        ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

bool PrimaryButton(const char *label, const ImVec2 &size)
{
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.92f, 0.74f, 0.34f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, kAccentText);
    ImGui::PushFont(fonts.bold, 0.0f);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    return pressed;
}

bool Toggle(const char *label, bool *on)
{
    // The same width on or off: the tick takes the room on the left either way.
    std::string withTick = std::string(ICON_CHECK "  ") + label;
    const float width = ImGui::CalcTextSize(withTick.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
    std::string text = *on ? withTick : std::string(label);
    text += "##";
    text += label;
    ImGui::PushStyleColor(ImGuiCol_Button, *on ? Rgb(255, 209, 102, 0.16f) : Rgb(36, 40, 50));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, *on ? Rgb(255, 209, 102, 0.24f) : Rgb(44, 49, 61));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, *on ? Rgb(255, 209, 102, 0.30f) : Rgb(52, 58, 72));
    ImGui::PushStyleColor(ImGuiCol_Text, *on ? kAccent : kDim);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.5f));
    const bool pressed = ImGui::Button(text.c_str(), ImVec2(width, 0));
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    if (pressed)
        *on = !*on;
    return pressed;
}

bool IconButton(const char *id, const char *icon, const char *tooltip)
{
    char label[64];
    snprintf(label, sizeof(label), "%s##%s", icon, id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Em(0.45f), Em(0.2f)));
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleVar();
    if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("%s", tooltip);
    return pressed;
}

bool NavItem(const char *icon, const char *label, bool selected)
{
    ImGui::PushID(label);
    ImGui::PushStyleColor(ImGuiCol_Header, selected ? Rgb(40, 45, 57) : Rgb(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Rgb(34, 38, 48));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, Rgb(44, 49, 61));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Em(0.4f));
    const bool clicked = ImGui::Selectable("##nav", selected, 0, ImVec2(0, Em(2.2f)));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (selected)
        dl->AddRectFilled(ImVec2(a.x, a.y + Em(0.5f)), ImVec2(a.x + Em(0.18f), b.y - Em(0.5f)), Col(kAccent), Em(0.1f));
    const float y = (a.y + b.y - ImGui::GetFontSize()) * 0.5f;
    dl->AddText(ImVec2(a.x + Em(0.8f), y), Col(selected ? kAccent : kDim), icon);
    ImGui::PushFont(selected ? fonts.bold : fonts.body, 0.0f);
    dl->AddText(ImVec2(a.x + Em(2.2f), y), Col(selected ? kText : ImVec4(0.75f, 0.77f, 0.82f, 1.0f)), label);
    ImGui::PopFont();
    ImGui::PopID();
    return clicked;
}

void Pill(const char *text, const ImVec4 &colour, bool dot)
{
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const float padX = Em(0.7f), padY = Em(0.25f), dotSpace = dot ? Em(0.9f) : 0.0f;
    const ImVec2 size(textSize.x + padX * 2 + dotSpace, textSize.y + padY * 2);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), Col(colour, 0.14f), size.y * 0.5f);
    if (dot)
        dl->AddCircleFilled(ImVec2(at.x + padX + Em(0.25f), at.y + size.y * 0.5f), Em(0.24f), Col(colour));
    dl->AddText(ImVec2(at.x + padX + dotSpace, at.y + padY), Col(colour), text);
    ImGui::Dummy(size);
}

void HelpMarker(const char *text)
{
    ImGui::TextDisabled(ICON_INFO);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(Em(24.0f));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void Label(const char *text, float width)
{
    const float x = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kDim, "%s", text);
    if (width > 0)
        ImGui::SameLine(x + width);
    else
        ImGui::SameLine();
}

void Step(int number, const char *text)
{
    const float r = Em(0.62f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 centre(at.x + r, at.y + ImGui::GetFontSize() * 0.5f + 1);
    dl->AddCircleFilled(centre, r, Col(kAccent, 0.18f));
    char n[8];
    snprintf(n, sizeof(n), "%d", number);
    ImGui::PushFont(fonts.bold, 0.0f);
    const ImVec2 ns = ImGui::CalcTextSize(n);
    dl->AddText(ImVec2(centre.x - ns.x * 0.5f, centre.y - ns.y * 0.5f), Col(kAccent), n);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(r * 2, 0));
    ImGui::SameLine(0, Em(0.7f));
    ImGui::TextWrapped("%s", text);
}

void BeginCard(const char *id, const ImVec4 *accentBar)
{
    s_cardBars.push_back(accentBar ? *accentBar : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kCard);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Em(0.9f), Em(0.75f)));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
}

void EndCard()
{
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    const ImVec4 bar = s_cardBars.back();
    s_cardBars.pop_back();
    if (bar.w > 0)
    {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled(a, ImVec2(a.x + Em(0.22f), b.y), Col(bar), Em(0.6f),
                                                  ImDrawFlags_RoundCornersLeft);
    }
}

void Notice(const char *icon, const ImVec4 &colour, const char *text)
{
    BeginCard(text, &colour);
    ImGui::TextColored(colour, "%s", icon);
    ImGui::SameLine(0, Em(0.6f));
    ImGui::TextWrapped("%s", text);
    EndCard();
}
} // namespace Ui
