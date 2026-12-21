#include "detail.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <fstream>
#include <limits>
#include <set>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace gmtools {
namespace fs = std::filesystem;
namespace {

std::string numbered_channel(std::size_t index) {
    return "CH" + std::string(index < 10 ? "0" : "") + std::to_string(index);
}

std::string safe_component(std::string_view name, std::string_view fallback) {
    const bool utf8 = text_view(std::as_bytes(std::span{name})).has_value();
    std::string result;
    for (const char c : name) {
        const auto value = static_cast<unsigned char>(c);
        if (value >= 0x80 && utf8) {
            // Reserve room for a whole UTF-8 code point and keep each filename
            // below common per-component limits even after appending a suffix.
            if ((value & 0xc0) != 0x80 && result.size() >= 80)
                break;
            result += c;
        } else {
            if (result.size() >= 80)
                break;
            const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                               (c >= '0' && c <= '9') || c == '_' || c == '-';
            result += plain ? c : '_';
        }
    }
    if (result.find_first_not_of('_') == result.npos)
        return std::string{fallback};
    return result;
}

std::vector<std::string> channel_names(std::span<const std::string_view> trace_names) {
    std::vector<std::string> names;
    std::set<std::string> used;
    for (std::size_t i = 0; i < trace_names.size(); ++i) {
        const auto sequence = numbered_channel(i + 1);
        const auto label = safe_component(trace_names[i], sequence);
        auto candidate = label;
        std::size_t suffix = 1;
        while (!used.insert(detail::lower(candidate)).second) {
            candidate = label + "_" + sequence;
            if (suffix > 1)
                candidate += "_" + std::to_string(suffix);
            ++suffix;
        }
        names.push_back(std::move(candidate));
    }
    return names;
}

bool writable_target(const fs::path& target, const fs::path& input, bool overwrite,
                     Diagnostics& diagnostics) {
    std::error_code ec;
    const auto status = fs::symlink_status(target, ec);
    if (status.type() == fs::file_type::not_found && (!ec || ec == std::errc::no_such_file_or_directory))
        return true;
    const auto label = path_to_utf8(target);
    if (ec) {
        detail::error(diagnostics, "output", label + ": " + ec.message());
        return false;
    }
    if (!fs::is_regular_file(status)) {
        detail::error(diagnostics, "output", label + ": target exists and is not a regular file");
        return false;
    }
    if (input == target || fs::equivalent(input, target, ec)) {
        detail::error(diagnostics, "output", label + ": target refers to the input file");
        return false;
    }
    if (!overwrite) {
        detail::error(diagnostics, "output", label + ": target already exists; choose a new path or enable overwrite");
        return false;
    }
    return true;
}

struct StagingDirectory {
    fs::path path;

    ~StagingDirectory() {
        if (!path.empty()) {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    }
};

bool make_stage(StagingDirectory& stage, const fs::path& directory, Diagnostics& diagnostics) {
    static std::atomic<unsigned long long> sequence{};
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto candidate = directory / (".gmtools-" + std::to_string(tick) + "-" + std::to_string(++sequence));
        std::error_code ec;
        if (fs::create_directory(candidate, ec)) {
            stage.path = candidate;
            return true;
        }
        if (ec && ec != std::errc::file_exists) {
            detail::error(diagnostics, "output", path_to_utf8(directory) + ": " + ec.message());
            return false;
        }
    }
    detail::error(diagnostics, "output", "could not reserve a temporary directory in " + path_to_utf8(directory));
    return false;
}

void publish(const fs::path& staged, const fs::path& target, bool overwrite, std::error_code& ec) {
    if (overwrite) {
        fs::rename(staged, target, ec);
        return;
    }
#ifdef _WIN32
    if (!MoveFileExW(staged.c_str(), target.c_str(), 0))
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
#ifdef SYS_renameat2
    constexpr unsigned rename_noreplace = 1;
    if (::syscall(SYS_renameat2, AT_FDCWD, staged.c_str(), AT_FDCWD, target.c_str(), rename_noreplace) == 0)
        return;
    if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) {
        ec = std::error_code(errno, std::generic_category());
        return;
    }
#endif
    fs::create_hard_link(staged, target, ec);
#endif
}

} // namespace

fs::path path_from_utf8(std::string_view value) {
    return fs::path(std::u8string{value.begin(), value.end()});
}

