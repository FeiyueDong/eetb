#include "result_io.hpp"

#include "core/detail.hpp"
#include "formats/text_provenance.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <vector>

namespace gmtools::detail {
namespace {

using nlohmann::json;

json channel_summary(const ProcessingTrace& processed) {
    const auto& trace = processed.trace;
    json item = {{"source_channel", processed.source_channel}, {"name", trace.name},
                 {"samples", trace.samples.size()}, {"quantity", name(trace.quantity)},
                 {"unit", name(trace.unit)}};
    if (trace.dt_seconds)
        item["dt"] = *trace.dt_seconds;
    if (trace.relative_start_seconds) {
        item["relative_start"] = *trace.relative_start_seconds;
        if (trace.attributes.contains("processing.derived_relative_start"))
            item["relative_start_from_samples"] = true;
    }
    if (trace.start_time)
        item["start_utc"] = timestamp(*trace.start_time);
    for (const auto* key : {"channel.source_id", "channel.code", "station.code", "station.network", "station.location"})
        if (const auto it = trace.attributes.find(key); it != trace.attributes.end())
            item[key] = it->second;
    return item;
}

std::string report_text(const ProcessingRecipe& recipe, const FileProcessingResult& result,
                        const std::filesystem::path& source) {
    json report = {{"kind", "gmtools-processing-report"}, {"schema_version", 1},
                   {"source", path_to_utf8(source)}, {"recipe", json::parse(encode_processing_recipe(recipe))},
                   {"channels", json::array()}, {"diagnostics", json::array()}};
    for (const auto& trace : result.traces) {
        auto item = channel_summary(trace);
        if (trace.elapsed_offset_seconds)
            item["elapsed_offset"] = *trace.elapsed_offset_seconds;
        if (trace.sample_offset)
            item["sample_offset"] = *trace.sample_offset;
        if (trace.resample_end_shift_seconds)
            item["resample_end_shift"] = *trace.resample_end_shift_seconds;
        item["steps"] = provenance_events(trace.trace);
        item["diagnostics"] = json::array();
        for (const auto& diagnostic : result.diagnostics)
            if (diagnostic.channel == trace.source_channel)
                item["diagnostics"].push_back(describe(diagnostic));
        report["channels"].push_back(std::move(item));
    }
    for (const auto& diagnostic : result.diagnostics)
        if (!diagnostic.channel)
            report["diagnostics"].push_back(describe(diagnostic));
    return report.dump(2) + "\n";
}

WriteResult sidecar(const ProcessingTrace& trace, const ProcessingRecipe& recipe,
                    const std::filesystem::path& source, const std::filesystem::path& target,
                    const WaveformEncoding& encoded, FormatId format) {
    auto history = channel_summary(trace);
    history["kind"] = "gmtools-processing-history";
    history["schema_version"] = 1;
    history["source"] = path_to_utf8(source);
    history["output"] = path_to_utf8(target);
    history["recipe"] = recipe.name;
    history["steps"] = provenance_events(trace.trace);
    if (encoded.unit != trace.trace.unit)
        history["steps"].push_back({{"type", "unit_conversion"}, {"from", name(trace.trace.unit)},
                                    {"to", name(encoded.unit)}});
    auto& output = history["encoded_waveform"];
    output = {{"format", name(format)}, {"samples", encoded.samples},
              {"quantity", name(encoded.quantity)}, {"unit", name(encoded.unit)}};
    if (encoded.dt_seconds)
        output["dt"] = *encoded.dt_seconds;
    WriteResult artifact;
    artifact.bytes = bytes_of(history.dump(2) + "\n");
    return artifact;
}

}  // namespace

enum class ProcessingArtifactKind { Waveform, History, Report, Recipe };

struct ProcessingArtifactLayoutEntry {
    std::filesystem::path target;
    ProcessingArtifactKind kind{ProcessingArtifactKind::Waveform};
    std::size_t local_index{0};
    std::size_t source_channel{0};
    std::filesystem::path waveform_target;
};

struct ProcessingArtifactLayout {
    std::vector<ProcessingArtifactLayoutEntry> entries;
    std::vector<std::filesystem::path> targets;
};

std::optional<ProcessingArtifactLayout> build_artifact_layout(
    const FileProcessingResult& result, const ProcessingRecipe&, const FileData& source_data,
    const std::filesystem::path& source, const ProcessingExportOptions& options,
    std::span<const std::filesystem::path> additional_inputs, Diagnostics& diagnostics) {
    if (result.state != ProcessingState::Succeeded || result.traces.empty()) {
        error(diagnostics, "output", "a successful processing result is required");
        return {};
    }

    ProcessingArtifactLayout layout;
    if (options.waveform) {
        const auto& writer = options.waveform->writer;
        std::vector<std::string_view> trace_names;
        trace_names.reserve(result.traces.size());
        for (const auto& trace : result.traces)
            trace_names.emplace_back(trace.trace.name);
        const auto plan = plan_outputs(trace_names, source, *options.waveform, diagnostics);
        if (!plan)
            return {};
        if (!source_data.attributes.empty())
            warn(diagnostics, "output", "source file-level format attributes are not exported");
        if (!options.history_sidecar &&
            !(is_generic_text(writer.format) && writer.text_header == TextHeader::Metadata))
            warn(diagnostics, "output",
                 "complete processing history is omitted; use a metadata header or sidecar");
        for (std::size_t index = 0; index < plan->channels.size(); ++index) {
            const auto local = plan->channels[index] - 1;
            if (local >= result.traces.size()) {
                error(diagnostics, "output", "invalid processing result channel mapping");
                return {};
            }
            const auto& trace = result.traces[local];
            const auto target = plan->targets[index];
            layout.entries.push_back({target, ProcessingArtifactKind::Waveform, local,
                                      trace.source_channel, target});
            if (options.history_sidecar) {
                auto history_path = target;
                history_path += ".processing.json";
                layout.entries.push_back({std::move(history_path), ProcessingArtifactKind::History,
                                          local, trace.source_channel, target});
            }
        }
    }
    if (options.report_path) {
        if (options.report_path->empty()) {
            error(diagnostics, "output", "a destination path is required");
            return {};
        }
        layout.entries.push_back({*options.report_path, ProcessingArtifactKind::Report, 0, 0, {}});
    }
    if (options.recipe_path) {
        if (options.recipe_path->empty()) {
            error(diagnostics, "output", "a destination path is required");
            return {};
        }
        layout.entries.push_back({*options.recipe_path, ProcessingArtifactKind::Recipe, 0, 0, {}});
    }

    std::vector<std::filesystem::path> protected_paths{source};
    protected_paths.insert(protected_paths.end(), additional_inputs.begin(), additional_inputs.end());
    for (std::size_t i = 0; i < layout.entries.size(); ++i) {
        const auto& target = layout.entries[i].target;
        if (target.empty()) {
            error(diagnostics, "output", "a destination path is required");
            return {};
        }
        for (const auto& protected_path : protected_paths) {
            if (same_location(target, protected_path)) {
                error(diagnostics, "output",
                      path_to_utf8(target) + ": target refers to the input waveform or configuration");
                return {};
            }
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (same_location(target, layout.entries[j].target)) {
                error(diagnostics, "output",
                      path_to_utf8(target) + ": multiple outputs target the same file");
                return {};
            }
        }
    }
    for (const auto& entry : layout.entries)
        layout.targets.push_back(entry.target);
    return layout;
}

ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs) {
    ExportResult exported;
    const auto layout = build_artifact_layout(result, recipe, source_data, source, options,
                                              additional_inputs, exported.diagnostics);
    if (!layout)
        return exported;

    std::vector<std::filesystem::path> protected_paths{source};
    protected_paths.insert(protected_paths.end(), additional_inputs.begin(), additional_inputs.end());
    std::vector<OutputArtifact> artifacts;
    artifacts.reserve(layout->entries.size());
    std::vector<std::optional<WaveformEncoding>> encodings;
    if (options.waveform)
        encodings.resize(result.traces.size());

    for (const auto& entry : layout->entries) {
        const auto local = entry.local_index;
        switch (entry.kind) {
        case ProcessingArtifactKind::Waveform: {
            const auto* trace = &result.traces[local];
            artifacts.push_back({entry.target,
                                 [&encodings, &options, trace, local] {
                                     auto encoded = write(trace->trace, options.waveform->writer);
                                     encodings[local] = encoded.waveform;
                                     return encoded;
                                 },
                                 trace->source_channel});
            break;
        }
        case ProcessingArtifactKind::History: {
            const auto* trace = &result.traces[local];
            const auto format = options.waveform->writer.format;
            artifacts.push_back({entry.target,
                                 [&encodings, &recipe, &source, trace, local, &entry, format] {
                                     return sidecar(*trace, recipe, source, entry.waveform_target,
                                                    encodings[local].value(), format);
                                 },
                                 trace->source_channel});
            break;
        }
        case ProcessingArtifactKind::Report:
            artifacts.push_back({entry.target, [&recipe, &result, &source] {
                                     WriteResult report;
                                     report.bytes = bytes_of(report_text(recipe, result, source));
                                     return report;
                                 }});
            break;
        case ProcessingArtifactKind::Recipe:
            artifacts.push_back({entry.target, [&recipe] {
                                     WriteResult saved;
                                     const auto text = encode_processing_recipe(recipe);
                                     saved.diagnostics = decode_processing_recipe(text).diagnostics;
                                     if (!has_errors(saved.diagnostics))
                                         saved.bytes = bytes_of(text);
                                     return saved;
                                 }});
            break;
        }
    }
    exported.written = publish_artifacts(artifacts, options.overwrite, exported.diagnostics,
                                         protected_paths, {}, nullptr,
                                         "target refers to the input waveform or configuration");
    return exported;
}

}  // namespace gmtools::detail

namespace gmtools {

ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs) {
    return detail::export_processing_result(result, recipe, source_data, source, options,
                                            additional_inputs);
}

ProcessingExportPlan plan_processing_export(const FileProcessingResult& result,
                                            const ProcessingRecipe& recipe,
                                            const FileData& source_data,
                                            const std::filesystem::path& source,
                                            const ProcessingExportOptions& options,
                                            std::span<const std::filesystem::path> additional_inputs) {
    ProcessingExportPlan planned;
    const auto layout = detail::build_artifact_layout(result, recipe, source_data, source, options,
                                                      additional_inputs, planned.diagnostics);
    if (!layout)
        return planned;
    planned.targets = layout->targets;
    for (const auto& entry : layout->entries) {
        switch (entry.kind) {
        case detail::ProcessingArtifactKind::Waveform:
            planned.waveform_targets.push_back(entry.target);
            break;
        case detail::ProcessingArtifactKind::History:
            planned.history_targets.push_back(entry.target);
            break;
        case detail::ProcessingArtifactKind::Report:
            planned.report_target = entry.target;
            break;
        case detail::ProcessingArtifactKind::Recipe:
            planned.recipe_target = entry.target;
            break;
        }
    }
    return planned;
}

}  // namespace gmtools
