// WASI target recognition, flags, runner profile, and configuration round trip.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

import mm.build;
import mm.configure;
import mm.test;

namespace {

using mm::test::expect;
using mm::configure::PlatformSystem;
using mm::configure::PlatformRuntime;

void recognizes_the_supported_wasi_targets() {
    using mm::configure::normalized_target;
    using mm::configure::same_target;
    using mm::configure::target_system;
    expect(normalized_target("wasm32-unknown-wasip1") == "wasm32-wasip1" &&
               normalized_target("wasm32-unknown-wasip2") == "wasm32-wasip2",
           "the SDK drivers' vendor-qualified triples normalize to the public names");
    expect(same_target("wasm32-unknown-wasip1", "wasm32-wasip1"),
           "a driver triple and the public name name one target");
    expect(target_system("wasm32-wasip1") == PlatformSystem::Wasi &&
               target_system("wasm32-wasip2") == PlatformSystem::Wasi &&
               target_system("wasm32-unknown-wasip1") == PlatformSystem::Wasi,
           "Preview 1 and Preview 2 are WASI targets");
    expect(!target_system("wasm32-wasip3") && !target_system("wasm32-wasip1-threads") &&
               !target_system("wasm32-wasi") && !target_system("wasm32-unknown-wasip3"),
           "Preview 3, threads, and the retired unqualified name are not supported");
    // Existing normalization is unchanged: only wasm32's three-field triple
    // loses its vendor field.
    expect(normalized_target("riscv32-unknown-elf") == "riscv32-unknown-elf",
           "another three-field triple keeps its vendor field");
    expect(normalized_target("aarch64-unknown-linux-gnu") == "aarch64-linux-gnu" &&
               normalized_target("arm-none-eabi") == "arm-none-eabi",
           "four-field and bare-metal triples normalize as before");
    expect(target_system("aarch64-linux-gnu") == PlatformSystem::Linux &&
               target_system("arm-none-eabi") == PlatformSystem::BareMetal,
           "Linux and bare-metal targets are recognized as before");
}

void hosted_systems_and_names() {
    using mm::configure::hosted_system;
    expect(hosted_system(PlatformSystem::Linux) && hosted_system(PlatformSystem::Wasi),
           "Linux and WASI are hosted");
    expect(!hosted_system(PlatformSystem::BareMetal) && !hosted_system(PlatformSystem::Posix),
           "bare metal and the host's POSIX record are not");
    expect(mm::configure::platform_system_name(PlatformSystem::Wasi) == "wasi" &&
               mm::configure::platform_runtime_name(PlatformRuntime::WasiLibc) == "wasi-libc",
           "the persisted names");
}

void wasi_flags() {
    using mm::configure::wasi_compile_flags;
    using mm::configure::wasi_link_flags;
    expect(wasi_compile_flags(PlatformSystem::Wasi) ==
               "-mcpu=lime1 -fno-exceptions -fno-rtti -fno-fast-math -ffp-contract=off",
           "a WASI production build pins lime1 and the profile's floating rules");
    expect(wasi_link_flags(PlatformSystem::Wasi) ==
               "--no-wasm-opt -Wl,--stack-first,-z,stack-size=65536",
           "a WASI production link runs no wasm-opt and places a 64 KiB stack first");
    expect(wasi_compile_flags(PlatformSystem::Linux).empty() &&
               wasi_link_flags(PlatformSystem::BareMetal).empty(),
           "no other system gets them");
    expect(mm::configure::firmware_compile_flags(PlatformSystem::Wasi).empty(),
           "WASI is not a firmware lane");

    const auto test_link = mm::configure::wasi_test_link_arguments(
        "-std=c++20 -g --target=wasm32-wasip1 --no-wasm-opt "
        "-Wl,--stack-first,-z,stack-size=65536");
    expect(test_link == "-std=c++20 -g --target=wasm32-wasip1 --no-wasm-opt -fwasm-exceptions "
                        "-Wl,--stack-first,-z,stack-size=1048576",
           "a test link replaces the production stack with the test stack");
    expect(test_link.find("stack-size=65536") == std::string::npos,
           "one effective stack size per link");
    expect(mm::configure::wasi_test_compile_flags() ==
               "-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -fexceptions -frtti",
           "a test build uses the standard exception-handling proposal");
}

void wasmtime_runner_profile() {
    mm::configure::PlatformSettings wasi;
    wasi.system = PlatformSystem::Wasi;
    const auto runner = mm::configure::runner_profile("wasmtime", "wasm32-wasip1", &wasi);
    expect(runner && runner->invocation == "wasmtime" && runner->prefix_arguments.size() == 1 &&
               runner->prefix_arguments.front() == "run" &&
               runner->image == mm::configure::RunnerImage::Positional &&
               runner->forwards_arguments && runner->suffix_arguments.empty(),
           "wasmtime runs a positional image with no grant and forwards guest arguments");
    expect(runner && runner->directory_arguments.size() == 2 &&
               runner->directory_arguments[0] == "--dir" &&
               runner->directory_arguments[1] == "{host}::{guest}",
           "wasmtime grants a directory only when a run asks for one, with --dir");
    for (const auto& argument : runner ? runner->prefix_arguments : std::vector<std::string>{})
        expect(argument.find("env") == std::string::npos,
               "no host environment is passed to the guest");
    expect(mm::configure::directory_template_complete({"--dir", "{host}::{guest}"}) &&
               !mm::configure::directory_template_complete({"--dir", "{host}"}) &&
               !mm::configure::directory_template_complete({}),
           "a grant template must name both ends");
    expect(!mm::configure::runner_profile("native", "wasm32-wasip1", &wasi),
           "the native runner refuses a WASI platform");
    mm::configure::PlatformSettings linux;
    linux.system = PlatformSystem::Linux;
    expect(!mm::configure::runner_profile("wasmtime", "aarch64-linux-gnu", &linux),
           "wasmtime refuses a non-WASI platform");
}

void wasi_configuration_round_trips() {
    const mm::test::scoped_tree tree{"configure_wasi_round_trip"};
    {
        std::filesystem::create_directories(tree.root() / "platforms/wasi/wasi-p1");
        std::ofstream(tree.root() / "platforms/wasi/wasi-p1/mm.mdy")
            << "---\nmm: 1.2\nkind: sdk\nname: wasi-p1\n---\n";
    }
    mm::configure::Settings settings;
    settings.host = {mm::configure::CompilerFamily::Gcc, "g++", "host", "POSIX",
                     "-std=c++20", "-std=c++20"};
    settings.name = "wasm32-wasip1-debug";
    settings.configuration_2 = true;
    settings.target_compiler = mm::configure::CompilerSelection::Cross;
    settings.target_build_directory = "out-target-wasm32-wasip1";
    settings.cross = mm::configure::CompilerSettings{
        mm::configure::CompilerFamily::Clang,
        "wasm32-wasip1-clang++",
        "wasm32-wasip1",
        "POSIX",
        "-std=c++20 -Werror -O0 -g --target=wasm32-wasip1 "
        "-mcpu=lime1 -fno-exceptions -fno-rtti -fno-fast-math -ffp-contract=off",
        "-std=c++20 -g --target=wasm32-wasip1 --no-wasm-opt "
        "-Wl,--stack-first,-z,stack-size=65536",
        "wasm32-wasip1-clang",
    };
    mm::configure::PlatformSettings platform;
    platform.target = "wasm32-wasip1";
    platform.system = PlatformSystem::Wasi;
    platform.runtime = PlatformRuntime::WasiLibc;
    platform.sdk = "wasi-p1";
    platform.sdk_manifest = "platforms/wasi/wasi-p1/mm.mdy";
    platform.sdk_family = mm::configure::CompilerFamily::Clang;
    settings.cross_platform = platform;
    settings.cross_runner = mm::configure::runner_profile("wasmtime", "wasm32-wasip1", &platform);

    expect(mm::configure::write_configuration(tree.root(), settings),
           "a WASI configuration writes");

    mm::build::BuildConfiguration configuration;
    expect(mm::build::load_configuration(tree.root() / "out/config.mdy", false, configuration),
           "a WASI configuration reloads");
    const auto* reloaded = configuration.configured_target_platform();
    const auto* toolchain = configuration.cross_toolchain();
    expect(reloaded != nullptr && reloaded->system == PlatformSystem::Wasi &&
               reloaded->runtime == PlatformRuntime::WasiLibc && reloaded->sdk &&
               *reloaded->sdk == "wasi-p1" && !reloaded->models_responsibilities,
           "the platform reloads as a hosted WASI platform");
    expect(toolchain != nullptr && toolchain->target == "wasm32-wasip1" &&
               toolchain->runner && toolchain->runner->invocation == "wasmtime" &&
               toolchain->runner->forwards_arguments &&
               toolchain->runner->directory_arguments ==
                   std::vector<std::string>{"--dir", "{host}::{guest}"} &&
               toolchain->c_compiler.invocation == "wasm32-wasip1-clang",
           "the toolchain, runner, and paired C driver reload");
    expect(configuration.cross_build_directory() &&
               *configuration.cross_build_directory() == "out-target-wasm32-wasip1",
           "the lane keeps its own output tree");
}

const mm::test::case_ cases[] = {
    {"recognizes the supported WASI targets", &recognizes_the_supported_wasi_targets},
    {"hosted systems and names", &hosted_systems_and_names},
    {"WASI flags", &wasi_flags},
    {"wasmtime runner profile", &wasmtime_runner_profile},
    {"WASI configuration round trips", &wasi_configuration_round_trips},
};

const mm::test::registrar reg{"mm.configure wasi", cases};

}  // namespace