void detail::save_bytes_file(const fs::path& path, std::span<const std::byte> bytes, bool overwrite,
                             const fs::path& protected_input, Diagnostics& diagnostics) {
    if (path.empty()) {
        error(diagnostics, "output", "a destination path is required");
        return;
    }
    if (!writable_target(path, protected_input, overwrite, diagnostics))
        return;
    StagingDirectory stage;
    const auto parent = path.parent_path();
    if (!make_stage(stage, parent.empty() ? fs::path{"."} : parent, diagnostics))
        return;
    const auto temporary = stage.path / "payload";
    std::ofstream stream(temporary, std::ios::binary);
    if (stream && bytes.size() <= static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        stream.close();
    } else {
        stream.setstate(std::ios::failbit);
    }
    if (!stream) {
        error(diagnostics, "output", path_to_utf8(path) + ": could not write the temporary file");
        return;
    }
    if (!writable_target(path, protected_input, overwrite, diagnostics))
        return;
    std::error_code ec;
    publish(temporary, path, overwrite, ec);
    if (ec)
        error(diagnostics, "output", path_to_utf8(path) + ": " + ec.message());
}

void detail::save_text_file(const fs::path& path, std::string_view text, bool overwrite,
                            const fs::path& protected_input, Diagnostics& diagnostics) {
    const auto bytes = std::as_bytes(std::span<const char>{text.data(), text.size()});
    save_bytes_file(path, bytes, overwrite, protected_input, diagnostics);
}

std::string path_to_utf8(const fs::path& value) {
    const auto utf8 = value.generic_u8string();
    return {utf8.begin(), utf8.end()};
}

InputFile load_file(const fs::path& path) {
    InputFile result;
    const auto label = path_to_utf8(path);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        detail::error(result.diagnostics, "input", label + ": expected a readable regular file");
        return result;
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size < 0 || size > std::numeric_limits<std::streamsize>::max() ||
        static_cast<std::uintmax_t>(size) > result.bytes.max_size()) {
        detail::error(result.diagnostics, "input", label + ": cannot open file or file is too large");
        return result;
    }
    result.bytes.resize(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input || (size != 0 && !input.read(reinterpret_cast<char*>(result.bytes.data()),
                                           static_cast<std::streamsize>(size))) ||
        input.peek() != std::char_traits<char>::eof() || input.bad()) {
        result.bytes.clear();
        detail::error(result.diagnostics, "input", label + ": reading failed or file size changed");
    }
    return result;
}

