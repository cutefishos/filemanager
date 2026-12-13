// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/drop.h"

#include "core/notifications.h"

#include "base/i18n.h"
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
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "CutefishFileManager/1.0");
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

std::string urlName(const std::string& url)
{
    if (url.starts_with("data:"))
        return {};
    const auto path = url.substr(0, url.find_first_of("?#"));
    const auto slash = path.rfind('/');
    if (slash <= path.find("://") + 2)
        return {};
    return base::url::percentDecoded(path.substr(slash + 1));
}

std::string offeredName(const std::string& type)
{
    const auto start = type.find(";name=");
    if (start == std::string::npos)
        return {};
    const auto value = type.substr(start + 6);
    if (value.starts_with('"'))
        return value.substr(1, value.find('"', 1) - 1);
    return value.substr(0, value.find(';'));
}

std::string imageName(std::string stem, const std::string& bytes)
{
    if (bytes.empty() || bytes.size() > kMaxBytes)
        return {};
    const std::string mime = base::mime::typeForData(bytes);
    if (const auto dot = stem.rfind('.'); dot != std::string::npos)
        stem.resize(dot);
    if (stem.empty() || stem.front() == '.' || stem.size() > 220 || !base::strings::isValidUtf8(stem)
        || std::any_of(stem.begin(), stem.end(), [](unsigned char c) {
            return c < 32 || c == 127 || c == '/' || c == '\\';
        }))
        stem = "Image";
    for (const auto& format : formats) {
        if (mime == format.mime)
            return stem + format.extension;
    }
    return {};
}

void saveFailed()
{
    notifications::show("cutefish-filemanager", "dialog-error", cutefish::i18n::tr("Could not save the image."), 5000);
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

void saveImage(std::string folder, std::string name, std::string bytes, Drop::Placement placed,
               std::string url = {})
{
    static base::ThreadPool transfers(2);
    auto image = std::make_shared<TemporaryImage>();
    transfers.run([image, folder, name = std::move(name), url = std::move(url), bytes = std::move(bytes)]() mutable {
        if (!url.empty())
            bytes = download(url);
        image->name = imageName(name, bytes);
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
            return saveFailed();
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
                break;
        }
        saveFailed();
    }).detach();
}

} // namespace

bool Drop::accepts(const ui::DropOffer& offer)
{
    return offer.hasMimeType("text/uri-list") || offer.hasMimeType("text/x-moz-url") || !imageType(offer).empty();
}

std::shared_ptr<Drop> Drop::read(ui::DropOffer& offer)
{
    auto drop = std::make_shared<Drop>();
    drop->actions = offer.sourceActions();
    drop->m_transferType = imageType(offer);
    const bool list = offer.hasMimeType("text/uri-list");
    if (const auto* source = offer.localSource(); list && source && source->data) {
        drop->urls = base::url::parseUriList(source->data("text/uri-list"));
        return drop;
    }

    // Some sources serve just one transfer per drag. Reserve it for the image at release.
    if (!list && drop->m_transferType.empty() && offer.hasMimeType("text/x-moz-url"))
        drop->m_transferType = "text/x-moz-url";
    if (!drop->m_transferType.empty() || !list)
        return drop;

    drop->m_pending = true;
    offer.read("text/uri-list", [drop](std::string data) {
        drop->urls = base::url::parseUriList(data);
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
    if (!m_pending && m_transferType.empty() && (urls.empty() || !std::all_of(urls.begin(), urls.end(), webImage)))
        return false;
    const auto folder = base::url::toLocalFile(target);
    std::error_code error;
    return folder && std::filesystem::is_directory(*folder, error) && ::access(folder->c_str(), W_OK | X_OK) == 0;
}

void Drop::save(ui::DropOffer& offer, const std::string& target, LocalCopy copy, Placement placed)
{
    const auto folder = base::url::toLocalFile(target);
    if (!folder || !canSave(target))
        return saveFailed();

    if (!m_transferType.empty()) {
        offer.read(m_transferType, [folder, placed, type = m_transferType](std::string data) {
            if (type == "text/x-moz-url") {
                const auto urls = imageUrl(std::move(data));
                if (urls.empty())
                    return saveFailed();
                saveImage(*folder, urlName(urls.front()), {}, placed, urls.front());
            } else {
                saveImage(*folder, offeredName(type), std::move(data), placed);
            }
        });
        return;
    }

    auto save = [folder, copy, placed](const Drop& drop) {
        if (drop.local()) {
            copy(drop.urls);
            return;
        }
        if (drop.urls.empty() || !std::all_of(drop.urls.begin(), drop.urls.end(), webImage))
            return saveFailed();
        for (size_t i = 0; i < drop.urls.size(); ++i)
            saveImage(*folder, urlName(drop.urls[i]), {}, i == 0 ? placed : Placement(), drop.urls[i]);
    };
    if (m_pending)
        m_ready = std::move(save);
    else
        save(*this);
}

} // namespace fm
