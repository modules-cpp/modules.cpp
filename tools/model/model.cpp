// modules.cpp model tool
//
// Usage: model [-v|--verbose] [-h|--help] [--configuration] [--tools]
//              [--boards] [<path to mm.mdy>]
//        (default: mm.mdy in the current dir)
//
// Checks the real project against itself, through the models.* abstract
// data model (models/) rather than mm::build's own structures directly:
// mm.model adapts mm::build's and mm::mdy's data onto models::Repository,
// and this front end walks only that abstraction.
//
// Two checks, both structural rather than textual, so neither depends on
// parsing docs/modules.mdy's prose:
//
//   - dependency resolution: every use: entry on a module, app, or test
//     names a module: that some kind:module manifest actually exports.
//     mm::build::order already rejects an unknown module at build time;
//     this re-derives the same fact independently, through the model.
//   - build completeness: every models::Tool's invocation() exists on disk,
//     i.e. the tree that's declared matches what has actually been built.
//     This covers every kind:app manifest's installed out/bin/<name>, plus
//     build0 and build1 (out/build0, out/build1), which mm.model also
//     represents as Tools despite having no kind:app manifest of their own.
//
// Module caches are reported informationally, not as a violation. Bootstrap
// and each output lane own separate caches, and their absence is legitimate
// any time nothing has compiled a module yet.
//
// --configuration additionally reports the project's build configuration
// (models.configuration, via mm::model::default_configuration): the live
// build/compiler/flags/verbose plus the selected platform and fixed locale/shell policy.
// Independent of the manifest tree, so it is reported even when the checks
// above fail to load one.
//
// --tools additionally lists every models::Tool the loaded tree produces:
// name, provenance, invocation(), and the app that declares it, if any.
// Unlike --configuration this needs the tree loaded, so it is reported
// after that succeeds, alongside the two checks rather than independent of
// them.
//
// --boards additionally lists every models::BoardNode from the loaded tree:
// for a derived board, its chain and resolved values with origin annotations
// when not authored locally, and supplying manifests for sequence entries.
//
// All the work lives in mm.model; this file is the front end.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <filesystem>
#include <iostream>
#include <set>
#include <string_view>
#include <vector>

import mm.app;
import mm.build;
import mm.model;
import models.configuration;
import models.platform;
import models.manifest;
import models.tool;
import models.toolchain;

