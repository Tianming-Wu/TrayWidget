#pragma once
#include "mediart.hpp"
#include <vector>

struct TitleRule {
    std::wstring pattern, replacement;
    bool operator==(const TitleRule&) const = default;
};

struct TitleRules {
    std::vector<TitleRule> entries{
        {LR"(( - \w+)? - 哔哩哔哩直播，二次元弹幕直播平台)", L""}
    };
    bool operator==(const TitleRules&) const = default;
    std::wstring clean(std::wstring title) const;
    std::wstring label(const mediaRT::MediaInfo& info) const;
};
