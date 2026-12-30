#pragma once
#include "title_rules.hpp"
#include "slots.hpp"
#include <algorithm>
#include <filesystem>
#include <vector>

struct Rule {
    std::wstring process, windowClass, title;
    bool matches(const wchar_t* exe, const wchar_t* cls, const wchar_t* caption) const;
};

struct Settings {
    tray::Slots slots;
    bool avoid = true;
    int left = 6, maxWidth = 448;
    std::vector<Rule> rules;
    TitleRules titles;
    static Settings load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;
    bool shouldHide() const;
};
