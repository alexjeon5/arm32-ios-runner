// SPDX-License-Identifier: GPL-2.0-or-later
#include "adapters/atlan/app_update.hpp"
#include "shell/json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace atlan::shell {
namespace {
constexpr std::string_view manifest_name = "atlan.plist";
constexpr std::size_t max_document = 64 * 1024, max_notes = 8000;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool hex(char c) { return digit(c) || (c >= 'a' && c <= 'f'); }
bool alnum(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool is_commit(std::string_view value) {
    return value.size() >= 7 && value.size() <= 40 && std::all_of(value.begin(), value.end(), hex);
}

// A file name that stays in the folder it is appended to and needs no escaping in an address.
bool is_ipa_name(std::string_view value) {
    constexpr std::string_view suffix = ".ipa";
    if (value.size() <= suffix.size() || value.size() > 200 || value.front() == '.') return false;
    if (value.substr(value.size() - suffix.size()) != suffix) return false;
    return std::all_of(value.begin(), value.end(), [](char c) { return alnum(c) || c == '.' || c == '-' || c == '_'; });
}

const std::string* string_member(const JsonValue& object, std::string_view key) {
    const auto* value = object.find(key);
    return value && value->kind == JsonValue::Kind::string ? &value->string : nullptr;
}

// Cuts at a character boundary of the UTF-8 text.
std::string clipped(const std::string& value, std::size_t limit) {
    if (value.size() <= limit) return value;
    std::size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0) == 0x80) --end;
    return value.substr(0, end);
}

// Days since 1970-01-01 of a proleptic Gregorian date.
std::int64_t days_from_civil(std::int64_t year, int month, int day) {
    year -= month <= 2;
    const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
    const auto year_of_era = static_cast<unsigned>(year - era * 400);
    const unsigned day_of_year = (153u * static_cast<unsigned>(month + (month > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(day) - 1;
    const unsigned day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + static_cast<std::int64_t>(day_of_era) - 719468;
}

// `count` digits at `at`, or -1.
int number(std::string_view text, std::size_t at, std::size_t count) {
    if (at + count > text.size()) return -1;
    int value = 0;
    for (std::size_t i = at; i < at + count; ++i) {
        if (!digit(text[i])) return -1;
        value = value * 10 + (text[i] - '0');
    }
    return value;
}

std::string percent_encoded(std::string_view value) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : value) {
        if (alnum(c) || c == '-' || c == '.' || c == '_' || c == '~') { out += c; continue; }
        const auto byte = static_cast<unsigned char>(c);
        out += '%';
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

std::string base64(std::string_view value) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < value.size(); i += 3) {
        const std::size_t left = value.size() - i;
        const unsigned a = static_cast<unsigned char>(value[i]);
        const unsigned b = left > 1 ? static_cast<unsigned char>(value[i + 1]) : 0;
        const unsigned c = left > 2 ? static_cast<unsigned char>(value[i + 2]) : 0;
        out += table[a >> 2];
        out += table[((a & 3) << 4) | (b >> 4)];
        out += left > 1 ? table[((b & 15) << 2) | (c >> 6)] : '=';
        out += left > 2 ? table[c & 63] : '=';
    }
    return out;
}
}

std::optional<std::int64_t> parse_iso_time(std::string_view text) {
    // YYYY-MM-DDTHH:MM:SS[.fff](Z|+HH:MM|-HH:MM)
    const int year = number(text, 0, 4), month = number(text, 5, 2), day = number(text, 8, 2);
    const int hour = number(text, 11, 2), minute = number(text, 14, 2), second = number(text, 17, 2);
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
        second < 0 || second > 60)
        return std::nullopt;
    if (text[4] != '-' || text[7] != '-' || (text[10] != 'T' && text[10] != 't' && text[10] != ' ') || text[13] != ':' || text[16] != ':')
        return std::nullopt;
    std::size_t at = 19;
    if (at < text.size() && text[at] == '.') {
        ++at;
        if (at >= text.size() || !digit(text[at])) return std::nullopt;
        while (at < text.size() && digit(text[at])) ++at;
    }
    std::int64_t offset = 0;
    if (at + 1 == text.size() && (text[at] == 'Z' || text[at] == 'z')) {
        // UTC
    } else if (at + 6 == text.size() && (text[at] == '+' || text[at] == '-') && text[at + 3] == ':') {
        const int hours = number(text, at + 1, 2), minutes = number(text, at + 4, 2);
        if (hours < 0 || hours > 14 || minutes < 0 || minutes > 59) return std::nullopt;
        offset = (hours * 60 + minutes) * 60 * (text[at] == '+' ? 1 : -1);
    } else {
        return std::nullopt;
    }
    return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - offset;
}

