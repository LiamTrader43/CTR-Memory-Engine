// Small helpers shared by the app's parts.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

#include <windows.h>

inline std::string Utf8(const std::wstring &w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring Wide(const std::string &s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline std::string Hex32(uint32_t v)
{
    char b[16];
    snprintf(b, sizeof(b), "0x%08X", v);
    return b;
}

inline std::string TitleHex(uint64_t id)
{
    char b[24];
    snprintf(b, sizeof(b), "%016llX", static_cast<unsigned long long>(id));
    return b;
}

// Parses a number the way the definitions do: 0x... is hex, anything else decimal. Also accepts
// bare hex digits when `hexDefault` is set (for address boxes).
inline bool ParseNumber(const std::string &text, double &out, bool hexDefault = false)
{
    std::string t;
    for (char c : text)
        if (c != ' ' && c != '\t' && c != ',' && c != '_')
            t += c;
    if (t.empty())
        return false;
    char *end = nullptr;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
    {
        out = static_cast<double>(std::strtoull(t.c_str() + 2, &end, 16));
        return *end == '\0';
    }
    if (hexDefault)
    {
        out = static_cast<double>(std::strtoull(t.c_str(), &end, 16));
        return *end == '\0';
    }
    out = std::strtod(t.c_str(), &end);
    return *end == '\0';
}

// The folder the program is in (where it keeps its watch lists and save history).
inline std::wstring ProgramDir()
{
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    std::wstring p(path, n);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}