namespace detail {

bool same_location(const fs::path& left, const fs::path& right) {
    if (left.empty() || right.empty())
        return false;
    std::error_code ec;
    if (fs::exists(left, ec) && !ec && fs::exists(right, ec) && !ec &&
        fs::equivalent(left, right, ec) && !ec)
        return true;
    const auto canonical = [](const fs::path& value) {
        std::error_code inner;
        auto result = fs::weakly_canonical(value, inner);
        if (inner) {
            inner.clear();
            result = fs::absolute(value, inner);
        }
        if (inner)
            result = value;
        return result.lexically_normal();
    };
    const auto canonical_left = canonical(left);
    const auto canonical_right = canonical(right);
#ifdef _WIN32
    return detail::lower(path_to_utf8(canonical_left)) == detail::lower(path_to_utf8(canonical_right));
#else
    return canonical_left == canonical_right;
#endif
}

std::vector<std::size_t> select_channels(const FileData& data, const ChannelSelection& selection,
                                         std::string_view source, Diagnostics& diagnostics) {
    std::vector<std::size_t> channels;
    if (selection.mode == ChannelSelectionMode::All) {
        channels.reserve(data.traces.size());
        for (std::size_t i = 0; i < data.traces.size(); ++i)
            channels.push_back(i + 1);
        return channels;
    }
    for (std::size_t i = 0; i < data.traces.size(); ++i) {
        if (data.traces[i].quantity == selection.quantity)
            channels.push_back(i + 1);
    }
    if (channels.empty()) {
        error(diagnostics, std::string{source},
              "no channel with quantity " + std::string{name(selection.quantity)} + " was found among " +
                  std::to_string(data.traces.size()) + " channel(s)");
    }
    return channels;
}

std::optional<OutputPlan> plan_outputs(const FileData& data, const fs::path& input,
                                       const ExportOptions& options, Diagnostics& diagnostics) {
    std::vector<std::string_view> trace_names;
    trace_names.reserve(data.traces.size());
    for (const auto& trace : data.traces)
        trace_names.emplace_back(trace.name);
    return plan_outputs(trace_names, input, options, diagnostics);
}

std::optional<OutputPlan> plan_outputs(std::span<const std::string_view> trace_names, const fs::path& input,
                                       const ExportOptions& options, Diagnostics& diagnostics) {
    const auto known = formats();
    const auto target_format =
        std::ranges::find_if(known, [&](const auto& item) { return item.id == options.writer.format; });
    if (target_format == known.end() || !target_format->writable) {
        error(diagnostics, "output", "target format is not writable in this build");
        return {};
    }
    if (options.output.empty() || trace_names.empty()) {
        error(diagnostics, "output", "an output path and at least one trace are required");
        return {};
    }

    auto channels = options.channels;
    if (channels.empty()) {
        for (std::size_t i = 1; i <= trace_names.size(); ++i)
            channels.push_back(i);
    }
    std::set<std::size_t> distinct;
    for (const auto channel : channels) {
        if (channel == 0 || channel > trace_names.size() || !distinct.insert(channel).second) {
            error(diagnostics, "output", "invalid or repeated channel index " + std::to_string(channel));
            return {};
        }
    }

    const auto output = options.output.lexically_normal();
    std::error_code ec;
    const bool output_is_directory = fs::is_directory(output, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        error(diagnostics, "output", path_to_utf8(output) + ": " + ec.message());
        return {};
    }
    const auto suffix = detail::lower(path_to_utf8(output.extension()));
    const bool named_file = !output_is_directory &&
        (suffix == target_format->extension || format_from_name(suffix) == options.writer.format);
    if (named_file && channels.size() != 1) {
        error(diagnostics, "output", "multiple traces require an output directory");
        return {};
    }

    OutputPlan plan;
    plan.format = options.writer.format;
    plan.named_file = named_file;
    plan.channels = std::move(channels);
    plan.directory = named_file ? output.parent_path() : output;
    if (plan.directory.empty())
        plan.directory = fs::path{"."};

    const auto labels = channel_names(trace_names);
    const auto stem = safe_component(path_to_utf8(input.stem()), "record");
    for (const auto channel : plan.channels)
        plan.targets.push_back(named_file ? output
                                          : plan.directory / path_from_utf8(
                                                stem + "_" + labels[channel - 1] +
                                                std::string{target_format->extension}));
    for (std::size_t i = 0; i < plan.targets.size(); ++i) {
        for (std::size_t j = i + 1; j < plan.targets.size(); ++j) {
            if (same_location(plan.targets[i], plan.targets[j])) {
                error(diagnostics, "output",
                      path_to_utf8(plan.targets[i]) + ": two channels would be written to the same path");
                return {};
            }
        }
    }
    return plan;
}

bool validate_target(const fs::path& target, std::span<const fs::path> protected_paths, bool overwrite,
                     std::span<const fs::path> reserved, Diagnostics& diagnostics,
                     std::string_view protected_reason) {
    if (target.empty()) {
        error(diagnostics, "output", "a destination path is required");
        return false;
    }
    std::error_code ec;
    const auto status = fs::symlink_status(target, ec);
    const bool missing = status.type() == fs::file_type::not_found &&
                         (!ec || ec == std::errc::no_such_file_or_directory);
    const auto label = path_to_utf8(target);
    if (!missing) {
        if (ec) {
            error(diagnostics, "output", label + ": " + ec.message());
            return false;
        }
        if (!fs::is_regular_file(status)) {
            error(diagnostics, "output", label + ": target exists and is not a regular file");
            return false;
        }
    }
    for (const auto& protected_path : protected_paths) {
        if (same_location(target, protected_path)) {
            error(diagnostics, "output", label + ": " + std::string{protected_reason});
            return false;
        }
    }
    for (const auto& claimed : reserved) {
        if (same_location(target, claimed)) {
            error(diagnostics, "output",
                  label + ": target is also produced by another file in this batch");
            return false;
        }
    }
    if (!missing && !overwrite) {
        error(diagnostics, "output", label + ": target already exists; choose a new path or enable overwrite");
        return false;
    }
    return true;
}

bool validate_targets(const OutputPlan& plan, std::span<const fs::path> protected_paths, bool overwrite,
                      std::span<const fs::path> reserved, Diagnostics& diagnostics,
                      std::string_view protected_reason) {
    for (const auto& target : plan.targets) {
        if (!validate_target(target, protected_paths, overwrite, reserved, diagnostics, protected_reason))
            return false;
    }
    return true;
}

std::vector<fs::path> publish_artifacts(std::span<const OutputArtifact> artifacts, bool overwrite,
                                        Diagnostics& diagnostics, std::span<const fs::path> protected_paths,
                                        std::span<const fs::path> reserved, std::string* stage,
                                        std::string_view protected_reason) {
    std::vector<fs::path> written;
    std::vector<fs::path> targets;
    targets.reserve(artifacts.size());
    for (const auto& artifact : artifacts) {
        if (!validate_target(artifact.target, protected_paths, overwrite, reserved, diagnostics, protected_reason))
            return written;
        for (const auto& other : targets) {
            if (same_location(artifact.target, other)) {
                error(diagnostics, "output", path_to_utf8(artifact.target) + ": multiple outputs target the same file");
                return written;
            }
        }
        targets.push_back(artifact.target);
    }
    for (const auto& target : targets) {
        for (auto parent = target.parent_path(); !parent.empty() && parent != parent.parent_path();
             parent = parent.parent_path()) {
            if (std::ranges::any_of(targets, [&](const auto& other) { return same_location(parent, other); })) {
                error(diagnostics, "output", path_to_utf8(parent) + ": an output is also needed as a directory");
                return written;
            }
        }
    }

    if (stage)
        *stage = "encode";
    std::map<fs::path, StagingDirectory> staging;
    std::vector<fs::path> staged;
    staged.reserve(artifacts.size());
    for (const auto& artifact : artifacts) {
        auto encoded = artifact.encode();
        for (auto& diagnostic : encoded.diagnostics) {
            if (artifact.channel)
                diagnostic.channel = artifact.channel;
            diagnostics.push_back(std::move(diagnostic));
        }
        if (has_errors(diagnostics))
            return written;

        auto directory = artifact.target.parent_path();
        if (directory.empty())
            directory = ".";
        auto [entry, inserted] = staging.try_emplace(directory);
        if (inserted) {
            std::error_code ec;
            fs::create_directories(directory, ec);
            if (ec) {
                error(diagnostics, "output", path_to_utf8(directory) + ": " + ec.message());
                return written;
            }
            if (!make_stage(entry->second, directory, diagnostics))
                return written;
        }
        staged.push_back(entry->second.path / std::to_string(staged.size() + 1));
        std::ofstream stream(staged.back(), std::ios::binary);
        if (stream && encoded.bytes.size() <= static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
            stream.write(reinterpret_cast<const char*>(encoded.bytes.data()),
                         static_cast<std::streamsize>(encoded.bytes.size()));
            stream.close();
        } else {
            stream.setstate(std::ios::failbit);
        }
        if (!stream) {
            error(diagnostics, "output", path_to_utf8(artifact.target) + ": could not stage the encoded file");
            return written;
        }
    }

    if (stage)
        *stage = "publish";
    written.reserve(targets.size());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (!validate_target(targets[i], protected_paths, overwrite, reserved, diagnostics, protected_reason))
            break;
        std::error_code ec;
        publish(staged[i], targets[i], overwrite, ec);
        if (ec) {
            error(diagnostics, "output", path_to_utf8(targets[i]) + ": " + ec.message());
            break;
        }
        written.push_back(targets[i]);
    }
    if (!written.empty() && written.size() != targets.size()) {
        error(diagnostics, "output", "publication stopped after writing " +
                      std::to_string(written.size()) + " of " + std::to_string(targets.size()) + " files");
    }
    return written;
}

