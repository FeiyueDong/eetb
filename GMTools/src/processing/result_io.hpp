#pragma once

#include "gmtools/processing.hpp"

namespace gmtools::detail {

using ProcessingExportOptions = ::gmtools::ProcessingExportOptions;

ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs = {});

} // namespace gmtools::detail
