#pragma once

#include "common/localization.hpp"
#include "common/settings.hpp"

#include <string>

namespace gmtools::imgui {

class App;

struct SettingsDialogState {
    bool open{false};
    LanguageSetting draft_language{LanguageSetting::System};
    ThemeSetting draft_theme{ThemeSetting::System};
    bool draft_remember_directories{true};
    bool draft_remember_export_settings{false};
    std::string error_text;

    void open_dialog(App& app);
    void draw(App& app);

private:
    void close_dialog();
};

} // namespace gmtools::imgui
