// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/drop.h"

#include "base/mime_database.h"
#include "base/strings.h"
#include "base/thread_pool.h"
#include "base/url.h"

#include <curl/curl.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <unistd.h>

namespace fm {
namespace {

constexpr size_t kMaxBytes = 32 * 1024 * 1024;

struct Format
{
    const char* mime;
    const char* extension;
};

constexpr Format formats[] = {
    {"image/png", ".png"},
    {"image/jpeg", ".jpg"},
    {"image/webp", ".webp"},
    {"image/gif", ".gif"},
    {"image/avif", ".avif"},
    {"image/bmp", ".bmp"},
    {"image/tiff", ".tiff"},
    {"image/svg+xml", ".svg"},
};

std::string imageType(const ui::DropOffer& offer)
{
    for (const auto& format : formats) {
        if (offer.hasMimeType(format.mime))
            return format.mime;
    }
    if (offer.hasMimeType("text/x-moz-url") || offer.hasMimeType("text/html")) {
        for (const auto& type : offer.mimeTypes()) {
            if (type == "application/octet-stream" || type.starts_with("application/octet-stream;"))
                return type;
        }
    }
    return {};
}

bool webImage(const std::string& url)
{
    return url.starts_with("https://") || url.starts_with("http://") || url.starts_with("data:image/");
}

std::vector<std::string> imageUrl(std::string data)
{
    // text/x-moz-url carries a UTF-16 URL and title on separate lines.
    if (data.size() >= 2 && (data[1] == '\0' || data.starts_with("\xff\xfe"))) {
        std::u16string text(data.size() / 2, u'\0');
        std::memcpy(text.data(), data.data(), text.size() * sizeof(char16_t));
        data = base::strings::utf16ToUtf8(text);
    }
    if (data.starts_with("\xef\xbb\xbf"))
        data.erase(0, 3);
    data = data.substr(0, data.find_first_of("\r\n\0", 0, 3));
    if (!webImage(data))
        return {};
    return {std::move(data)};
}

size_t appendBytes(char* data, size_t size, size_t count, void* context)
{
    auto& bytes = *static_cast<std::string*>(context);
    const size_t length = size * count;
    if (length > kMaxBytes - bytes.size())
        return 0;
    bytes.append(data, length);
    return length;
}

std::string decodeBase64(std::string_view data)
{
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string bytes;
    bytes.reserve(data.size() / 4 * 3);
    unsigned value = 0;
    int bits = 0;
    int padding = 0;
    for (char c : data) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        if (c == '=') {
            if (++padding > 2)
                return {};
            continue;
        }
        const auto digit = alphabet.find(c);
        if (padding || digit == std::string_view::npos)
            return {};
        value = (value << 6) | unsigned(digit);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(char(value >> bits));
        }
    }
    if (bits == 6 || (padding && bits != padding * 2))
        return {};
    return bytes;
}

std::string download(const std::string& url)
{
    if (url.starts_with("data:")) {
        const auto comma = url.find(',');
        if (comma == std::string::npos || url.size() > 2 * kMaxBytes)
            return {};
        const std::string data = base::url::percentDecoded(std::string_view(url).substr(comma + 1));
        if (!std::string_view(url).substr(0, comma).ends_with(";base64"))
            return data;
        return decodeBase64(data);
    }

    std::string bytes;
    CURL* curl = curl_easy_init();
    if (!curl)
        return {};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendBytes);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &bytes);
    const auto result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (result != CURLE_OK || status != 200)
        return {};
    return bytes;
}

std::string imageName(const std::string& url, const std::string& bytes)
{
    if (bytes.empty() || bytes.size() > kMaxBytes)
        return {};
    const std::string mime = base::mime::typeForData(bytes);
    std::string stem = "Image";
    if (!url.empty() && !url.starts_with("data:")) {
        const auto path = url.substr(0, url.find_first_of("?#"));
        const auto slash = path.rfind('/');
        if (slash > path.find("://") + 2) {
            auto name = base::url::percentDecoded(path.substr(slash + 1));
            if (const auto dot = name.rfind('.'); dot != std::string::npos)
                name.resize(dot);
            if (!name.empty() && name.front() != '.' && name.size() <= 220 && base::strings::isValidUtf8(name)
                && std::none_of(name.begin(), name.end(), [](unsigned char c) {
                    return c < 32 || c == 127 || c == '/' || c == '\\';
                }))
                stem = name;
        }
    }
    for (const auto& format : formats) {
        if (mime == format.mime)
            return stem + format.extension;
    }
    return {};
}

struct TemporaryImage
{
    std::string path;
    std::string name;

