// The app's look: fonts, colours, and the few widgets everything is built from (cards, icon
// buttons, the side bar's items, pills). Icons come from Windows' own icon font (Segoe Fluent
// Icons on Windows 11, Segoe MDL2 Assets on Windows 10), merged into the text fonts.
#pragma once
#include "imgui.h"

#define ICON_SEARCH  "\xEE\x9C\xA1"   // U+E721
#define ICON_SAVE    "\xEE\x9D\x8E"   // U+E74E
#define ICON_CHIP    "\xEE\xA5\x90"   // U+E950
#define ICON_HELP    "\xEE\xA2\x97"   // U+E897
#define ICON_EYE     "\xEE\xA2\x90"   // U+E890
#define ICON_ADD     "\xEE\x9C\x90"   // U+E710
#define ICON_TRASH   "\xEE\x9D\x8D"   // U+E74D
#define ICON_COPY    "\xEE\xA3\x88"   // U+E8C8
#define ICON_FOLDER  "\xEE\xA2\xB7"   // U+E8B7
#define ICON_HISTORY "\xEE\xA0\x9C"   // U+E81C
#define ICON_INFO    "\xEE\xA5\x86"   // U+E946
#define ICON_WARN    "\xEE\x9E\xBA"   // U+E7BA
#define ICON_CHECK   "\xEE\x9C\xBE"   // U+E73E
#define ICON_CLOSE   "\xEE\x9C\x91"   // U+E711
#define ICON_CODE    "\xEE\xA5\x83"   // U+E943
#define ICON_GAME    "\xEE\x9F\xBC"   // U+E7FC
#define ICON_LEFT    "\xEE\x9D\xAB"   // U+E76B
#define ICON_RIGHT   "\xEE\x9D\xAC"   // U+E76C
#define ICON_DOWN    "\xEE\x9C\x8D"   // U+E70D
#define ICON_REFRESH "\xEE\x9C\xAC"   // U+E72C
#define ICON_EDIT    "\xEE\x9C\x8F"   // U+E70F
#define ICON_LINK    "\xEE\x9C\x9B"   // U+E71B
#define ICON_LOCK    "\xEE\x9C\xAE"   // U+E72E
#define ICON_UNLOCK  "\xEE\x9E\x85"   // U+E785
#define ICON_UNDO    "\xEE\x9E\xA7"   // U+E7A7

namespace Ui
{
// Colours (the accent is 3DS Achievements' gold).
extern const ImVec4 kAccent, kAccentHover, kAccentText, kGood, kWarn, kBad, kDim, kText, kChanged, kCard, kCardHover,
    kSidebar, kLine, kFrozen;

struct FontSet
{
    ImFont *body = nullptr;     // Segoe UI + icons
    ImFont *bold = nullptr;     // Segoe UI Semibold + icons
    ImFont *mono = nullptr;     // Cascadia Mono, else Consolas
};
extern FontSet fonts;
constexpr float kBodySize = 17.0f;

// Loads the fonts and sets the style. scale: the monitor's DPI scale.
void Load(float scale);

ImU32 Col(const ImVec4 &c, float alpha = 1.0f);
float Em(float n);                          // n times the font size (layout that follows the DPI scale)

void Title(const char *icon, const char *title, const char *subtitle);
void Heading(const char *text);             // a semibold line inside a card
void Hint(const char *text);                // dim, wrapped
void TextMono(const char *text, const ImVec4 *colour = nullptr);
bool PrimaryButton(const char *label, const ImVec2 &size = ImVec2(0, 0));
bool Toggle(const char *label, bool *on);  // an on/off chip (instead of a checkbox)
bool IconButton(const char *id, const char *icon, const char *tooltip);
bool NavItem(const char *icon, const char *label, bool selected);
void Pill(const char *text, const ImVec4 &colour, bool dot);
void HelpMarker(const char *text);
// A label before the next widget (call before SetNextItemWidth). width > 0: the widget starts that
// far from the label's start, so labels of a column line up.
void Label(const char *text, float width = 0.0f);
void Step(int number, const char *text);    // a numbered step in the guide

// A rounded panel that grows to fit what's in it.
void BeginCard(const char *id, const ImVec4 *accentBar = nullptr);
void EndCard();
// A one-line notice in a card with a coloured bar on its left.
void Notice(const char *icon, const ImVec4 &colour, const char *text);
} // namespace Ui
