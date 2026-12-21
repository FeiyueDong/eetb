#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace gmtools::imgui {

// User-facing preference. The source strings in this GUI remain Chinese and
// are translated to English by the lightweight table in localization.cpp.
enum class LanguageSetting { System, Chinese, English };
enum class Language { Chinese, English };

std::string_view language_setting_code(LanguageSetting setting);
std::optional<LanguageSetting> language_setting_from_code(std::string_view code);

// Deterministic system-language probe: locale environment on POSIX and the
// user UI language on Windows; falls back to Chinese when unavailable.
Language detected_system_language();
Language effective_language(LanguageSetting requested);

void set_ui_language(Language language);
Language ui_language();

// Translate a Chinese source string for the active UI language. Unknown
// strings are returned unchanged (safe fallback for new diagnostics).
std::string_view translate(std::string_view chinese);
const char* tr(const char* chinese);
std::string tr(std::string_view chinese);
std::string tr(const std::string& chinese);

} // namespace gmtools::imgui