namespace {

// Every use: on a module, app, or test, paired with the node that declared
// it, so a mismatch can be reported against something a reader can find.
struct Dependency {
    std::string_view declarer;
    std::string_view used;
};

std::string_view role_name(models::ToolRole role) {
    switch (role) {
        case models::ToolRole::Compiler: return "compiler";
        case models::ToolRole::Assembler: return "assembler";
        case models::ToolRole::Linker: return "linker";
        case models::ToolRole::Librarian: return "librarian";
        case models::ToolRole::Debugger: return "debugger";
        case models::ToolRole::CCompiler: return "c-compiler";
    }
    return {};
}

void report_toolchain(std::string_view label, const models::Toolchain& toolchain) {
    constexpr models::ToolRole roles[] = {
        models::ToolRole::Compiler, models::ToolRole::Assembler, models::ToolRole::Linker,
        models::ToolRole::Librarian, models::ToolRole::Debugger, models::ToolRole::CCompiler,
    };

    std::cout << "  " << label << " toolchain\n";
    std::cout << "    target " << toolchain.target() << "\n";
    for (const auto role : roles) {
        const auto* program = toolchain.program(role);
        std::cout << "    " << role_name(role) << " "
                  << (program == nullptr ? "unbound" : program->invocation().string())
                  << "  invoked " << (toolchain.invoked(role) ? "yes" : "no") << "\n";
    }
}

void collect_uses(const std::vector<const models::BuildableNode*>& nodes,
                   std::vector<Dependency>& out) {
    for (const auto* node : nodes)
        for (const auto used : node->uses()) out.push_back({node->name(), used});
}

std::string_view responsibility_name(models::PlatformResponsibility r) {
    switch (r) {
        case models::PlatformResponsibility::ResetVector:
            return "reset-vector";
        case models::PlatformResponsibility::InitialStack:
            return "initial-stack";
        case models::PlatformResponsibility::MemoryLayout:
            return "memory-layout";
        case models::PlatformResponsibility::RuntimeInit:
            return "runtime-init";
        case models::PlatformResponsibility::Syscalls:
            return "syscalls";
    }
    return {};
}

void print_scalar(std::string_view key, std::string_view value,
                  models::ValueProvenance prov) {
    std::cout << "    " << key << ": ";
    if (prov.origin == models::ValueOrigin::Absent) {
        std::cout << "(none) [absent]\n";
        return;
    }
    std::cout << value;
    if (prov.origin == models::ValueOrigin::Inherited) {
        std::cout << " [inherited from " << prov.manifest.string() << "]";
    } else if (prov.origin == models::ValueOrigin::SchemaDefault) {
        std::cout << " [schema default]";
    }
    std::cout << "\n";
}

void report_board(const models::BoardNode* board) {
    std::cout << "  " << board->name() << "\n";
    if (board->derives_from() != nullptr) {
        std::cout << "    chain: ";
        const models::BoardNode* curr = board;
        bool first = true;
        while (curr != nullptr) {
            if (!first) std::cout << " -> ";
            std::cout << curr->name();
            first = false;
            curr = curr->derives_from();
        }
        std::cout << "\n";
    }
    print_scalar("sdk", board->sdk(), board->sdk_provenance());
    print_scalar("cpu", board->cpu(), board->cpu_provenance());
    print_scalar("instruction-set", board->instruction_set(),
                 board->instruction_set_provenance());
    print_scalar("float-abi", board->float_abi(),
                 board->float_abi_provenance());
    print_scalar("security-domain", board->security_domain(),
                 board->security_domain_provenance());
    print_scalar("machine", board->machine(), board->machine_provenance());
    print_scalar("linker-script", board->linker_script().string(),
                 board->linker_script_provenance());

    const auto sources = board->source_entries();
    if (!sources.empty()) {
        std::cout << "    sources:\n";
        for (const auto& s : sources) {
            std::cout << "      " << s.path.string() << " [from "
                      << s.manifest.string() << "]\n";
        }
    }

    const auto provides = board->provides_entries();
    if (!provides.empty()) {
        std::cout << "    provides:\n";
        for (const auto& p : provides) {
            std::cout << "      " << responsibility_name(p.responsibility)
                      << " [from " << p.manifest.string() << "]\n";
        }
    }

    const auto platform_providers = board->platform_provider_entries();
    if (!platform_providers.empty()) {
        std::cout << "    platform-providers:\n";
        for (const auto& p : platform_providers) {
            std::cout << "      " << p.binding.interface_module << " -> "
                      << p.binding.provider_module << " [from "
                      << p.manifest.string() << "]\n";
        }
    }

    const auto declared_providers = board->declared_platform_provider_entries();
    if (!declared_providers.empty()) {
        std::cout << "    declared platform-providers:\n";
        for (const auto& p : declared_providers) {
            std::cout << "      " << p.binding.interface_module << " -> "
                      << p.binding.provider_module << " [from "
                      << p.manifest.string() << "]\n";
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    mm::app::Options options("model");
    options.flag("--configuration");
    options.flag("--tools");
    options.flag("--boards");
    options.help("model [-v|--verbose] [-h|--help] [--configuration] "
                 "[--tools] [--boards] [manifest]");
    const auto cli = options.parse(argc, argv);
    if (cli == mm::app::Cli::help) return mm::build::exit_ok;
    if (cli != mm::app::Cli::ok) return mm::build::exit_usage;

    const bool verbose = options.verbose();
    const bool report_configuration = options.seen("--configuration");
    const bool report_tools = options.seen("--tools");
    const bool report_boards = options.seen("--boards");
    auto manifest_path = options.positional().empty()
                             ? std::filesystem::path("mm.mdy")
                             : std::filesystem::path(options.positional().front());
    manifest_path = mm::build::resolve_manifest(manifest_path);

    // enter_root is false: mm::model::Loaded::load enters and leaves the
    // root itself, so this tool must stay where it was invoked.
    std::filesystem::path root;
    if (const auto status = mm::app::open_manifest("model", manifest_path, root, false);
        status != mm::app::Cli::ok)
        return status == mm::app::Cli::usage ? mm::build::exit_usage : mm::build::exit_manifest;

    std::cout << "modules.cpp model tool\n";
    std::cout << "  root " << root.string() << "\n\n";

    if (report_configuration) {
        // Independent of the manifest tree: configuration() needs no loaded
        // tree, so this is reported even if the tree below fails to load.
        const auto configuration = mm::model::configuration(".", verbose);
        if (configuration == nullptr) {
            std::cerr << "model: cannot resolve the project configuration\n";
            return mm::build::exit_manifest;
        }
        std::cout << "Configuration (declared policy, not a measurement of this run)\n";
        std::cout << "  name           " << configuration->name()
                  << (configuration->persisted() ? "  [out/config.mdy]"
                                                 : "  [unconfigured default]")
                  << "\n";
        std::cout << "  selection      "
                  << (configuration->selection() == models::CompilerSelection::Host ? "host"
                                                                                    : "cross")
                  << "\n";
        std::cout << "  build dir      " << configuration->build_directory().generic_string()
                  << "\n";
        std::cout << "  host build dir "
                  << configuration->host_build_directory().generic_string() << "\n";
        std::cout << "  build          "
                  << (configuration->build() == models::Build::Debug ? "debug" : "release")
                  << "\n";
        std::cout << "  family         "
                  << (configuration->compiler_family() == models::CompilerFamily::Gcc
                          ? "gcc"
                          : "clang")
                  << "\n";
        std::cout << "  compiler       " << configuration->compiler()
                  << "  [self hosted build only; bootstrap.sh/build0 use c++ by design]\n";
        std::cout << "  compiler flags " << configuration->compiler_flags() << "\n";
        std::cout << "  linker flags   " << configuration->linker_flags() << "\n";
        std::cout << "  verbose        " << (configuration->verbose() ? "true" : "false") << "\n";
        const auto* selected_platform = configuration->target_platform();
        const auto& platform = selected_platform != nullptr ? *selected_platform
                                                             : configuration->host_platform();
        std::string_view platform_name = "unknown";
        switch (platform.system()) {
            case models::PlatformSystem::Posix: platform_name = "POSIX"; break;
            case models::PlatformSystem::Linux: platform_name = "linux"; break;
            case models::PlatformSystem::BareMetal: platform_name = "bare-metal"; break;
            case models::PlatformSystem::Wasi: platform_name = "wasi"; break;
            case models::PlatformSystem::Unknown: break;
        }
        std::cout << "  platform       " << platform_name << "\n";
        std::cout << "  link ownership "
                  << (platform.link_ownership() == models::LinkOwnership::External ? "external" : "project")
                  << "\n";
        std::cout << "  locale         " << configuration->locale()
                  << "  [declared, not enforced: no setlocale/LC_ALL/LANG]\n";
        std::cout << "  shell          " << configuration->shell() << "\n\n";
        report_toolchain("host", configuration->host_toolchain());
        if (const auto* target = configuration->target_toolchain(); target != nullptr)
            report_toolchain("target", *target);
        std::cout << "\n";
    }

    bool ok = false;
    auto loaded = mm::model::Loaded::load(root, ok);
    if (!ok) {
        std::cerr << "model: failed to load the manifest tree\n";
        return mm::build::exit_manifest;
    }

    const auto& repository = loaded.repository();
    const auto modules = repository.modules();
    const auto apps = repository.apps();
    const auto tests = repository.tests();
    const auto libraries = repository.libraries();
    const auto boards = repository.boards();

    if (!libraries.empty()) {
        std::cout << "Libraries\n";
        for (const auto* library : libraries)
            std::cout << "  " << library->name() << " checkout "
                      << (library->checkout_present() ? "present" : "absent")
                      << "\n";
        std::cout << "\n";
    }

    std::vector<const models::BoardNode*> boards_to_report;
    for (const auto* b : boards) {
        if (report_boards || b->derives_from() != nullptr)
            boards_to_report.push_back(b);
    }
    if (!boards_to_report.empty()) {
        std::cout << (report_boards ? "Boards\n" : "Derived boards\n");
        for (const auto* board : boards_to_report) {
            report_board(board);
        }
        std::cout << "\n";
    }

    if (report_tools) {
        const auto tools_list = loaded.tools();
        std::cout << "Tools\n";
        for (const auto* tool : tools_list) {
            std::cout << "  " << tool->name() << "\n";
            std::cout << "    provenance  "
                      << (tool->provenance() == models::Provenance::BuiltIn
                              ? "BuiltIn"
                              : "ThirdParty")
                      << "\n";
            std::cout << "    invocation  " << tool->invocation().string()
                      << "\n";
            std::cout << "    declared by "
                      << (tool->declared_by() != nullptr
                              ? tool->declared_by()->name()
                              : "(none)")
                      << "\n";
        }
        std::cout << "\n";
    }

    if (verbose) {
        std::cout << "  modules " << modules.size() << "\n";
        std::cout << "  apps    " << apps.size() << "\n";
        std::cout << "  tests     " << tests.size() << "\n";
        std::cout << "  libraries " << libraries.size() << "\n";
        std::cout << "  boards    " << boards.size() << "\n\n";
    }

    std::set<std::string_view> known_modules;
    for (const auto* node : modules) known_modules.insert(node->exported_module_name());

    std::vector<const models::BuildableNode*> buildable;
    for (const auto* node : modules) buildable.push_back(node);
    for (const auto* node : apps) buildable.push_back(node);
    for (const auto* node : tests) buildable.push_back(node);

    std::vector<Dependency> dependencies;
    collect_uses(buildable, dependencies);

    int violations = 0;

    std::cout << "Dependency resolution\n";
    for (const auto& dependency : dependencies) {
        if (known_modules.contains(dependency.used)) continue;
        std::cout << "  FAIL " << dependency.declarer << " uses: " << dependency.used
                  << " (no module exports this name)\n";
        ++violations;
    }
    if (violations == 0) std::cout << "  ok: " << dependencies.size() << " use: entries resolved\n";

    std::cout << "\nBuild completeness\n";
    const auto tools = loaded.tools();
    int missing = 0;
    int checked = 0;
    for (const auto* tool : tools) {
        // ThirdParty tools such as c++ or cppcheck are resolved from $PATH,
        // not a root relative path: invocation() is a bare command name for
        // them, and checking it against root would always fail.
        if (tool->provenance() != models::Provenance::BuiltIn) continue;
        // out/bin contains host-installed applications only. A target-only
        // app is a modeled Tool, but its absence from the host installation
        // is a capability fact rather than an incomplete build.
        if (tool->declared_by() != nullptr && !tool->declared_by()->buildable_host()) continue;
        ++checked;

        const auto binary = root / tool->invocation();
        if (std::filesystem::exists(binary)) continue;
        std::cout << "  FAIL " << tool->name() << " has no installed binary at "
                  << binary.string() << "\n";
        ++missing;
    }
    if (missing == 0)
        std::cout << "  ok: " << checked << " tool(s) exist at their declared invocation()\n";
    violations += missing;

    // Informational, not a violation: unlike a Tool's invocation(), nothing
    // declares these compiler side effects. Resolve the configuration even
    // without --configuration so the active and host lane caches are named.
    std::cout << "\nModule caches\n";
    std::set<std::filesystem::path> module_caches = {
        root / "out/bootstrap-bmi",
    };
    if (const auto configuration = mm::model::configuration(root, false);
        configuration != nullptr) {
        module_caches.insert(root / configuration->build_directory() / "bmi");
        module_caches.insert(root / configuration->host_build_directory() / "bmi");
    }
    bool cache_present = false;
    for (const auto& cache : module_caches) {
        if (!std::filesystem::exists(cache)) continue;
        std::cout << "  present: " << cache.string() << "\n";
        cache_present = true;
    }
    if (!cache_present)
        std::cout << "  absent (nothing has compiled a module yet)\n";

    std::cout << "\n";
    if (violations == 0) {
        std::cout << "model: no violations found\n";
        return mm::build::exit_ok;
    }

    std::cout << "model: " << violations << " violation(s) found\n";
    return 1;
}
