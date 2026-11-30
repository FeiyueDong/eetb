#include "core/detail.hpp"
#include "gmtools/analysis.hpp"
#include "gmtools/gmtools.hpp"
#include "gmtools/processing.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <set>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
using namespace gmtools;
using Args = std::vector<std::string>;

std::atomic<bool> stop_requested{false};

void request_stop(int) {
    stop_requested.store(true);
}

void usage(std::ostream& out) {
    out << "Usage:\n"
           "  gmtools formats\n"
           "  gmtools info INPUT [read options]\n"
           "  gmtools convert INPUT --to FORMAT -o PATH [read options] [--channel N] [--output-unit UNIT] "
           "[--overwrite]\n"
           "  gmtools convert INPUT --preset FILE -o PATH [options] [--overwrite]\n"
           "  gmtools batch INPUT... --to FORMAT -o DIR [options] [--overwrite]\n"
           "  gmtools batch --input-dir DIR [--filter PATTERN] --to FORMAT -o DIR [options] [--overwrite]\n"
           "  gmtools analyze INPUT --type stats|intensity|fft|amplitude|fas|psd|response [read options] "
           "[--channel N] [analysis options] [-o PATH]\n"
           "  gmtools process INPUT [read options] --recipe FILE --to FORMAT -o PATH [--channel N] [--overwrite]\n"
           "  gmtools process INPUT [read options] --crop-time 0:20 --detrend 0 --filter-mode bandpass "
           "--filter-low 0.1 --filter-high 20 --to FORMAT -o PATH [--overwrite]\n"
           "  gmtools process INPUT --crop-samples 1:2001 --filter-mode lowpass --filter-cutoff 15 --to csv -o PATH\n"
           "Run gmtools formats for available targets, including the optional miniSEED 2 target.\n"
           "Read options:\n"
           "  --format auto|text|dat|csv|tsv|at2|vt2|dt2|knet-ascii|sac|mseed|modified-mseed\n"
           "  --profile FILE  apply a text JSON profile before explicit command options\n"
           "  --preset FILE  load a conversion preset; explicit options override its fields\n"
           "  --layout sequential|columnar  --delimiter auto|whitespace|comma|tab\n"
           "  --first-line N  --last-line N  --data-columns N[,N...]  --time-column N\n"
           "  --dt SECONDS | --fs HZ  --input-unit UNIT\n"
           "  --quantity acceleration|velocity|displacement|counts|unknown  --numeric-factor FACTOR\n"
           "  --calibration raw|source|manual  --calibration-factor UNIT_PER_COUNT --calibration-unit UNIT\n"
           "  --start-time UTC --relative-start SECONDS --network NET --station STA --location LOC | --clear-location\n"
           "  --channel-code CHA | --source-id FDSN:...   --sac-input-units keep|standard\n"
           "  --channel N selects a trace for identity edits and export. Empty metadata arguments clear fields.\n"
           "Writer options:\n"
           "  --text-layout values|time-values --text-header none|columns|metadata\n"
           "  --text-delimiter whitespace|tab|comma --precision 1..17\n"
           "  --sac-version 6|7 --sac-unit-mode keep|standard --mseed-encoding float64|float32|int32|steim2\n"
           "  --output-unit UNIT converts the written samples; --output-unit keep preserves the input unit.\n"
           "Batch options:\n"
           "  --input-dir DIR  collect files from one directory (not recursive)\n"
           "  --filter PATTERN  filename wildcard for --input-dir (default *)\n"
           "  --select-quantity QUANTITY  export only channels with that physical quantity\n"
           "  --select-all  export every channel (default)\n"
           "  -o/--output DIR must name a directory. --overwrite replaces existing outputs but never a source.\n"
           "Analysis options:\n"
           "  --type stats|intensity|fft|amplitude|fas|psd|response selects the analysis\n"
           "  --integration none|trapezoid|trapezoid-detrend  integrate acceleration for PGV/PGD (intensity)\n"
           "  --window rectangular|hann|hamming|blackman  --nfft N  --remove-mean | --keep-mean\n"
           "  --welch  --segment-length N  --overlap FRACTION\n"
           "  --damping RATIO  --period-min SECONDS  --period-max SECONDS  --period-step SECONDS\n"
           "  stats and intensity print JSON; spectra require -o PATH for an analysis CSV.\n"
           "Processing options:\n"
           "  --recipe FILE  apply a processing recipe JSON; --save-recipe FILE writes the inline steps\n"
           "  --crop-time START:END (seconds) | --crop-samples FIRST:LAST (1-based)  --detrend 0|1\n"
           "  (--remove-mean is a migration alias for --detrend 0)\n"
           "  --filter-mode lowpass|highpass|bandpass|bandstop  --filter-order 1..4  --filter-causal\n"
           "  --filter-cutoff HZ (low/high-pass)  --filter-low HZ --filter-high HZ (band filters)\n"
           "  --integrate  --differentiate  --resample HZ\n"
           "  steps run in the order they are given; a recipe and inline steps cannot be combined.\n"
           "Units: g, m/s2, cm/s2 (Gal), nm/s2; m/s, cm/s, mm/s, nm/s; m, cm, mm, nm; counts, unknown.\n"
           "Lines and columns are 1-based. Time columns use seconds.\n"
           "Exit codes: 0 success, 1 conversion/partial failure, 2 invalid arguments, 130 interrupted.\n";
}

enum class Action { Info, Convert, Batch, Analyze, Process };

struct Command {
    std::filesystem::path input;
    std::vector<std::filesystem::path> inputs;
    std::optional<std::filesystem::path> profile;
    std::optional<std::filesystem::path> preset;
    std::optional<std::filesystem::path> input_directory;
    ReadOptions read;
    ExportOptions output;
    std::optional<ChannelSelection> selection;
    std::string filter{"*"};
    std::set<std::string_view> seen;
    bool explicit_format{};
    bool explicit_delimiter{};
    std::optional<SpectrumKind> spectrum_kind;
    std::string analysis_type;
    IntensityOptions intensity;
    std::optional<std::size_t> nfft;
    std::optional<WindowType> window;
    std::optional<bool> remove_mean;
    bool welch{};
    std::size_t segment_length{};
    double overlap{0.5};
    ResponseSpectrumOptions response;
    std::optional<std::filesystem::path> analysis_output;
    std::optional<std::filesystem::path> processing_recipe;
    std::optional<std::filesystem::path> save_recipe;
    std::optional<std::filesystem::path> processing_report;
    bool history_sidecar{};
    std::vector<ProcessingOperation> operations;
    std::optional<std::size_t> pending_filter;
    ProcessingRecipe recipe;
};

