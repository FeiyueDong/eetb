#include "result_io.hpp"

#include "core/detail.hpp"
#include "formats/text_provenance.hpp"

#include <nlohmann/json.hpp>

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

} // namespace

ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs) {
    ExportResult exported;
    if (result.state != ProcessingState::Succeeded || result.traces.empty()) {
        error(exported.diagnostics, "output", "a successful processing result is required");
        return exported;
    }
    std::vector<std::filesystem::path> protected_paths{source};
    protected_paths.insert(protected_paths.end(), additional_inputs.begin(), additional_inputs.end());

    std::vector<OutputArtifact> artifacts;
    std::vector<std::optional<WaveformEncoding>> encodings;
    if (options.waveform) {
        const auto& writer = options.waveform->writer;
        std::vector<std::string_view> trace_names;
        trace_names.reserve(result.traces.size());
        for (const auto& trace : result.traces)
            trace_names.emplace_back(trace.trace.name);
        const auto plan = plan_outputs(trace_names, source, *options.waveform, exported.diagnostics);
        if (!plan)
            return exported;
        if (!source_data.attributes.empty())
            warn(exported.diagnostics, "output", "source file-level format attributes are not exported");
        if (!options.history_sidecar &&
            !(is_generic_text(writer.format) && writer.text_header == TextHeader::Metadata))
            warn(exported.diagnostics, "output", "complete processing history is omitted; use a metadata header or sidecar");

        encodings.resize(result.traces.size());
        for (std::size_t index = 0; index < plan->channels.size(); ++index) {
            const auto local = plan->channels[index] - 1;
            const auto* trace = &result.traces[local];
            const auto target = plan->targets[index];
            artifacts.push_back({target, [&encodings, &writer, trace, local] {
                auto encoded = write(trace->trace, writer);
                encodings[local] = encoded.waveform;
                return encoded;
            }, trace->source_channel});
            if (options.history_sidecar) {
                auto history_path = target;
                history_path += ".processing.json";
                artifacts.push_back({std::move(history_path), [&, trace, local, target] {
                    return sidecar(*trace, recipe, source, target, encodings[local].value(), writer.format);
                }, trace->source_channel});
            }
        }
    }
    if (options.report_path) {
        artifacts.push_back({*options.report_path, [&] {
            WriteResult report;
            report.bytes = bytes_of(report_text(recipe, result, source));
            return report;
        }});
    }
    if (options.recipe_path) {
        artifacts.push_back({*options.recipe_path, [&] {
            WriteResult saved;
            const auto text = encode_processing_recipe(recipe);
            saved.diagnostics = decode_processing_recipe(text).diagnostics;
            if (!has_errors(saved.diagnostics))
                saved.bytes = bytes_of(text);
            return saved;
        }});
    }
    exported.written = publish_artifacts(artifacts, options.overwrite, exported.diagnostics, protected_paths, {},
                                         nullptr, "target refers to the input waveform or configuration");
    return exported;
}

} // namespace gmtools::detail
