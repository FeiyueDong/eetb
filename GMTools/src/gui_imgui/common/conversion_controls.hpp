#pragma once

#include "gmtools/gmtools.hpp"

#include <optional>
#include <string>

namespace gmtools::imgui {

// Editable conversion configuration shared by the batch window and preset
// management. `preset` carries every core ReadOptions/WriteOptions/
// ChannelSelection field accepted by the ConversionPreset contract plus the
// preset name; the remaining members only hold text-form edit buffers for
// numeric/line fields. `build()` writes those buffers back without dropping
// fields that are not edited here.
struct ConversionDraft {
    ConversionPreset preset;

    std::string first_line;
    std::string last_line;
    std::string data_columns;
    std::string time_column;
    std::string numeric_factor;

    int sampling_kind{0}; // 0 = dt (s), 1 = fs (Hz)
    std::string sampling_value;
    bool quantity_override{false};
    Quantity quantity{Quantity::Acceleration};
    bool unit_override{false};
    Unit unit{Unit::Unknown};

    std::string calibration_factor;
    std::optional<Unit> calibration_unit;

    void load(const ConversionPreset& loaded);
    bool build(ConversionPreset& out, std::string& error) const;
};

std::optional<Unit> peer_forced_unit(FormatId format);
bool write_format_writable(FormatId format);

// Cross-field Writer constraints that core write() checks for each file.
// Used before starting a batch and before applying an output-only preset.
bool validate_write_semantics(const WriteOptions& write, std::string& error);

// Resets format-specific writer options when the user selects a new target
// format in the draft, preserving a user-selected output unit where sensible.
void set_draft_write_format(ConversionDraft& draft, FormatId format);

// Draws all conversion configuration sections (read/parse, calibration,
// overrides, channel filtering, write format/unit and shared Writer options).
// Returns true if any draft field changed. Does not draw paths or overwrite.
bool draw_conversion_editor(ConversionDraft& draft);

// Draws only the format-specific Writer options for `write.format`. Shared by
// the batch editor and the export dialog. Returns true if any option changed.
bool draw_writer_specific_options(WriteOptions& write);

} // namespace gmtools::imgui
