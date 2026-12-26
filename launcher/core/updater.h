// Finding a newer build. Pure logic with no network code, so it can be tested anywhere; the Windows launcher does the downloading.
// Stable builds ("v1.2.3") and pre-releases ("v1.2.4-prerelease.20261218044832": the version it is for, then the date and time) are GitHub releases.
// Nightlies share one rolling release tagged "nightly" (scripts/publish-nightly.sh): a build is told apart by the commit that tag points to.
// Older nightlies are "nightly-2026.12.18-044832". Version 1.0.0 takes any tag starting with "v" for a stable release, so pre-releases are tagged "pre-v1.2.4-prerelease.<time>".
#pragma once
#include <optional>
#include <string>
#include <vector>

namespace gru_launcher {

struct ReleaseInfo {
    std::string tag, page_url, setup_url, setup_name, setup_sha256, body, published_at;   // body: the release notes (Markdown); published_at: ISO time in UTC
      // the installer asset, if the release has one
    std::string commit;   // the rolling nightly only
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
// The rolling nightly, from GitHub's answers about its release and about the tag "nightly". Nothing if either is not what was expected.
std::optional<ReleaseInfo> parse_nightly(const std::string& release_json, const std::string& ref_json);
// That nightly, if it was built from another commit than `current_commit` (the short form this build carries). A "dev" build is never updated.
std::optional<ReleaseInfo> pick_nightly(const std::optional<ReleaseInfo>& nightly, const std::string& current, const std::string& current_commit);
// The newest build on `channel` ("stable", "prerelease" or "nightly") that is newer than `current` and has an installer, or nothing. A "dev" build is never updated.
std::optional<ReleaseInfo> pick_update(const std::vector<ReleaseInfo>& releases, const std::string& current, const std::string& channel);
// Only installers from this project's own releases are ever run.
bool is_trusted_download(const std::string& url);
inline constexpr const char* kNightlyReleaseUrl = "https://api.github.com/repos/glisteningtwilights/Gold-Run-Unleashed/releases/tags/nightly";
inline constexpr const char* kNightlyRefUrl = "https://api.github.com/repos/glisteningtwilights/Gold-Run-Unleashed/git/ref/tags/nightly";

}  // namespace gru_launcher
