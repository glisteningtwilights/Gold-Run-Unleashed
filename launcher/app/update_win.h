// Plain HTTPS downloads through WinHTTP (part of Windows, nothing to bundle).
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace gru_launcher {
bool http_get(const std::wstring& url, std::string& body, std::string& error);
// Streams the response into `to`. `progress` gets 0..1 when the size is known.
bool http_download(const std::wstring& url, const std::filesystem::path& to, const std::function<void(double)>& progress, std::string& error);
}  // namespace gru_launcher
