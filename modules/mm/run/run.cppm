// Reusable host and target application execution.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

export module mm.run;

import mm.build;

export namespace mm::run {

// Constructs the safely quoted command for a host executable or configured
// target runner. extra_runner_arguments are inserted after the runner's
// configured prefix and before its executable image. nullopt means the
// selected target lane has no runner, or host execution incorrectly supplied
// runner arguments.
[[nodiscard]] std::optional<std::string> command(
    const mm::build::Toolchain& toolchain, bool target_lane,
    const std::filesystem::path& executable,
    const std::vector<std::string>& arguments = {},
    const std::vector<std::string>& extra_runner_arguments = {});

// Executes command() through the project's common shell process wrapper.
// Returns -1 when command construction is unavailable.
int execute(const mm::build::Toolchain& toolchain, bool target_lane,
            const std::filesystem::path& executable,
            const std::vector<std::string>& arguments = {});

// What a target guest may see of the host's file system. A default policy
// grants nothing: an ordinary target command starts with no directory.
//
// fixtures are project-relative files or directories, read from project_root
// and copied to the same relative path under a fresh private working
// directory that the runner grants as the guest's ".". private_root grants
// that working directory even with no fixture, empty. scratch grants a second
// fresh directory as the guest's /tmp. The runner owns every directory it
// creates and removes it after the run, whatever the outcome.
//
// A policy describes a target guest's needs. A host executable runs in the
// caller's working directory with the host's view, and the policy is not
// applied to it.
struct ExecutionPolicy {
    std::filesystem::path project_root;
    std::vector<std::string> fixtures;
    bool private_root = false;
    bool scratch = false;
};

// Whether a policy asks for any directory at all.
[[nodiscard]] bool grants_directories(const ExecutionPolicy& policy);

// The stage that ended an execution early or failed after it.
//   Command  no runner, or the runner cannot grant a directory the policy needs
//   Setup    a private directory or fixture copy could not be made
//   Run      the process could not be started, or exited nonzero
//   Cleanup  a private directory could not be removed
enum class ExecutionStage { None, Command, Setup, Run, Cleanup };

// status is the host status: the program's exit status, 128 + signal for a
// signalled runner, or -1 when nothing ran. The runner may map distinct guest
// outcomes (a trap, an exit status out of range) to one status; that
// ambiguity is kept, not resolved. diagnostic names the failing stage's cause;
// the runner's own diagnostics go to the inherited standard error.
struct ExecutionResult {
    int status = -1;
    ExecutionStage stage = ExecutionStage::None;
    std::string diagnostic;
    // Private directories this execution made; all removed unless stage is
    // Cleanup. Kept so a caller and its tests can report and check them.
    std::vector<std::filesystem::path> private_directories;
};

[[nodiscard]] const char* stage_name(ExecutionStage stage);

// Executes under policy. With grants, on a target lane: resolves the image
// to an absolute path, makes one fresh private root holding the guest
// working directory and any scratch directory, stages the fixtures, runs the
// runner with one grant per directory before the image, and removes the
// root. A fixture that is missing, escapes project_root, or holds a symbolic
// link fails Setup before the runner starts.
[[nodiscard]] ExecutionResult execute(const mm::build::Toolchain& toolchain, bool target_lane,
                                      const std::filesystem::path& executable,
                                      const std::vector<std::string>& arguments,
                                      const ExecutionPolicy& policy);

}
