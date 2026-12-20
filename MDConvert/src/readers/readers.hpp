#pragma once

#include "../core/reader.hpp"

#include <cstdint>
#include <span>

namespace mdc::detail {

bool sniff_dat(std::span<const std::uint8_t> bytes);
bool sniff_tdms(std::span<const std::uint8_t> bytes);
bool sniff_modified_mseed(std::span<const std::uint8_t> bytes);

MonitorData read_dat_file(const std::filesystem::path &path, const ReadOptions &options);
MonitorData read_tdms_file(const std::filesystem::path &path, const ReadOptions &options);
MonitorData read_modified_mseed_file(const std::filesystem::path &path, const ReadOptions &options);

} // namespace mdc::detail
