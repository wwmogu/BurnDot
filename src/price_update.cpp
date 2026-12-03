#include "burndot/paths.hpp"
#include "burndot/price_update.hpp"
#include "burndot/pricing.hpp"
#include "burndot/version.hpp"

#include "json_util.hpp"

// The only network code in BurnDot, built as burndot_net rather than burndot_core.
// It runs only when the user asks to update prices, and it only downloads a
// public price list over HTTPS.

#include <fstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace burndot {
namespace {

constexpr const char* kDefaultUrl =
    "https://raw.githubusercontent.com/BerriAI/litellm/main/model_prices_and_context_window.json";
constexpr std::size_t kMaxBytes = 32u * 1024u * 1024u;

bool https_url(const std::string& url) {
    return url.size() >= 8 && (url.compare(0, 8, "https://") == 0 || url.compare(0, 8, "HTTPS://") == 0);
}

#if !defined(_WIN32)
std::size_t write_body(char* data, std::size_t size, std::size_t count, void* userdata) {
    auto* body = static_cast<std::string*>(userdata);
    const std::size_t bytes = size * count;
    if (body->size() + bytes > kMaxBytes) return 0;
    body->append(data, bytes);
    return bytes;
}
#endif

}  // namespace

bool price_snapshot_usable(std::string_view body, std::string& error) {
    PriceTable table;
    if (!table.load_json(body, error)) {
        if (error.empty()) error = "Downloaded price list has no usable model rates";
        return false;
    }
    error.clear();
    return true;
}

bool store_price_snapshot(const std::filesystem::path& data_dir, std::string_view body, std::string& error) {
    if (!price_snapshot_usable(body, error)) return false;
    if (data_dir.empty()) {
        error = "Choose a data folder before updating prices. BurnDot does not write to a default location.";
        return false;
    }
    std::error_code fs_error;
    std::filesystem::create_directories(data_dir, fs_error);
    if (fs_error) {
        error = "Could not create the data folder.";
        return false;
    }
    const auto temp = data_dir / "prices.json.tmp";
    const auto dest = data_dir / "prices.json";
    const auto backup = data_dir / "prices.json.bak";
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output) {
            error = "Could not write the price snapshot.";
            return false;
        }
        output.write(body.data(), static_cast<std::streamsize>(body.size()));
        if (!output) {
            error = "Could not finish writing the price snapshot.";
            std::filesystem::remove(temp, fs_error);
            return false;
        }
    }
    std::filesystem::rename(temp, dest, fs_error);
    if (!fs_error) return true;
    // A failed replace must leave the previous prices.json in place.
    std::filesystem::remove(backup, fs_error);
    std::filesystem::rename(dest, backup, fs_error);
    if (fs_error) {
        std::filesystem::remove(temp, fs_error);
        error = "Could not replace prices.json.";
        return false;
    }
    std::filesystem::rename(temp, dest, fs_error);
    if (fs_error) {
        std::error_code restore;
        std::filesystem::rename(backup, dest, restore);
        std::filesystem::remove(temp, restore);
        error = "Could not replace prices.json.";
        return false;
    }
    std::filesystem::remove(backup, fs_error);
    return true;
}

const char* default_price_url() { return kDefaultUrl; }

PriceUpdateResult update_prices(const std::filesystem::path& data_dir, std::string url) {
    PriceUpdateResult result;
    if (data_dir.empty()) {
        result.message =
            "Choose a data folder before updating prices. BurnDot does not write to a default location.";
        return result;
    }
    if (url.empty()) url = kDefaultUrl;
    if (!https_url(url)) {
        result.message = "Price updates only use https URLs.";
        return result;
    }

    std::string body;
    std::string error;
#if defined(_WIN32)
    std::wstring wide(url.begin(), url.end());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256];
    wchar_t path[2048];
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        result.message = "Could not parse the https price URL.";
        return result;
    }
    HINTERNET session = WinHttpOpen(L"BurnDot price update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        result.message = "Could not open WinHTTP.";
        return result;
    }
    // WinHTTP waits forever for name resolution by default; a stuck DNS lookup must fail instead.
    // Resolve, connect, send, receive, in milliseconds.
    WinHttpSetTimeouts(session, 15000, 15000, 30000, 30000);
    HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                : nullptr;
    bool ok = request &&
              WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(request, nullptr);
    if (ok) {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);
        ok = status == 200;
        if (!ok) error = "Price server returned HTTP " + std::to_string(status);
    } else {
        error = "Price download failed.";
    }
    while (ok) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) {
            ok = false;
            error = "Could not read the price download.";
            break;
        }
        if (available == 0) break;
        if (body.size() + available > kMaxBytes) {
            ok = false;
            error = "Price download is larger than 32MB.";
            break;
        }
        const std::size_t offset = body.size();
        body.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request, body.data() + offset, available, &read)) {
            ok = false;
            error = "Could not read the price download.";
            break;
        }
        body.resize(offset + read);
    }
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok) {
        result.message = error.empty() ? "Price download failed." : error;
        return result;
    }
#else
    CURL* curl = curl_easy_init();
    if (!curl) {
        result.message = "Could not start the HTTPS client.";
        return result;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    // libcurl before 7.85 (for example Ubuntu 22.04) has only the bit-mask options.
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    const std::string user_agent = std::string("BurnDot/") + kVersion + " price-snapshot";
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    const CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (code != CURLE_OK) {
        result.message = std::string("Price download failed: ") + curl_easy_strerror(code);
        return result;
    }
    if (status != 200) {
        result.message = "Price server returned HTTP " + std::to_string(status);
        return result;
    }
#endif
    if (!store_price_snapshot(data_dir, body, error)) {
        result.message = error;
        return result;
    }
    const auto dest = data_dir / "prices.json";
    result.ok = true;
    result.written = dest;
    result.message = "Saved " + std::to_string(body.size()) + " bytes to " + path_to_utf8(dest);
    return result;
}

}  // namespace burndot
