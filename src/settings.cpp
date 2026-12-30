#include <algorithm>
#include "settings.hpp"
#include <windows.h>
#include <dwmapi.h>
#include <shlwapi.h>

namespace fs = std::filesystem;

// PathMatchSpecW is a filename matcher and misses some CJK substrings.
static bool matchesPattern(std::wstring_view value, std::wstring_view pattern) {
    size_t i = 0, j = 0, star = pattern.npos, start = 0;
    while (i < value.size()) {
        if (j < pattern.size() && pattern[j] == L'*') {
            star = j++;
            start = i;
        } else if (j < pattern.size() && (pattern[j] == L'?' ||
                   CompareStringOrdinal(&value[i], 1, &pattern[j], 1, TRUE) == CSTR_EQUAL)) {
            ++i;
            ++j;
        } else if (star != pattern.npos) {
            i = ++start;
            j = star + 1;
        } else return false;
    }
    return pattern.find_first_not_of(L'*', j) == pattern.npos;
}

Settings Settings::load(const fs::path& file) {
    Settings s;
    auto integer = [&](const wchar_t* key, int fallback) {
        return int(GetPrivateProfileIntW(L"TrayWidget", key, fallback, file.c_str()));
    };
    wchar_t layout[4096]{};
    if (GetPrivateProfileStringW(L"TrayWidget", L"Layout", L"", layout, DWORD(std::size(layout)), file.c_str()))
        s.slots = tray::Slots::parse(layout);
    else if (!integer(L"Media", 1)) s.slots.items[1] = tray::Kind::Empty;
    else if (!integer(L"Network", 1)) s.slots.items = {tray::Kind::Media, tray::Kind::Empty};
    s.avoid = integer(L"Avoid", 1) != 0;
    s.left = std::clamp(integer(L"Left", s.left), 0, 4096);
    s.maxWidth = std::clamp(integer(L"MaxWidth", 448), 96, 448);
    auto titleField = [&](const std::wstring& key) {
        wchar_t buffer[2048]{};
        GetPrivateProfileStringW(L"MediaTitle", key.c_str(), L"", buffer, 2048, file.c_str());
        return std::wstring(buffer);
    };
    // Old INIs have no MediaTitle section. Count=0 explicitly disables filtering.
    const int filters = int(GetPrivateProfileIntW(L"MediaTitle", L"Count", -1, file.c_str()));
    if (filters >= 0) {
        s.titles.entries.clear();
        for (int i = 1; i <= std::min(filters, 32); ++i) {
            const auto id = std::to_wstring(i);
            s.titles.entries.push_back({titleField(L"Pattern" + id), titleField(L"Replace" + id)});
        }
    }

    const int count = std::clamp(integer(L"Rules", 2), 0, 32);
    for (int i = 1; i <= count; ++i) {
        const auto section = L"Rule" + std::to_wstring(i);
        auto field = [&](const wchar_t* key, const wchar_t* fallback) {
            wchar_t value[512]{};
            GetPrivateProfileStringW(section.c_str(), key, fallback, value, 512, file.c_str());
            return std::wstring(value);
        };
        auto process = field(L"Process", i <= 2 ? L"cloudmusic.exe" : L"");
        if (process.empty()) continue;
        s.rules.push_back({process, field(L"Class", i == 1 ? L"*lyric*" : L"*"),
                           field(L"Title", i == 2 ? L"*歌词*" : L"*")});
    }
    return s;
}

bool Settings::save(const fs::path& file) const {
    const auto layout = slots.encode();
    if (layout.empty()) return false;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) return false;
    // Win32 profile functions preserve UTF-16 only for files with a BOM.
    HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (out != INVALID_HANDLE_VALUE) {
        DWORD bytes{};
        const wchar_t bom = 0xfeff;
        const bool ok = WriteFile(out, &bom, sizeof(bom), &bytes, nullptr) && bytes == sizeof(bom);
        CloseHandle(out);
        if (!ok) return false;
    } else if (GetLastError() != ERROR_FILE_EXISTS) return false;
    auto set = [&](const wchar_t* key, int value) {
        return WritePrivateProfileStringW(L"TrayWidget", key, std::to_wstring(value).c_str(), file.c_str());
    };
    if (!WritePrivateProfileStringW(L"TrayWidget", L"Layout", layout.c_str(), file.c_str()) ||
        !set(L"Avoid", avoid) ||
        !set(L"Left", left) || !set(L"MaxWidth", maxWidth) || !set(L"Rules", int(rules.size()))) return false;
    auto writeFilter = [&](const std::wstring& key, const std::wstring& value) {
        return WritePrivateProfileStringW(L"MediaTitle", key.c_str(), value.c_str(), file.c_str());
    };
    if (!writeFilter(L"Count", std::to_wstring(titles.entries.size()))) return false;
    for (size_t i = 0; i < titles.entries.size(); ++i) {
        const auto& rule = titles.entries[i];
        const auto id = std::to_wstring(i+1);
        // Profile reads strip enclosing quotes. Preserve spaces in the expressions.
        if (!writeFilter(L"Pattern" + id, L"\"" + rule.pattern + L"\"") ||
            !writeFilter(L"Replace" + id, L"\"" + rule.replacement + L"\"")) return false;
    }
    int index = 0;
    for (auto& r : rules) {
        const auto section = L"Rule" + std::to_wstring(++index);
        if (!WritePrivateProfileStringW(section.c_str(), L"Process", r.process.c_str(), file.c_str()) ||
            !WritePrivateProfileStringW(section.c_str(), L"Class", r.windowClass.c_str(), file.c_str()) ||
            !WritePrivateProfileStringW(section.c_str(), L"Title", r.title.c_str(), file.c_str())) return false;
    }
    return true;
}

bool Rule::matches(const wchar_t* exe, const wchar_t* cls, const wchar_t* caption) const {
    return matchesPattern(cls, windowClass) && matchesPattern(caption, title) && matchesPattern(exe, process);
}

bool Settings::shouldHide() const {
    if (!avoid || rules.empty()) return false;
    struct Search { const Settings* settings; bool found = false; } search{this};
    EnumWindows([](HWND h, LPARAM param) -> BOOL {
        auto& state = *reinterpret_cast<Search*>(param);
        if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
        DWORD pid{};
        GetWindowThreadProcessId(h, &pid);
        if (!pid || pid == GetCurrentProcessId()) return TRUE;
        wchar_t cls[256]{}, title[512]{};
        GetClassNameW(h, cls, 256);
        GetWindowTextW(h, title, 512);
        for (auto& rule : state.settings->rules) {
            if (!matchesPattern(cls, rule.windowClass) || !matchesPattern(title, rule.title)) continue;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) return TRUE;
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!process) return TRUE;
            wchar_t path[2048];
            DWORD length = 2048;
            const bool ok = QueryFullProcessImageNameW(process, 0, path, &length);
            CloseHandle(process);
            if (ok && rule.matches(PathFindFileNameW(path), cls, title)) {
                state.found = true;
                return FALSE;
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}
