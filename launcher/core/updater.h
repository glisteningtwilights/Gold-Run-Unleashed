// Finding a newer build. Pure logic with no network code, so it can be tested anywhere; the Windows launcher does the downloading.
// Stable builds ("v1.2.3") and pre-releases ("v1.2.4-pre.20261218044832": the version that comes next, then the date and time) are GitHub releases.
// Nightlies ("v1.2.4-nightly.20261218044832") are not: the newest is described by latest.json on the repository's nightly-builds branch (scripts/publish-nightly.sh).
// Older nightlies are "nightly-2026.12.18-044832". Version 1.0.0 takes anything that starts with "v1" for a stable release, so the other kinds' installers have names of their own that it does not look for.
#pragma once
#include <optional>
#include <string>
#include <vector>

namespace gru_launcher {

struct ReleaseInfo {
    std::string tag, page_url, setup_url, setup_name, setup_sha256, body, published_at;   // body: the release notes (Markdown); published_at: ISO time in UTC
      // the installer asset, if the release has one
    long long setup_size = 0;
    bool prerelease = false;
};

bool is_nightly_tag(const std::string& tag);
// The kind of build `tag` is: "nightly", "prerelease" or "stable". Anything that is not a release tag (a local build) counts as "dev".
std::string channel_of(const std::string& tag);
// Is `candidate` newer than `current`? Same kind: stable by version number, the others by date and time. Different kinds: true, because the player chose that channel.
bool is_newer(const std::string& candidate, const std::string& current);

// Reads GitHub's list of releases (JSON). Drafts are skipped. Returns an empty list if the text is not what was expected.
std::vector<ReleaseInfo> parse_releases(const std::string& json);
// Reads latest.json of the nightly-builds branch. Returns the one build it describes, or nothing if the text is not what was expected.
std::vector<ReleaseInfo> parse_nightly(const std::string& json);
// The newest build on `channel` ("stable", "prerelease" or "nightly") that is newer than `current` and has an installer, or nothing. A "dev" build is never updated.
std::optional<ReleaseInfo> pick_update(const std::vector<ReleaseInfo>& releases, const std::string& current, const std::string& channel);
// Only installers from this project's own releases and its nightly-builds branch are ever run.
bool is_trusted_download(const std::string& url);
inline constexpr const char* kNightlyInfoUrl = "https://raw.githubusercontent.com/glisteningtwilights/Gold-Run-Unleashed/nightly-builds/latest.json";

}  // namespace gru_launcher
