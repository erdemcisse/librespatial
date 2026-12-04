// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors

#include "chain_parse.h"

#include <objbase.h>

#include <iterator>

namespace librespatial {
namespace {

bool IsValueDelimiter(char c) {
    return c == ',' || c == '}' || c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// The MMDevices render key is the endpoint GUID without the "{0.0.0.00000000}." prefix.
constexpr wchar_t kIdPrefix[] = L"{0.0.0.00000000}.";
constexpr std::size_t kIdPrefixLength = std::size(kIdPrefix) - 1;

}  // namespace

bool NormalizeClsidText(const wchar_t* text, std::wstring* normalized) {
    if (text == nullptr || normalized == nullptr) return false;

    // Registry text arrives with stray spaces often enough to be worth trimming, and CLSIDFromString
    // only accepts the braced form, so a bare GUID gets braces instead of being rejected.
    std::wstring trimmed(text);
    const std::size_t first = trimmed.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return false;
    trimmed.erase(0, first);
    trimmed.erase(trimmed.find_last_not_of(L" \t\r\n") + 1);
    if (trimmed.empty()) return false;
    if (trimmed.front() != L'{') {
        trimmed.insert(trimmed.begin(), L'{');
        trimmed.push_back(L'}');
    }

    CLSID id{};
    if (FAILED(CLSIDFromString(const_cast<LPOLESTR>(trimmed.c_str()), &id))) return false;
    wchar_t buffer[64] = {};
    if (StringFromGUID2(id, buffer, static_cast<int>(std::size(buffer))) == 0) return false;
    // Canonical lower case: registry keys compare case-insensitively, but the installer writes
    // records and log lines that a human reads, and one spelling makes those comparable.
    CharLowerBuffW(buffer, static_cast<DWORD>(wcslen(buffer)));
    *normalized = buffer;
    return true;
}

bool EndpointIdToKey(const wchar_t* device_id, std::wstring* key) {
    if (device_id == nullptr || key == nullptr) return false;
    const std::wstring id(device_id);

    std::wstring candidate;
    const std::size_t prefix = id.find(kIdPrefix);
    if (prefix != std::wstring::npos) {
        candidate = id.substr(prefix + kIdPrefixLength);
    } else {
        const std::size_t open = id.rfind(L'{');
        if (open == std::wstring::npos) return false;
        candidate = id.substr(open);
    }
    return NormalizeClsidText(candidate.c_str(), key);
}

bool SplitOriginalApoRecord(const wchar_t* record, std::wstring* slot, std::wstring* clsid,
                            std::wstring* backup) {
    if (record == nullptr || slot == nullptr || clsid == nullptr || backup == nullptr) return false;
    const std::wstring text(record);

    const std::size_t first = text.find(L'|');
    if (first == std::wstring::npos) return false;
    const std::size_t second = text.find(L'|', first + 1);
    if (second == std::wstring::npos) return false;
    if (text.find(L'|', second + 1) != std::wstring::npos) return false;

    std::wstring parsed_clsid;
    if (!NormalizeClsidText(text.substr(first + 1, second - first - 1).c_str(), &parsed_clsid)) {
        return false;
    }

    *slot = text.substr(0, first);
    *clsid = parsed_clsid;
    *backup = text.substr(second + 1);
    return true;
}

bool ParseBypassFlagText(const std::string& text, bool* value) {
    if (value == nullptr) return false;
    const std::string key = "\"bypass\"";
    std::size_t start = text.find(key);
    if (start == std::string::npos) return false;
    start = text.find(':', start + key.size());
    if (start == std::string::npos) return false;
    ++start;
    while (start < text.size() && IsValueDelimiter(text[start]) && text[start] != ',' && text[start] != '}') {
        ++start;
    }
    if (text.compare(start, 4, "true") == 0) {
        const std::size_t after = start + 4;
        if (after < text.size() && !IsValueDelimiter(text[after])) return false;
        *value = true;
        return true;
    }
    if (text.compare(start, 5, "false") == 0) {
        const std::size_t after = start + 5;
        if (after < text.size() && !IsValueDelimiter(text[after])) return false;
        *value = false;
        return true;
    }
    return false;
}

}  // namespace librespatial