template<class T>
T require(std::optional<T> value, std::string_view option, std::string_view expected) {
    if (!value)
        throw std::invalid_argument(std::string{option} + " requires " + std::string{expected});
    return *value;
}

Command parse(const Args& args, Action action) {
    const bool convert = action == Action::Convert;
    const bool batch = action == Action::Batch;
    const bool analyze = action == Action::Analyze;
    const bool process = action == Action::Process;
    const bool writes = convert || batch || process;
    Command command;
    std::set<std::string_view> seen;
    command.output.writer.format = FormatId::Auto;
    bool end_options = false;
    for (std::size_t i = 2; i < args.size(); ++i) {
        std::string_view option = args[i];
        if (!end_options && option == "--") {
            end_options = true;
            continue;
        }
        if (end_options || !option.starts_with('-')) {
            if (batch) {
                command.inputs.push_back(path_from_utf8(option));
                continue;
            }
            if (!command.input.empty())
                throw std::invalid_argument("provide exactly one input file");
            command.input = path_from_utf8(option);
            continue;
        }
        if (option == "-o")
            option = "--output";
        if (!seen.insert(option).second)
            throw std::invalid_argument("repeated option " + std::string{option});
        if (option == "--clear-location") {
            if (batch)
                throw std::invalid_argument("batch does not accept per-file identity edits (--clear-location)");
            command.read.metadata.clear_location = true;
            continue;
        }
        if (option == "--overwrite") {
            if (!writes && !analyze)
                throw std::invalid_argument("--overwrite requires convert, batch or analyze");
            command.output.overwrite = true;
            continue;
        }
        if (option == "--remove-mean" || option == "--keep-mean") {
            if (analyze) {
                command.remove_mean = option == "--remove-mean";
                continue;
            }
            if (process && option == "--remove-mean") {
                command.operations.emplace_back(DetrendOptions{0});
                continue;
            }
            throw std::invalid_argument(std::string{option} + " requires analyze or process --remove-mean");
        }
        if (process && option == "--integrate") {
            command.operations.emplace_back(IntegrationOptions{});
            continue;
        }
        if (process && option == "--differentiate") {
            command.operations.emplace_back(DifferentiationOptions{});
            continue;
        }
        if (process && option == "--history-sidecar") {
            command.history_sidecar = true;
            continue;
        }
        if (process && option == "--filter-causal") {
            if (!command.pending_filter)
                throw std::invalid_argument("--filter-causal requires --filter-mode");
            std::get<ButterworthOptions>(command.operations[*command.pending_filter]).zero_phase = false;
            continue;
        }
        if (option == "--welch") {
            if (!analyze)
                throw std::invalid_argument("--welch requires analyze");
            command.welch = true;
            continue;
        }
        if (option == "--select-all") {
            command.selection = ChannelSelection{ChannelSelectionMode::All, Quantity::Unknown};
            continue;
        }
        if (++i == args.size())
            throw std::invalid_argument("missing value for " + std::string{option});
        const std::string_view value = args[i];
        auto& read = command.read;
        auto& text = read.text;
        auto& writer = command.output.writer;
        const auto choice = [&](std::initializer_list<std::string_view> values) {
            int index = 0;
            for (auto candidate : values) {
                if (candidate == value)
                    return index;
                ++index;
            }
            throw std::invalid_argument("invalid value for " + std::string{option});
        };
        if (analyze && option == "--type") {
            const auto kind = spectrum_kind_from_name(value);
            if (!kind && value != "stats" && value != "intensity" && value != "response")
                throw std::invalid_argument("--type requires stats, intensity, fft, amplitude, fas, psd or response");
            command.spectrum_kind = kind;
            command.analysis_type = std::string{value};
        } else if (analyze && option == "--integration")
            command.intensity.integration =
                require(integration_scheme_from_name(value), option, "none, trapezoid or trapezoid-detrend");
        else if (process && option == "--recipe") {
            if (value.empty())
                throw std::invalid_argument("--recipe requires a file path");
            command.processing_recipe = path_from_utf8(value);
        } else if (process && option == "--save-recipe") {
            if (value.empty())
                throw std::invalid_argument("--save-recipe requires a file path");
            command.save_recipe = path_from_utf8(value);
        } else if (process && option == "--processing-report") {
            if (value.empty())
                throw std::invalid_argument("--processing-report requires a file path");
            command.processing_report = path_from_utf8(value);
        } else if (process && option == "--crop") {
            throw std::invalid_argument(
                "--crop was replaced by --crop-time START:END (seconds) and --crop-samples FIRST:LAST");
        } else if (process && (option == "--crop-time" || option == "--crop-samples")) {
            const std::size_t colon = value.find(':');
            if (colon == std::string_view::npos)
                throw std::invalid_argument(std::string{option} + " requires START:END");
            const std::string_view first = value.substr(0, colon);
            const std::string_view last = value.substr(colon + 1);
            CropOptions crop;
            if (option == "--crop-time") {
                crop.start_seconds = require(parse_number(first), option, "a non-negative start time");
                crop.end_seconds = require(parse_number(last), option, "a non-negative end time");
            } else {
                crop.first_sample = require(parse_index(first), option, "a positive first sample");
                crop.last_sample = require(parse_index(last), option, "a positive last sample");
                if (*crop.last_sample < *crop.first_sample)
                    throw std::invalid_argument("--crop-samples requires FIRST:LAST with FIRST <= LAST");
            }
            command.operations.emplace_back(crop);
        } else if (process && option == "--detrend") {
            const long order = choice({"0", "1"});
            command.operations.emplace_back(DetrendOptions{static_cast<int>(order)});
        } else if (process && option == "--filter-mode") {
            ButterworthOptions filter;
            filter.mode = require(filter_mode_from_name(value), option,
                                  "lowpass, highpass, bandpass or bandstop");
            command.operations.emplace_back(filter);
            command.pending_filter = command.operations.size() - 1;
        } else if (process && option == "--filter-order") {
            if (!command.pending_filter)
                throw std::invalid_argument("--filter-order requires --filter-mode");
            const long order = require(parse_index(value), option, "an order between 1 and 4");
            if (order < 1 || order > 4)
                throw std::invalid_argument("--filter-order must be between 1 and 4");
            std::get<ButterworthOptions>(command.operations[*command.pending_filter]).order =
                static_cast<int>(order);
        } else if (process && option == "--filter-low") {
            if (!command.pending_filter)
                throw std::invalid_argument("--filter-low requires --filter-mode");
            auto& filter = std::get<ButterworthOptions>(command.operations[*command.pending_filter]);
            if (filter.mode == FilterMode::LowPass || filter.mode == FilterMode::HighPass)
                throw std::invalid_argument("--filter-low applies to band filters; use --filter-cutoff for low-pass or high-pass");
            filter.low_hz = require(parse_number(value), option, "a positive frequency");
        } else if (process && option == "--filter-high") {
            if (!command.pending_filter)
                throw std::invalid_argument("--filter-high requires --filter-mode");
            auto& filter = std::get<ButterworthOptions>(command.operations[*command.pending_filter]);
            if (filter.mode == FilterMode::LowPass || filter.mode == FilterMode::HighPass)
                throw std::invalid_argument("--filter-high applies to band filters; use --filter-cutoff for low-pass or high-pass");
            filter.high_hz = require(parse_number(value), option, "a positive frequency");
        } else if (process && option == "--filter-cutoff") {
            if (!command.pending_filter)
                throw std::invalid_argument("--filter-cutoff requires --filter-mode");
            auto& filter = std::get<ButterworthOptions>(command.operations[*command.pending_filter]);
            if (filter.mode == FilterMode::BandPass || filter.mode == FilterMode::BandStop)
                throw std::invalid_argument("--filter-cutoff applies to low-pass or high-pass; band filters use --filter-low and --filter-high");
            filter.cutoff_hz = require(parse_number(value), option, "a positive frequency");
        } else if (process && option == "--resample") {
            ResampleOptions resample;
            resample.target_sampling_rate_hz = require(parse_number(value), option, "a positive sampling rate");
            command.operations.emplace_back(resample);
        } else if (analyze && option == "--nfft")
            command.nfft = require(parse_index(value), option, "a positive FFT length");
        else if (analyze && option == "--window")
            command.window = require(window_from_name(value), option, "rectangular, hann, hamming or blackman");
        else if (analyze && option == "--segment-length")
            command.segment_length = require(parse_index(value), option, "a positive segment length");
        else if (analyze && option == "--overlap") {
            command.overlap = require(parse_number(value), option, "a fraction between 0 and 1");
            if (!(command.overlap >= 0.0 && command.overlap < 1.0))
                throw std::invalid_argument("--overlap must be between 0 (inclusive) and 1 (exclusive)");
        } else if (analyze && option == "--damping")
            command.response.damping_ratio = require(parse_number(value), option, "a non-negative damping ratio");
        else if (analyze && option == "--period-min")
            command.response.period_min_seconds = require(parse_number(value), option, "a period in seconds");
        else if (analyze && option == "--period-max")
            command.response.period_max_seconds = require(parse_number(value), option, "a period in seconds");
        else if (analyze && option == "--period-step")
            command.response.period_step_seconds = require(parse_number(value), option, "a positive period step");
        else if (analyze && option == "--output")
            command.analysis_output = path_from_utf8(value);
        else if (option == "--format") {
            const auto format = require(format_from_name(value), option, "a known input format");
            if (batch && format != FormatId::Auto && !is_generic_text(format)) {
                const auto known = formats();
                const auto entry = std::ranges::find_if(known, [&](const auto& item) { return item.id == format; });
                if (entry != known.end() && !entry->readable)
                    throw std::invalid_argument("input format " + std::string{entry->name} +
                                                " is not readable in this build");
            }
            read.format = format;
        } else if (option == "--profile") {
            if (value.empty())
                throw std::invalid_argument("--profile requires a file path");
            command.profile = path_from_utf8(value);
        } else if (option == "--preset") {
            if (value.empty())
                throw std::invalid_argument("--preset requires a file path");
            if (!convert && !batch)
                throw std::invalid_argument("--preset requires convert or batch");
            command.preset = path_from_utf8(value);
        } else if (option == "--first-line")
            text.first_line = require(parse_index(value), option, "a positive line number");
        else if (option == "--last-line")
            text.last_line = require(parse_index(value), option, "a positive line number");
        else if (option == "--layout")
            text.layout = require(layout_from_name(value), option, "sequential or columnar");
        else if (option == "--delimiter")
            text.delimiter = require(delimiter_from_name(value), option, "auto, whitespace, comma or tab");
        else if (option == "--data-columns")
            text.data_columns = require(parse_indices(value), option, "comma-separated positive column numbers");
        else if (option == "--time-column")
            text.time_column = require(parse_index(value), option, "a positive column number");
        else if (option == "--dt")
            read.overrides.dt_seconds = require(parse_number(value), option, "a finite number");
        else if (option == "--fs")
            read.overrides.fs_hz = require(parse_number(value), option, "a finite number");
        else if (option == "--input-unit")
            read.overrides.unit = require(unit_from_name(value), option, "a known unit");
        else if (option == "--quantity")
            read.overrides.quantity = require(quantity_from_name(value), option, "a known physical quantity");
        else if (option == "--numeric-factor")
            text.numeric_factor = require(parse_number(value), option, "a finite number");
        else if (option == "--calibration")
            read.calibration = static_cast<Calibration>(1 + choice({"raw", "source", "manual"}));
        else if (option == "--calibration-factor")
            read.calibration_factor = require(parse_number(value), option, "a finite physical-unit/count ratio");
        else if (option == "--calibration-unit")
            read.calibration_unit = require(unit_from_name(value), option, "a physical unit");
        else if (option == "--sac-input-units")
            read.sac_standard_units = choice({"keep", "standard"}) == 1;
        else if (option == "--start-time" || option == "--relative-start" || option == "--network" ||
                 option == "--station" || option == "--location" || option == "--channel-code" ||
                 option == "--source-id" || option == "--channel") {
            if (batch)
                throw std::invalid_argument("batch does not accept per-file overrides such as " +
                                            std::string{option});
            if (option == "--start-time")
                read.metadata.start_utc = value;
            else if (option == "--relative-start")
                read.metadata.relative_start = value;
            else if (option == "--network")
                read.metadata.network = value;
            else if (option == "--station")
                read.metadata.station = value;
            else if (option == "--location")
                read.metadata.location = value;
            else if (option == "--channel-code")
                read.metadata.channel = value;
            else if (option == "--source-id")
                read.metadata.source_id = value;
            else {
                read.selected_channel = require(parse_index(value), option, "a positive channel number");
                command.output.channels = {*read.selected_channel};
            }
        } else if (writes && option == "--input-dir") {
            if (!batch)
                throw std::invalid_argument("--input-dir requires batch");
            command.input_directory = path_from_utf8(value);
        } else if (writes && option == "--filter") {
            if (!batch)
                throw std::invalid_argument("--filter requires batch");
            if (value.empty())
                throw std::invalid_argument("--filter requires a filename pattern");
            command.filter = std::string{value};
        } else if (writes && option == "--select-quantity") {
            const auto quantity = require(quantity_from_name(value), option, "a known physical quantity");
            if (quantity == Quantity::Unknown)
                throw std::invalid_argument("--select-quantity requires acceleration, velocity, displacement or counts");
            command.selection = ChannelSelection{ChannelSelectionMode::Quantity, quantity};
        } else if (writes && option == "--text-layout")
            writer.text_time_values = choice({"values", "time-values"}) == 1;
        else if (writes && option == "--text-header")
            writer.text_header = static_cast<TextHeader>(choice({"none", "columns", "metadata"}));
        else if (writes && option == "--text-delimiter")
            writer.text_delimiter = require(delimiter_from_name(value), option, "whitespace, comma or tab");
        else if (writes && option == "--precision")
            writer.precision = require(parse_index(value), option, "1..17");
        else if (writes && option == "--sac-version")
            writer.sac_version = 6 + choice({"6", "7"});
        else if (writes && option == "--sac-unit-mode")
            writer.sac_standard_units = choice({"keep", "standard"}) == 1;
        else if (writes && option == "--mseed-encoding")
            writer.mseed_encoding = static_cast<MseedEncoding>(choice({"float64", "float32", "int32", "steim2"}));
        else if (writes && option == "--to")
            command.output.writer.format = require(format_from_name(value), option, "a writable target format");
        else if (writes && option == "--output")
            command.output.output = path_from_utf8(value);
        else if (writes && option == "--output-unit") {
            if (value == "keep") {
                command.output.writer.output_unit.reset();
            } else {
                const auto unit = require(unit_from_name(value), option, "a physical unit or keep");
                if (!unit_factor(unit, unit))
                    throw std::invalid_argument("--output-unit requires a physical unit or keep");
                command.output.writer.output_unit = unit;
            }
        } else
            throw std::invalid_argument("unknown option " + std::string{option});
    }
    if (command.profile && command.preset)
        throw std::invalid_argument("convert accepts either --profile or --preset, not both");
    if (batch) {
        if (command.inputs.empty() && !command.input_directory)
            throw std::invalid_argument("batch requires input files or --input-dir DIR");
        if (!command.inputs.empty() && command.input_directory)
            throw std::invalid_argument("batch accepts either input files or --input-dir DIR, not both");
        if (seen.contains("--filter") && !command.input_directory)
            throw std::invalid_argument("--filter requires --input-dir DIR");
        if (command.output.output.empty())
            throw std::invalid_argument("batch requires --output DIR");
        if (!command.preset && command.output.writer.format == FormatId::Auto)
            throw std::invalid_argument("batch requires --to FORMAT or --preset FILE");
    } else if (action == Action::Convert) {
        if (command.input.empty())
            throw std::invalid_argument("an input file is required");
        if (command.output.output.empty() ||
            (!command.preset && command.output.writer.format == FormatId::Auto))
            throw std::invalid_argument("convert requires --to FORMAT and --output PATH");
        if (command.read.selected_channel &&
            (seen.contains("--select-all") || seen.contains("--select-quantity")))
            throw std::invalid_argument("--channel cannot be combined with --select-all or --select-quantity");
    } else if (action == Action::Analyze) {
        if (command.input.empty())
            throw std::invalid_argument("an input file is required");
        if (command.analysis_type.empty())
            throw std::invalid_argument("analyze requires --type stats|intensity|fft|amplitude|fas|psd|response");
        const bool frequency = command.spectrum_kind.has_value();
        const bool spectral = frequency || command.analysis_type == "response";
        if (spectral && !command.analysis_output)
            throw std::invalid_argument("analyze with a spectrum type requires --output PATH");
        if (!spectral && command.analysis_output)
            throw std::invalid_argument("analyze with stats or intensity writes JSON to stdout; omit --output");
        if (seen.contains("--integration") && command.analysis_type != "intensity")
            throw std::invalid_argument("--integration applies only to --type intensity");
        if (!frequency && seen.contains("--nfft"))
            throw std::invalid_argument("--nfft requires a spectrum type");
        if (!frequency && seen.contains("--window"))
            throw std::invalid_argument("--window requires a spectrum type");
        if (!frequency && (seen.contains("--welch") || seen.contains("--segment-length") || seen.contains("--overlap")))
            throw std::invalid_argument("--welch, --segment-length and --overlap require a spectrum type");
        if (command.spectrum_kind != SpectrumKind::Psd && !command.welch &&
            (seen.contains("--segment-length") || seen.contains("--overlap")))
            throw std::invalid_argument("--segment-length and --overlap require --welch or --type psd");
        if (seen.contains("--welch") && !frequency)
            throw std::invalid_argument("--welch requires a spectrum type");
        if (command.spectrum_kind && *command.spectrum_kind == SpectrumKind::Psd)
            command.welch = true;
        if (command.analysis_type != "response" &&
            (seen.contains("--damping") || seen.contains("--period-min") || seen.contains("--period-max") ||
             seen.contains("--period-step")))
            throw std::invalid_argument("--damping and the --period-* options require --type response");
    } else if (action == Action::Process) {
        if (command.input.empty())
            throw std::invalid_argument("an input file is required");
        if (command.processing_recipe && !command.operations.empty())
            throw std::invalid_argument("process accepts either --recipe FILE or inline steps, not both");
        if (!command.processing_recipe && command.operations.empty())
            throw std::invalid_argument("process requires --recipe FILE or at least one step");
        if (command.output.output.empty() != (command.output.writer.format == FormatId::Auto))
            throw std::invalid_argument("process requires --to FORMAT together with --output PATH");
        if (seen.contains("--select-quantity") || seen.contains("--select-all"))
            throw std::invalid_argument("process does not accept --select-quantity or --select-all");
        if (command.selection && command.selection->mode != ChannelSelectionMode::All)
            throw std::invalid_argument("process selects one channel with --channel N");
        const bool band_edges_given =
            seen.contains("--filter-low") && seen.contains("--filter-high");
        for (const ProcessingOperation& operation : command.operations) {
            if (!std::holds_alternative<ButterworthOptions>(operation))
                continue;
            const ButterworthOptions& filter = std::get<ButterworthOptions>(operation);
            const bool band = filter.mode == FilterMode::BandPass || filter.mode == FilterMode::BandStop;
            if (band) {
                if (!band_edges_given)
                    throw std::invalid_argument(
                        "--filter-mode bandpass/bandstop requires --filter-low HZ and --filter-high HZ");
                if (!(filter.low_hz > 0.0 && filter.high_hz > filter.low_hz))
                    throw std::invalid_argument(
                        "--filter-mode bandpass/bandstop requires --filter-low HZ and a higher --filter-high HZ");
            } else if (!(filter.cutoff_hz > 0.0)) {
                throw std::invalid_argument(std::string{"--filter-mode "} + std::string{name(filter.mode)} +
                                            " requires --filter-cutoff HZ");
            }
        }
    } else if (command.input.empty()) {
        throw std::invalid_argument("an input file is required");
    }
    command.seen = seen;
    command.explicit_format = seen.contains("--format");
    command.explicit_delimiter = seen.contains("--delimiter");
    command.read.extension_hint = path_to_utf8(command.input.extension());
    return command;
}

