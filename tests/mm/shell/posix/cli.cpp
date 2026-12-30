// Native CLI and child-policy integration in disposable project trees.
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <algorithm>
#include <cerrno>
#include <iterator>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

import mm.shell.full;
import mm.shell.posix;
import mm.test;

namespace {

using mm::test::expect;

struct Result {
    int status = 127;
    std::string standard_output;
    std::string standard_error;
    std::string output;
};

void script(const std::filesystem::path& path,
            std::string_view source, bool executable = true);

[[nodiscard]] Result invoke(const std::filesystem::path& binary,
                            const std::filesystem::path& directory,
                            const std::vector<std::string>& arguments,
                            bool legacy = false,
                            std::string_view extra_path = {},
                            bool isolated_environment = false) {
    int output_pipe[2]{-1, -1};
    int error_pipe[2]{-1, -1};
    if (::pipe(output_pipe) != 0) return {};
    if (::pipe(error_pipe) != 0) {
        (void)::close(output_pipe[0]);
        (void)::close(output_pipe[1]);
        return {};
    }
    std::vector<std::string> environment;
    if (isolated_environment) {
        std::string path = "PATH=";
        if (!extra_path.empty()) {
            path.append(extra_path);
            path.push_back(':');
        }
        path.append("/usr/bin:/bin");
        environment = {path, "HOME=" + directory.string(),
                       "PWD=" + directory.string(), "LC_ALL=C"};
    }
    const auto child = ::fork();
    if (child < 0) {
        (void)::close(output_pipe[0]);
        (void)::close(output_pipe[1]);
        (void)::close(error_pipe[0]);
        (void)::close(error_pipe[1]);
        return {};
    }
    if (child == 0) {
        (void)::close(output_pipe[0]);
        (void)::close(error_pipe[0]);
        (void)::dup2(output_pipe[1], 1);
        (void)::dup2(error_pipe[1], 2);
        (void)::close(output_pipe[1]);
        (void)::close(error_pipe[1]);
        if (::chdir(directory.c_str()) != 0) ::_exit(127);
        if (legacy) {
            (void)::setenv("MM_SHELL_LEGACY", "1", 1);
        } else {
            (void)::unsetenv("MM_SHELL_LEGACY");
        }
        if (!isolated_environment && !extra_path.empty()) {
            const auto* inherited = ::getenv("PATH");
            std::string path{extra_path};
            if (inherited != nullptr) {
                path.push_back(':');
                path.append(inherited);
            }
            (void)::setenv("PATH", path.c_str(), 1);
        }
        std::vector<char*> argv;
        argv.reserve(arguments.size() + 2);
        auto name = binary.string();
        argv.push_back(name.data());
        for (const auto& argument : arguments) {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        if (isolated_environment) {
            std::vector<char*> envp;
            for (auto& entry : environment) {
                envp.push_back(entry.data());
            }
            envp.push_back(nullptr);
            (void)::execve(binary.c_str(), argv.data(), envp.data());
        } else {
            (void)::execv(binary.c_str(), argv.data());
        }
        ::_exit(127);
    }
    (void)::close(output_pipe[1]);
    (void)::close(error_pipe[1]);
    Result result;
    struct pollfd streams[2]{
        {output_pipe[0], POLLIN, 0},
        {error_pipe[0], POLLIN, 0},
    };
    std::size_t open = 2;
    char bytes[1024];
    while (open != 0) {
        if (::poll(streams, 2, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            if (streams[i].fd < 0 ||
                (streams[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
                continue;
            }
            const auto count = ::read(streams[i].fd, bytes,
                                      sizeof(bytes));
            if (count > 0) {
                auto& target = i == 0 ? result.standard_output
                                      : result.standard_error;
                target.append(bytes, static_cast<std::size_t>(count));
            } else if (count == 0 || errno != EINTR) {
                (void)::close(streams[i].fd);
                streams[i].fd = -1;
                --open;
            }
        }
    }
    for (auto& stream : streams) {
        if (stream.fd >= 0) (void)::close(stream.fd);
    }
    result.output = result.standard_output + result.standard_error;
    int raw = 0;
    if (::waitpid(child, &raw, 0) >= 0 && WIFEXITED(raw)) {
        result.status = WEXITSTATUS(raw);
    }
    return result;
}

// What a shell run produced, on standard error, for a check about to fail:
// the expectation alone says only that the output differed.
void show(std::string_view what, const Result& result) {
    std::cerr << what << ": status " << result.status << "\n"
              << "stdout: [" << result.standard_output << "]\n"
              << "stderr: [" << result.standard_error << "]\n";
}

void wrapper_contracts() {
    const auto repository = std::filesystem::current_path();
    const mm::test::scoped_tree installed{"shell_wrappers_installed"};
    const mm::test::scoped_tree missing{"shell_wrappers_missing"};
    std::filesystem::create_directories(installed.root() / "out/bin");
    script(installed.root() / "out/bin/shell",
           "#!/bin/sh\nprintf 'arg:%s\\n' \"$@\"\n");
    struct Wrapper {
        std::string_view name;
        std::string_view banner;
    };
    constexpr Wrapper wrappers[]{
        {"bootstrap", "Run bootstrap\n"},
        {"build", "Run build\n"},
        {"check", "Run check\n"},
        {"clean", "Run clean\n"},
        {"configure", "Run configure\n"},
        {"coverage", "Run coverage\n\n"},
        {"debug", "Debug application\n"},
        {"document", "Run document\n"},
        {"flash", "Flash application\n"},
        {"json", ""},
        {"model", "Run model\n"},
        {"run", "Run application\n"},
        {"sketch", "Run sketch\n"},
        {"test", "Run test\n"},
    };
    for (const auto& wrapper : wrappers) {
        const auto name = std::string(wrapper.name);
        std::filesystem::copy_file(repository / name,
                                   installed.root() / name);
        std::filesystem::copy_file(repository / name,
                                   missing.root() / name);
        script(missing.root() / (name + ".sh"),
               "#!/bin/sh\nprintf 'fallback:%s\\n' \"$@\"\n");
        const auto normal = invoke(
            "/bin/sh", installed.root(),
            {name, "two words", "quote'argument"});
        // External-app launchers pass absolute paths so they work from any cwd.
        const bool absolute_script = name == "build" || name == "clean" ||
            name == "configure" || name == "debug" || name == "flash" ||
            name == "run" || name == "sketch";
        const auto script_path = absolute_script
            ? installed.root() / (name + ".sh")
            : std::filesystem::path(name + ".sh");
        const auto marker = "arg:--run\narg:" + script_path.string() +
            "\narg:--\narg:two words\narg:quote'argument\n";
        expect(normal.status == 0 &&
                   normal.output.find(marker) != std::string::npos &&
                   normal.output.starts_with(wrapper.banner),
               "installed wrapper passes argv directly and keeps banner");
        const auto rollback = invoke(
            "/bin/sh", installed.root(), {name, "value"}, true);
        expect(rollback.status == 0 &&
                   rollback.output.find("arg:--legacy-sh\n") !=
                       std::string::npos,
               "legacy flag is an explicit one-release escape");
        const auto fallback = invoke(
            "/bin/sh", missing.root(), {name, "two words"});
        expect(fallback.status == 0 &&
                   fallback.output.find("fallback:two words\n") !=
                       std::string::npos &&
                   fallback.output.starts_with(wrapper.banner),
               "missing-tool fallback remains usable");
    }
}

void script(const std::filesystem::path& path,
            std::string_view source, bool executable) {
    std::ofstream{path, std::ios::binary} << source;
    if (!executable) return;
    std::filesystem::permissions(
        path, std::filesystem::perms::owner_exec,
        std::filesystem::perm_options::add);
}

[[nodiscard]] std::filesystem::path shell_binary() {
    return std::filesystem::current_path() / "out/bin/shell";
}

void cli_modes_and_exit_codes() {
    const auto binary = shell_binary();
    expect(std::filesystem::exists(binary), "installed shell exists");
    const mm::test::scoped_tree tree{"shell_cli_modes"};
    tree.manifest("", "kind: project\nname: shell_cli_modes\n");
    script(tree.root() / "sample.sh", "#!/bin/sh\necho run \"$1\"\n");
    const auto run = [&](const std::vector<std::string>& args) {
        return invoke(binary, tree.root(), args);
    };

    const auto command = run({"-c", "echo native $((2+3))", "--"});
    const bool command_ok = command.status == 0 && command.output == "native 5\n";
    if (!command_ok) show("-c echo native $((2+3))", command);
    expect(command_ok, "-c runs native arithmetic and output");
    const auto positional = run({"-c", "echo \"$@\"", "--",
                                 "alpha", "beta"});
    expect(positional.status == 0 &&
               positional.output == "alpha beta\n",
           "-c preserves positional values after --");
    const auto no_positionals = run({
        "-c", "set -- \"$@\"; echo $#", "--"});
    expect(no_positionals.status == 0 && no_positionals.output == "0\n",
           "quoted $@ contributes no field without positional arguments");
    const auto substitution = run({
        "-c", "status=0; value=$(exit 64) || status=$?; echo $status",
        "--"});
    const bool substitution_ok =
        substitution.status == 0 && substitution.output == "64\n";
    if (!substitution_ok) show("value=$(exit 64) || status=$?", substitution);
    expect(substitution_ok,
           "assignment-only command keeps substitution exit status");
    // A host environment larger than the default state capacity, as on
    // Windows: substitutions and subshells copy the whole state.
    (void)::setenv("MM_TEST_LARGE", std::string(12000, 'x').c_str(), 1);
    const auto large = run({
        "-c", "value=$(echo sub); (echo \"$value\" shell)", "--"});
    (void)::unsetenv("MM_TEST_LARGE");
    if (large.output != "sub shell\n") show("large environment", large);
    expect(large.status == 0 && large.output == "sub shell\n",
           "substitution and subshell copy a large environment");
    const auto canonical = run({
        "-c", "echo \"$(CDPATH= cd -- . && pwd)\""});
    expect(canonical.status == 0 &&
               canonical.output == tree.root().string() + "\n",
           "cd -- in command substitution publishes canonical pwd");
    const auto files = run({
        "-c", "[ -x sample.sh ] && [ -f sample.sh ] && "
              "[ -d . ] && [ -s sample.sh ] && echo files"});
    expect(files.status == 0 && files.output == "files\n",
           "file predicates consult the host file-service boundary");
    const auto file = run({"--run", "sample.sh", "--", "value"});
    expect(file.status == 0 && file.output == "run value\n",
           "--run executes a project script natively");
    expect(run({"--check", "sample.sh"}).status == 0,
           "--check accepts a valid script");
    expect(run({"--tokens", "sample.sh"}).output.find("word") !=
               std::string::npos,
           "--tokens reports lexical tokens");
    expect(run({"--dump-ast", "sample.sh"}).output.find("program") !=
               std::string::npos,
           "--dump-ast reports syntax nodes");
    expect(run({"--capabilities"}).output.find("scripts") !=
               std::string::npos,
           "--capabilities reports the full profile");
    expect(run({"--commands"}).output.find("echo") !=
               std::string::npos,
           "--commands lists registered builtins");
    const auto embedded = run({"--profile=embedded", "-c",
                               "echo embedded $((6*7))"});
    expect(embedded.status == 0 &&
               embedded.output == "embedded 42\n",
           "embedded mode uses the bounded evaluator");
    expect(run({"-c", "exit 7"}).status == 7,
           "script exit status reaches the caller");
    const auto exported = run({"-e", "SHELL_FIXTURE=kept", "-c",
                               "echo \"$SHELL_FIXTURE\""});
    expect(exported.status == 0 && exported.output == "kept\n",
           "-e initializes an exported variable");
    expect(run({"--run"}).status == 64,
           "missing file is a usage error");
    const auto pipeline = run({
        "-c",
        "awk 'BEGIN {for (i=0; i<100000; ++i) print i}' | wc -l"});
    expect(pipeline.status == 0 &&
               pipeline.output.find("100000") != std::string::npos,
           "a producer larger than pipe capacity runs concurrently");
    const auto legacy = run({"--legacy-sh", "-c", "echo legacy"});
    expect(legacy.status == 0 &&
               legacy.output.find("legacy\n") != std::string::npos &&
               legacy.output.find("deprecated") != std::string::npos,
           "legacy mode is explicit and diagnosed");
}

void native_child_resolution() {
    const auto binary = shell_binary();
    const mm::test::scoped_tree tree{"shell_native_children"};
    const mm::test::scoped_tree outside{"shell_native_outside"};
    tree.manifest("", "kind: project\nname: native_children\n");
    script(tree.root() / "parent.sh",
           "#!/bin/sh\n./child.sh \"$1\"\n");
    script(tree.root() / "child.sh",
           "#!/bin/sh\necho child \"$1\"\n");
    script(tree.root() / "plain.sh", "echo plain\n");
    script(tree.root() / "nonexec.sh",
           "#!/bin/sh\necho hidden\n", false);
    script(tree.root() / "foreign.sh",
           "#!/bin/bash\necho foreign\n");
    script(tree.root() / "status.sh", "#!/bin/sh\nexit 9\n");
    script(tree.root() / "build", "#!/bin/sh\nexit 17\n");
    script(outside.root() / "escape.sh",
           "#!/bin/sh\necho escaped\n");
    std::filesystem::create_symlink(
        outside.root() / "escape.sh", tree.root() / "escape.sh");

    const auto run = [&](std::string_view command) {
        return invoke(binary, tree.root(),
                      {"-c", std::string(command), "--project",
                       (tree.root() / "mm.mdy").string()});
    };
    const auto nested = invoke(binary, tree.root(),
                               {"--run", "parent.sh", "--", "value"});
    const bool nested_ok = nested.status == 0 && nested.output == "child value\n";
    if (!nested_ok) show("--run parent.sh -- value", nested);
    expect(nested_ok, "nested project script preserves arguments");
    const auto plain = run("./plain.sh");
    expect(plain.status == 126 &&
               plain.output.find("plain\n") == std::string::npos,
           "executable text without a shebang never falls to /bin/sh");
    // Only where a file can be non-executable: MSYS2 mounts noacl, and then
    // any file that starts with #! is executable whatever its mode says.
    if (::access((tree.root() / "nonexec.sh").c_str(), X_OK) != 0) {
        expect(run("./nonexec.sh").status == 126,
               "non-executable script is refused");
    }
    expect(run("./foreign.sh").output == "foreign\n",
           "foreign shebang keeps external exec behavior");
    const auto escape = run("./escape.sh");
    expect(escape.status == 126 &&
               escape.output.find("escaped\n") ==
                   std::string::npos,
           "symlink outside project cannot enter native policy");

    mm::shell::posix::HostServices host;
    const auto directory = tree.root().string();
    expect(host.set_native_project_root(directory),
           "host service records the canonical project root");
    const std::string_view arguments[]{"./status.sh"};
    mm::shell::full::ProcessRequest request;
    request.arguments = arguments;
    request.directory = directory;
    auto process = host.process();
    mm::shell::full::Handle child =
        mm::shell::full::invalid_handle;
    expect(process.spawn(process.context, request, child) ==
               mm::shell::full::ServiceStatus::Ok &&
               host.native_scripts_started() == 1,
           "project script enters the native interpreter before exec");
    int status = 0;
    expect(process.wait(process.context, child, status) ==
               mm::shell::full::ServiceStatus::Ok && status == 9,
           "native child exit reaches the process-service caller");
    const std::string_view wrapper[]{"./build"};
    request.arguments = wrapper;
    expect(process.spawn(process.context, request, child) ==
               mm::shell::full::ServiceStatus::Ok &&
               host.native_scripts_started() == 2,
           "registered no-extension wrapper enters native policy");
    expect(process.wait(process.context, child, status) ==
               mm::shell::full::ServiceStatus::Ok && status == 17,
           "registered wrapper returns its native status");
}

void safe_script_differential() {
    if (!std::filesystem::exists("/bin/sh")) return;
    const auto binary = shell_binary();
    const auto repository = std::filesystem::current_path();
    const mm::test::scoped_tree tree{"shell_reference_help"};
    tree.manifest("", "kind: project\nname: reference_help\n");
    std::filesystem::create_directories(tree.root() / "scripts");
    std::filesystem::copy(repository / "scripts/lib", tree.root() / "scripts/lib",
                          std::filesystem::copy_options::recursive);
    constexpr std::string_view names[]{
        "build-aarch64-linux-gnu.sh",
        "build-analog.sh",
        "build-arm-linux-gnueabihf.sh",
        "build-arm-none-eabi.sh",
        "build-audio.sh",
        "build-blink-linux.sh",
        "build-blink-pico.sh",
        "build-board.sh",
        "build-display.sh",
        "build-epaper.sh",
        "build-font.sh",
        "build-gfx.sh",
        "build-gpio-edge.sh",
        "build-linux-smoke.sh",
        "build-linux.sh",
        "build-m68k-linux-external.sh",
        "build-m68k-linux-gnu.sh",
        "build-pico-project.sh",
        "build-pico.sh",
        "build-sdl.sh",
        "build-stdio.sh",
        "build-target.sh",
        "build-x86_64-linux-gnu.sh",
        "configure-pico.sh",
        "release.sh",
    };
    for (const auto name : names) {
        const auto relative = std::string{"scripts/"} +
                              std::string{name};
        std::filesystem::copy_file(repository / relative,
                                   tree.root() / relative);
        const auto reference = invoke("/bin/sh", tree.root(),
                                      {relative, "--help"}, false, {}, true);
        const auto native = invoke(binary, tree.root(),
                                   {"--run", relative, "--", "--help"},
                                   false, {}, true);
        if (native.status != reference.status ||
            native.standard_output != reference.standard_output ||
            native.standard_error != reference.standard_error) {
            std::cerr << relative << " sh=" << reference.status
                      << " native=" << native.status << "\n"
                      << "sh: " << reference.output << "\n"
                      << "native: " << native.output << "\n";
        }
        expect(native.status == reference.status &&
                   native.standard_output == reference.standard_output &&
                   native.standard_error == reference.standard_error,
               "safe tracked script help matches /bin/sh exactly");
    }
}

void fixture_script_differential() {
    if (!std::filesystem::exists("/bin/sh")) return;
    const auto binary = shell_binary();
    const auto repository = std::filesystem::current_path();
    struct Case {
        std::string_view path;
        std::string_view argument;
    };
    constexpr Case cases[]{
        {"bootstrap.sh", ""},
        {"build.sh", ""},
        {"check.sh", ""},
        {"clean.sh", ""},
        {"configure.sh", ""},
        {"debug.sh", ""},
        {"document.sh", "--help"},
        {"flash.sh", ""},
        {"json.sh", ""},
        {"model.sh", ""},
        {"run.sh", ""},
        {"sketch.sh", ""},
        {"test.sh", "--not-supported"},
        {"scripts/build-board.sh", ""},
        {"platforms/pico/install-sdk-tools.sh", ""},
        {"platforms/pico/sdk/pico-sdk/vendor.sh", ""},
    };
    struct Observation {
        Result process;
        std::vector<std::string> files;
    };
    const auto execute = [&](const Case& item, bool native) {
        const mm::test::scoped_tree tree{"shell_reference_fixture"};
        tree.manifest("", "kind: project\nname: reference_fixture\n");
        const auto relative = std::filesystem::path{item.path};
        std::filesystem::create_directories(
            (tree.root() / relative).parent_path());
        std::filesystem::copy_file(repository / relative,
                                   tree.root() / relative);
        if (relative.parent_path() == "scripts") {
            std::filesystem::copy(repository / "scripts/lib",
                                  tree.root() / "scripts/lib",
                                  std::filesystem::copy_options::recursive);
        }
        std::filesystem::create_directories(tree.root() / "out/bin");
        std::filesystem::create_directories(tree.root() / "bin");
        for (const auto tool : {"build", "check", "configure", "debug",
                                "flash", "json", "model", "run",
                                "sketch"}) {
            script(tree.root() / "out/bin" / tool,
                   "#!/bin/sh\n"
                   "{ printf 'program:%s\\n' \"$0\"; "
                   "printf 'cwd:%s\\n' \"$(pwd -P)\"; "
                   "printf 'arg:%s\\n' \"$@\"; "
                   "env | LC_ALL=C sort; } >> fixture.trace\n"
                   "printf 'tool:%s\\n' \"$0\"\n");
        }
        script(tree.root() / "bin/cppcheck", "#!/bin/sh\nexit 0\n");
        script(tree.root() / "bin/c++",
               "#!/bin/sh\n"
               "{ printf 'program:%s\\n' \"$0\"; "
               "printf 'cwd:%s\\n' \"$(pwd -P)\"; "
               "printf 'arg:%s\\n' \"$@\"; "
               "env | LC_ALL=C sort; } >> fixture.trace\n"
               "case \"$1\" in\n"
               "  --version) echo 'c++ fake 15'; exit 0 ;;\n"
               "  -dumpversion) echo 15; exit 0 ;;\n"
               "esac\necho 'fake compiler refused' >&2\nexit 1\n");
        if (relative ==
            "platforms/pico/install-sdk-tools.sh") {
            const auto target = tree.root() /
                "platforms/pico/pico-sdk";
            std::filesystem::create_directories(target);
            std::ofstream{target / "marker"} << "occupied\n";
        }
        if (relative ==
            "platforms/pico/sdk/pico-sdk/vendor.sh") {
            const auto target = tree.root() /
                "platforms/pico/sdk/pico-sdk/upstream";
            std::filesystem::create_directories(target);
            std::ofstream{target / "marker"} << "occupied\n";
        }
        std::vector<std::string> args;
        if (native) {
            args = {"--run", relative.string(), "--"};
        } else {
            args = {relative.string()};
        }
        if (!item.argument.empty()) {
            args.emplace_back(item.argument);
        }
        Observation observed;
        observed.process = invoke(native ? binary :
                                  std::filesystem::path{"/bin/sh"},
                                  tree.root(), args, false,
                                  (tree.root() / "bin").string(), true);
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(tree.root())) {
            const auto path = std::filesystem::relative(
                entry.path(), tree.root()).string();
            if (entry.is_directory()) {
                observed.files.push_back("dir:" + path);
            } else if (entry.is_regular_file()) {
                std::ifstream input{entry.path(), std::ios::binary};
                const std::string contents{
                    std::istreambuf_iterator<char>{input},
                    std::istreambuf_iterator<char>{}};
                observed.files.push_back("file:" + path + "=" +
                                         contents);
            }
        }
        std::sort(observed.files.begin(), observed.files.end());
        return observed;
    };
    for (const auto& item : cases) {
        const auto reference = execute(item, false);
        const auto native = execute(item, true);
        if (reference.process.status != native.process.status ||
            reference.process.standard_output !=
                native.process.standard_output ||
            reference.process.standard_error !=
                native.process.standard_error ||
            reference.files != native.files) {
            std::cerr << item.path << " sh=" << reference.process.status
                      << " native=" << native.process.status << "\n"
                      << "sh: " << reference.process.output << "\n"
                      << "native: " << native.process.output << "\n";
            if (reference.files != native.files) {
                const auto count = std::min(reference.files.size(),
                                            native.files.size());
                for (std::size_t i = 0; i < count; ++i) {
                    if (reference.files[i] == native.files[i]) continue;
                    std::cerr << "sh file: " << reference.files[i] << "\n"
                              << "native file: " << native.files[i]
                              << "\n";
                    break;
                }
                std::cerr << "file counts: " << reference.files.size()
                          << " vs " << native.files.size() << "\n";
            }
        }
        expect(reference.process.status == native.process.status &&
                   reference.process.standard_output ==
                       native.process.standard_output &&
                   reference.process.standard_error ==
                       native.process.standard_error &&
                   reference.files == native.files,
               "isolated tracked script matches /bin/sh and fixture files");
    }
}

void regression_scripts_match_reference() {
    if (!std::filesystem::exists("/bin/sh")) return;
    const auto binary = shell_binary();
    struct Case {
        std::string_view name;
        std::string_view source;
    };
    constexpr Case scripts[]{
        {"pipeline-redirection.sh",
         "printf 'a\\n' | cat -n > one.txt; cat one.txt\n"
         "printf 'b\\n' | cat | cat >> one.txt; cat one.txt\n"
         "printf 'c\\n' | LC_ALL=C tr c C\n"
         "printf 'd\\n' | cat < /dev/null; echo after\n"
         "printf 'e\\n' | cat missing-file 2> err.txt\n"
         "[ -s err.txt ] && echo error-redirected\n"},
        {"compound-redirection.sh",
         "{ echo x; echo y; } > group.txt; cat group.txt\n"
         "( echo sub ) > sub.txt; cat sub.txt\n"
         "printf '1\\n2\\n' > in.txt\n"
         "while read line; do echo \"got $line\"; done < in.txt\n"
         "for i in a b; do echo $i; done > for.txt; cat for.txt\n"
         "if true; then echo yes; else echo no; fi > if.txt; cat if.txt\n"
         "case x in x) echo cx ;; esac > case.txt; cat case.txt\n"
         "{ echo out; echo err >&2; } 2> e.txt > o.txt; cat o.txt e.txt\n"},
        {"exit-trap.sh",
         "on_exit() { echo EXIT; }\n"
         "trap on_exit EXIT\n"
         "x=$(echo inner); y=$( (echo nested) )\n"
         "( echo subshell )\n"
         "echo \"$x $y\"\n"},
        {"dollar-dollar.sh",
         "a=$$\n"
         "[ \"$a\" -gt 1 ] && echo positive\n"
         "b=$(echo $$); c=$( (echo $$) )\n"
         "[ \"$a\" = \"$b\" ] && [ \"$a\" = \"$c\" ] && echo stable\n"
         "echo $(( $$ > 0 ))\n"},
        {"arithmetic.sh",
         "x=4; set -- 5 6; false\n"
         "echo $(( $x + ${x} + $1 + $# + $? + $(echo 3) + ${x:-9} ))\n"
         "echo $(( 5 > 1 )) $(( 1 >= 2 )) $(( 1 < 2 )) $(( 2 <= 2 ))"
         " $(( 3 == 3 )) $(( 3 != 3 ))\n"
         "echo $(( 1 && 0 )) $(( 1 || 0 )) $(( !0 )) $(( ~0 ))"
         " $(( 6 & 3 )) $(( 6 | 3 )) $(( 6 ^ 3 ))\n"
         "echo $(( 1 << 4 )) $(( 256 >> 2 )) $(( 1 ? 7 : 8 ))"
         " $(( 0 ? 7 : 8 )) $(( 2 + 3 << 1 ))\n"},
        {"classes.sh",
         "printf '\\101\\102\\n'\n"
         "for v in a \"$(printf '\\001')\" ' ' Z 9 _ f; do\n"
         "  case \"$v\" in\n"
         "    *[[:cntrl:]]*) printf C ;; [[:upper:]]) printf U ;;\n"
         "    [[:digit:]]) printf D ;; [[:space:]]) printf S ;;\n"
         "    [[:xdigit:]]) printf X ;; [[:alpha:]]) printf A ;;\n"
         "    [[:punct:]]) printf P ;;\n"
         "  esac\n"
         "done\n"
         "echo\n"
         "case b in [![:digit:]]) echo negated ;; esac\n"
         "case a in [[:bogus:]]) echo matched ;; *) echo unknown-class ;; esac\n"},
        {"pipeline-assignment.sh",
         "FOO=1 FOO=2 printenv FOO\n"
         "export FOO=old\n"
         "FOO=1 FOO=2 env | grep '^FOO='\n"
         "printf 'x\\n' | FOO=new printenv FOO\n"
         "printf 'x\\n' | FOO=1 FOO=2 printenv FOO\n"},
        {"redirection-position.sh",
         "printf 'a\\n' | > one.txt cat -n; cat one.txt\n"
         "printf 'e\\n' | cat 2> err.txt missing-file\n"
         "[ -s err.txt ] && echo redirected\n"
         "echo 2>/dev/null hello\n"
         "echo > words.txt hello world; cat words.txt\n"},
        {"pipeline-stderr.sh",
         "printf 'x\\n' | cat missing 2>&1 | cat -n\n"
         "printf 'x\\n' | cat missing 2>&1 > out.txt | cat -n\n"
         "echo \"file: $(cat out.txt)\"\n"},
        {"subshell-exit-trap.sh",
         "on_top() { echo TOP; }\n"
         "trap on_top EXIT\n"
         "( on_sub() { echo SUB; }; trap on_sub EXIT; echo body )\n"
         "echo after\n"},
        {"class-edges.sh",
         "case a in [[:whitespace:]]) echo yes ;; *) echo no ;; esac\n"
         "case : in [[:a]) echo yes ;; *) echo no ;; esac\n"
         "case 'a:]' in [[:a]:]) echo yes ;; *) echo no ;; esac\n"
         "case '[:]' in [[:a]:]) echo yes ;; *) echo no ;; esac\n"
         "case ':x9' in [[:a]*[[:digit:]]) echo yes ;; *) echo no ;; esac\n"
         "case 'b]' in [[:a:b]]) echo yes ;; *) echo no ;; esac\n"
         "case 'a:]' in [[:a:b]]) echo yes ;; *) echo no ;; esac\n"
         "case 5 in [[:alpha:][:digit:]]) echo alnum ;; esac\n"},
        {"heredoc-arithmetic.sh",
         "x=4\n"
         "cat <<EOF\n"
         "$(( $x + 1 )) and $(( x * 2 )) and ${x}\n"
         "EOF\n"},
        {"short-circuit.sh",
         "d=0\n"
         "bad=hello\n"
         "echo $(( d != 0 ? 10 / d : 99 )) $(( 0 && 1 / d )) $(( 1 || 1 / d ))\n"
         "echo $(( 0 && bad )) $(( 1 ? 42 : bad ))\n"
         "echo $(( 0 ? 99999999999999999999999 : 7 ))"
         " $(( 0 ? -99999999999999999999999 : 8 ))"
         " $(( 0 ? 0x99999999999999999999999 : 9 ))\n"
         "set -u\n"
         "echo $(( 0 && nothere )) $(( 1 || nothere ))\n"},
        {"not-found.sh",
         "echo start\n"
         "nosuchcmd\n"
         "echo \"status $?\"\n"
         "printf 'x\\n' | nosuchcmd | cat; echo \"pipeline $?\"\n"
         "printf 'x\\n' | cat |\n"
         "  nosuchcmd2\n"
         "nosuchcmd3 2> err.txt; cat err.txt\n"
         "f() {\n"
         "  nosuchcmd4\n"
         "}\n"
         "f\n"
         "x=$(\n"
         "  nosuchcmd5\n"
         ")\n"},
        {"arithmetic-error.sh",
         "d=0; v=4\n"
         "( echo $(( $v / d )) ); echo \"subshell $?\"\n"
         "x=$(echo $(( 1 / d ))); echo \"substitution $?\"\n"
         "cat <<EOF\n"
         "$(( 1 / d ))\n"
         "EOF\n"
         "echo \"here-document $?\"\n"
         "printf 'x\\n' | X=$(( 1 / d )) cat; echo \"stage $?\"\n"
         "( echo $(( 1 + )) ); ( echo $(( 1 2 )) )\n"
         "echo $(( v / d ))\n"
         "echo never\n"},
        {"umask.sh",
         "umask 027; umask; umask -S\n"
         ": > masked.txt; ls -l masked.txt | cut -c1-10\n"
         "umask 022; (umask 077); umask\n"
         "x=$(umask 077; umask); echo \"$x\"; umask\n"},
    };
    for (const auto& item : scripts) {
        const mm::test::scoped_tree reference_tree{"shell_regression_reference"};
        const mm::test::scoped_tree native_tree{"shell_regression_native"};
        reference_tree.manifest("", "kind: project\nname: regression\n");
        native_tree.manifest("", "kind: project\nname: regression\n");
        const auto name = std::string{item.name};
        script(reference_tree.root() / name, item.source, false);
        script(native_tree.root() / name, item.source, false);
        const auto reference = invoke("/bin/sh", reference_tree.root(), {name},
                                      false, {}, true);
        const auto native = invoke(binary, native_tree.root(),
                                   {"--run", name, "--"}, false, {}, true);
        if (native.status != reference.status ||
            native.standard_output != reference.standard_output ||
            native.standard_error != reference.standard_error) {
            std::cerr << name << " sh=" << reference.status
                      << " native=" << native.status << "\n"
                      << "sh: " << reference.output << "\n"
                      << "native: " << native.output << "\n";
        }
        expect(native.status == reference.status &&
                   native.standard_output == reference.standard_output &&
                   native.standard_error == reference.standard_error,
               "regression script matches /bin/sh exactly");
    }
}

void coverage_script_differential() {
    if (!std::filesystem::exists("/bin/sh")) return;
    const auto binary = shell_binary();
    const auto repository = std::filesystem::current_path();
    const auto prepare = [&](const std::filesystem::path& root) {
        std::filesystem::copy_file(repository / "coverage.sh",
                                   root / "coverage.sh");
        std::filesystem::create_directories(root / "out/bin");
        std::filesystem::create_directories(root / "bin");
        std::ofstream{root / "out/config.mdy"}
            << "host-compile-flags: -std=c++20 -fprofile-instr-generate -fcoverage-mapping\n";
        for (const auto suite : {"alpha", "beta", "skip"}) {
            std::filesystem::create_directories(root / "tests/mm" / suite);
            std::ofstream{root / "tests/mm" / suite / "mm.mdy"}
                << "kind: test\nname: " << suite << "\n";
        }
        script(root / "out/bin/test",
               "#!/bin/sh\n"
               "[ \"$1\" = -v ] && shift\n"
               "case \"$1\" in\n"
               "  *skip*) exit 77 ;;\n"
               "  *alpha*) name=alpha ;;\n"
               "  *beta*) name=beta ;;\n"
               "  *) exit 1 ;;\n"
               "esac\n"
               ": > \"$LLVM_PROFILE_FILE\"\n"
               "mkdir -p \"out-host/tests/$name\"\n"
               "printf '#!/bin/sh\\nexit 0\\n' > \"out-host/tests/$name/$name\"\n"
               "chmod +x \"out-host/tests/$name/$name\"\n");
        script(root / "bin/llvm-profdata-21",
               "#!/bin/sh\n"
               "while [ \"$#\" -gt 0 ]; do\n"
               "  if [ \"$1\" = -o ]; then : > \"$2\"; exit 0; fi\n"
               "  shift\n"
               "done\n"
               "exit 1\n");
        script(root / "bin/llvm-cov-21",
               "#!/bin/sh\n"
               "for last in \"$@\"; do :; done\n"
               "echo 'Filename  Regions  Missed Regions  Cover  Functions  Missed Functions  Executed  Lines  Missed Lines  Cover'\n"
               "echo '----------------------------------------------------------------------------------------------------------'\n"
               "case \"$last\" in\n"
               "  *alpha)\n"
               "    echo 'modules/mm/shared.cpp      4 1 75.00% 2 0 100.00% 10 4 60.00%'\n"
               "    echo 'modules/mm/only_alpha.cpp  2 1 50.00% 1 0 100.00%  5 3 40.00%'\n"
               "    echo 'tests/mm/alpha/t.cpp       2 0 100.00% 1 0 100.00% 20 0 100.00%'\n"
               "    echo 'modules/mm/test/src/t.cpp  2 0 100.00% 1 0 100.00% 30 0 100.00%'\n"
               "    ;;\n"
               "  *beta)\n"
               "    echo 'modules/mm/shared.cpp      4 0 100.00% 2 0 100.00% 10 2 80.00%'\n"
               "    ;;\n"
               "esac\n"
               "echo\n"
               "echo '----------------------------------------------------------------------------------------------------------'\n"
               "echo 'TOTAL                      6 1 83.33% 3 0 100.00% 15 5 66.67%'\n");
    };

    const auto run_pair = [&](const std::vector<std::string>& extra_args,
                              int expected_status) {
        const mm::test::scoped_tree ref_tree{"shell_coverage_ref"};
        const mm::test::scoped_tree nat_tree{"shell_coverage_nat"};
        ref_tree.manifest("", "kind: project\nname: coverage_fixture\n");
        nat_tree.manifest("", "kind: project\nname: coverage_fixture\n");
        prepare(ref_tree.root());
        prepare(nat_tree.root());

        std::vector<std::string> ref_args{"coverage.sh"};
        ref_args.insert(ref_args.end(), extra_args.begin(), extra_args.end());
        std::vector<std::string> nat_args{"--run", "coverage.sh", "--"};
        nat_args.insert(nat_args.end(), extra_args.begin(), extra_args.end());

        const auto reference = invoke("/bin/sh", ref_tree.root(), ref_args,
                                      false, (ref_tree.root() / "bin").string(),
                                      true);
        const auto native = invoke(binary, nat_tree.root(), nat_args, false,
                                   (nat_tree.root() / "bin").string(), true);
        std::ifstream ref_sum{ref_tree.root() / "out-host/coverage/summary.txt",
                              std::ios::binary};
        std::ifstream nat_sum{nat_tree.root() / "out-host/coverage/summary.txt",
                              std::ios::binary};
        const std::string ref_summary{std::istreambuf_iterator<char>{ref_sum},
                                      std::istreambuf_iterator<char>{}};
        const std::string nat_summary{std::istreambuf_iterator<char>{nat_sum},
                                      std::istreambuf_iterator<char>{}};
        if (native.status != expected_status ||
            native.status != reference.status ||
            native.standard_output != reference.standard_output ||
            native.standard_error != reference.standard_error ||
            nat_summary != ref_summary) {
            std::cerr << "coverage.sh sh=" << reference.status
                      << " native=" << native.status << "\n"
                      << "sh out: " << reference.standard_output
                      << "native out: " << native.standard_output
                      << "sh err: " << reference.standard_error
                      << "native err: " << native.standard_error;
        }
        expect(native.status == expected_status &&
                   native.status == reference.status &&
                   native.standard_output == reference.standard_output &&
                   native.standard_error == reference.standard_error &&
                   nat_summary == ref_summary &&
                   nat_summary.find("66.67% (10/15 lines)\nproduction files: 2") !=
                       std::string::npos,
               "coverage.sh matches /bin/sh and computes union coverage in shell");
    };

    run_pair({"--min=66", "tests/mm/alpha/", "tests/mm/beta/mm.mdy",
              "tests/mm/skip/"},
             0);
    run_pair({"--min=67", "tests/mm/alpha/", "tests/mm/beta/"}, 66);
}

const mm::test::case_ cases[]{
    {"native CLI modes and exit codes", &cli_modes_and_exit_codes},
    {"regression scripts match /bin/sh", &regression_scripts_match_reference},
    {"native child resolution", &native_child_resolution},
    {"all root wrapper contracts", &wrapper_contracts},
    {"safe tracked script differential", &safe_script_differential},
    {"isolated tracked script differential",
     &fixture_script_differential},
    {"coverage script differential", &coverage_script_differential},
};

const mm::test::registrar reg{"mm.shell.posix CLI", cases};

}  // namespace
