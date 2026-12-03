// No precompiled header: nothing here needs the game.
#include "PluginIni.h"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string_view>

#include <SimpleIni.h>

namespace
{
    // SimpleIni takes '#' lines for comments, but a plugin file name, and so
    // a key, may start with '#'. Such keys carry this character in memory.
    constexpr char kHash = '\x01';

    struct Document
    {
        CSimpleIniA ini;
        std::string tail;  // comment lines after the last entry; SimpleIni drops them

        // Bytes are kept as they are (plugin names in the ANSI code page).
        Document() : ini(false, false, false) { ini.SetSpaces(false); }
    };

    struct Cached
    {
        std::string                     path;
        std::filesystem::file_time_type time;
        std::uintmax_t                  size{ 0 };
        std::shared_ptr<Document>       document;
    };

    // Startup reads several hundred values; parse the file once for them.
    std::mutex          g_lock;
    std::vector<Cached> g_cache;

    std::string FileKey(const std::string& a_key)
    {
        auto key = a_key;
        if (!key.empty() && key.front() == '#') {
            key.front() = kHash;
        }
        return key;
    }

    // Null when the file exists but cannot be read or parsed.
    std::shared_ptr<Document> Parse(const std::string& a_path)
    {
        auto            document = std::make_shared<Document>();
        std::error_code ec;
        if (!std::filesystem::exists(a_path, ec)) {
            return ec ? nullptr : document;
        }
        std::ifstream in(a_path, std::ios::binary);
        if (!in) {
            return nullptr;
        }
        std::string text{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
        if (in.bad()) {
            return nullptr;
        }

        std::size_t tailStart = 0;
        for (std::size_t start = 0; start < text.size();) {
            const auto newline = text.find('\n', start);
            const auto end = newline == std::string::npos ? text.size() : newline;
            const auto first = text.find_first_not_of(" \t\r", start);
            if (first < end) {
                if (text[first] == '#' && text.find('=', first) < end) {
                    text[first] = kHash;
                }
                if (text[first] != ';' && text[first] != '#') {
                    tailStart = end == text.size() ? end : end + 1;
                }
            }
            start = end + 1;
        }
        // tailStart 0: only comments, which SimpleIni keeps as file comment up
        // to the first blank line; nothing of ours looks like that.
        if (tailStart > 0) {
            document->tail = text.substr(tailStart);
            text.resize(tailStart);
        }
        return document->ini.LoadData(text) < 0 ? nullptr : document;
    }

    bool Save(const Document& a_document, const std::string& a_path)
    {
        std::string text;
        if (a_document.ini.Save(text) < 0) {
            return false;
        }
        text += a_document.tail;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == kHash && (i == 0 || text[i - 1] == '\n')) {
                text[i] = '#';
            }
        }
        // In place, not through a temporary file: under MO2 the file stays
        // where it is (overwrite/ or a mod folder).
        std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        return !out.fail();
    }

    std::shared_ptr<Document> Load(const std::string& a_path)
    {
        if (a_path.empty()) {
            return nullptr;
        }
        std::error_code ec;
        const auto      time = std::filesystem::last_write_time(a_path, ec);
        const auto      size = ec ? 0 : std::filesystem::file_size(a_path, ec);
        if (ec) {
            return nullptr;  // no file
        }
        for (auto& cached : g_cache) {
            if (cached.path == a_path) {
                if (cached.time != time || cached.size != size) {
                    cached = Cached{ a_path, time, size, Parse(a_path) };
                }
                return cached.document;
            }
        }
        g_cache.push_back(Cached{ a_path, time, size, Parse(a_path) });
        return g_cache.back().document;
    }

    std::string Value(const Document& a_document, const char* a_section, const std::string& a_key)
    {
        std::string value = a_document.ini.GetValue(a_section, FileKey(a_key).c_str(), "");
        // As GetPrivateProfileString did: one pair of quotes around the value goes.
        if (value.size() >= 2 && value.front() == value.back() && (value.front() == '"' || value.front() == '\'')) {
            value = value.substr(1, value.size() - 2);
        }
        return value;
    }
}

namespace QAS::Ini
{
    std::string Read(const std::string& a_path, const char* a_section, const std::string& a_key)
    {
        const std::scoped_lock lock(g_lock);
        const auto             document = Load(a_path);
        return document ? Value(*document, a_section, a_key) : std::string{};
    }

    int ReadInt(const std::string& a_path, const char* a_section, const char* a_key, int a_default)
    {
        const auto text = Read(a_path, a_section, a_key);
        int        value = 0;
        // Like GetPrivateProfileInt: leading digits count, "1 ; note" is 1.
        return std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{} ? value : a_default;
    }

    std::vector<std::string> Keys(const std::string& a_path, const char* a_section)
    {
        const std::scoped_lock   lock(g_lock);
        std::vector<std::string> result;
        if (const auto document = Load(a_path)) {
            CSimpleIniA::TNamesDepend keys;
            document->ini.GetAllKeys(a_section, keys);
            for (const auto& key : keys) {
                result.emplace_back(key.pItem);
                if (result.back().starts_with(kHash)) {
                    result.back().front() = '#';
                }
            }
        }
        return result;
    }

    bool Write(const std::string& a_path, const char* a_section, std::span<const Change> a_changes, std::string& a_error)
    {
        const std::scoped_lock lock(g_lock);
        std::erase_if(g_cache, [&](const Cached& a_cached) { return a_cached.path == a_path; });

        // Always from disk: the user may have edited the file meanwhile. A
        // file that cannot be read is not replaced.
        const auto document = Parse(a_path);
        if (!document) {
            a_error = "the file cannot be read";
            return false;
        }
        bool changed = false;
        for (const auto& change : a_changes) {
            const auto key = FileKey(change.key);
            if (change.remove) {
                changed |= document->ini.Delete(a_section, key.c_str());
            } else if (const auto* old = document->ini.GetValue(a_section, key.c_str()); !old || change.value != old) {
                document->ini.SetValue(a_section, key.c_str(), change.value.c_str());
                changed = true;
            }
        }
        if (!changed) {
            return true;
        }
        if (!Save(*document, a_path)) {
            a_error = "the file cannot be written";
            return false;
        }
        const auto onDisk = Parse(a_path);
        for (const auto& change : a_changes) {
            if (!onDisk || (!change.remove && Value(*onDisk, a_section, change.key) != change.value)) {
                a_error = "the value read back differs";
                return false;
            }
        }
        return true;
    }
}