void print_diagnostics(const Diagnostics& diagnostics, const std::filesystem::path& file) {
    for (const auto& diagnostic : diagnostics)
        std::cerr << path_to_utf8(file) << ": " << describe(diagnostic) << '\n';
}

void print_suggestions(const TextSuggestion& suggestion, const std::filesystem::path& input) {
    for (const auto& evidence : suggestion.evidence)
        std::cerr << path_to_utf8(input) << ": suggestion: " << evidence << '\n';
    print_diagnostics(suggestion.diagnostics, input);
    const auto& options = suggestion.options;
    if (!options.text.first_line && !options.text.layout && !options.text.time_column &&
        !options.overrides.unit && !options.overrides.quantity)
        return;
    std::cerr << "Suggested input options";
    if (options.text.first_line) std::cerr << " --first-line " << *options.text.first_line;
    if (options.text.layout) std::cerr << " --layout " << name(*options.text.layout);
    if (options.text.time_column) std::cerr << " --time-column " << *options.text.time_column;
    if (options.overrides.quantity) std::cerr << " --quantity " << name(*options.overrides.quantity);
    if (options.overrides.unit) std::cerr << " --input-unit " << name(*options.overrides.unit);
    std::cerr << '\n';
}

void print_attributes(const Metadata& attributes, std::string_view indent) {
    for (const auto& [key, value] : attributes)
        std::cout << indent << key << " = " << value << '\n';
}

