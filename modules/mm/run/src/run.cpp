// Reusable host and target application execution implementation.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <atomic>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

module mm.run;

namespace mm::run {
namespace {

void append(std::string& result, const std::filesystem::path& argument) {
    result += " " + mm::build::shell_quote(argument);
}

std::string replace_all(std::string word, std::string_view from, std::string_view to) {
    for (auto pos = word.find(from); pos != std::string::npos;
         pos = word.find(from, pos + to.size()))
        word.replace(pos, from.size(), to);
    return word;
}

// One grant: the runner's template words with both ends filled in.
void append_grant(std::vector<std::string>& words, const std::vector<std::string>& pattern,
                  const std::filesystem::path& host, std::string_view guest) {
    for (const auto& word : pattern)
        words.push_back(replace_all(replace_all(word, "{host}", host.string()), "{guest}", guest));
}

// A fresh directory under the system temporary directory, created
// exclusively so a concurrent run or a stale root left by an interrupted one
// is never reused. The name carries a process-wide counter and a clock stamp.
std::optional<std::filesystem::path> fresh_root(std::string& diagnostic) {
    static std::atomic<unsigned> counter{0};
    std::error_code ec;
    const auto base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        diagnostic = "no temporary directory: " + ec.message();
        return std::nullopt;
    }
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 64; ++attempt) {
        const auto candidate = base / ("mm-run-" + std::to_string(stamp) + "-" +
                                       std::to_string(counter.fetch_add(1)));
        if (std::filesystem::create_directory(candidate, ec)) {
            std::filesystem::permissions(candidate, std::filesystem::perms::owner_all,
                                         std::filesystem::perm_options::replace, ec);
            if (ec) {
                diagnostic = "cannot restrict " + candidate.string() + ": " + ec.message();
                std::filesystem::remove(candidate, ec);
                return std::nullopt;
            }
            return candidate;
        }
        if (ec) {
            diagnostic = "cannot create " + candidate.string() + ": " + ec.message();
            return std::nullopt;
        }
    }
    diagnostic = "cannot find an unused private directory name under " + base.string();
    return std::nullopt;
}

// Copies one fixture to the same relative path under work. The fixture must
// lie inside project, every component of its path must be a real directory
// or file (a symbolic link anywhere in it, or inside a fixture directory,
// could expose files outside the declared inputs), and it must hold only
// directories and regular files.
bool stage_fixture(const std::filesystem::path& project, const std::string& fixture,
                   const std::filesystem::path& work, std::string& diagnostic) {
    const std::filesystem::path relative(fixture);
    auto normal = relative.lexically_normal();
    if (normal.has_parent_path() && normal.filename().empty()) normal = normal.parent_path();
    bool climbs = false;
    for (const auto& part : normal) climbs = climbs || part == "..";
    if (fixture.empty() || relative.is_absolute() || climbs || normal == ".") {
        diagnostic = "unsafe fixture path \"" + fixture + "\"";
        return false;
    }
    const auto source = (project / normal).lexically_normal();
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(source, ec);
    if (ec || !std::filesystem::exists(status)) {
        diagnostic = "fixture does not exist: " + fixture;
        return false;
    }
    const auto resolved = std::filesystem::canonical(source, ec);
    if (ec || resolved != source) {
        diagnostic = "fixture path passes through a symbolic link: " + fixture;
        return false;
    }
    if (std::filesystem::is_directory(status)) {
        std::filesystem::recursive_directory_iterator it(
            source, std::filesystem::directory_options::none, ec);
        for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            const auto entry = it->symlink_status(ec);
            if (ec) break;
            if (std::filesystem::is_symlink(entry)) {
                diagnostic = "fixture holds a symbolic link: " +
                             it->path().lexically_relative(project).string();
                return false;
            }
            if (!std::filesystem::is_directory(entry) &&
                !std::filesystem::is_regular_file(entry)) {
                diagnostic = "fixture holds a file that is neither regular nor a directory: " +
                             it->path().lexically_relative(project).string();
                return false;
            }
        }
        if (ec) {
            diagnostic = "cannot read fixture " + fixture + ": " + ec.message();
            return false;
        }
    } else if (!std::filesystem::is_regular_file(status)) {
        diagnostic = "fixture is neither a regular file nor a directory: " + fixture;
        return false;
    }

    const auto destination = work / normal;
    std::filesystem::create_directories(destination.parent_path(), ec);
    if (!ec)
        std::filesystem::copy(source, destination,
                              std::filesystem::copy_options::recursive |
                                  std::filesystem::copy_options::skip_existing,
                              ec);
    if (ec) {
        diagnostic = "cannot stage fixture " + fixture + ": " + ec.message();
        return false;
    }
    return true;
}

