#include "gmtools/processing.hpp"

#include "core/detail.hpp"

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace gmtools {
namespace {

using json = nlohmann::json;

constexpr std::string_view kind_name = "gmtools-processing-recipe";

Diagnostic recipe_error(std::string message) {
    return {Severity::Error, "processing recipe", std::move(message), 0, 0, 0};
}

bool has_only(const json& object, std::initializer_list<std::string_view> allowed, std::string& message,
              const std::string& prefix) {
    for (const auto& item : object.items()) {
        bool known = false;
        for (const std::string_view candidate : allowed)
            if (item.key() == candidate)
                known = true;
        if (!known) {
            message = prefix + item.key() + ": unknown field";
            return false;
        }
    }
    return true;
}

bool read_number(const json& object, const char* key, double& value, std::string& message, const std::string& prefix,
                 bool required) {
    const auto it = object.find(key);
    if (it == object.end()) {
        if (required)
            message = prefix + key + ": required";
        return !required;
    }
    if (!it->is_number())
        message = prefix + key + ": expected a number";
    else {
        value = it->get<double>();
        if (!std::isfinite(value))
            message = prefix + key + ": expected a finite number";
        else
            return true;
    }
    return false;
}

bool read_integer(const json& object, const char* key, long long& value, std::string& message,
                  const std::string& prefix, bool required) {
    const auto it = object.find(key);
    if (it == object.end()) {
        if (required)
            message = prefix + key + ": required";
        return !required;
    }
    if (!it->is_number_integer())
        message = prefix + key + ": expected an integer";
    else {
        value = it->get<long long>();
        return true;
    }
    return false;
}

bool read_optional_index(const json& object, const char* key, std::optional<std::size_t>& value, std::string& message,
                         const std::string& prefix) {
    long long raw = 0;
    if (!read_integer(object, key, raw, message, prefix, false))
        return false;
    if (object.contains(key)) {
        if (raw < 1) {
            message = prefix + key + ": expected a positive sample index";
            return false;
        }
        value = static_cast<std::size_t>(raw);
    }
    return true;
}

bool read_optional_seconds(const json& object, const char* key, std::optional<double>& value, std::string& message,
                           const std::string& prefix) {
    double raw = 0.0;
    if (!read_number(object, key, raw, message, prefix, false))
        return false;
    if (object.contains(key)) {
        if (raw < 0.0) {
            message = prefix + key + ": expected a non-negative time";
            return false;
        }
        value = raw;
    }
    return true;
}

bool decode_operation(const json& item, ProcessingOperation& operation, Diagnostics& diagnostics,
                      std::size_t index) {
    const std::string prefix = "operations[" + std::to_string(index) + "]";
    if (!item.is_object()) {
        diagnostics.push_back(recipe_error(prefix + ": expected an object"));
        return false;
    }
    const auto type_it = item.find("type");
    if (type_it == item.end() || !type_it->is_string()) {
        diagnostics.push_back(recipe_error(prefix + ".type: required"));
        return false;
    }
    const std::string type = type_it->get<std::string>();
    std::string message;
    const auto fail = [&](const std::string& text) {
        diagnostics.push_back(recipe_error(text));
        return false;
    };
    if (type == "crop") {
        if (!has_only(item, {"type", "first_sample", "last_sample", "start_seconds", "end_seconds"}, message, prefix + "."))
            return fail(message);
        CropOptions options;
        if (!read_optional_index(item, "first_sample", options.first_sample, message, prefix + ".") ||
            !read_optional_index(item, "last_sample", options.last_sample, message, prefix + ".") ||
            !read_optional_seconds(item, "start_seconds", options.start_seconds, message, prefix + ".") ||
            !read_optional_seconds(item, "end_seconds", options.end_seconds, message, prefix + "."))
            return fail(message);
        if ((options.first_sample.has_value() != options.last_sample.has_value()) ||
            (options.start_seconds.has_value() != options.end_seconds.has_value())) {
            message = prefix + ": the sample pair or the time pair must be complete";
            return fail(message);
        }
        if ((options.first_sample || options.start_seconds) == false) {
            message = prefix + ": give the sample pair or the time pair";
            return fail(message);
        }
        if (options.first_sample && options.start_seconds) {
            message = prefix + ": use either sample indices or times, not both";
            return fail(message);
        }
        if (options.first_sample && *options.last_sample < *options.first_sample) {
            message = prefix + ": last_sample must not precede first_sample";
            return fail(message);
        }
        if (options.start_seconds && *options.end_seconds < *options.start_seconds) {
            message = prefix + ": end_seconds must not precede start_seconds";
            return fail(message);
        }
        operation = options;
        return true;
    }
    if (type == "remove_mean") {
        // Legacy alias from the unpublished P7 draft: a mean removal is the
        // zero-order detrend and is normalised to that single operation.
        if (!has_only(item, {"type"}, message, prefix + "."))
            return fail(message);
        operation = DetrendOptions{0};
        return true;
    }
    if (type == "detrend") {
        if (!has_only(item, {"type", "order"}, message, prefix + "."))
            return fail(message);
        long long order = 1;
        if (!read_integer(item, "order", order, message, prefix + ".", false))
            return fail(message);
        if (order != 0 && order != 1) {
            message = prefix + ".order: expected 0 or 1";
            return fail(message);
        }
        operation = DetrendOptions{static_cast<int>(order)};
        return true;
    }
    if (type == "filter") {
        if (!has_only(item, {"type", "mode", "order", "cutoff_hz", "low_hz", "high_hz", "zero_phase"}, message,
                     prefix + "."))
            return fail(message);
        const auto mode_it = item.find("mode");
        if (mode_it == item.end() || !mode_it->is_string()) {
            message = prefix + ".mode: required";
            return fail(message);
        }
        const std::optional<FilterMode> mode = filter_mode_from_name(mode_it->get<std::string>());
        if (!mode) {
            message = prefix + ".mode: expected lowpass, highpass, bandpass or bandstop";
            return fail(message);
        }
        ButterworthOptions options;
        options.mode = *mode;
        long long order = 2;
        if (!read_integer(item, "order", order, message, prefix + ".", false))
            return fail(message);
        if (order < 1 || order > 4) {
            message = prefix + ".order: expected an order between 1 and 4";
            return fail(message);
        }
        options.order = static_cast<int>(order);
        const bool band = options.mode == FilterMode::BandPass || options.mode == FilterMode::BandStop;
        if (band) {
            if (item.contains("cutoff_hz")) {
                message = prefix + ".cutoff_hz: band filters use low_hz and high_hz";
                return fail(message);
            }
            if (!read_number(item, "low_hz", options.low_hz, message, prefix + ".", true) ||
                !read_number(item, "high_hz", options.high_hz, message, prefix + ".", true))
                return fail(message);
            if (!(options.low_hz > 0.0) || !(options.high_hz > 0.0)) {
                message = prefix + ": the band limits must be positive";
                return fail(message);
            }
            if (!(options.low_hz < options.high_hz)) {
                message = prefix + ": low_hz must be below high_hz";
                return fail(message);
            }
        } else {
            if (item.contains("low_hz") || item.contains("high_hz")) {
                message = prefix + ": low-pass and high-pass filters use cutoff_hz";
                return fail(message);
            }
            if (!item.contains("cutoff_hz")) {
                // Read the P7 shape with its actual semantics: a low-pass used
                // low_hz and a high-pass used high_hz as the single cutoff.
                const char* legacy = options.mode == FilterMode::LowPass ? "low_hz" : "high_hz";
                if (item.contains(legacy) && item.at(legacy).is_number())
                    options.cutoff_hz = item.at(legacy).get<double>();
                else {
                    message = prefix + ".cutoff_hz: required";
                    return fail(message);
                }
            } else if (!read_number(item, "cutoff_hz", options.cutoff_hz, message, prefix + ".", true)) {
                return fail(message);
            }
            if (!(options.cutoff_hz > 0.0)) {
                message = prefix + ".cutoff_hz: expected a positive frequency";
                return fail(message);
            }
        }
        if (item.contains("zero_phase")) {
            const auto& flag = item.at("zero_phase");
            if (!flag.is_boolean()) {
                message = prefix + ".zero_phase: expected true or false";
                return fail(message);
            }
            options.zero_phase = flag.get<bool>();
        }
        operation = options;
        return true;
    }
    if (type == "integrate") {
        if (!has_only(item, {"type", "initial_value"}, message, prefix + "."))
            return fail(message);
        double initial = 0.0;
        if (!read_number(item, "initial_value", initial, message, prefix + ".", false))
            return fail(message);
        operation = IntegrationOptions{initial};
        return true;
    }
    if (type == "differentiate") {
        if (!has_only(item, {"type"}, message, prefix + "."))
            return fail(message);
        operation = DifferentiationOptions{};
        return true;
    }
    if (type == "resample") {
        if (!has_only(item, {"type", "target_sampling_rate_hz", "method"}, message, prefix + "."))
            return fail(message);
        ResampleOptions options;
        if (!read_number(item, "target_sampling_rate_hz", options.target_sampling_rate_hz, message, prefix + ".", true))
            return fail(message);
        if (!(options.target_sampling_rate_hz > 0.0)) {
            message = prefix + ".target_sampling_rate_hz: expected a positive frequency";
            return fail(message);
        }
        if (item.contains("method")) {
            const auto& method = item.at("method");
            if (!method.is_string()) {
                message = prefix + ".method: expected linear_v1";
                return fail(message);
            }
            const std::optional<ResampleMethod> parsed = resample_method_from_name(method.get<std::string>());
            if (!parsed) {
                message = prefix + ".method: expected linear_v1";
                return fail(message);
            }
            options.method = *parsed;
        }
        operation = options;
        return true;
    }
    return fail(prefix + ".type: expected crop, remove_mean, detrend, filter, integrate, differentiate or resample");
}

json encode_operation(const ProcessingOperation& operation) {
    return std::visit(
        [](const auto& value) -> json {
            using T = std::decay_t<decltype(value)>;
            json item = json::object();
            if constexpr (std::is_same_v<T, CropOptions>) {
                item["type"] = "crop";
                if (value.first_sample)
                    item["first_sample"] = *value.first_sample;
                if (value.last_sample)
                    item["last_sample"] = *value.last_sample;
                if (value.start_seconds)
                    item["start_seconds"] = *value.start_seconds;
                if (value.end_seconds)
                    item["end_seconds"] = *value.end_seconds;
            } else if constexpr (std::is_same_v<T, DetrendOptions>) {
                item["type"] = "detrend";
                item["order"] = value.order;
            } else if constexpr (std::is_same_v<T, ButterworthOptions>) {
                item["type"] = "filter";
                item["mode"] = std::string(name(value.mode));
                item["order"] = value.order;
                if (value.mode == FilterMode::BandPass || value.mode == FilterMode::BandStop) {
                    item["low_hz"] = value.low_hz;
                    item["high_hz"] = value.high_hz;
                } else {
                    item["cutoff_hz"] = value.cutoff_hz;
                }
                item["zero_phase"] = value.zero_phase;
            } else if constexpr (std::is_same_v<T, IntegrationOptions>) {
                item["type"] = "integrate";
                item["initial_value"] = value.initial_value;
            } else if constexpr (std::is_same_v<T, DifferentiationOptions>) {
                item["type"] = "differentiate";
            } else if constexpr (std::is_same_v<T, ResampleOptions>) {
                item["type"] = "resample";
                item["target_sampling_rate_hz"] = value.target_sampling_rate_hz;
                item["method"] = std::string(name(value.method));
            }
            return item;
        },
        operation);
}

}  // namespace

RecipeResult decode_processing_recipe(std::string_view text) {
    RecipeResult result;
    json document;
    try {
        document = json::parse(text.begin(), text.end(), nullptr, true, true);
    } catch (const json::exception& error_value) {
        result.diagnostics.push_back(recipe_error(std::string("invalid JSON: ") + error_value.what()));
        return result;
    }
    if (!document.is_object()) {
        result.diagnostics.push_back(recipe_error("the recipe must be a JSON object"));
        return result;
    }
    std::string message;
    if (!has_only(document, {"kind", "schema_version", "name", "operations"}, message, "")) {
        result.diagnostics.push_back(recipe_error(message));
        return result;
    }
    const auto kind = document.find("kind");
    if (kind == document.end() || !kind->is_string() || kind->get<std::string>() != kind_name) {
        result.diagnostics.push_back(recipe_error(std::string("kind must be \"") + std::string(kind_name) + "\""));
        return result;
    }
    const auto version = document.find("schema_version");
    if (version == document.end() || !version->is_number_integer() || version->get<long long>() != 1) {
        result.diagnostics.push_back(recipe_error("schema_version must be 1"));
        return result;
    }
    if (document.contains("name")) {
        if (!document.at("name").is_string()) {
            result.diagnostics.push_back(recipe_error("name: expected a string"));
            return result;
        }
        result.recipe.name = document.at("name").get<std::string>();
        if (result.recipe.name.size() > 120) {
            result.diagnostics.push_back(recipe_error("name: keep the recipe name below 120 characters"));
            return result;
        }
    }
    const auto operations = document.find("operations");
    if (operations == document.end() || !operations->is_array()) {
        result.diagnostics.push_back(recipe_error("operations: expected an array"));
        return result;
    }
    for (std::size_t index = 0; index < operations->size(); ++index) {
        ProcessingOperation operation;
        if (!decode_operation((*operations)[index], operation, result.diagnostics, index))
            return result;
        result.recipe.operations.push_back(std::move(operation));
    }
    return result;
}

std::string encode_processing_recipe(const ProcessingRecipe& recipe) {
    json document = json::object();
    document["kind"] = std::string(kind_name);
    document["schema_version"] = 1;
    document["name"] = recipe.name;
    json operations = json::array();
    for (const ProcessingOperation& operation : recipe.operations)
        operations.push_back(encode_operation(operation));
    document["operations"] = std::move(operations);
    return document.dump(2) + "\n";
}

RecipeResult load_processing_recipe(const std::filesystem::path& path) {
    RecipeResult result;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        result.diagnostics.push_back(recipe_error("could not open " + path_to_utf8(path)));
        return result;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (stream.bad()) {
        result.diagnostics.push_back(recipe_error("could not read " + path_to_utf8(path)));
        return result;
    }
    return decode_processing_recipe(buffer.str());
}

Diagnostics save_processing_recipe(const std::filesystem::path& path, const ProcessingRecipe& recipe, bool overwrite,
                                   const std::filesystem::path& protected_input) {
    Diagnostics diagnostics;
    if (path.empty()) {
        diagnostics.push_back({Severity::Error, "processing recipe", "a recipe path is required", 0, 0, 0});
        return diagnostics;
    }
    const std::string text = encode_processing_recipe(recipe);
    detail::save_text_file(path, text, overwrite, protected_input, diagnostics);
    return diagnostics;
}

}  // namespace gmtools
