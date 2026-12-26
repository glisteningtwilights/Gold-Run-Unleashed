// Save backups: the saves folder as one .zip with a small backup.json describing it.
#pragma once
#include "layout.h"
#include <string>
#include <vector>

namespace gru_launcher {

struct BackupInfo { std::string created, game_version; };   // created: local time, "2026-12-23 14:40"

bool has_saves(const Layout& l);

struct Backup { std::filesystem::path file; BackupInfo info; };
// The backups in the backups folder, newest first. Other files there are left out.
std::vector<Backup> list_backups(const Layout& l);
// Where a new backup called `name` goes: never over one that exists. Characters Windows does not allow are dropped; with no name left it is `fallback`.
std::filesystem::path new_backup_path(const Layout& l, const std::string& name, const std::string& fallback);
// `created` is stored in the backup and shown when it is imported.
bool export_saves(const Layout& l, const std::filesystem::path& dest, const std::string& created, std::string& error);
// Reads and checks the whole backup without changing anything.
bool check_backup(const std::filesystem::path& source, BackupInfo& info, std::string& error);
// Replaces the saves with the backup's. The current saves are first exported to `safety_copy` (left alone if there are none), and nothing is replaced unless
// the backup is sound and was unpacked completely.
bool import_saves(const Layout& l, const std::filesystem::path& source, const std::filesystem::path& safety_copy, const std::string& now, std::string& error);

}  // namespace gru_launcher
