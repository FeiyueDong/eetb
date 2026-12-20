#pragma once

#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace gmtools::imgui {

class App;

// 配置导入/重新解析弹窗。草稿只影响本弹窗；只有用户确认且解析无错误时
// 才通过 App::commit_parsed 替换当前记录。
struct ParseDialogState {
    bool open{false};
    std::shared_ptr<const InputFile> input;
    std::filesystem::path path;
    std::string extension;
    FormatId detected{FormatId::Auto};
    bool raw_text{false};
    std::string raw_preview_text;
    std::string raw_preview_label;
    std::string header_preview_text;
    bool header_preview_available{false};

    // 表单草稿
    FormatId format{FormatId::Auto};
    int layout_index{0}; // 0 default, 1 sequential, 2 columnar
    Delimiter delimiter{Delimiter::Auto};
    std::string first_line, last_line, data_columns, time_column, numeric_factor;
    int sampling_kind{0}; // 0 dt (s), 1 fs (Hz)
    std::string sampling_value;
    bool quantity_override{false};
    Quantity quantity{Quantity::Unknown};
    bool unit_override{false};
    Unit unit{Unit::Unknown};
    Calibration calibration{Calibration::Default};
    std::string calibration_factor;
    std::optional<Unit> calibration_unit;
    bool sac_standard_units{false};
    bool profile_overwrite{false};

    // 解析预览
    bool preview_valid{false};
    bool busy{false};
    bool confirming{false};
    std::string feedback;
    ReadOptions preview_options;
    std::shared_ptr<ReadResult> preview_result;
    std::shared_ptr<ReadResult> pending_confirm_result;
    ReadOptions pending_confirm_options;
    bool confirm_ready{false};
    TextSuggestion suggestion;
    bool has_suggestion{false};
    TextSuggestion pending_apply_suggestion;

    explicit ParseDialogState() = default;
    void open_dialog(App& app, std::shared_ptr<const InputFile> input, std::filesystem::path path,
                     const ReadOptions& initial);
    void draw(App& app);

private:
    ReadOptions current_options() const;
    void load_options(const ReadOptions& options);
    void build_source_preview();
    void update_header_preview();
    void invalidate_preview();
    void start_preview(App& app, bool confirm);
    void close_dialog();
    void apply_suggestions(App& app);
};

} // namespace gmtools::imgui