void print_info(const ReadResult& result, std::optional<std::size_t> selected) {
    std::cout << "Format: " << name(result.data.source_format) << '\n';
    std::cout << "Traces: " << result.data.traces.size() << '\n';
    if (result.first_data_line)
        std::cout << "First data line: " << result.first_data_line << '\n';
    print_attributes(result.data.attributes, "  ");
    for (std::size_t i = 0; i < result.data.traces.size(); ++i) {
        if (selected && *selected != i + 1)
            continue;
        const auto& trace = result.data.traces[i];
        std::cout << '[' << i + 1 << "] " << (trace.name.empty() ? "(unnamed)" : trace.name) << '\n';
        std::cout << "  samples = " << trace.samples.size() << '\n';
        if (trace.dt_seconds) {
            std::cout << "  dt = " << *trace.dt_seconds << " s\n";
            std::cout << "  first-to-last span = " << *trace.sample_span() << " s\n";
            std::cout << "  nominal record length = " << *trace.record_length() << " s\n";
        } else {
            std::cout << "  dt = unknown\n";
        }
        if (trace.start_time)
            std::cout << "  start = " << timestamp(*trace.start_time) << '\n';
        if (trace.relative_start_seconds)
            std::cout << "  relative start = " << *trace.relative_start_seconds << " s\n";
        std::cout << "  quantity = " << name(trace.quantity) << "\n  unit = " << name(trace.unit) << '\n';
        print_attributes(trace.attributes, "  ");
    }
}

