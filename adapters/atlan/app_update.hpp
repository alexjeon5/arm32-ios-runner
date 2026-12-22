// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// The app's own update check (the launcher, not the navigation app it runs). A build that was given an update
// address (a private value put into the app when it is packaged; this repository holds none) reads one small
// document there, `latest.json`, and offers the release it names when that is a newer build than the running one.
// Everything else at that address is named by the document or fixed here: the IPA and the install manifest.
// Without an address the check is off. This file is the part that needs no device: reading the document, deciding
// and composing the addresses.
namespace atlan::shell {
// The release `latest.json` names:
//   {"version_name": "0.1.0-abc1234", "commit": "abc1234", "build_version": "1", "date": "2026-12-18T13:52:27Z",
//    "ipa": "name.ipa", "bytes": 1287685, "notes": "..."}
struct AppRelease {
    std::string version_name;   // what the notice shows
    std::string commit;         // of the source the build was made from, 7 to 40 lowercase hex digits
    std::string date;           // when the build was published, ISO 8601
    std::int64_t time{};        // the same in seconds since 1970 (UTC)
    std::string ipa;            // file name of the IPA beside the document
    std::uint64_t bytes{};      // its size; 0 when not given
    std::string notes;          // what changed, plain text with Markdown list marks; may be empty
};

// Reads `latest.json`. `commit`, `date` and `ipa` are needed; keys this version does not know are skipped, so the
// document can grow. `ipa` must be a bare file name ending in .ipa: the document cannot point anywhere else.
[[nodiscard]] std::optional<AppRelease> parse_app_release(std::string_view text, std::string& why);

// Seconds since 1970 of an ISO 8601 time with a zone ("2026-12-18T13:52:27Z", fractions and "+09:00" accepted).
[[nodiscard]] std::optional<std::int64_t> parse_iso_time(std::string_view text);

// The running build, as the app's Info.plist states it (both put in when the app is built).
struct InstalledBuild {
    std::string commit;  // may be longer or shorter than the release's; one being the start of the other is a match
    std::string date;    // ISO 8601 build time
};

// The release is another build than the installed one and was published after the installed one was built. A build
// that does not know its own time is never told to update.
[[nodiscard]] bool is_newer_release(const AppRelease& release, const InstalledBuild& installed);

// The update address as configured, with a trailing slash; empty when it is missing or not a plain https address
// (then the check is off).
[[nodiscard]] std::string update_base(std::string_view configured);

// Addresses under `base` (from update_base).
[[nodiscard]] std::string release_document_url(std::string_view base);
[[nodiscard]] std::string release_ipa_url(std::string_view base, const AppRelease& release);
// The install manifest. Its name is fixed; the query only keeps a cached copy of an older build from being served.
[[nodiscard]] std::string release_manifest_url(std::string_view base, const AppRelease& release);
// What an app running inside LiveContainer opens to have LiveContainer install the release: LiveContainer's
// "open a web page" link carrying, in base64, the itms-services link to the manifest.
[[nodiscard]] std::string livecontainer_install_url(std::string_view manifest_url);

// The notes as the notice shows them: list marks become bullets, heading marks and emphasis marks are dropped,
// runs of blank lines collapse.
[[nodiscard]] std::string display_notes(std::string_view notes);
// "1.2MB", "870KB"; empty for 0.
[[nodiscard]] std::string display_size(std::uint64_t bytes);
}
