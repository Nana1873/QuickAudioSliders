#pragma once

#include <span>
#include <string>
#include <vector>

// The plugin's own INI files: shared constants and all reading and writing.
//
// SimpleIni on the plain file, never Get/WritePrivateProfile*: those can be
// hooked. PrivateProfileRedirector keeps every change in memory and writes it
// when the process exits; under MO2 the virtual file system is gone by then
// and the change is lost, while reading the value back still "succeeds".
namespace QAS::Ini
{
    // Relative to the game CWD; resolve to an absolute path before use.
    // MenuIntegration and NowPlaying read their switches from it before
    // AudioSliders resolves its paths at kDataLoaded.
    inline constexpr auto kPluginIniRelative = "Data/SKSE/Plugins/QuickAudioSliders.ini";
    inline constexpr auto kModCategoriesSection = "ModCategories";
    inline constexpr auto kModCategoriesEnabledKey = "Enabled";
    inline constexpr bool kModCategoriesEnabledDefault = true;

    struct Change
    {
        std::string key;
        std::string value;
        bool        remove{ false };  // delete the key instead of setting it
    };

    // Empty / the default when the file, section or key is missing.
    [[nodiscard]] std::string              Read(const std::string& a_path, const char* a_section, const std::string& a_key);
    [[nodiscard]] int                      ReadInt(const std::string& a_path, const char* a_section, const char* a_key, int a_default);
    [[nodiscard]] std::vector<std::string> Keys(const std::string& a_path, const char* a_section);

    // Applies all changes in one write and reads the file again from disk.
    // False, with the reason, when the file does not hold them afterwards.
    bool Write(const std::string& a_path, const char* a_section, std::span<const Change> a_changes, std::string& a_error);
}