void note(Diagnostics& diagnostics, std::string message) {
    diagnostics.push_back(Diagnostic{Severity::Warning, "preset", std::move(message), 0, 0, 0});
}

// Overlay explicitly provided command options onto a preset. Explicit settings
// win; changing the target format drops parameters that no longer apply.
Diagnostics overlay_preset(ConversionPreset& preset, const Command& command,
                           const std::set<std::string_view>& seen) {
    Diagnostics diagnostics;
    const auto given = [&](std::string_view option) { return seen.contains(option); };
    auto& read = preset.read;
    auto& writer = preset.write;
    const auto& explicit_read = command.read;

    if (given("--format")) {
        if (read.format != explicit_read.format)
            note(diagnostics, "explicit --format overrides the preset input format");
        read.format = explicit_read.format;
    }
    if (given("--first-line")) read.text.first_line = explicit_read.text.first_line;
    if (given("--last-line")) read.text.last_line = explicit_read.text.last_line;
    if (given("--layout")) read.text.layout = explicit_read.text.layout;
    if (given("--delimiter")) read.text.delimiter = explicit_read.text.delimiter;
    if (given("--data-columns")) read.text.data_columns = explicit_read.text.data_columns;
    if (given("--time-column")) read.text.time_column = explicit_read.text.time_column;
    if (given("--numeric-factor")) read.text.numeric_factor = explicit_read.text.numeric_factor;
    if (given("--dt") || given("--fs")) {
        read.overrides.dt_seconds = explicit_read.overrides.dt_seconds;
        read.overrides.fs_hz = explicit_read.overrides.fs_hz;
    }
    if (given("--input-unit")) read.overrides.unit = explicit_read.overrides.unit;
    if (given("--quantity")) read.overrides.quantity = explicit_read.overrides.quantity;
    if (given("--calibration")) read.calibration = explicit_read.calibration;
    if (given("--calibration-factor")) read.calibration_factor = explicit_read.calibration_factor;
    if (given("--calibration-unit")) read.calibration_unit = explicit_read.calibration_unit;
    if (given("--sac-input-units")) read.sac_standard_units = explicit_read.sac_standard_units;

    if (given("--to")) {
        const auto target = command.output.writer.format;
        if (writer.format != FormatId::Auto && writer.format != target) {
            note(diagnostics, "explicit --to overrides the preset target format");
            if (!is_generic_text(target)) {
                writer.text_time_values.reset();
                writer.text_header.reset();
                writer.text_delimiter.reset();
                writer.precision.reset();
            }
            if (target != FormatId::Sac) {
                writer.sac_version.reset();
                writer.sac_standard_units.reset();
            }
            if (target != FormatId::Mseed && target != FormatId::Mseed2)
                writer.mseed_encoding.reset();
        }
        writer.format = target;
    }
    if (given("--output-unit")) writer.output_unit = command.output.writer.output_unit;
    if (given("--text-layout")) writer.text_time_values = command.output.writer.text_time_values;
    if (given("--text-header")) writer.text_header = command.output.writer.text_header;
    if (given("--text-delimiter")) writer.text_delimiter = command.output.writer.text_delimiter;
    if (given("--precision")) writer.precision = command.output.writer.precision;
    if (given("--sac-version")) writer.sac_version = command.output.writer.sac_version;
    if (given("--sac-unit-mode")) writer.sac_standard_units = command.output.writer.sac_standard_units;
    if (given("--mseed-encoding")) writer.mseed_encoding = command.output.writer.mseed_encoding;
    if (command.selection)
        preset.selection = *command.selection;
    try {
        (void)encode_preset(preset);
    } catch (const std::exception& problem) {
        diagnostics.push_back(Diagnostic{Severity::Error, "preset", problem.what(), 0, 0, 0});
    }
    return diagnostics;
}

