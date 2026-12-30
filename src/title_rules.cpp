#include "title_rules.hpp"
#include <windows.h>
#define UCHAR_TYPE wchar_t
#include <icu.h>

// Called only on metadata or configuration changes, never on animation frames.
// Windows ICU treats Chinese letters as word characters in \w.
std::wstring TitleRules::clean(std::wstring title) const {
    for (const auto& rule : entries) {
        if (rule.pattern.empty()) continue;
        UErrorCode status = U_ZERO_ERROR;
        std::unique_ptr<URegularExpression, decltype(&uregex_close)> regex(
            uregex_open(rule.pattern.c_str(), -1, 0, nullptr, &status), uregex_close);
        if (U_FAILURE(status) || !regex) continue;
        uregex_setTimeLimit(regex.get(), 10, &status);
        uregex_setStackLimit(regex.get(), 256 * 1024, &status);
        uregex_setText(regex.get(), title.c_str(), -1, &status);
        // Bound replacement expansion and ignore failed rules without losing the previous text.
        std::wstring output(16384, L'\0');
        const auto n = uregex_replaceAll(regex.get(), rule.replacement.c_str(), -1,
            output.data(), int32_t(output.size()), &status);
        regex.reset(); // release the borrowed title before replacing it
        if (U_SUCCESS(status) && n >= 0) {
            output.resize(n);
            title.swap(output);
        }
    }
    return title;
}

std::wstring TitleRules::label(const mediaRT::MediaInfo& info) const {
    if (!info.active) return {};
    std::wstring text = clean(info.title);
    const auto& detail = info.artist.empty() ? info.album : info.artist;
    if (text.empty()) return detail.empty() ? L"未知曲目" : detail;
    if (!detail.empty() && detail != text) text += L"  ·  " + detail;
    return text;
}