std::optional<AppRelease> parse_app_release(std::string_view document, std::string& why) {
    if (document.size() > max_document) { why = "release document is too large"; return std::nullopt; }
    const auto root = parse_json(document, why);
    if (!root) return std::nullopt;
    if (root->kind != JsonValue::Kind::object) { why = "release document is not an object"; return std::nullopt; }
    AppRelease release;
    const auto* commit = string_member(*root, "commit");
    if (!commit || !is_commit(*commit)) { why = "release needs a commit of 7 to 40 lowercase hex digits"; return std::nullopt; }
    release.commit = *commit;
    const auto* date = string_member(*root, "date");
    const auto time = date ? parse_iso_time(*date) : std::nullopt;
    if (!time) { why = "release needs an ISO 8601 date"; return std::nullopt; }
    release.date = *date;
    release.time = *time;
    const auto* ipa = string_member(*root, "ipa");
    if (!ipa || !is_ipa_name(*ipa)) { why = "release needs an ipa file name"; return std::nullopt; }
    release.ipa = *ipa;
    if (const auto* name = string_member(*root, "version_name"); name && !name->empty()) release.version_name = clipped(*name, 64);
    else release.version_name = release.commit.substr(0, 7);
    if (const auto* bytes = root->find("bytes"); bytes && bytes->kind == JsonValue::Kind::number && bytes->number >= 0 && bytes->number < 1e15)
        release.bytes = static_cast<std::uint64_t>(bytes->number);
    if (const auto* notes = string_member(*root, "notes")) release.notes = clipped(*notes, max_notes);
    return release;
}

bool is_newer_release(const AppRelease& release, const InstalledBuild& installed) {
    const auto built = parse_iso_time(installed.date);
    if (!built) return false;
    const std::size_t shared = std::min(release.commit.size(), installed.commit.size());
    if (shared > 0 && release.commit.compare(0, shared, installed.commit, 0, shared) == 0) return false;
    return release.time > *built;
}

std::string update_base(std::string_view configured) {
    constexpr std::string_view scheme = "https://";
    while (!configured.empty() && (configured.back() == ' ' || configured.back() == '\n' || configured.back() == '\r' || configured.back() == '\t'))
        configured.remove_suffix(1);
    while (!configured.empty() && (configured.front() == ' ' || configured.front() == '\n' || configured.front() == '\r' || configured.front() == '\t'))
        configured.remove_prefix(1);
    if (configured.size() <= scheme.size() || configured.size() > 1000 || configured.substr(0, scheme.size()) != scheme) return {};
    // A path only: a query or fragment could not have file names appended.
    for (const char c : configured)
        if (!(alnum(c) || c == ':' || c == '/' || c == '.' || c == '-' || c == '_' || c == '~' || c == '%')) return {};
    if (configured[scheme.size()] == '/') return {};
    std::string base(configured);
    if (base.back() != '/') base += '/';
    return base;
}

std::string release_document_url(std::string_view base) { return std::string(base) + "latest.json"; }

std::string release_ipa_url(std::string_view base, const AppRelease& release) { return std::string(base) + release.ipa; }

std::string release_manifest_url(std::string_view base, const AppRelease& release) {
    return std::string(base) + std::string(manifest_name) + "?b=" + release.commit;
}

std::string livecontainer_install_url(std::string_view manifest_url) {
    const std::string install = "itms-services://?action=download-manifest&url=" + percent_encoded(manifest_url);
    // The primary LiveContainer answers to this name, and it is the one that installs apps (a second or third copy
    // runs them but leaves installing to the first).
    return "livecontainer://open-web-page?url=" + percent_encoded(base64(install));
}

std::string display_notes(std::string_view notes) {
    std::string out;
    bool blank = false;
    std::size_t at = 0;
    while (at <= notes.size()) {
        std::size_t end = notes.find('\n', at);
        if (end == std::string_view::npos) end = notes.size();
        std::string_view line = notes.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r' || line.back() == '\t')) line.remove_suffix(1);
        std::size_t indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) ++indent;
        line.remove_prefix(indent);
        if (line.empty()) { blank = !out.empty(); continue; }
        std::string text;
        if (line.size() >= 2 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ') {
            text = "\xE2\x80\xA2 ";  // U+2022
            line.remove_prefix(2);
        } else if (line[0] == '#') {
            while (!line.empty() && line[0] == '#') line.remove_prefix(1);
            while (!line.empty() && line[0] == ' ') line.remove_prefix(1);
            if (line.empty()) continue;
        }
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '`') continue;
            if (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '*') { ++i; continue; }
            text += line[i];
        }
        if (!out.empty()) out += blank ? "\n\n" : "\n";
        blank = false;
        out += text;
    }
    return out;
}

std::string display_size(std::uint64_t bytes) {
    if (bytes == 0) return {};
    char text[32];
    const double megabytes = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (megabytes >= 100) std::snprintf(text, sizeof text, "%.0fMB", megabytes);
    else if (megabytes >= 1) std::snprintf(text, sizeof text, "%.1fMB", megabytes);
    else std::snprintf(text, sizeof text, "%.0fKB", std::max(1.0, std::round(static_cast<double>(bytes) / 1024.0)));
    return text;
}
}
