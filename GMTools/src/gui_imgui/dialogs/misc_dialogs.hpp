#pragma once

#include <cstddef>
#include <functional>
#include <string>

namespace gmtools::imgui {

class App;

struct MessageModal {
    bool open{false};
    std::string title;
    std::string message;
    std::string details;
};

struct ConfirmModal {
    bool open{false};
    std::string title;
    std::string message;
    std::string confirm_label{"确定"};
    std::function<void()> on_confirm;
};

void draw_message_modal(App& app, MessageModal& modal);
void draw_confirm_modal(App& app, ConfirmModal& modal);

struct DetailsDialogState {
    bool open{false};
    int tab{0};

    void open_dialog(App& app);
    void draw(App& app);

private:
    void close_dialog();
};

} // namespace gmtools::imgui
