// Tests for reusable host and target execution.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

import mm.build;
import mm.run;
import mm.test;

namespace {

void constructs_a_host_command() {
    const auto toolchain = mm::build::default_toolchain();
    const auto result = mm::run::command(toolchain, false, "host app", {"a; false"});
    mm::test::expect(result && *result == "'host app' 'a; false'",
                     "expected one safely quoted host command");
    mm::test::expect(!mm::run::command(toolchain, false, "host app", {}, {"runner-only"}),
                     "expected runner arguments to be rejected for a host command");
}

void constructs_a_target_runner_command() {
    auto toolchain = mm::build::default_toolchain();
    toolchain.runner = mm::build::ToolchainRunner{
        .invocation = "target runner",
        .prefix_arguments = {"--sysroot", "/target root"},
        .suffix_arguments = {"--suffix"},
    };
    const auto result = mm::run::command(toolchain, true, "guest image", {"a; false"},
                                          {"-g", "1234"});
    mm::test::expect(result &&
                         *result == "'target runner' '--sysroot' '/target root' '-g' '1234' "
                                    "'guest image' '--suffix' 'a; false'",
                     "expected configured and extension arguments in runner order");
}

void constructs_an_option_image_command_without_forwarding() {
    auto toolchain = mm::build::default_toolchain();
    toolchain.runner = mm::build::ToolchainRunner{
        .invocation = "runner",
        .image = mm::build::RunnerImage::Option,
        .image_option = "--image",
        .forwards_arguments = false,
    };
    const auto result = mm::run::command(toolchain, true, "guest", {"not-forwarded"});
    mm::test::expect(result && *result == "'runner' '--image' 'guest'",
                     "expected option image placement and forwarding policy");
}

void constructs_an_option_image_command_with_template() {
    auto toolchain = mm::build::default_toolchain();
    toolchain.runner = mm::build::ToolchainRunner{
        .invocation = "openocd",
        .prefix_arguments = {"-f", "interface/cmsis-dap.cfg", "-f", "target/rp2040.cfg",
                             "-c", "adapter speed 5000", "-c", "init", "-c", "arm semihosting enable"},
        .image = mm::build::RunnerImage::Option,
        .image_option = "-c \"program ... verify reset\"",
        .image_arguments = {"-c", "program {} verify reset"},
        .forwards_arguments = false,
    };
    const auto result = mm::run::command(toolchain, true, "out/bin/smoke", {"not-forwarded"});
    mm::test::expect(result &&
                         *result == "'openocd' '-f' 'interface/cmsis-dap.cfg' '-f' 'target/rp2040.cfg' "
                                    "'-c' 'adapter speed 5000' '-c' 'init' '-c' 'arm semihosting enable' "
                                    "'-c' 'program out/bin/smoke verify reset'",
                     "expected openocd template image expansion");
}

void executes_directly_or_through_a_runner() {
    auto toolchain = mm::build::default_toolchain();
    mm::test::expect(mm::run::execute(toolchain, false, "true") == 0,
                     "expected a host executable to run directly");
    mm::test::expect(mm::run::execute(toolchain, true, "true") == -1,
                     "expected a target without a runner to be unavailable");
    toolchain.runner = mm::build::ToolchainRunner{.invocation = "true"};
    mm::test::expect(mm::run::execute(toolchain, true, "guest image", {"a; false"}) == 0,
                     "expected a configured target runner to execute safely");
}

// --- execution policy ---------------------------------------------------
//
// A shell script stands in for a directory-granting runner. It records its
// arguments, which grants named an existing directory, and the files staged
// in the guest working directory, then acts on the mode its guest arguments
// name. Its log path is the first guest argument, so concurrent runs never
// share one.

constexpr const char* recording_runner = R"(lines=''
add() { lines="$lines$1
"; }
for a in "$@"; do add "arg $a"; done
work=''
scratch=''
while [ $# -gt 0 ] && [ "$1" = --grant ]; do
    shift
    host=${1%%::*}
    guest=${1#*::}
    shift
    [ -d "$host" ] && add "dir $guest"
    [ "$guest" = . ] && work=$host
    [ "$guest" = /tmp ] && scratch=$host
done
log=$2
mode=$3
printf '%s' "$lines" > "$log"
if [ -n "$work" ]; then
    find "$work" -type f | while IFS= read -r f; do printf 'file %s\n' "${f#"$work"/}"; done |
        sort >> "$log"
fi
case "$mode" in
    fail) exit 3 ;;
    abort) kill -ABRT $$ ;;
    interrupt) kill -INT $$ ;;
    lock) mkdir "$work/sub" && : > "$work/sub/f" && chmod 500 "$work/sub" ;;
    write) : > "$work/made" && : > "$scratch/made" ;;
esac
exit 0
)";

