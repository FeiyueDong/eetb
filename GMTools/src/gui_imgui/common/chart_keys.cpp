#include "common/chart_keys.hpp"

#include "common/format.hpp"

#include <string>

namespace gmtools::imgui {
namespace {

std::vector<AnalysisSource> spectrum_sources(AnalysisObject object) {
    switch (object) {
    case AnalysisObject::Original: return {AnalysisSource::Original};
    case AnalysisObject::Processed: return {AnalysisSource::Processed};
    case AnalysisObject::Compare: return {AnalysisSource::Original, AnalysisSource::Processed};
    }
    return {AnalysisSource::Original};
}

std::string spectrum_options_tag(const SpectrumOptions& options) {
    std::string text;
    text += "k" + std::to_string(static_cast<int>(options.kind));
    text += "w" + std::to_string(static_cast<int>(options.window));
    text += options.welch ? "W" : "w";
    text += options.remove_mean ? (*options.remove_mean ? "M" : "m") : "d";
    text += "n" + (options.nfft ? std::to_string(*options.nfft) : std::string{"a"});
    text += "s" + std::to_string(options.segment_length);
    text += "o" + exact_number(options.overlap_fraction);
    text += "f" + std::to_string(options.fft_length);
    return text;
}

std::string response_options_tag(const ResponseSpectrumOptions& options) {
    return "d" + exact_number(options.damping_ratio) + "|min" +
           exact_number(options.period_min_seconds) + "|max" +
           exact_number(options.period_max_seconds) + "|step" +
           exact_number(options.period_step_seconds);
}

std::string channel_identity(const Workspace& ws, std::size_t channel) {
    std::string key = "g" + std::to_string(ws.record.generation) + "|ch" +
                      std::to_string(channel) + "|cv";
    key += channel < ws.record.channel_versions.size()
               ? std::to_string(ws.record.channel_versions[channel])
               : std::string{"0"};
    return key;
}

} // namespace

std::string time_history_chart_key(const Workspace& ws) {
    const auto channel = ws.selection.view_channel;
    const auto object = ws.selection.analysis_object;
    const auto& plot = ws.plot;
    std::string key = "time|" + channel_identity(ws, channel);
    key += "|obj" + std::to_string(static_cast<int>(object));
    key += "|recipe" + std::to_string(ws.processing.recipe_version);
    key += "|result" + std::to_string(ws.processed_result_version(channel));
    key += "|layout" + std::to_string(static_cast<int>(plot.compare_layout));
    key += plot.compare_show_original ? "|so1" : "|so0";
    key += plot.compare_show_processed ? "|sp1" : "|sp0";
    return key;
}

std::string spectrum_chart_key(const Workspace& ws, std::size_t channel,
                               AnalysisObject object) {
    std::string key = "spectrum|" + channel_identity(ws, channel);
    key += "|obj" + std::to_string(static_cast<int>(object));
    key += "|" + spectrum_options_tag(ws.analysis.spectrum_options);
    key += ws.analysis.spectrum_log_x ? "|lx1" : "|lx0";
    key += ws.analysis.spectrum_log_y ? "|ly1" : "|ly0";
    key += ws.analysis.spectrum_show_original ? "|so1" : "|so0";
    key += ws.analysis.spectrum_show_processed ? "|sp1" : "|sp0";
    for (const auto source : spectrum_sources(object)) {
        if (channel >= ws.analysis.spectrum_slots.size())
            continue;
        const auto token = ws.analysis.spectrum_slot(channel, source).token;
        key += "|t" + std::to_string(static_cast<int>(source)) + ":" +
               std::to_string(token);
        if (source == AnalysisSource::Processed) {
            key += ":r" + std::to_string(ws.processing.recipe_version) + ":" +
                   std::to_string(ws.processed_result_version(channel));
        }
    }
    return key;
}

std::string response_chart_key(const Workspace& ws, std::size_t channel,
                               AnalysisObject object) {
    std::string key = "response|" + channel_identity(ws, channel);
    key += "|obj" + std::to_string(static_cast<int>(object));
    key += "|" + response_options_tag(ws.analysis.response_options);
    key += "|component" +
           std::to_string(static_cast<int>(ws.analysis.response_component));
    key += ws.analysis.response_log_x ? "|lx1" : "|lx0";
    key += ws.analysis.response_log_y ? "|ly1" : "|ly0";
    key += ws.analysis.response_show_original ? "|so1" : "|so0";
    key += ws.analysis.response_show_processed ? "|sp1" : "|sp0";
    for (const auto source : spectrum_sources(object)) {
        if (channel >= ws.analysis.response_slots.size())
            continue;
        const auto token = ws.analysis.response_slot(channel, source).token;
        key += "|t" + std::to_string(static_cast<int>(source)) + ":" +
               std::to_string(token);
        if (source == AnalysisSource::Processed) {
            key += ":r" + std::to_string(ws.processing.recipe_version) + ":" +
                   std::to_string(ws.processed_result_version(channel));
        }
    }
    return key;
}

} // namespace gmtools::imgui
