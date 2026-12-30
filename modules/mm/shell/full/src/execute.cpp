// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <span>
#include <vector>

module mm.shell.full;

import :execute;
import :service;

namespace mm::shell::full {

PipelineOutcome run_pipeline(
    std::span<const ProcessRequest> stages, Services services) {
    if (stages.empty() || services.process.spawn == nullptr ||
        services.process.wait == nullptr || services.io.close == nullptr ||
        (stages.size() > 1 && services.io.pipe == nullptr)) {
        return {.service = ServiceStatus::Invalid};
    }
    std::vector<Handle> children;
    children.reserve(stages.size());
    std::vector<MissingStage> missing;
    Handle previous_read = invalid_handle;
    ServiceStatus failure = ServiceStatus::Ok;
    for (std::size_t i = 0; i < stages.size(); ++i) {
        Handle next_read = invalid_handle;
        Handle next_write = invalid_handle;
        if (i + 1 < stages.size()) {
            failure = services.io.pipe(services.io.context,
                                       next_read, next_write);
            if (failure != ServiceStatus::Ok) {
                if (next_read != invalid_handle) {
                    (void)services.io.close(services.io.context,
                                            next_read);
                }
                if (next_write != invalid_handle) {
                    (void)services.io.close(services.io.context,
                                            next_write);
                }
                break;
            }
        }
        auto request = stages[i];
        if (request.input == invalid_handle) {
            request.input = previous_read;
        }
        if (request.output == invalid_handle) {
            request.output = next_write;
        }
        if (request.error_to_output_pipe && next_write != invalid_handle) {
            request.error = next_write;
        }
        Handle child = invalid_handle;
        if (request.status_without_running >= 0) {
            failure = ServiceStatus::Ok;
        } else {
            failure = services.process.spawn(
                services.process.context, request, child);
        }
        if (previous_read != invalid_handle) {
            (void)services.io.close(services.io.context,
                                    previous_read);
        }
        if (next_write != invalid_handle) {
            (void)services.io.close(services.io.context, next_write);
        }
        previous_read = next_read;
        if (request.status_without_running >= 0) {
            missing.push_back({i, ServiceStatus::Ok, request.status_without_running});
            children.push_back(invalid_handle);
            continue;
        }
        if (failure == ServiceStatus::NotFound ||
            failure == ServiceStatus::PermissionDenied) {
            missing.push_back({i, failure,
                               failure == ServiceStatus::NotFound ? 127 : 126});
            failure = ServiceStatus::Ok;
            children.push_back(invalid_handle);
            continue;
        }
        if (failure != ServiceStatus::Ok) break;
        children.push_back(child);
    }
    if (previous_read != invalid_handle) {
        (void)services.io.close(services.io.context, previous_read);
    }
    if (failure != ServiceStatus::Ok &&
        services.process.signal != nullptr) {
        for (const auto child : children) {
            if (child == invalid_handle) continue;
            (void)services.process.signal(services.process.context,
                                          child, 15);
        }
    }
    int last_status = 0;
    std::size_t started = 0;
    for (std::size_t i = 0; i < children.size(); ++i) {
        int status = 0;
        if (children[i] == invalid_handle) {
            for (const auto& stage : missing) {
                if (stage.index == i) status = stage.status;
            }
        } else {
            ++started;
            const auto waited = services.process.wait(
                services.process.context, children[i], status);
            if (waited != ServiceStatus::Ok &&
                failure == ServiceStatus::Ok) failure = waited;
        }
        if (i + 1 == stages.size()) last_status = status;
    }
    return {.service = failure, .exit_status = last_status,
            .stages_started = started, .missing = missing};
}

}  // namespace mm::shell::full