struct policy_fixture {
    // A space and a quote in every host path the runner sees.
    mm::test::scoped_tree tree{"run policy 'quoted' root"};
    std::filesystem::path project = tree.root() / "project";
    mm::build::Toolchain toolchain = mm::build::default_toolchain();

    policy_fixture() {
        std::filesystem::create_directories(project / "data dir/nested");
        std::ofstream(project / "data dir/it's.txt") << "a";
        std::ofstream(project / "data dir/nested/b.txt") << "b";
        std::ofstream(project / "single.txt") << "c";
        std::ofstream(project / "undeclared.txt") << "d";
        std::ofstream(tree.root() / "runner.sh") << recording_runner;
        toolchain.runner = mm::build::ToolchainRunner{
            .invocation = "sh",
            .prefix_arguments = {(tree.root() / "runner.sh").string()},
            .directory_arguments = {"--grant", "{host}::{guest}"},
        };
    }

    [[nodiscard]] std::filesystem::path log(std::string_view name) const {
        return tree.root() / (std::string(name) + ".log");
    }

    [[nodiscard]] mm::run::ExecutionResult run(const mm::run::ExecutionPolicy& policy,
                                               std::string_view name,
                                               std::vector<std::string> extra = {}) const {
        std::vector<std::string> arguments{log(name).string()};
        arguments.insert(arguments.end(), extra.begin(), extra.end());
        return mm::run::execute(toolchain, true, "out/guest image", arguments, policy);
    }
};

std::vector<std::string> read_lines(const std::filesystem::path& path) {
    std::vector<std::string> lines;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    return lines;
}