// Removes a private root. A guest may leave a directory without write
// permission behind; the owner's permissions are restored and removal is
// retried once before cleanup is reported as failed.
bool remove_root(const std::filesystem::path& root, std::string& diagnostic) {
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    if (!ec) return true;
    std::error_code walk;
    std::filesystem::permissions(root, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::add, walk);
    std::filesystem::recursive_directory_iterator it(
        root, std::filesystem::directory_options::skip_permission_denied, walk);
    for (; !walk && it != std::filesystem::recursive_directory_iterator(); it.increment(walk)) {
        std::error_code ignored;
        if (it->is_directory(ignored) && !it->is_symlink(ignored))
            std::filesystem::permissions(it->path(), std::filesystem::perms::owner_all,
                                         std::filesystem::perm_options::add, ignored);
    }
    ec.clear();
    std::filesystem::remove_all(root, ec);
    if (!ec) return true;
    diagnostic = "cannot remove " + root.string() + ": " + ec.message();
    return false;
}

}

std::optional<std::string> command(
    const mm::build::Toolchain& toolchain, bool target_lane,
    const std::filesystem::path& executable,
    const std::vector<std::string>& arguments,
    const std::vector<std::string>& extra_runner_arguments) {
    if (!target_lane) {
        if (!extra_runner_arguments.empty()) return std::nullopt;
        std::string result = mm::build::shell_quote(executable);
        for (const auto& argument : arguments) append(result, argument);
        return result;
    }
    if (!toolchain.runner) return std::nullopt;

    const auto& runner = *toolchain.runner;
    std::string result = mm::build::shell_quote(std::filesystem::path(runner.invocation));
    for (const auto& argument : runner.prefix_arguments) append(result, argument);
    for (const auto& argument : extra_runner_arguments) append(result, argument);
    if (runner.image == mm::build::RunnerImage::Option) {
        if (!runner.image_arguments.empty()) {
            for (const auto& argument : runner.image_arguments) {
                const auto pos = argument.find("{}");
                if (pos != std::string::npos) {
                    std::string expanded = argument;
                    expanded.replace(pos, 2, executable.string());
                    append(result, expanded);
                } else {
                    append(result, argument);
                }
            }
        } else {
            append(result, runner.image_option);
            append(result, executable);
        }
    } else {
        append(result, executable);
    }
    for (const auto& argument : runner.suffix_arguments) append(result, argument);
    if (runner.forwards_arguments)
        for (const auto& argument : arguments) append(result, argument);
    return result;
}

int execute(const mm::build::Toolchain& toolchain, bool target_lane,
            const std::filesystem::path& executable,
            const std::vector<std::string>& arguments) {
    const auto result = command(toolchain, target_lane, executable, arguments);
    return result ? mm::build::run(toolchain, *result) : -1;
}

bool grants_directories(const ExecutionPolicy& policy) {
    return policy.private_root || policy.scratch || !policy.fixtures.empty();
}

