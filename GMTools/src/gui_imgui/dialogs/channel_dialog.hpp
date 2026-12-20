#pragma once

#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <string>

namespace gmtools::imgui {

class App;

// 通道参数编辑弹窗。字段为独立草稿；取消不改变记录，应用时先在副本上
// 校验并整体提交。
struct ChannelDialogState {
    bool open{false};
    std::size_t channel{0};

    std::string name;
    int sampling_kind{0};
    std::string sampling_value;
    bool quantity_override{false};
    Quantity quantity{};
    bool unit_override{false};
    Unit unit{};
    std::string start_utc;
    std::string relative_start;
    std::string network;
    std::string station;
    std::string location;
    std::string channel_code;
    std::string source_id;
    std::string error_text;

    // 打开弹窗时的原始文本，用于只提交真正修改过的字段。
    std::string original_name;
    std::string original_start_utc;
    std::string original_relative_start;
    std::string original_network;
    std::string original_station;
    std::string original_location;
    std::string original_channel_code;
    std::string original_source_id;

    void open_dialog(App& app);
    void draw(App& app);

private:
    void close_dialog();
    bool apply(App& app);
};

} // namespace gmtools::imgui
