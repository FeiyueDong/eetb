#pragma once

#include "gmtools/gmtools.hpp"
#include <nlohmann/json_fwd.hpp>

namespace gmtools::detail {

nlohmann::json recorded_provenance(const Trace& trace);
nlohmann::json provenance_events(const Trace& trace);
void read_text_provenance(const nlohmann::json& provenance, Trace& trace, Diagnostics& diagnostics);
void write_text_provenance(nlohmann::json& header, const Trace& trace);

} // namespace gmtools::detail
