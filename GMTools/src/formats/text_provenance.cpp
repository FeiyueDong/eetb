#include "text_provenance.hpp"
#include "../core/detail.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gmtools::detail {
namespace {
using Json = nlohmann::json;

[[noreturn]] void invalid(const std::string& field) {
    throw std::invalid_argument("invalid waveform provenance: " + field);
}

const std::string& string_field(const Json& object, const char* key) {
    const auto field = object.find(key);
    if (field == object.end() || !field->is_string())
        invalid(std::string{key} + " must be a string");
    return field->get_ref<const std::string&>();
}

Unit checked_unit(const Json& object, const char* key) {
    if (const auto unit = unit_from_name(string_field(object, key)))
        return *unit;
    invalid(std::string{key} + " contains an unknown unit");
}

double checked_factor(const Json& step) {
    const auto v = step.find("factor");
    if (v == step.end() || !v->is_number() || !std::isfinite(v->get<double>()) || v->get<double>() == 0)
        invalid("factor must be a finite, nonzero number");
    return v->get<double>();
}

double recorded_factor(const Metadata& attrs, const char* key) {
    const auto value = parse_number(attrs.at(key));
    if (!value || *value == 0)
        invalid(key);
    return *value;
}
void validate_state(const Json& state) {
    const auto quantity = quantity_from_name(string_field(state, "quantity"));
    const auto unit = checked_unit(state, "unit");
    if (!quantity || !compatible(*quantity, unit) || !state.contains("samples") ||
        !state.at("samples").is_number_unsigned() || state.at("samples") == 0)
        invalid("invalid processing state");
    if (state.contains("dt") && (!state.at("dt").is_number() || !positive(state.at("dt").get<double>())))
        invalid("invalid processing sampling interval");
    if (state.contains("relative_start") && (!state.at("relative_start").is_number() ||
                                             !std::isfinite(state.at("relative_start").get<double>())))
        invalid("invalid processing relative start");
    if (state.contains("start_utc") && !parse_utc(string_field(state, "start_utc")))
        invalid("invalid processing UTC start");
}
} // namespace

Json recorded_provenance(const Trace& trace) {
    for (const auto* key : {"history.steps", "history.processing.steps"}) {
        const auto found = trace.attributes.find(key);
        if (found == trace.attributes.end())
            continue;
        auto events = Json::parse(found->second);
        if (!events.is_array())
            invalid("stored history must be an array");
        for (const auto& event : events)
            string_field(event, "type");
        return events;
    }
    return Json::array();
}