bool has(const std::vector<std::string>& lines, std::string_view line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

bool removed(const mm::run::ExecutionResult& result) {
    for (const auto& directory : result.private_directories)
        if (std::filesystem::exists(directory)) return false;
    return true;
}

void a_default_policy_grants_nothing() {
    const policy_fixture fixture;
    const auto result = fixture.run({}, "none");
    const auto lines = read_lines(fixture.log("none"));
    mm::test::expect(result.stage == mm::run::ExecutionStage::None && result.status == 0,
                     "expected an ordinary command to run");
    mm::test::expect(result.private_directories.empty() && !has(lines, "arg --grant"),
                     "expected no private directory and no grant");
    mm::test::expect(has(lines, "arg out/guest image"),
                     "expected the image exactly as given when nothing is granted");
}

void stages_fixtures_at_their_project_path() {
    const policy_fixture fixture;
    const auto result = fixture.run({.project_root = fixture.project,
                                     .fixtures = {"data dir/", "single.txt"},
                                     .scratch = true},
                                    "staged", {"write", "a; false", "it's $HOME"});
    const auto lines = read_lines(fixture.log("staged"));
    mm::test::expect(result.stage == mm::run::ExecutionStage::None && result.status == 0,
                     "expected the staged run to succeed");
    mm::test::expect(has(lines, "dir .") && has(lines, "dir /tmp"),
                     "expected a working directory and a scratch directory to be granted");
    mm::test::expect(has(lines, "file data dir/it's.txt") &&
                         has(lines, "file data dir/nested/b.txt") &&
                         has(lines, "file single.txt") && !has(lines, "file undeclared.txt"),
                     "expected exactly the declared fixtures at their project paths");
    mm::test::expect(has(lines, "arg a; false") && has(lines, "arg it's $HOME"),
                     "expected guest arguments to arrive unexpanded and whole");
    const auto image = std::filesystem::absolute("out/guest image").lexically_normal();
    mm::test::expect(has(lines, "arg " + image.string()),
                     "expected the image to be resolved to an absolute path");
    mm::test::expect(result.private_directories.size() == 1 && removed(result),
                     "expected the private root to be removed after the run");
    mm::test::expect(!std::filesystem::exists(fixture.project / "made") &&
                         !std::filesystem::exists(fixture.project / "data dir/made"),
                     "expected guest writes to land in the copy, not the project");
}

void a_private_root_alone_is_empty() {
    const policy_fixture fixture;
    const auto result = fixture.run({.private_root = true}, "empty");
    const auto lines = read_lines(fixture.log("empty"));
    mm::test::expect(result.stage == mm::run::ExecutionStage::None,
                     "expected the private volume run to succeed");
    mm::test::expect(has(lines, "dir .") && !has(lines, "dir /tmp"),
                     "expected only a working directory");
    for (const auto& line : lines)
        mm::test::expect(!line.starts_with("file "), "expected the working directory empty");
    mm::test::expect(removed(result), "expected the private root removed");
}

void rejects_fixtures_that_escape_or_are_missing() {
    const policy_fixture fixture;
    std::filesystem::create_directories(fixture.tree.root() / "outside");
    std::ofstream(fixture.tree.root() / "outside/secret.txt") << "s";
    std::filesystem::create_directory_symlink(fixture.tree.root() / "outside",
                                              fixture.project / "data dir/link");
    std::filesystem::create_directory_symlink(fixture.tree.root() / "outside",
                                              fixture.project / "linked");
    const std::vector<std::string> unsafe[] = {
        {"missing"}, {"../outside"}, {"/etc"}, {"data dir"}, {"linked/secret.txt"}, {"."}};
    int index = 0;
    for (const auto& fixtures : unsafe) {
        const auto name = "unsafe" + std::to_string(index++);
        const auto result = fixture.run(
            {.project_root = fixture.project, .fixtures = fixtures}, name);
        mm::test::expect(result.stage == mm::run::ExecutionStage::Setup && result.status == -1,
                         "expected setup to fail for " + fixtures.front());
        mm::test::expect(!std::filesystem::exists(fixture.log(name)),
                         "expected the runner never to start for " + fixtures.front());
        mm::test::expect(!result.diagnostic.empty() && removed(result),
                         "expected a named cause and no directory left for " + fixtures.front());
    }
}

void refuses_a_runner_that_cannot_grant() {
    policy_fixture fixture;
    fixture.toolchain.runner->directory_arguments.clear();
    const auto result = fixture.run({.scratch = true}, "nogrant");
    mm::test::expect(result.stage == mm::run::ExecutionStage::Command &&
                         result.private_directories.empty() &&
                         !std::filesystem::exists(fixture.log("nogrant")),
                     "expected a runner without a grant template to be refused before setup");
}

void reports_guest_failures_and_still_cleans_up() {
    const policy_fixture fixture;
    const struct {
        const char* mode;
        int status;
    } outcomes[] = {{"fail", 3}, {"abort", 134}, {"interrupt", 130}};
    for (const auto& outcome : outcomes) {
        const auto result = fixture.run({.scratch = true}, outcome.mode, {outcome.mode});
        mm::test::expect(result.stage == mm::run::ExecutionStage::Run &&
                             result.status == outcome.status,
                         std::string("expected the run stage and host status for ") +
                             outcome.mode);
        mm::test::expect(removed(result),
                         std::string("expected cleanup after ") + outcome.mode);
    }
}

void cleans_up_a_directory_the_guest_locked() {
    const policy_fixture fixture;
    const auto result = fixture.run({.private_root = true}, "lock", {"lock"});
    mm::test::expect(result.stage == mm::run::ExecutionStage::None && removed(result),
                     "expected a read-only directory left by the guest to be removed");
}

void concurrent_runs_get_distinct_roots() {
    const policy_fixture fixture;
    mm::run::ExecutionResult first;
    mm::run::ExecutionResult second;
    std::thread a([&] { first = fixture.run({.private_root = true, .scratch = true}, "a"); });
    std::thread b([&] { second = fixture.run({.private_root = true, .scratch = true}, "b"); });
    a.join();
    b.join();
    mm::test::expect(first.stage == mm::run::ExecutionStage::None &&
                         second.stage == mm::run::ExecutionStage::None,
                     "expected both concurrent runs to succeed");
    mm::test::expect(first.private_directories.size() == 1 &&
                         second.private_directories.size() == 1 &&
                         first.private_directories.front() != second.private_directories.front(),
                     "expected each run its own root");
    mm::test::expect(removed(first) && removed(second), "expected both roots removed");
}

void a_host_lane_ignores_the_policy() {
    const auto toolchain = mm::build::default_toolchain();
    const auto result = mm::run::execute(toolchain, false, "true", {}, {.scratch = true});
    mm::test::expect(result.stage == mm::run::ExecutionStage::None &&
                         result.private_directories.empty(),
                     "expected a host program to run without a private directory");
}

const mm::test::case_ cases[] = {
    {"constructs host command", &constructs_a_host_command},
    {"constructs target runner command", &constructs_a_target_runner_command},
    {"constructs option image command", &constructs_an_option_image_command_without_forwarding},
    {"constructs option image template command", &constructs_an_option_image_command_with_template},
    {"executes directly or through runner", &executes_directly_or_through_a_runner},
    {"a default policy grants nothing", &a_default_policy_grants_nothing},
    {"stages fixtures at their project path", &stages_fixtures_at_their_project_path},
    {"a private root alone is empty", &a_private_root_alone_is_empty},
    {"rejects fixtures that escape or are missing", &rejects_fixtures_that_escape_or_are_missing},
    {"refuses a runner that cannot grant", &refuses_a_runner_that_cannot_grant},
    {"reports guest failures and still cleans up", &reports_guest_failures_and_still_cleans_up},
    {"cleans up a directory the guest locked", &cleans_up_a_directory_the_guest_locked},
    {"concurrent runs get distinct roots", &concurrent_runs_get_distinct_roots},
    {"a host lane ignores the policy", &a_host_lane_ignores_the_policy},
};

const mm::test::registrar reg{"mm.run", cases};

}