std::vector<fs::path> publish_outputs(const FileData& data, const OutputPlan& plan,
                                      const WriteOptions& writer, bool overwrite,
                                      Diagnostics& diagnostics, std::string* stage,
                                      std::span<const fs::path> protected_paths,
                                      std::span<const fs::path> reserved,
                                      std::string_view protected_reason) {
    if (!data.attributes.empty())
        warn(diagnostics, "output", "source file-level format attributes are not exported");
    std::vector<OutputArtifact> artifacts;
    artifacts.reserve(plan.channels.size());
    for (std::size_t i = 0; i < plan.channels.size(); ++i) {
        const auto channel = plan.channels[i];
        artifacts.push_back({plan.targets[i], [&data, &writer, channel] {
            return write(data.traces[channel - 1], writer);
        }, channel});
    }
    return publish_artifacts(artifacts, overwrite, diagnostics, protected_paths, reserved, stage, protected_reason);
}

} // namespace detail

ExportResult export_file(const FileData& data, const fs::path& input, const ExportOptions& options) {
    ExportResult result;
    const auto plan = detail::plan_outputs(data, input, options, result.diagnostics);
    if (!plan)
        return result;
    const std::array protected_paths{input};
    if (!detail::validate_targets(*plan, protected_paths, options.overwrite, {}, result.diagnostics))
        return result;
    result.written = detail::publish_outputs(data, *plan, options.writer, options.overwrite,
                                             result.diagnostics, nullptr, protected_paths);
    return result;
}

ExportPlan plan_export(const FileData& data, const fs::path& input, const ExportOptions& options) {
    ExportPlan result;
    if (const auto plan = detail::plan_outputs(data, input, options, result.diagnostics))
        result.targets = plan->targets;
    return result;
}

Diagnostics save_binary_output(const fs::path& path, std::span<const std::byte> bytes,
                               bool overwrite, const fs::path& protected_input) {
    Diagnostics diagnostics;
    detail::save_bytes_file(path, bytes, overwrite, protected_input, diagnostics);
    return diagnostics;
}

} // namespace gmtools
