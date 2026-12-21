#pragma once

#include "common/preset_store.hpp"
#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

class App;

enum class ExportSource { Original, Processed };

// 波形导出弹窗草稿。通道选择与主界面处理勾选相互独立，关闭/取消不改变
// 主界面选择；默认来源为原始数据。
struct ExportDialogState {
    bool open{false};
    bool busy{false};
    ExportSource source{ExportSource::Original};
    std::vector<bool> channels;
    std::vector<std::size_t> planned_channels;

    FormatId format{FormatId::Csv};
    std::optional<Unit> output_unit;
    bool text_time_values{false};
    int text_header_mode{0}; // 0 default, 1 none, 2 columns, 3 metadata
    Delimiter text_delimiter{Delimiter::Whitespace};
    int precision{0};
    int sac_version{7};
    bool sac_standard_units{false};
    MseedEncoding mseed_encoding{MseedEncoding::Float64};

    std::string output_directory;
    bool overwrite{false};
    bool history_sidecar{true};
    bool execution_report{false};

    std::vector<PresetListEntry> presets;
    int preset_choice{0};
    std::string preset_message;

    bool has_result{false};
    ExportResult result;
    std::string result_message;
    std::string error_text;

    void open_dialog(App& app);
    void draw(App& app);

private:
    void reset_writer_options();
    void close_dialog();
    void start_export(App& app);
};

} // namespace gmtools::imgui