bool wildcard_match(std::string_view pattern, std::string_view name) {
    std::size_t p = 0, n = 0;
    std::size_t star = std::string_view::npos;
    std::size_t mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

std::vector<std::filesystem::path> collect_inputs(const Command& command) {
    std::vector<std::filesystem::path> collected;
    if (command.input_directory) {
        std::error_code ec;
        std::vector<std::filesystem::path> entries;
        for (std::filesystem::directory_iterator it(*command.input_directory, ec), end; !ec && it != end;
             it.increment(ec)) {
            std::error_code type_error;
            if (!it->is_regular_file(type_error) || type_error)
                continue;
            const auto filename = path_to_utf8(it->path().filename());
            if (!wildcard_match(command.filter, filename))
                continue;
            entries.push_back(it->path());
        }
        if (ec) {
            std::cerr << path_to_utf8(*command.input_directory) << ": " << ec.message() << '\n';
            return {};
        }
        std::ranges::sort(entries, [](const auto& left, const auto& right) {
            return path_to_utf8(left.filename()) < path_to_utf8(right.filename());
        });
        collected = std::move(entries);
    } else {
        collected = command.inputs;
    }

    std::vector<std::filesystem::path> unique;
    for (const auto& candidate : collected) {
        bool duplicate = false;
        for (const auto& kept : unique) {
            std::error_code ec;
            if (std::filesystem::equivalent(kept, candidate, ec) && !ec) {
                duplicate = true;
                break;
            }
            if (kept.lexically_normal() == candidate.lexically_normal())
                duplicate = true;
        }
        if (duplicate) {
            std::cerr << path_to_utf8(candidate) << ": skipping duplicate input\n";
            continue;
        }
        unique.push_back(candidate);
    }
    return unique;
}

int run_batch(Command& command) {
    ConversionPreset preset;
    preset.write.format = FormatId::Auto;
    if (command.preset) {
        auto loaded = load_preset(*command.preset);
        print_diagnostics(loaded.diagnostics, *command.preset);
        if (has_errors(loaded.diagnostics))
            return 1;
        preset = std::move(loaded.preset);
    }
    auto merged = overlay_preset(preset, command, command.seen);
    for (const auto& diagnostic : merged) {
        if (command.preset && !command.preset->empty())
            std::cerr << path_to_utf8(*command.preset) << ": " << describe(diagnostic) << '\n';
        else
            std::cerr << "gmtools: " << describe(diagnostic) << '\n';
    }
    if (has_errors(merged))
        return 2;

    BatchOptions batch;
    batch.inputs = collect_inputs(command);
    if (batch.inputs.empty()) {
        std::cerr << "gmtools: no input files were collected\n";
        return 2;
    }
    batch.preset = std::move(preset);
    batch.output_directory = command.output.output;
    batch.overwrite = command.output.overwrite;

    std::set<std::size_t> printed;
    const auto progress = [&](const BatchResult& result) {
        for (std::size_t i = 0; i < result.files.size(); ++i) {
            const auto& file = result.files[i];
            if (file.state == BatchFileState::Pending || file.state == BatchFileState::Running ||
                printed.contains(i))
                continue;
            printed.insert(i);
            std::cout << path_to_utf8(file.input) << ": " << name(file.state);
            if (!file.written.empty())
                std::cout << ", " << file.written.size() << " file(s) written";
            if (file.state != BatchFileState::Succeeded) {
                const auto failure = std::ranges::find_if(file.diagnostics, [](const Diagnostic& diagnostic) {
                    return diagnostic.severity == Severity::Error;
                });
                if (failure != file.diagnostics.end())
                    std::cout << " (" << failure->message << ')';
            }
            std::cout << '\n';
            for (const auto& diagnostic : file.diagnostics)
                std::cerr << path_to_utf8(file.input) << ": " << describe(diagnostic) << '\n';
        }
    };
    const auto result = convert_batch(batch, progress, [] { return stop_requested.load(); });
    for (const auto& diagnostic : result.diagnostics)
        std::cerr << "gmtools: " << describe(diagnostic) << '\n';
    if (has_errors(result.diagnostics))
        return 2;

    const auto& summary = result.summary;
    std::cout << "Batch: " << summary.succeeded << " succeeded, " << summary.partial << " partial, "
              << summary.failed << " failed, " << summary.cancelled << " cancelled; "
              << summary.files_written << " file(s) written\n";
    if (summary.stopped) {
        std::cout << "Stopped after the current file; unfinished inputs were cancelled.\n";
        return 130;
    }
    return (summary.failed || summary.partial || summary.cancelled) ? 1 : 0;
}


int run_analyze(Command& command, const FileData& data, const std::filesystem::path& input) {
    const Trace* selected = nullptr;
    if (data.traces.size() == 1) {
        selected = &data.traces.front();
    } else if (command.read.selected_channel && *command.read.selected_channel >= 1 &&
               *command.read.selected_channel <= data.traces.size()) {
        selected = &data.traces[*command.read.selected_channel - 1];
    }
    if (!selected) {
        std::cerr << "gmtools: the file contains " << data.traces.size()
                  << " channels; select one with --channel N\n";
        return 2;
    }
    const Trace& trace = *selected;
    Diagnostics diagnostics;
    std::string text;
    if (command.analysis_type == "stats") {
        const Statistics statistics = calculate_statistics(trace, diagnostics);
        for (const auto& diagnostic : diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        if (has_errors(diagnostics))
            return 1;
        std::cout << statistics_json(trace, statistics);
        return 0;
    }
    if (command.analysis_type == "intensity") {
        const IntensityMeasures measures = calculate_intensity(trace, command.intensity, diagnostics);
        for (const auto& diagnostic : diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        if (has_errors(diagnostics) || !measures.available)
            return 1;
        std::cout << intensity_json(trace, measures);
        return 0;
    }
    if (command.analysis_type == "response") {
        ResponseSpectrumOptions options = command.response;
        options.stop = [] { return stop_requested.load(); };
        const ResponseSpectrum spectrum = calculate_response_spectrum(trace, options, diagnostics);
        for (const auto& diagnostic : diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        if (has_errors(diagnostics) || !spectrum.available)
            return 1;
        text = response_spectrum_csv(trace, spectrum);
    } else {
        SpectrumOptions options;
        options.kind = *command.spectrum_kind;
        options.nfft = command.nfft;
        options.window = command.window.value_or(command.welch ? WindowType::Hann : WindowType::Rectangular);
        options.remove_mean = command.remove_mean;
        options.welch = command.welch;
        options.segment_length = command.segment_length;
        options.overlap_fraction = command.overlap;
        if (command.welch && command.nfft)
            options.fft_length = *command.nfft;
        options.stop = [] { return stop_requested.load(); };
        const Spectrum spectrum = calculate_spectrum(trace, options, diagnostics);
        for (const auto& diagnostic : diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        if (has_errors(diagnostics) || !spectrum.available)
            return 1;
        text = spectrum_csv(trace, spectrum);
    }
    Diagnostics write_diagnostics;
    detail::save_text_file(*command.analysis_output, text, command.output.overwrite, input, write_diagnostics);
    for (const auto& diagnostic : write_diagnostics)
        std::cerr << describe(diagnostic) << '\n';
    if (has_errors(write_diagnostics))
        return 1;
    std::cout << path_to_utf8(*command.analysis_output) << '\n';
    return 0;
}


namespace {

std::string processing_steps_text(const ProcessingTrace& trace) {
    const auto found = trace.trace.attributes.find("history.processing.steps");
    if (found == trace.trace.attributes.end())
        return "[]";
    const auto parsed = nlohmann::json::parse(found->second, nullptr, false);
    return parsed.is_discarded() ? std::string{"[]"} : parsed.dump();
}

std::string processing_report_text(const ProcessingRecipe& recipe, const FileProcessingResult& result,
                                   const std::filesystem::path& input) {
    nlohmann::json report = nlohmann::json::object();
    report["kind"] = "gmtools-processing-report";
    report["schema_version"] = 1;
    report["source"] = path_to_utf8(input);
    const auto encoded = nlohmann::json::parse(encode_processing_recipe(recipe), nullptr, false);
    report["recipe"] = encoded.is_discarded() ? nlohmann::json::object() : encoded;
    report["channels"] = nlohmann::json::array();
    for (const ProcessingTrace& trace : result.traces) {
        nlohmann::json item = nlohmann::json::object();
        item["source_channel"] = trace.source_channel;
        item["name"] = trace.trace.name;
        item["samples"] = trace.trace.samples.size();
        if (trace.trace.dt_seconds)
            item["dt"] = *trace.trace.dt_seconds;
        item["quantity"] = name(trace.trace.quantity);
        item["unit"] = name(trace.trace.unit);
        if (trace.elapsed_offset_seconds)
            item["elapsed_offset"] = *trace.elapsed_offset_seconds;
        if (trace.sample_offset)
            item["sample_offset"] = *trace.sample_offset;
        if (trace.resample_end_shift_seconds)
            item["resample_end_shift"] = *trace.resample_end_shift_seconds;
        item["steps"] = nlohmann::json::parse(processing_steps_text(trace), nullptr, false);
        item["diagnostics"] = nlohmann::json::array();
        report["channels"].push_back(std::move(item));
    }
    return report.dump(2) + "\n";
}

}  // namespace

int run_process(Command& command, const FileData& data, const std::filesystem::path& input) {
    ProcessingRecipe recipe;
    if (command.processing_recipe) {
        auto loaded = load_processing_recipe(*command.processing_recipe);
        print_diagnostics(loaded.diagnostics, *command.processing_recipe);
        if (has_errors(loaded.diagnostics))
            return 1;
        recipe = std::move(loaded.recipe);
    } else {
        recipe.name = "inline";
        recipe.operations = command.operations;
    }
    if (command.save_recipe) {
        const auto saved =
            save_processing_recipe(*command.save_recipe, recipe, command.output.overwrite, input);
        print_diagnostics(saved, *command.save_recipe);
        if (has_errors(saved))
            return 1;
        std::cerr << "saved the processing recipe to " << path_to_utf8(*command.save_recipe) << '\n';
    }

    std::vector<std::size_t> channels;
    if (command.read.selected_channel)
        channels = {*command.read.selected_channel};
    else {
        channels.resize(data.traces.size());
        for (std::size_t index = 0; index < channels.size(); ++index)
            channels[index] = index + 1;
    }

    ProcessingRequest request;
    request.recipe = recipe;
    request.channels = channels;
    request.stop = [] { return stop_requested.load(); };
    const FileProcessingResult result = process_file(data, request);
    for (const auto& diagnostic : result.diagnostics)
        std::cerr << path_to_utf8(input) << ": " << describe(diagnostic) << '\n';
    if (result.state == ProcessingState::Cancelled)
        return stop_requested.load() ? 130 : 1;
    if (result.state != ProcessingState::Succeeded || !result.data)
        return 1;

    for (const ProcessingTrace& trace : result.traces) {
        std::cerr << "channel " << trace.source_channel << ": " << trace.trace.samples.size() << " samples, "
                  << trace.steps.size() << " step(s), quantity " << name(trace.trace.quantity) << ", unit "
                  << name(trace.trace.unit);
        if (trace.trace.dt_seconds)
            std::cerr << ", dt " << *trace.trace.dt_seconds << " s";
        std::cerr << '\n';
    }

    Diagnostics extra;
    if (command.processing_report) {
        const std::string text = processing_report_text(recipe, result, input);
        detail::save_text_file(*command.processing_report, text, command.output.overwrite, input, extra);
        print_diagnostics(extra, *command.processing_report);
        if (has_errors(extra))
            return 1;
    }

    if (command.output.writer.format != FormatId::Auto) {
        ExportOptions options = command.output;
        options.channels.clear();
        const auto exported = export_file(*result.data, input, options);
        print_diagnostics(exported.diagnostics, input);
        for (const auto& path : exported.written)
            std::cout << path_to_utf8(path) << '\n';
        if (has_errors(exported.diagnostics))
            return 1;
        if (command.history_sidecar) {
            Diagnostics sidecar_diagnostics;
            for (std::size_t index = 0; index < exported.written.size() && index < result.traces.size();
                 ++index) {
                const auto& trace = result.traces[index];
                nlohmann::json sidecar = nlohmann::json::object();
                sidecar["kind"] = "gmtools-processing-history";
                sidecar["schema_version"] = 1;
                sidecar["source"] = path_to_utf8(input);
                sidecar["source_channel"] = trace.source_channel;
                sidecar["output"] = path_to_utf8(exported.written[index]);
                sidecar["recipe"] = recipe.name;
                sidecar["steps"] = nlohmann::json::parse(processing_steps_text(trace), nullptr, false);
                std::filesystem::path sidecar_path = exported.written[index];
                sidecar_path += ".processing.json";
                detail::save_text_file(sidecar_path, sidecar.dump(2) + "\n", command.output.overwrite, input,
                                       sidecar_diagnostics);
                if (!has_errors(sidecar_diagnostics))
                    std::cerr << "wrote the processing history sidecar "
                              << path_to_utf8(sidecar_path) << '\n';
            }
            print_diagnostics(sidecar_diagnostics, input);
            if (has_errors(sidecar_diagnostics))
                return 1;
        }
        return 0;
    }

    nlohmann::json summary = nlohmann::json::object();
    summary["recipe"] = recipe.name;
    summary["channels"] = nlohmann::json::array();
    for (const ProcessingTrace& trace : result.traces) {
        nlohmann::json item = nlohmann::json::object();
        item["source_channel"] = trace.source_channel;
        item["name"] = trace.trace.name;
        item["samples"] = trace.trace.samples.size();
        if (trace.trace.dt_seconds)
            item["dt"] = *trace.trace.dt_seconds;
        if (trace.trace.relative_start_seconds)
            item["relative_start"] = *trace.trace.relative_start_seconds;
        if (trace.trace.start_time)
            item["start_utc"] = timestamp(*trace.trace.start_time);
        item["quantity"] = name(trace.trace.quantity);
        item["unit"] = name(trace.trace.unit);
        item["steps"] = trace.steps.size();
        if (trace.elapsed_offset_seconds)
            item["elapsed_offset"] = *trace.elapsed_offset_seconds;
        summary["channels"].push_back(std::move(item));
    }
    std::cout << summary.dump(2) << '\n';
    return 0;
}

int run(const Args& args) {
    std::cout.imbue(std::locale::classic());
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    if (args.size() == 1 || (args.size() == 2 && (args[1] == "--help" || args[1] == "-h"))) {
        usage(std::cout);
        return 0;
    }
    const auto& action_name = args[1];
    if (action_name == "formats" && args.size() == 2) {
        for (const auto& format : formats()) {
            std::cout << format.name << '\t' << (format.readable ? "read" : "—") << '\t'
                      << (format.writable ? "write" : "—") << '\t' << format.notes << '\n';
        }
        return 0;
    }
    if (action_name != "info" && action_name != "convert" && action_name != "batch" && action_name != "analyze" &&
        action_name != "process") {
        usage(std::cerr);
        return 2;
    }
    const Action action = action_name == "info"      ? Action::Info
                         : action_name == "convert"  ? Action::Convert
                         : action_name == "analyze"  ? Action::Analyze
                         : action_name == "process"  ? Action::Process
                                                     : Action::Batch;
    auto command = parse(args, action);
    if (action == Action::Batch)
        return run_batch(command);

    if (command.preset) {
        auto loaded = load_preset(*command.preset);
        print_diagnostics(loaded.diagnostics, *command.preset);
        if (has_errors(loaded.diagnostics))
            return 1;
        auto merged = overlay_preset(loaded.preset, command, command.seen);
        print_diagnostics(merged, *command.preset);
        if (has_errors(merged))
            return 1;
        // Identity edits and --channel are per-file settings: the preset never
        // carries them, so keep the ones given on this command line.
        const auto metadata = command.read.metadata;
        const auto selected = command.read.selected_channel;
        command.read = loaded.preset.read;
        command.read.metadata = metadata;
        command.read.selected_channel = selected;
        command.read.extension_hint = path_to_utf8(command.input.extension());
        command.output.writer = loaded.preset.write;
        if (command.read.selected_channel) {
            // An explicit --channel names one trace and outranks the preset's
            // quantity rule; the two are never silently combined.
            command.selection = ChannelSelection{};
        } else if (!command.selection) {
            command.selection = loaded.preset.selection;
        }
    }
    if (command.profile) {
        const auto profile = load_profile(*command.profile);
        print_diagnostics(profile.diagnostics, *command.profile);
        if (has_errors(profile.diagnostics))
            return 1;
        auto merged = merge_profile(profile.options, command.read, command.explicit_format, command.explicit_delimiter);
        print_diagnostics(merged.diagnostics, *command.profile);
        command.read = std::move(merged.options);
    }
    const auto input = load_file(command.input);
    if (has_errors(input.diagnostics)) {
        for (const auto& diagnostic : input.diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        return 1;
    }
    const auto parsed = read(input.bytes, command.read);
    print_diagnostics(parsed.diagnostics, command.input);
    if (is_generic_text(parsed.data.source_format)) {
        auto suggested_read = command.read;
        suggested_read.format = parsed.data.source_format;
        print_suggestions(suggest_text(input.bytes, suggested_read), command.input);
    }
    if (has_errors(parsed.diagnostics))
        return 1;
    if (action == Action::Info) {
        print_info(parsed, command.read.selected_channel);
        return 0;
    }
    if (action == Action::Analyze)
        return run_analyze(command, parsed.data, command.input);
    if (action == Action::Process)
        return run_process(command, parsed.data, command.input);
    if (command.selection && command.selection->mode == ChannelSelectionMode::Quantity) {
        Diagnostics selection_diagnostics;
        const auto source = path_to_utf8(command.input);
        const auto channels =
            detail::select_channels(parsed.data, *command.selection, source, selection_diagnostics);
        for (const auto& diagnostic : selection_diagnostics)
            std::cerr << describe(diagnostic) << '\n';
        if (has_errors(selection_diagnostics))
            return 1;
        command.output.channels = channels;
    }
    const auto output = export_file(parsed.data, command.input, command.output);
    print_diagnostics(output.diagnostics, command.input);
    for (const auto& path : output.written)
        std::cout << path_to_utf8(path) << '\n';
    return has_errors(output.diagnostics) ? 1 : 0;
}

int main_impl(const Args& args) {
    try {
        return run(args);
    } catch (const std::invalid_argument& problem) {
        std::cerr << "gmtools: " << problem.what() << '\n';
        return 2;
    } catch (const std::exception& problem) {
        std::cerr << "gmtools: " << problem.what() << '\n';
        return 1;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::signal(SIGINT, request_stop);
    Args args;
    for (int i = 0; i < argc; ++i) {
        const auto value = std::filesystem::path(argv[i]).u8string();
        args.emplace_back(value.begin(), value.end());
    }
    return main_impl(args);
}
#else
int main(int argc, char** argv) {
    std::signal(SIGINT, request_stop);
    return main_impl(Args(argv, argv + argc));
}
#endif