const char* stage_name(ExecutionStage stage) {
    switch (stage) {
    case ExecutionStage::None: return "none";
    case ExecutionStage::Command: return "command";
    case ExecutionStage::Setup: return "setup";
    case ExecutionStage::Run: return "run";
    case ExecutionStage::Cleanup: return "cleanup";
    }
    return "unknown";
}

ExecutionResult execute(const mm::build::Toolchain& toolchain, bool target_lane,
                        const std::filesystem::path& executable,
                        const std::vector<std::string>& arguments,
                        const ExecutionPolicy& policy) {
    ExecutionResult result;
    const auto finish_run = [&](const std::optional<std::string>& line) {
        result.status = mm::build::run(toolchain, *line);
        if (result.status != 0) {
            result.stage = ExecutionStage::Run;
            if (result.status < 0) result.diagnostic = "cannot start the runner";
        }
    };

    if (!target_lane || !grants_directories(policy)) {
        const auto line = command(toolchain, target_lane, executable, arguments);
        if (!line) {
            result.stage = ExecutionStage::Command;
            result.diagnostic = "the target lane has no runner";
            return result;
        }
        finish_run(line);
        return result;
    }

    if (!toolchain.runner) {
        result.stage = ExecutionStage::Command;
        result.diagnostic = "the target lane has no runner";
        return result;
    }
    const auto& pattern = toolchain.runner->directory_arguments;
    if (pattern.empty()) {
        result.stage = ExecutionStage::Command;
        result.diagnostic = "runner " + toolchain.runner->invocation +
                            " cannot grant a private directory";
        return result;
    }

    // Resolved before anything else: the runner must find the image whatever
    // directory the caller or the runner itself works in.
    std::error_code ec;
    const auto image = std::filesystem::absolute(executable, ec).lexically_normal();
    if (ec) {
        result.stage = ExecutionStage::Setup;
        result.diagnostic = "cannot resolve " + executable.string() + ": " + ec.message();
        return result;
    }

    const auto root = fresh_root(result.diagnostic);
    if (!root) {
        result.stage = ExecutionStage::Setup;
        return result;
    }
    result.private_directories.push_back(*root);

    std::vector<std::string> grants;
    bool ready = true;
    const bool needs_work = policy.private_root || !policy.fixtures.empty();
    if (needs_work) {
        const auto work = *root / "work";
        std::filesystem::create_directory(work, ec);
        if (ec) {
            result.diagnostic = "cannot create " + work.string() + ": " + ec.message();
            ready = false;
        }
        std::filesystem::path project;
        if (ready && !policy.fixtures.empty()) {
            project = std::filesystem::canonical(policy.project_root, ec);
            if (ec) {
                result.diagnostic = "cannot resolve the project root " +
                                    policy.project_root.string() + ": " + ec.message();
                ready = false;
            }
        }
        for (const auto& fixture : policy.fixtures) {
            if (!ready) break;
            ready = stage_fixture(project, fixture, work, result.diagnostic);
        }
        if (ready) append_grant(grants, pattern, work, ".");
    }
    if (ready && policy.scratch) {
        const auto scratch = *root / "tmp";
        std::filesystem::create_directory(scratch, ec);
        if (ec) {
            result.diagnostic = "cannot create " + scratch.string() + ": " + ec.message();
            ready = false;
        } else {
            append_grant(grants, pattern, scratch, "/tmp");
        }
    }

    if (!ready) {
        result.stage = ExecutionStage::Setup;
    } else {
        finish_run(command(toolchain, true, image, arguments, grants));
    }

    std::string cleanup;
    if (!remove_root(*root, cleanup)) {
        // The earlier failure, if any, stays the reported stage; the cleanup
        // failure is added to its diagnostic.
        if (result.stage == ExecutionStage::None) {
            result.stage = ExecutionStage::Cleanup;
            result.diagnostic = cleanup;
        } else {
            result.diagnostic += result.diagnostic.empty() ? cleanup : "; " + cleanup;
        }
    }
    return result;
}

}
