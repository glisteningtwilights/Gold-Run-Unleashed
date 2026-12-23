// Save backups: the saves folder as one .zip with a small backup.json describing it.
#pragma once
#include "layout.h"
#include <string>

namespace gru_launcher {

struct BackupInfo { std::string created, game_version; };   // created: local time, "2026-12-23 14:40"

bool has_saves(const Layout& l);
// `created` is stored in the backup and shown when it is imported.
bool export_saves(const Layout& l, const std::filesystem::path& dest, const std::string& created, std::string& error);
// Reads and checks the whole backup without changing anything.
bool check_backup(const std::filesystem::path& source, BackupInfo& info, std::string& error);
// Replaces the saves with the backup's. The current saves are first exported to `safety_copy` (left alone if there are none), and nothing is replaced unless
// the backup is sound and was unpacked completely.
bool import_saves(const Layout& l, const std::filesystem::path& source, const std::filesystem::path& safety_copy, const std::string& now, std::string& error);

}  // namespace gru_launcher
