#pragma once

#include "workspace/workspace.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>

namespace gmtools::imgui {

// True when the slot reserved by `request` still carries the exact Pending
// token that was issued for it. This check deliberately ignores parameter,
// channel and result-version validity; callers use the status helpers below
// when deciding whether the request is still actionable for the current data.
inline bool analysis_slot_has_pending_token(const Workspace& workspace,
                                            const AnalysisRequest& request) {
    if (request.token == 0 || !workspace.record.valid() ||
        request.channel >= workspace.record.channel_count())
        return false;
    switch (request.type) {
    case AnalysisTaskType::Spectrum: {
        if (request.channel >= workspace.analysis.spectrum_slots.size())
            return false;
        const auto& slot = workspace.analysis.spectrum_slot(request.channel, request.source);
        return slot.status == AnalysisSlotStatus::Pending && slot.token == request.token;
    }
    case AnalysisTaskType::ResponseSpectrum: {
        if (request.channel >= workspace.analysis.response_slots.size())
            return false;
        const auto& slot = workspace.analysis.response_slot(request.channel, request.source);
        return slot.status == AnalysisSlotStatus::Pending && slot.token == request.token;
    }
    case AnalysisTaskType::GroundMotion: {
        if (request.channel >= workspace.analysis.ground_motion_slots.size())
            return false;
        const auto& slot = workspace.analysis.ground_motion_slot(request.channel, request.source);
        return slot.status == AnalysisSlotStatus::Pending && slot.token == request.token;
    }
    }
    return false;
}

inline AnalysisSlotStatus current_analysis_slot_status(const Workspace& workspace,
                                                       const AnalysisRequest& request) {
    switch (request.type) {
    case AnalysisTaskType::Spectrum:
        return workspace.spectrum_slot_status(request.channel, request.source);
    case AnalysisTaskType::ResponseSpectrum:
        return workspace.response_slot_status(request.channel, request.source);
    case AnalysisTaskType::GroundMotion:
        return workspace.ground_motion_slot_status(request.channel, request.source);
    }
    return AnalysisSlotStatus::Empty;
}

// A request is actionable only when its reserved token is still Pending and
// the current options/channel/recipe/result versions still match the slot.
inline bool analysis_request_actionable(const Workspace& workspace,
                                        const AnalysisRequest& request) {
    return analysis_slot_has_pending_token(workspace, request) &&
           current_analysis_slot_status(workspace, request) == AnalysisSlotStatus::Pending;
}

inline void reset_analysis_request_slot(Workspace& workspace,
                                        const AnalysisRequest& request) {
    if (!analysis_slot_has_pending_token(workspace, request))
        return;
    switch (request.type) {
    case AnalysisTaskType::Spectrum:
        workspace.analysis.spectrum_slot(request.channel, request.source) =
            AnalysisSlot<Spectrum, SpectrumOptions>{};
        break;
    case AnalysisTaskType::ResponseSpectrum:
        workspace.analysis.response_slot(request.channel, request.source) =
            AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
        break;
    case AnalysisTaskType::GroundMotion:
        workspace.analysis.ground_motion_slot(request.channel, request.source) = GroundMotionSlot{};
        break;
    }
}

inline bool analysis_request_same_task(const AnalysisRequest& left, const AnalysisRequest& right) {
    return left.type == right.type && left.channel == right.channel &&
           left.source == right.source && left.token == right.token;
}

// Removes queued requests that are no longer actionable and clears Pending
// slots that have neither a matching queued request nor a matching running
// task. Valid/Failed/Pending slots that are still represented are untouched.
// `active` must only be non-null while that analysis task is actually running.
inline void reconcile_analysis_state(Workspace& workspace,
                                     std::deque<AnalysisRequest>& queued,
                                     const AnalysisRequest* active) {
    std::erase_if(queued, [&](const AnalysisRequest& request) {
        return !analysis_request_actionable(workspace, request);
    });
    if (!workspace.record.valid()) {
        queued.clear();
        workspace.analysis.invalidate_all();
        return;
    }

    const auto still_owned = [&](AnalysisTaskType type, std::size_t channel,
                                 AnalysisSource source, std::uint64_t token) {
        const AnalysisRequest probe{type, channel, source, token};
        if (active && analysis_request_same_task(*active, probe))
            return true;
        return std::ranges::any_of(queued, [&](const AnalysisRequest& request) {
            return analysis_request_same_task(request, probe);
        });
    };

    const auto channel_count = workspace.record.channel_count();
    for (std::size_t channel = 0; channel < channel_count; ++channel) {
        for (std::size_t source_index = 0; source_index < 2; ++source_index) {
            const auto source = source_index == 0 ? AnalysisSource::Original
                                                  : AnalysisSource::Processed;
            if (channel < workspace.analysis.spectrum_slots.size()) {
                auto& slot = workspace.analysis.spectrum_slot(channel, source);
                if (slot.status == AnalysisSlotStatus::Pending &&
                    !still_owned(AnalysisTaskType::Spectrum, channel, source, slot.token))
                    slot = AnalysisSlot<Spectrum, SpectrumOptions>{};
            }
            if (channel < workspace.analysis.response_slots.size()) {
                auto& slot = workspace.analysis.response_slot(channel, source);
                if (slot.status == AnalysisSlotStatus::Pending &&
                    !still_owned(AnalysisTaskType::ResponseSpectrum, channel, source, slot.token))
                    slot = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
            }
            if (channel < workspace.analysis.ground_motion_slots.size()) {
                auto& slot = workspace.analysis.ground_motion_slot(channel, source);
                if (slot.status == AnalysisSlotStatus::Pending &&
                    !still_owned(AnalysisTaskType::GroundMotion, channel, source, slot.token))
                    slot = GroundMotionSlot{};
            }
        }
    }
}

} // namespace gmtools::imgui