    ~TemporaryImage()
    {
        if (!path.empty())
            ::unlink(path.c_str());
    }
};

void saveImage(std::string folder, std::string url, std::string bytes, Drop::Placement placed)
{
    static base::ThreadPool transfers(2);
    auto image = std::make_shared<TemporaryImage>();
    transfers.run([image, folder, url = std::move(url), bytes = std::move(bytes)]() mutable {
        image->name = imageName(url, bytes);
        if (image->name.empty() && webImage(url)) {
            bytes = download(url);
            image->name = imageName(url, bytes);
        }
        if (image->name.empty())
            return false;

        std::string path = folder + "/.image-XXXXXX";
        const int fd = ::mkstemp(path.data());
        if (fd < 0)
            return false;
        image->path = path;
        size_t offset = 0;
        while (offset < bytes.size()) {
            const auto written = ::write(fd, bytes.data() + offset, bytes.size() - offset);
            if (written <= 0)
                break;
            offset += written;
        }
        return ::close(fd) == 0 && offset == bytes.size();
    }, [image, folder, placed](bool ready) {
        if (!ready)
            return;
        // Publish without replacing a file, before the listing can observe the new name.
        const std::filesystem::path path(image->name);
        for (int i = 0; i < 1000; ++i) {
            const std::string suffix = i ? " (" + std::to_string(i) + ")" : "";
            const std::string name = path.stem().string() + suffix + path.extension().string();
            const std::string target = folder + "/" + name;
            if (::renameat2(AT_FDCWD, image->path.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0) {
                image->path.clear();
                if (placed)
                    placed(name);
                return;
            }
            if (errno != EEXIST)
                return;
        }
    }).detach();
}

} // namespace

bool Drop::accepts(const ui::DropOffer& offer)
{
    return offer.hasMimeType("text/uri-list") || !imageType(offer).empty();
}

std::shared_ptr<Drop> Drop::read(ui::DropOffer& offer)
{
    auto drop = std::make_shared<Drop>();
    drop->actions = offer.sourceActions();
    drop->m_imageType = imageType(offer);
    const bool list = offer.hasMimeType("text/uri-list");
    if (!list && !offer.hasMimeType("text/x-moz-url"))
        return drop;
    if (const auto* source = offer.localSource(); list && source && source->data) {
        drop->urls = base::url::parseUriList(source->data("text/uri-list"));
        return drop;
    }

    drop->m_pending = true;
    offer.read(list ? "text/uri-list" : "text/x-moz-url", [drop, list](std::string data) {
        drop->urls = list ? base::url::parseUriList(data) : imageUrl(std::move(data));
        drop->m_pending = false;
        if (auto ready = std::move(drop->m_ready))
            ready(*drop);
    });
    return drop;
}

bool Drop::local() const
{
    return !urls.empty() && std::all_of(urls.begin(), urls.end(), [](const std::string& url) {
        return base::url::isLocalFile(url) || url.starts_with("trash:/");
    });
}

bool Drop::canSave(const std::string& target) const
{
    if (!(actions & ui::CopyAction))
        return false;
    if (!m_pending && m_imageType.empty() && (urls.empty() || !std::all_of(urls.begin(), urls.end(), webImage)))
        return false;
    const auto folder = base::url::toLocalFile(target);
    std::error_code error;
    return folder && std::filesystem::is_directory(*folder, error) && ::access(folder->c_str(), W_OK | X_OK) == 0;
}

void Drop::save(ui::DropOffer& offer, const std::string& target, LocalCopy copy, Placement placed)
{
    const auto folder = base::url::toLocalFile(target);
    if (!folder || !canSave(target))
        return;
    auto receive = [self = shared_from_this(), folder, copy, placed](std::string bytes) {
        auto save = [folder, copy, placed, bytes = std::move(bytes)](const Drop& drop) mutable {
            if (drop.local()) {
                copy(drop.urls);
                return;
            }
            if (!bytes.empty()) {
                const auto& urls = drop.urls;
                const std::string url = urls.empty() || !webImage(urls.front()) ? "" : urls.front();
                saveImage(*folder, url, std::move(bytes), placed);
                return;
            }
            if (!std::all_of(drop.urls.begin(), drop.urls.end(), webImage))
                return;
            for (size_t i = 0; i < drop.urls.size(); ++i)
                saveImage(*folder, drop.urls[i], {}, i == 0 ? placed : Placement());
        };
        if (self->m_pending)
            self->m_ready = std::move(save);
        else
            save(*self);
    };
    if (m_imageType.empty())
        receive({});
    else
        offer.read(m_imageType, std::move(receive));
}

} // namespace fm
