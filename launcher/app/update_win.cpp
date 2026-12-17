#include "update_win.h"
#include <windows.h>
#include <winhttp.h>
#include <fstream>
#include <memory>

namespace gru_launcher {
namespace {
struct Handle {
    HINTERNET h = nullptr; Handle() = default; explicit Handle(HINTERNET x) : h(x) {} Handle(const Handle&) = delete; Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};
// Opens the request and reads the response headers. Returns the HTTP status, or 0 with `error` set.
int open(const std::wstring& url, Handle& session, Handle& conn, Handle& req, std::string& error) {
    URL_COMPONENTS u{sizeof u}; wchar_t host[256], path[2048]; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) { error = "bad address"; return 0; }
    session.h = WinHttpOpen(L"GoldRunUnleashed-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) { error = "could not start the connection"; return 0; }
    WinHttpSetTimeouts(session.h, 10000, 10000, 20000, 30000);
    conn.h = WinHttpConnect(session.h, host, u.nPort, 0); if (!conn.h) { error = "could not connect"; return 0; }
    req.h = WinHttpOpenRequest(conn.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!req.h) { error = "could not open the request"; return 0; }
    static const wchar_t* hdr = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (!WinHttpSendRequest(req.h, hdr, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req.h, nullptr)) { error = "no answer from the server"; return 0; }
    DWORD status = 0, n = sizeof status;
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &n, WINHTTP_NO_HEADER_INDEX)) { error = "unreadable answer"; return 0; }
    return int(status);
}
}  // namespace

bool http_get(const std::wstring& url, std::string& body, std::string& error) {
    Handle s, c, r; int status = open(url, s, c, r, error); if (!status) return false;
    if (status != 200) { error = "HTTP " + std::to_string(status); return false; }
    char buf[16384]; DWORD got = 0; body.clear();
    while (WinHttpReadData(r.h, buf, sizeof buf, &got) && got) { body.append(buf, got); if (body.size() > (8u << 20)) { error = "answer too large"; return false; } }
    return true;
}

bool http_download(const std::wstring& url, const std::filesystem::path& to, const std::function<void(double)>& progress, std::string& error) {
    Handle s, c, r; int status = open(url, s, c, r, error); if (!status) return false;
    if (status != 200) { error = "HTTP " + std::to_string(status); return false; }
    DWORD len = 0, n = sizeof len; double total = WinHttpQueryHeaders(r.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &len, &n, WINHTTP_NO_HEADER_INDEX) ? double(len) : 0;
    std::error_code ec; std::filesystem::create_directories(to.parent_path(), ec);
    std::ofstream f(to, std::ios::binary | std::ios::trunc); if (!f) { error = "cannot write " + to.string(); return false; }
    auto buf = std::make_unique<char[]>(1 << 16); DWORD got = 0; double done = 0;
    while (WinHttpReadData(r.h, buf.get(), 1 << 16, &got) && got) { f.write(buf.get(), got); done += got; if (total > 0 && progress) progress(done / total); }
    f.close(); if (!f) { error = "write failed"; return false; }
    if (total > 0 && done < total) { error = "download was cut short"; return false; }
    return true;
}
}  // namespace gru_launcher
