#pragma once

#include "gmtools/processing.hpp"

namespace gmtools::detail {

struct ProcessingExportOptions {
    std::optional<ExportOptions> waveform;
    std::optional<std::filesystem::path> recipe_path;
    std::optional<std::filesystem::path> report_path;
    bool overwrite{};
    bool history_sidecar{};
};

ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs = {});

} // namespace gmtools::detail
