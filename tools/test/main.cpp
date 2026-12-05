// modules.cpp test tool
//
// Usage: test [-v|--verbose] [-h|--help] [--host | --target] [--compile-only]
//             <path to a kind:test mm.mdy>
//
// Reads a test manifest, compiles every declared unit in order, links the
// objects directly into one test binary, and either stops for --compile-only
// or executes it directly on the host or through a configured target runner.
// Compilation and linking live in mm.build; execution lives in mm.run. This
// file is the front end. The rules it relies on are specified by
// docs/modules-test.mdy.
//
// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

import mm.app;
import mm.build;
import mm.configure;
import mm.run;

int main(int argc, char** argv) {
    mm::app::Options options("test");
    options.flag("--host");
    options.flag("--target");
    options.flag("--compile-only");
    options.help("test [-v|--verbose] [-h|--help] [--host | --target] [--compile-only] "
                 "<test-manifest>");
    const auto cli = options.parse(argc, argv);
    if (cli == mm::app::Cli::help) return mm::build::exit_ok;
    if (cli != mm::app::Cli::ok) return mm::build::exit_usage;

    if (options.count("--host") > 1 || options.count("--target") > 1 ||
        options.count("--compile-only") > 1) {
        std::cerr << "test: option may be given only once\n";
        return mm::build::exit_usage;
    }
    if (options.seen("--host") && options.seen("--target")) {
        std::cerr << "test: --host and --target are mutually exclusive\n";
        return mm::build::exit_usage;
    }

    const bool verbose = options.verbose();
    const bool compile_only = options.seen("--compile-only");

    // The one tool with no default manifest: a test target must be named.
    if (options.positional().empty()) {
        std::cerr << "usage: test [-v] [--host | --target] [--compile-only] <path to mm.mdy>\n";
        return mm::build::exit_usage;
    }

    auto manifest_path = mm::build::resolve_manifest(options.positional().front());

    // enter_root is false here: the directory this tool needs is not the
    // manifest's own, but the kind:project root found above it below.
    std::filesystem::path manifest_dir;
    if (const auto status = mm::app::open_manifest("test", manifest_path, manifest_dir, false);
        status != mm::app::Cli::ok)
        return status == mm::app::Cli::usage ? mm::build::exit_usage : mm::build::exit_manifest;

    const auto roots = mm::build::resolve_roots(manifest_path);
    if (!roots.ok) {
        std::cerr << "test: cannot resolve root for "
                  << manifest_path.string() << "\n";
        return mm::build::exit_manifest;
    }
    if (roots.external_root) {
        std::cerr << "test: " << manifest_path.string()
                  << ": external root holds no test\n";
        return mm::build::exit_manifest;
    }

    bool ok = false;
    auto target = mm::build::load_test(manifest_path, ok, {.tool = "test", .warn_options = true});
    if (!ok) return mm::build::exit_manifest;

    const auto root = roots.project_root;

    std::error_code ec;
    const auto requested_manifest = std::filesystem::weakly_canonical(manifest_path, ec);
    if (ec) {
        std::cerr << "test: cannot resolve manifest: " << ec.message() << "\n";
        return mm::build::exit_manifest;
    }

    const auto name = target.name;
    const auto units = target.sources.size();
    const auto uses = target.uses.size();
    // What the test declares it needs at run time, kept before the target is
    // moved into the build tree. Applied only to a target guest.
    mm::run::ExecutionPolicy run_policy{
        .project_root = roots.project_root,
        .fixtures = target.fixtures,
        .scratch = target.scratch,
    };

    // TranslationUnit paths are root relative. The project root remains the
    // compiler working directory, while prepare_module_cache maps GCC CMIs to
    // this test's private build directory.
    std::filesystem::current_path(root, ec);
    if (ec) {
        std::cerr << "test: cannot enter project root: " << ec.message() << "\n";
        return mm::build::exit_manifest;
    }

    mm::build::BuildConfiguration configuration;
    if (!mm::build::resolve_configuration(".", verbose, configuration))
        return mm::build::exit_manifest;
    const bool target_lane = options.seen("--target") ||
                             (!options.seen("--host") && configuration.selects_cross());
    const auto* toolchain_ptr = configuration.toolchain_for(target_lane);
    const auto* lane_directory = configuration.build_directory_for(target_lane);
    if (toolchain_ptr == nullptr || lane_directory == nullptr) {
        std::cerr << "test: target lane is not configured\n";
        return mm::build::exit_manifest;
    }
    // A firmware lane compiles without exceptions and RTTI, and mm.test
    // reports a failed expectation by throwing, so a test build turns both
    // back on.
    // Every module of a test is compiled here with these same flags, so the
    // module interfaces agree. The platform is resolved first: a WASI lane
    // needs the standard WebAssembly exception-handling proposal, the
    // unwinder, and a larger stack instead of the generic switches, and these
    // are set before any module cache or provider is compiled.
    const auto* platform = target_lane ? configuration.configured_target_platform()
                                       : &configuration.host_platform();
    auto toolchain = *toolchain_ptr;
    const bool wasi_lane =
        platform != nullptr && platform->system == mm::configure::PlatformSystem::Wasi;
    if (wasi_lane) {
        toolchain.compiler.arguments += ' ';
        toolchain.compiler.arguments += mm::configure::wasi_test_compile_flags();
        toolchain.linker.arguments =
            mm::configure::wasi_test_link_arguments(toolchain.linker.arguments);
    } else if (toolchain.compiler.arguments.find("-fno-exceptions") != std::string::npos) {
        toolchain.compiler.arguments += " -fexceptions -frtti -funwind-tables";
    }
    const auto build_dir = *lane_directory / "tests" / name;

    auto project = mm::build::load_project(".", {.tool = "test", .warn_options = true});
    if (!project.ok) return mm::build::exit_manifest;
    if (!mm::build::check_configuration_staleness(configuration, project, target_lane, "test"))
        return mm::build::exit_manifest;

    mm::build::StructuralProperties properties;
    if (!mm::build::resolve_structural_properties(".", configuration.build, project, properties,
                                                  "test"))
        return mm::build::exit_manifest;

    std::size_t test_node = mm::build::no_target;
    for (std::size_t i = 0; i < project.nodes.size(); ++i) {
        const auto candidate = std::filesystem::weakly_canonical(project.nodes[i].manifest, ec);
        if (ec) {
            std::cerr << "test: cannot resolve manifest: " << ec.message() << "\n";
            return mm::build::exit_manifest;
        }
        if (candidate == requested_manifest) {
            test_node = i;
            break;
        }
    }
    if (test_node == mm::build::no_target || project.nodes[test_node].kind != "test") {
        std::cerr << "test: requested manifest is not a registered test: "
                  << manifest_path.string() << "\n";
        return mm::build::exit_manifest;
    }

    const auto buildable = properties.lane(
        target_lane, configuration.target_has_host_capability());

    // The same shared analysis build uses, resolved from the complete project
    // before this tool builds its own filtered tree below. The two tools differ
    // in how they select roots; they must not differ in how they resolve
    // providers.
    const auto providers = mm::build::platform_providers(project, target_lane, platform, "test");

    const auto test_availability = mm::build::availability(
        project, test_node, buildable[test_node], target_lane, platform, &providers,
        &buildable);
    if (!test_availability.available) {
        std::cerr << "test: " << project.nodes[test_node].manifest.string() << ": "
                  << test_availability.reason << "\n";
        return mm::build::exit_unavailable;
    }
    if (target_lane && !compile_only && !toolchain.runner) {
        std::cerr << "test: target " << toolchain.target
                  << " has no test runner; use --compile-only\n";
        return mm::build::exit_manifest;
    }
    // A test that declares fixture: or scratch: needs a private guest
    // directory; a runner that cannot grant one is refused before compiling,
    // rather than run with the host's view.
    if (target_lane && !compile_only && mm::run::grants_directories(run_policy) &&
        toolchain.runner->directory_arguments.empty()) {
        std::cerr << "test: " << manifest_path.string()
                  << " declares fixture: or scratch:, and runner "
                  << toolchain.runner->invocation << " cannot grant a private directory\n";
        return mm::build::exit_manifest;
    }

    mm::build::Tree tree;
    for (std::size_t i = 0; i < project.nodes.size(); ++i) {
        if ((project.nodes[i].kind == "module" || project.nodes[i].kind == "app") &&
            project.target[i] != mm::build::no_target && buildable[i])
            tree.targets.push_back(std::move(project.targets[project.target[i]]));
    }

    std::cout << "modules.cpp test tool\n";
    std::cout << "  manifest " << manifest_path.string() << "\n";
    std::cout << "  root     " << root.string() << "\n";
    if (!mm::configure::log_configuration({
            .tool = "test",
            .build = mm::build::build_name(configuration.build),
            .compiler_family = mm::build::compiler_family_name(toolchain.family),
            .compiler = toolchain.compiler.invocation,
            .compile_flags = toolchain.compiler.arguments,
            .link_flags = toolchain.linker.arguments,
            .runner = toolchain.runner ? toolchain.runner->invocation : std::string_view{},
            .debugger = toolchain.debugger ? toolchain.debugger->invocation : std::string_view{},
            .target = root / build_dir,
            .verbose = verbose,
        }))
        return mm::build::exit_manifest;
    std::cout << "  units    " << units << "\n";
    std::cout << "  uses     " << uses << "\n\n";

    // The modules a test uses come from the project tree, not from its own
    // manifest: appending the test as a target lets the ordinary use: machinery
    // resolve them transitively, so a test manifest lists only its own units.
    tree.targets.push_back(std::move(target));
    const auto index = tree.targets.size() - 1;

    std::vector<std::size_t> order;
    if (!mm::build::order_from(tree, index, order)) return mm::build::exit_manifest;

    // A selected provider is compiled because this test requires its interface,
    // never as a root of its own.
    std::vector<bool> ordered(tree.targets.size(), false);
    for (const auto position : order) ordered[position] = true;
    for (const auto& interface_module : providers.requirements[test_node]) {
        const auto* binding = providers.binding(interface_module);
        if (binding == nullptr) continue;
        for (std::size_t candidate = 0; candidate < tree.targets.size(); ++candidate) {
            if (tree.targets[candidate].kind != "module" ||
                tree.targets[candidate].module_name != binding->provider_module)
                continue;
            std::vector<std::size_t> provider_order;
            if (!mm::build::order_from(tree, candidate, provider_order))
                return mm::build::exit_manifest;
            for (const auto position : provider_order) {
                if (ordered[position]) continue;
                ordered[position] = true;
                order.push_back(position);
            }
            break;
        }
    }

    const auto test_output_root = root / build_dir;
    mm::build::ArtifactContext context(root, test_output_root,
                                       roots.tools_dir, false);
    if (!context.valid()) {
        std::cerr << "test: refusing to write outside the project: "
                  << test_output_root.string() << "\n";
        return mm::build::exit_manifest;
    }

    std::filesystem::remove_all(build_dir, ec);
    if (ec) {
        std::cerr << "test: cannot clear " << build_dir.string() << ": " << ec.message() << "\n";
        return mm::build::exit_compile;
    }
    if (!mm::build::prepare_module_cache(toolchain, tree, context))
        return mm::build::exit_compile;

    std::cout << "Compile\n";
    for (const auto position : order) {
        auto& built = tree.targets[position];
        if (built.kind != "test")
            std::cout << "  " << built.kind << " " << built.name << "\n";

        std::vector<std::filesystem::path> include_directories;
        if (!mm::build::library_include_directories(
                ".", project.libraries, built, include_directories, "test"))
            return mm::build::exit_manifest;
        if (const int status = mm::build::compile(
                toolchain, built, context, include_directories); status != 0)
            return status;
    }

    auto board = mm::build::platform_unit(platform);
    if (board) {
        std::cout << "  board " << board->name << "\n";
        if (const int status = mm::build::compile(toolchain, *board, context);
            status != 0)
            return status;
    }

    const auto binary = build_dir / name;

    std::map<std::string, std::vector<std::filesystem::path>> library_objects;
    std::cout << "\nLink\n  " << binary.string() << "\n";

    if (!mm::build::can_link_executable(platform, "test", name))
        return mm::build::exit_manifest;
    std::vector<std::string> merged;
    std::vector<std::size_t> reached;
    auto objects = mm::build::augmented_closure(tree, index, providers,
                                                context, &merged, &reached);
    std::vector<std::string> link_inputs;
    for (const auto& provider : merged)
        std::cout << "  platform provider " << provider << "\n";
    if (board) {
        const auto& bo = context.board_objects(board->name);
        objects.insert(objects.end(), bo.begin(), bo.end());
    }
    const bool external_link =
        platform != nullptr &&
        platform->link_ownership == mm::configure::LinkOwnership::External;
    if (const int status = mm::build::library_c_objects(
            ".", project.libraries, tree, reached, toolchain, context, external_link,
            library_objects, objects, "test");
        status != mm::build::exit_ok)
        return status;
    if (external_link) {
        if (const int status = mm::build::external_link(
                project, *platform, toolchain, name, objects, context, binary,
                verbose);
            status != 0)
            return status;
    } else {
        if (!mm::build::library_link_inputs(".", project.libraries, tree, reached,
                                            link_inputs, "test"))
            return mm::build::exit_manifest;
        // The WebAssembly unwinder, after the objects, for mm.test's throw.
        if (wasi_lane) link_inputs.push_back("unwind");
        if (const int status =
                mm::build::link(toolchain, objects, binary, link_inputs,
                                &context);
            status != 0)
            return status;
    }

    if (compile_only) return mm::build::exit_ok;

    std::cout << "\nRun\n\n";

    const auto result = mm::run::execute(toolchain, target_lane, binary, {}, run_policy);
    switch (result.stage) {
    case mm::run::ExecutionStage::None:
        return mm::build::exit_ok;
    case mm::run::ExecutionStage::Run:
        if (result.status >= 0) {
            if (!result.diagnostic.empty())
                std::cerr << "test: " << result.diagnostic << "\n";
            return result.status;
        }
        break;
    case mm::run::ExecutionStage::Command:
    case mm::run::ExecutionStage::Setup:
    case mm::run::ExecutionStage::Cleanup:
        break;
    }
    std::cerr << "test: " << mm::run::stage_name(result.stage) << " failed for "
              << binary.string() << ": " << result.diagnostic << "\n";
    return result.stage == mm::run::ExecutionStage::Command ? mm::build::exit_manifest
                                                            : mm::build::exit_run;
}