void read_text_provenance(const Json& p, Trace& trace, Diagnostics& diagnostics) {
    if (!p.is_object())
        invalid("expected an object");
    auto& attrs = trace.attributes;
    Quantity origin = Quantity::Unknown;
    if (p.contains("original_quantity")) {
        const auto quantity = quantity_from_name(string_field(p, "original_quantity"));
        if (!quantity)
            invalid("unknown original_quantity");
        origin = *quantity;
        attrs["history.original_quantity"] = name(origin);
    }
    if (p.contains("original_unit")) {
        const Unit unit = checked_unit(p, "original_unit");
        if (!compatible(origin, unit))
            invalid("incompatible original quantity and unit");
        if (origin == Quantity::Unknown)
            origin = quantity_for(unit);
        attrs["history.original_unit"] = name(unit);
    }
    const auto steps = p.value("steps", Json::array());
    if (!steps.is_array())
        invalid("steps must be an array");
    Json processing = Json::array();
    bool has_unknown = false;
    const Json* prior_output = nullptr;
    std::size_t prior_index = 0;
    for (const auto& step : steps) {
        const auto& type = string_field(step, "type");
        if (type != "processing") {
            prior_output = nullptr;
            prior_index = 0;
        }
        if (type == "calibration") {
            const auto& source = string_field(step, "source");
            const auto unit = checked_unit(step, "unit");
            if (trim(source).empty() || !unit_factor(unit, unit))
                invalid("calibration requires a source and physical unit per count");
            if ((origin != Quantity::Counts && origin != Quantity::Unknown) ||
                attrs.contains("history.calibration.source") || attrs.contains("history.last_conversion_unit"))
                invalid("invalid or repeated calibration");
            const auto factor = checked_factor(step);
            attrs["history.calibration.source"] = source;
            attrs["history.calibration.factor"] = number(factor);
            attrs["history.calibration.unit"] = name(unit);
        } else if (type == "scale") {
            const auto factor = checked_factor(step);
            attrs["history.last_numeric_factor"] = number(factor);
        } else if (type == "processing") {
            if (trim(string_field(step, "operation")).empty() || trim(string_field(step, "implementation")).empty() ||
                !step.contains("parameters") || !step.at("parameters").is_object() ||
                !step.contains("input") || !step.contains("output"))
                invalid("invalid processing event");
            validate_state(step.at("input"));
            validate_state(step.at("output"));
            if (step.contains("step_index")) {
                const auto& index = step.at("step_index");
                if (!index.is_number_unsigned() || index == 0)
                    invalid("invalid processing step index");
                const auto current = index.get<std::size_t>();
                if (prior_output && current != 1 &&
                    (current - 1 != prior_index || *prior_output != step.at("input")))
                    invalid("processing steps disagree on their shared state");
                prior_index = current;
                prior_output = &step.at("output");
            } else {
                prior_output = nullptr;
                prior_index = 0;
            }
            processing.push_back(step);
        } else if (type == "archive") {
            const auto quantity = quantity_from_name(string_field(step, "input_quantity"));
            if (!quantity || !compatible(*quantity, checked_unit(step, "input_unit")))
                invalid("invalid archive input labels");
            if (step.contains("calibration_source") || step.contains("calibration_unit") ||
                step.contains("calibration_factor")) {
                const auto& source = string_field(step, "calibration_source");
                const auto unit = checked_unit(step, "calibration_unit");
                const auto factor = parse_number(string_field(step, "calibration_factor"));
                if (trim(source).empty() || !unit_factor(unit, unit) || !factor || !*factor ||
                    attrs.contains("history.calibration.source"))
                    invalid("invalid or repeated archived calibration");
                attrs["history.calibration.source"] = source;
                attrs["history.calibration.factor"] = number(*factor);
                attrs["history.calibration.unit"] = name(unit);
            }
            if (step.contains("numeric_factor")) {
                const auto scale = parse_number(string_field(step, "numeric_factor"));
                if (!scale || !*scale)
                    invalid("invalid archived scale");
                attrs["history.last_numeric_factor"] = number(*scale);
            }
            processing.push_back(step);
        } else if (type == "unit_conversion") {
            const auto from = checked_unit(step, "from");
            const auto to = checked_unit(step, "to");
            if (!unit_factor(from, to) || (origin == Quantity::Counts && !attrs.contains("history.calibration.source")))
                invalid("incompatible conversion units");
            attrs["history.last_conversion_unit"] = name(to);
        } else {
            has_unknown = true;
        }
    }
    const auto current = trace.quantity == Quantity::Unknown ? quantity_for(trace.unit) : trace.quantity;
    if (current == Quantity::Counts && (attrs.contains("history.calibration.source") ||
        attrs.contains("history.last_conversion_unit") || (origin != Quantity::Unknown && origin != Quantity::Counts)))
        invalid("physical history conflicts with stored counts");
    if (origin == Quantity::Counts && current != Quantity::Counts && current != Quantity::Unknown &&
        !attrs.contains("history.calibration.source"))
        invalid("stored physical samples with a counts origin require a calibration step");
    if (!steps.empty())
        attrs["history.steps"] = steps.dump();
    if (!processing.empty())
        attrs["history.processing.steps"] = processing.dump();
    if (has_unknown)
        warn(diagnostics, "text", "unknown provenance events were retained without interpretation");
}

Json provenance_events(const Trace& trace) {
    const auto& attrs = trace.attributes;
    Json steps = recorded_provenance(trace);
    // Only live attributes describe operations on this import/export. Previous steps are already in order.
    if (attrs.contains("calibration.applied_unit"))
        steps.push_back({{"type", "calibration"}, {"source", attrs.at("calibration.source")},
                         {"factor", recorded_factor(attrs, "calibration.factor")}, {"unit", attrs.at("calibration.applied_unit")}});
    if (attrs.contains("text.numeric_factor"))
        steps.push_back({{"type", "scale"}, {"factor", recorded_factor(attrs, "text.numeric_factor")}});
    if (attrs.contains("output.converted_from"))
        steps.push_back({{"type", "unit_conversion"}, {"from", attrs.at("output.converted_from")}, {"to", name(trace.unit)}});
    return steps;
}

void write_text_provenance(Json& header, const Trace& trace) {
    const auto& attrs = trace.attributes;
    Json p = Json::object();
    Json steps = provenance_events(trace);
    if (!steps.empty())
        p["steps"] = std::move(steps);

    // A prior record can legitimately have incomplete input labels. Never fill them from a later import.
    const bool prior = attrs.contains("history.steps") || attrs.contains("history.original_quantity") ||
                       attrs.contains("history.original_unit");
    for (const auto* field : {"original_quantity", "original_unit"}) {
        const auto it = attrs.find(std::string{prior ? "history." : "source."} + field);
        if (it != attrs.end())
            p[field] = it->second;
    }
    if (!prior && attrs.contains("output.converted_from") && !attrs.contains("text.numeric_factor") &&
        !p.contains("original_unit") && !p.contains("original_quantity")) {
        p["original_unit"] = attrs.at("output.converted_from");
        p["original_quantity"] = name(trace.quantity);
    }
    if (!p.empty())
        header["provenance"] = std::move(p);
}
} // namespace gmtools::detail
