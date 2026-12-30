// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module mm.shell.full;

import :execute;
import :function;
import :interpret;
import :parse;
import :service;
import :state;
import :syntax;
import :trap;
import :word;
import mm.shell;

namespace mm::shell::full {
namespace {

[[nodiscard]] bool assignment_word(std::string_view word) {
    const auto equal = word.find('=');
    if (equal == std::string_view::npos || equal == 0) return false;
    const auto name = word.substr(0, equal);
    const auto first = name.front();
    if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') ||
          first == '_')) {
        return false;
    }
    for (const char c : name.substr(1)) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_') {
            continue;
        }
        return false;
    }
    return true;
}

[[nodiscard]] bool keeps_assignments(std::string_view name) {
    // POSIX: a special builtin and a function keep a prefix assignment; a
    // regular builtin and an external do not.
    return name == ":" || name == "break" || name == "continue" ||
           name == "exit" || name == "return" || name == "set" ||
           name == "shift" || name == "export" || name == "trap" ||
           name == "exec";
}

[[nodiscard]] bool parse_count(std::string_view text, std::size_t& out) {
    if (text.empty()) return false;
    out = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + static_cast<std::size_t>(c - '0');
    }
    return true;
}

void set_environment_entry(std::vector<std::string>& environment,
                           std::string entry) {
    const auto equal = entry.find('=');
    if (equal == std::string::npos) {
        environment.push_back(std::move(entry));
        return;
    }
    const auto prefix = std::string_view{entry}.substr(0, equal + 1);
    for (auto& existing : environment) {
        if (existing.compare(0, prefix.size(), prefix) == 0) {
            existing = std::move(entry);
            return;
        }
    }
    environment.push_back(std::move(entry));
}

[[nodiscard]] int evaluate_test(std::span<const std::string> operands,
                                bool& usage, FileService files,
                                std::string_view directory,
                                ServiceStatus& service) {
    usage = false;
    if (operands.empty()) return 1;
    if (operands[0] == "!") {
        const auto inner = evaluate_test(operands.subspan(1), usage,
                                         files, directory, service);
        return usage ? 2 : (inner == 0 ? 1 : 0);
    }
    if (operands.size() == 1) return operands[0].empty() ? 1 : 0;
    if (operands.size() == 2) {
        if (operands[0] == "-n") return operands[1].empty() ? 1 : 0;
        if (operands[0] == "-z") return operands[1].empty() ? 0 : 1;
        auto predicate = FilePredicate::Exists;
        const auto& op = operands[0];
        if (op == "-e") predicate = FilePredicate::Exists;
        else if (op == "-f") predicate = FilePredicate::Regular;
        else if (op == "-d") predicate = FilePredicate::Directory;
        else if (op == "-r") predicate = FilePredicate::Readable;
        else if (op == "-w") predicate = FilePredicate::Writable;
        else if (op == "-x") predicate = FilePredicate::Executable;
        else if (op == "-s") predicate = FilePredicate::Nonempty;
        else if (op == "-L" || op == "-h") {
            predicate = FilePredicate::SymbolicLink;
        } else {
            usage = true;
            return 2;
        }
        if (files.test == nullptr) {
            service = ServiceStatus::Invalid;
            return 1;
        }
        std::string path = operands[1];
        if (!path.empty() && path.front() != '/' &&
            !directory.empty()) {
            path = std::string{directory} + "/" + path;
        }
        bool answer = false;
        service = files.test(files.context, path, predicate, answer);
        return service == ServiceStatus::Ok && answer ? 0 : 1;
    }
    if (operands.size() == 3) {
        const auto& op = operands[1];
        if (op == "=") return operands[0] == operands[2] ? 0 : 1;
        if (op == "!=") return operands[0] != operands[2] ? 0 : 1;
        auto numeric = NumericOperator::Eq;
        if (op == "-eq") numeric = NumericOperator::Eq;
        else if (op == "-ne") numeric = NumericOperator::Ne;
        else if (op == "-lt") numeric = NumericOperator::Lt;
        else if (op == "-le") numeric = NumericOperator::Le;
        else if (op == "-gt") numeric = NumericOperator::Gt;
        else if (op == "-ge") numeric = NumericOperator::Ge;
        else {
            usage = true;
            return 2;
        }
        const auto compared = numeric_test(numeric, operands[0],
                                           operands[2]);
        if (compared.status != ArithmeticStatus::Ok) {
            usage = true;
            return 2;
        }
        return compared.value ? 0 : 1;
    }
    usage = true;
    return 2;
}

[[nodiscard]] std::string format_printf(
    std::string_view format, std::span<const std::string> operands,
    bool& unsupported) {
    unsupported = false;
    std::string out;
    std::size_t next = 0;
    for (;;) {
        const auto consumed = next;
        for (std::size_t i = 0; i < format.size(); ++i) {
            if (format[i] == '\\' && i + 1 < format.size()) {
                ++i;
                if (format[i] >= '0' && format[i] <= '7') {
                    unsigned int value = 0;
                    std::size_t digits = 0;
                    while (digits < 3 && i < format.size() &&
                           format[i] >= '0' && format[i] <= '7') {
                        value = value * 8u + static_cast<unsigned int>(format[i] - '0');
                        ++i;
                        ++digits;
                    }
                    --i;
                    out.push_back(static_cast<char>(value & 0xffu));
                    continue;
                }
                switch (format[i]) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    case 'a': out.push_back('\a'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'v': out.push_back('\v'); break;
                    case '\\': out.push_back('\\'); break;
                    default:
                        out.push_back('\\');
                        out.push_back(format[i]);
                        break;
                }
                continue;
            }
            if (format[i] == '%' && i + 1 < format.size()) {
                ++i;
                if (format[i] == '%') {
                    out.push_back('%');
                    continue;
                }
                if (format[i] != 's') {
                    unsupported = true;
                    return out;
                }
                if (next < operands.size()) out.append(operands[next++]);
                continue;
            }
            out.push_back(format[i]);
        }
        if (next >= operands.size() || next == consumed) return out;
    }
}

}  // namespace

Interpreter::Step Interpreter::run_simple(const FullScript& script,
                                          std::size_t node, bool tested) {
    (void)tested;
    const auto& simple = script.nodes[node];
    Step failure;
    Command command;
    command.streams = streams_;
    if (simple.first_token < script.tokens.size()) {
        command.line = script.line(script.tokens[simple.first_token].source.offset);
        current_line_ = command.line;
    }

    // Only redirections are children; half-open [first_token, last_token) spans
    // mark tokens owned by a redirection rather than command words.
    std::vector<std::size_t> words;
    for (auto token = simple.first_token;
         token <= simple.last_token && token < script.tokens.size();
         ++token) {
        if (script.tokens[token].kind != TokenKind::Word) continue;
        auto redirected = false;
        for (const auto child : simple.children) {
            const auto& part = script.nodes[child.node];
            if (part.kind != NodeKind::Redirection) continue;
            if (token >= part.first_token && token < part.last_token) {
                redirected = true;
                break;
            }
        }
        if (!redirected) words.push_back(token);
    }

    std::vector<std::string> names;
    std::vector<std::string> values;
    last_substitution_ = 0;
    std::size_t index = 0;
    for (; index < words.size(); ++index) {
        const auto spelling = script.text(script.tokens[words[index]].source);
        if (!assignment_word(spelling)) break;
        const auto equal = spelling.find('=');
        const Substituter substituter{this, &Interpreter::substitute};
        const auto expanded = expand_word_full(
            spelling.substr(equal + 1), state_.core(),
            {false, false, state_.directory()}, services_.file, substituter);
        if (!expanded.ok() && !expanded.arithmetic.empty()) {
            return arithmetic_failure(command.line, expanded.arithmetic);
        }
        if (!expanded.ok()) {
            failure.status = 1;
            failure.service = expanded.service;
            failure.diagnostic = {ParseStatus::Malformed, 0,
                                  "assignment value"};
            return failure;
        }
        names.emplace_back(spelling.substr(0, equal));
        values.push_back(expanded.fields.empty() ? std::string{}
                                                : expanded.fields[0]);
        last_substitution_ = expanded.substitution_status;
    }

    for (; index < words.size(); ++index) {
        if (!expand_fields(script, words[index], true, true,
                           command.arguments, failure)) {
            return failure;
        }
    }

    if (!apply_redirections(script, node, command, failure)) {
        release(command);
        // A failed here-document body expansion fails only the command (status 2).
        if (command.here_document_failed && failure.flow == Flow::Exit) {
            failure.flow = Flow::Normal;
        }
        return failure;
    }

    if (command.arguments.empty()) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (state_.core().assign(names[i], values[i]).ok()) continue;
            release(command);
            failure.status = 1;
            failure.diagnostic = {ParseStatus::Malformed, 0,
                                  "variable capacity"};
            return failure;
        }
        release(command);
        Step step;
        step.status = last_substitution_;
        state_.core().last_status = step.status;
        if (state_.core().errexit && step.status != 0 &&
            tested_ == 0) {
            step.flow = Flow::Exit;
        }
        return step;
    }

    const auto& name = command.arguments[0];
    const auto* function = functions_.find(name);
    const auto persist = keeps_assignments(name) || function != nullptr;

    std::vector<std::string> saved;
    std::vector<bool> had;
    if (!persist) {
        for (const auto& entry : names) {
            const auto previous = state_.core().lookup(entry);
            had.push_back(previous.found);
            saved.emplace_back(previous.value);
        }
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (state_.core().assign(names[i], values[i]).ok()) continue;
        release(command);
        failure.status = 1;
        failure.diagnostic = {ParseStatus::Malformed, 0,
                              "variable capacity"};
        return failure;
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        command.assignments.push_back(names[i] + "=" + values[i]);
    }

    Step step;
    auto handled = false;
    if (function != nullptr) {
        const auto body = functions_.body(name);
        step = body == nullptr
                   ? Step{.status = 1}
                   : call(*body, command);
    } else {
        step = builtin(command, handled);
        if (!handled) step = external(command);
    }

    if (!persist) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            // Core variables have no unset state, so previously absent names revert to empty.
            (void)state_.core().assign(names[i], had[i] ? saved[i]
                                                        : std::string{});
        }
    }
    release(command);
    state_.core().last_status = step.status;
    if (step.flow == Flow::Normal && state_.core().errexit &&
        step.status != 0 && tested_ == 0) {
        step.flow = Flow::Exit;
    }
    return step;
}

// The first stage runs in an isolated native child, so it cannot fill a pipe
// before its reader has been started. Later stages are external programs.
Interpreter::Step Interpreter::run_pipeline_node(const FullScript& script,
                                                 std::size_t node,
                                                 bool tested) {
    (void)tested;
    const auto& children = script.nodes[node].children;
    if (children.empty()) {
        return {.status = 2,
                .diagnostic = {ParseStatus::Malformed, 0, "empty pipeline"}};
    }
    if (children.size() == 1) {
        return run_node(script, children[0].node);
    }
    if (services_.io.pipe == nullptr) {
        return {.status = 1, .service = ServiceStatus::Invalid};
    }

    const auto& first = script.nodes[children[0].node];
    if (first.first_token >= script.tokens.size() ||
        first.last_token >= script.tokens.size()) {
        return {.status = 2,
                .diagnostic = {ParseStatus::Malformed, 0,
                               "invalid pipeline stage"}};
    }
    const auto begin = script.tokens[first.first_token].source.offset;
    const auto end = script.tokens[first.last_token].source.offset;
    if (end <= begin || end > script.source.size()) {
        return {.status = 2,
                .diagnostic = {ParseStatus::Malformed, begin,
                               "empty pipeline stage"}};
    }
    const std::string_view first_source{
        script.source.data() + begin, end - begin};

    std::vector<std::string> environment;
    state_.environment(environment);
    std::vector<std::vector<std::string>> arguments;
    std::vector<std::vector<std::string>> environments;
    std::vector<Command> commands(children.size());
    std::vector<bool> not_run(children.size(), false);
    arguments.push_back({"pipeline"});
    environments.push_back(environment);
    Step failure;
    for (std::size_t i = 1; i < children.size(); ++i) {
        const auto stage_node = children[i].node;
        const auto& stage = script.nodes[stage_node];
        if (stage.kind != NodeKind::Simple) {
            release(commands);
            return {.status = 2,
                    .diagnostic = {ParseStatus::Unsupported, 0,
                                   "only a simple command may follow a pipe"}};
        }
        auto& command = commands[i];
        command.streams.input = invalid_handle;
        command.streams.output =
            i + 1 == children.size() ? streams_.output : invalid_handle;
        command.streams.error = streams_.error;

        std::vector<std::size_t> words;
        for (auto token = stage.first_token;
             token <= stage.last_token && token < script.tokens.size();
             ++token) {
            if (script.tokens[token].kind != TokenKind::Word) continue;
            auto redirected = false;
            for (const auto child : stage.children) {
                const auto& part = script.nodes[child.node];
                if (part.kind != NodeKind::Redirection) continue;
                if (token >= part.first_token && token < part.last_token) {
                    redirected = true;
                    break;
                }
            }
            if (!redirected) words.push_back(token);
        }

        auto stage_environment = environment;
        auto stage_failed = false;
        std::size_t index = 0;
        for (; index < words.size(); ++index) {
            const auto spelling =
                script.text(script.tokens[words[index]].source);
            if (!assignment_word(spelling)) break;
            const auto equal = spelling.find('=');
            const Substituter substituter{this, &Interpreter::substitute};
            const auto expanded = expand_word_full(
                spelling.substr(equal + 1), state_.core(),
                {false, false, state_.directory()}, services_.file,
                substituter);
            if (!expanded.ok() && !expanded.arithmetic.empty()) {
                // Stage expansion runs in the stage's subshell context: fail only this stage.
                (void)arithmetic_failure(
                    script.line(script.tokens[words[index]].source.offset),
                    expanded.arithmetic);
                stage_failed = true;
                break;
            }
            if (!expanded.ok()) {
                release(commands);
                failure.status = 1;
                failure.service = expanded.service;
                failure.diagnostic = {ParseStatus::Malformed, 0,
                                      "assignment value"};
                return failure;
            }
            auto entry = std::string{spelling.substr(0, equal + 1)} +
                (expanded.fields.empty() ? std::string{} : expanded.fields[0]);
            set_environment_entry(stage_environment, std::move(entry));
        }
        std::vector<std::string> fields;
        for (; !stage_failed && index < words.size(); ++index) {
            if (!expand_fields(script, words[index], true, true, fields,
                               failure)) {
                if (failure.flow == Flow::Exit && failure.status == 2) {
                    stage_failed = true;
                    break;
                }
                release(commands);
                return failure;
            }
        }
        if (!stage_failed &&
            !apply_redirections(script, stage_node, command, failure)) {
            if (failure.flow == Flow::Exit && failure.status == 2) {
                stage_failed = true;
            } else {
                release(commands);
                return failure;
            }
        }
        if (stage_failed) {
            arguments.push_back({"sh"});
            environments.push_back(stage_environment);
            not_run[i] = true;
            continue;
        }
        if (fields.empty()) {
            release(commands);
            return {.status = 2,
                    .diagnostic = {ParseStatus::Malformed, 0,
                                   "pipeline stage has no command"}};
        }
        arguments.push_back(fields);
        environments.push_back(stage_environment);
    }

    std::vector<std::vector<std::string_view>> views;
    std::vector<std::vector<std::string_view>> environment_views;
    views.reserve(arguments.size());
    environment_views.reserve(environments.size());
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        std::vector<std::string_view> stage_views;
        stage_views.reserve(arguments[i].size());
        for (const auto& field : arguments[i]) stage_views.push_back(field);
        views.push_back(stage_views);
        std::vector<std::string_view> stage_environment;
        stage_environment.reserve(environments[i].size());
        for (const auto& entry : environments[i]) {
            stage_environment.push_back(entry);
        }
        environment_views.push_back(stage_environment);
    }
    std::vector<ProcessRequest> stages;
    stages.reserve(views.size());
    for (std::size_t i = 0; i < views.size(); ++i) {
        ProcessRequest request;
        request.arguments = views[i];
        request.environment = environment_views[i];
        request.directory = state_.directory();
        if (i == 0) {
            request.input = streams_.input;
            request.error = streams_.error;
            request.native_source = first_source;
            request.native_line_base = script.line(begin) - 1;
            request.native_state = &state_;
            request.native_functions = &functions_;
        } else {
            request.input = commands[i].streams.input;
            request.output = commands[i].streams.output;
            request.error = commands[i].streams.error;
            request.error_to_output_pipe = commands[i].error_to_output_pipe;
            if (not_run[i]) request.status_without_running = 2;
        }
        stages.push_back(request);
        if (i == 0) continue;
        ExternalRecord record;
        record.arguments = arguments[i];
        record.environment = environments[i];
        record.directory = std::string{state_.directory()};
        externals_.push_back(record);
    }
    const auto outcome = run_pipeline(stages, services_);
    for (const auto& stage : outcome.missing) {
        if (stage.index == 0 || stage.index >= children.size()) continue;
        if (stage.service != ServiceStatus::NotFound &&
            stage.service != ServiceStatus::PermissionDenied) {
            continue;
        }
        const auto& node = script.nodes[children[stage.index].node];
        const auto line = node.first_token < script.tokens.size()
            ? script.line(script.tokens[node.first_token].source.offset)
            : current_line_;
        const auto saved = streams_.error;
        streams_.error = commands[stage.index].streams.error;
        diagnose(line, arguments[stage.index][0] +
                           (stage.service == ServiceStatus::NotFound
                                ? ": not found" : ": Permission denied"));
        streams_.error = saved;
    }
    release(commands);

    if (outcome.stages_started > 1) {
        spawns_ += outcome.stages_started - 1;
    }

    Step step;
    if (outcome.ok()) {
        step.status = outcome.exit_status;
    } else if (outcome.service == ServiceStatus::NotFound) {
        step.status = 127;
    } else if (outcome.service == ServiceStatus::PermissionDenied) {
        step.status = 126;
    } else {
        step.status = 1;
        step.service = outcome.service;
    }
    state_.core().last_status = step.status;
    if (state_.core().errexit && step.status != 0 && tested_ == 0) {
        step.flow = Flow::Exit;
    }
    return step;
}

Interpreter::Step Interpreter::external(const Command& command) {
    Step step;
    if (services_.process.spawn == nullptr) {
        step.status = 127;
        return step;
    }
    std::vector<std::string> environment;
    state_.environment(environment);
    for (const auto& entry : command.assignments) {
        set_environment_entry(environment, entry);
    }
    std::vector<std::string_view> arguments;
    arguments.reserve(command.arguments.size());
    for (const auto& field : command.arguments) arguments.push_back(field);
    std::vector<std::string_view> environment_views;
    environment_views.reserve(environment.size());
    for (const auto& entry : environment) environment_views.push_back(entry);

    ProcessRequest request;
    request.arguments = arguments;
    request.environment = environment_views;
    request.directory = state_.directory();
    request.input = command.streams.input;
    request.output = command.streams.output;
    request.error = command.streams.error;

    ExternalRecord record;
    record.arguments = command.arguments;
    record.environment = environment;
    record.directory = std::string{state_.directory()};
    externals_.push_back(record);

    Handle child = invalid_handle;
    const auto spawned = services_.process.spawn(
        services_.process.context, request, child);
    if (spawned == ServiceStatus::NotFound ||
        spawned == ServiceStatus::PermissionDenied) {
        const bool missing = spawned == ServiceStatus::NotFound;
        const auto saved = streams_.error;
        streams_.error = command.streams.error;
        diagnose(command.line, command.arguments[0] +
                                   (missing ? ": not found" : ": Permission denied"));
        streams_.error = saved;
        step.status = missing ? 127 : 126;
        return step;
    }
    if (spawned != ServiceStatus::Ok) {
        step.status = 1;
        step.service = spawned;
        return step;
    }
    ++spawns_;
    int status = 0;
    const auto waited = services_.process.wait(services_.process.context,
                                               child, status);
    if (waited != ServiceStatus::Ok) {
        step.status = 1;
        step.service = waited;
        return step;
    }
    step.status = status;
    return step;
}

Interpreter::Step Interpreter::call(const FullScript& body,
                                    const Command& command) {
    Step step;
    if (depth_ >= 64) {
        step.status = 2;
        step.diagnostic = {ParseStatus::Malformed, 0, "call depth"};
        return step;
    }
    std::vector<std::string_view> arguments;
    for (std::size_t i = 1; i < command.arguments.size(); ++i) {
        arguments.push_back(command.arguments[i]);
    }
    std::vector<PositionalSlot> saved(64);
    PositionalFrame frame;
    const std::string name0{state_.core().positional(0).value};
    if (!state_.core()
             .push_positionals(name0, arguments, saved, frame)
             .ok()) {
        step.status = 1;
        step.diagnostic = {ParseStatus::Malformed, 0,
                           "positional capacity"};
        return step;
    }
    const auto saved_streams = streams_;
    const auto was_in_function = in_function_;
    streams_ = command.streams;
    in_function_ = true;
    ++depth_;
    const auto& program = body.nodes[body.root];
    for (const auto& child : program.children) {
        step = run_node(body, child.node);
        if (step.flow == Flow::Return) {
            step.flow = Flow::Normal;
            break;
        }
        if (step.flow != Flow::Normal || !step.ok()) break;
    }
    --depth_;
    in_function_ = was_in_function;
    streams_ = saved_streams;
    (void)state_.core().pop_positionals(saved, frame);
    return step;
}

bool Interpreter::read_script(const std::string& path, std::string& text) {
    if (services_.io.open == nullptr || services_.io.read == nullptr) {
        return false;
    }
    Handle handle = invalid_handle;
    if (services_.io.open(services_.io.context, path, OpenMode::Read,
                          handle) != ServiceStatus::Ok) {
        return false;
    }
    text.clear();
    std::byte buffer[4096];
    auto ok = true;
    for (;;) {
        std::size_t moved = 0;
        const auto status = services_.io.read(services_.io.context, handle,
                                              std::span<std::byte>{buffer}, moved);
        if (status == ServiceStatus::Interrupted) continue;
        if (status != ServiceStatus::Ok) {
            ok = false;
            break;
        }
        if (moved == 0) break;
        text.append(reinterpret_cast<const char*>(buffer), moved);
    }
    if (services_.io.close != nullptr) {
        (void)services_.io.close(services_.io.context, handle);
    }
    return ok;
}

// Runs FILE in the current shell; PATH is searched when FILE has no slash,
// and an unreadable or malformed script exits with status 2.
Interpreter::Step Interpreter::dot(const Command& command) {
    Step step;
    if (command.arguments.size() < 2) {
        (void)emit(command.streams.error, ".: filename argument required\n");
        step.status = 2;
        step.flow = Flow::Exit;
        return step;
    }
    const auto& operand = command.arguments[1];
    const auto absolute = [this](const std::string& path) {
        if (!path.empty() && path.front() == '/') return path;
        std::string resolved{state_.directory()};
        if (!resolved.empty() && resolved.back() != '/') resolved.push_back('/');
        resolved.append(path);
        return resolved;
    };
    std::vector<std::string> candidates;
    if (operand.find('/') != std::string::npos) {
        candidates.push_back(absolute(operand));
    } else {
        const std::string_view path = state_.core().lookup("PATH").value;
        std::size_t at = 0;
        for (;;) {
            const auto colon = path.find(':', at);
            auto directory = std::string{path.substr(
                at, colon == std::string_view::npos ? std::string_view::npos
                                                    : colon - at)};
            if (directory.empty()) directory = ".";
            candidates.push_back(absolute(directory + "/" + operand));
            if (colon == std::string_view::npos) break;
            at = colon + 1;
        }
    }
    std::string text;
    auto found = false;
    for (const auto& candidate : candidates) {
        if (read_script(candidate, text)) {
            found = true;
            break;
        }
    }
    if (!found) {
        (void)emit(command.streams.error, ".: cannot open " + operand + "\n");
        step.status = 2;
        step.flow = Flow::Exit;
        return step;
    }
    auto parsed = parse_full(text);
    if (!parsed.ok()) {
        step.status = 2;
        step.flow = Flow::Exit;
        step.diagnostic = parsed.diagnostic;
        return step;
    }
    if (depth_ >= 64) {
        step.status = 2;
        step.diagnostic = {ParseStatus::Malformed, 0, "call depth"};
        return step;
    }
    const auto replace = command.arguments.size() > 2;
    std::vector<PositionalSlot> saved(64);
    PositionalFrame frame;
    if (replace) {
        std::vector<std::string_view> arguments;
        for (std::size_t i = 2; i < command.arguments.size(); ++i) {
            arguments.push_back(command.arguments[i]);
        }
        const std::string name0{state_.core().positional(0).value};
        if (!state_.core()
                 .push_positionals(name0, arguments, saved, frame)
                 .ok()) {
            step.status = 1;
            step.diagnostic = {ParseStatus::Malformed, 0,
                               "positional capacity"};
            return step;
        }
    }
    const auto saved_streams = streams_;
    const auto was_in_function = in_function_;
    streams_ = command.streams;
    in_function_ = true;
    ++depth_;
    const auto& script = parsed.script;
    const auto& program = script.nodes[script.root];
    for (const auto& child : program.children) {
        step = run_node(script, child.node);
        if (step.flow == Flow::Return) {
            step.flow = Flow::Normal;
            break;
        }
        if (step.flow != Flow::Normal || !step.ok()) break;
    }
    --depth_;
    in_function_ = was_in_function;
    streams_ = saved_streams;
    if (replace) (void)state_.core().pop_positionals(saved, frame);
    return step;
}

Interpreter::Step Interpreter::builtin(const Command& command,
                                       bool& handled) {
    handled = true;
    Step step;
    const auto& name = command.arguments[0];
    const std::span<const std::string> operands{
        command.arguments.data() + 1, command.arguments.size() - 1};

    if (name == ":" || name == "true") return step;
    if (name == ".") return dot(command);
    if (name == "false") {
        step.status = 1;
        return step;
    }
    if (name == "echo") {
        std::string text;
        for (std::size_t i = 0; i < operands.size(); ++i) {
            if (i != 0) text.push_back(' ');
            text.append(operands[i]);
        }
        text.push_back('\n');
        if (!emit(command.streams.output, text)) step.status = 1;
        return step;
    }
    if (name == "printf") {
        if (operands.empty()) {
            step.status = 2;
            return step;
        }
        auto unsupported = false;
        const auto text = format_printf(operands[0],
                                        operands.subspan(1), unsupported);
        if (!emit(command.streams.output, text)) step.status = 1;
        if (unsupported) step.status = 1;
        return step;
    }
    if (name == "test" || name == "[") {
        auto arguments = operands;
        if (name == "[") {
            if (arguments.empty() || arguments.back() != "]") {
                step.status = 2;
                return step;
            }
            arguments = arguments.first(arguments.size() - 1);
        }
        auto usage = false;
        ServiceStatus service = ServiceStatus::Ok;
        step.status = evaluate_test(arguments, usage, services_.file,
                                    state_.directory(), service);
        step.service = service;
        return step;
    }
    if (name == "pwd") {
        if (!emit(command.streams.output,
                  std::string{state_.directory()} + "\n")) {
            step.status = 1;
        }
        return step;
    }
    if (name == "umask") {
        if (services_.process.mask == nullptr) {
            (void)emit(command.streams.error, "umask: not available here\n");
            step.status = 1;
            return step;
        }
        auto rest = operands;
        const bool symbolic = !rest.empty() && rest.front() == "-S";
        if (symbolic) rest = rest.subspan(1);
        if (rest.size() > 1) {
            (void)emit(command.streams.error, "umask: usage: umask [-S] [mode]\n");
            step.status = 2;
            return step;
        }
        unsigned int mask = 0;
        if (rest.empty()) {
            if (services_.process.mask(services_.process.context, false, 0,
                                       mask) != ServiceStatus::Ok) {
                step.status = 1;
                return step;
            }
            std::string text;
            if (symbolic) {
                const auto allowed = ~mask & 0777u;
                constexpr std::array<std::string_view, 3> who = {"u=", ",g=", ",o="};
                for (std::size_t part = 0; part < who.size(); ++part) {
                    const auto bits = (allowed >> (6 - 3 * static_cast<unsigned int>(part))) & 7u;
                    text += who[part];
                    if (bits & 4u) text.push_back('r');
                    if (bits & 2u) text.push_back('w');
                    if (bits & 1u) text.push_back('x');
                }
            } else {
                text = "0";
                for (int shift = 6; shift >= 0; shift -= 3) {
                    text.push_back(static_cast<char>('0' + ((mask >> shift) & 7u)));
                }
            }
            if (!emit(command.streams.output, text + "\n")) step.status = 1;
            return step;
        }
        const auto& mode = rest.front();
        auto valid = !mode.empty() && mode.size() <= 4;
        for (const char c : mode) {
            if (c < '0' || c > '7') valid = false;
            else mask = mask * 8u + static_cast<unsigned int>(c - '0');
        }
        if (!valid || mask > 0777u) {
            (void)emit(command.streams.error,
                       "umask: " + mode +
                           ": an octal mode of at most 0777 is required\n");
            step.status = 2;
            return step;
        }
        unsigned int previous = 0;
        if (services_.process.mask(services_.process.context, true, mask,
                                   previous) != ServiceStatus::Ok) {
            step.status = 1;
        }
        return step;
    }
    if (name == "cd") {
        auto paths = operands;
        if (!paths.empty() && paths.front() == "--") {
            paths = paths.subspan(1);
        }
        if (paths.size() > 1) {
            step.status = 2;
            return step;
        }
        const auto target = paths.empty()
                                ? std::string{state_.core().lookup("HOME")
                                                  .value}
                                : paths[0];
        if (target.empty()) {
            step.status = 1;
            return step;
        }
        std::string resolved = target;
        if (!target.empty() && target.front() != '/') {
            resolved = std::string{state_.directory()};
            if (!resolved.empty() && resolved.back() != '/') {
                resolved.push_back('/');
            }
            resolved.append(target);
        }
        auto exists = false;
        auto directory = false;
        if (services_.file.status == nullptr ||
            services_.file.status(services_.file.context, resolved, exists,
                                  directory) != ServiceStatus::Ok ||
            !exists || !directory) {
            (void)emit(command.streams.error,
                       "cd: " + target + ": not a directory\n");
            step.status = 1;
            return step;
        }
        if (services_.file.canonical != nullptr) {
            std::string canonical;
            if (services_.file.canonical(services_.file.context,
                                         resolved, canonical) !=
                ServiceStatus::Ok) {
                step.status = 1;
                return step;
            }
            resolved = std::move(canonical);
        }
        const std::string old_directory{state_.directory()};
        (void)state_.core().assign("OLDPWD", old_directory);
        state_.export_name("OLDPWD");
        state_.set_directory(resolved);
        (void)state_.core().assign("PWD", resolved);
        state_.export_name("PWD");
        return step;
    }
    if (name == "exit") {
        step.flow = Flow::Exit;
        step.status = state_.core().last_status;
        if (!operands.empty()) {
            std::size_t value = 0;
            if (!parse_count(operands[0], value) || value > 255) {
                step.flow = Flow::Normal;
                step.status = 2;
                return step;
            }
            step.status = static_cast<int>(value);
        }
        return step;
    }
    if (name == "return") {
        if (!in_function_) {
            step.status = 2;
            return step;
        }
        step.flow = Flow::Return;
        step.status = state_.core().last_status;
        if (!operands.empty()) {
            std::size_t value = 0;
            if (!parse_count(operands[0], value) || value > 255) {
                step.flow = Flow::Normal;
                step.status = 2;
                return step;
            }
            step.status = static_cast<int>(value);
        }
        return step;
    }
    if (name == "break" || name == "continue") {
        step.flow = name == "break" ? Flow::Break : Flow::Continue;
        step.levels = 1;
        if (!operands.empty()) {
            std::size_t value = 0;
            if (!parse_count(operands[0], value) || value == 0) {
                step.flow = Flow::Normal;
                step.status = 2;
                return step;
            }
            step.levels = value;
        }
        return step;
    }
    if (name == "shift") {
        std::size_t count = 1;
        if (!operands.empty() && !parse_count(operands[0], count)) {
            step.status = 2;
            return step;
        }
        if (!state_.core().shift(count).ok()) step.status = 1;
        return step;
    }
    if (name == "set") {
        if (!operands.empty() && operands[0] == "--") {
            std::vector<std::string_view> replacement;
            for (std::size_t i = 1; i < operands.size(); ++i) {
                replacement.push_back(operands[i]);
            }
            const auto name0 = state_.core().positional(0);
            if (!state_.core()
                     .set_positionals(name0.value, replacement)
                     .ok()) {
                step.status = 1;
            }
            return step;
        }
        for (const auto& option : operands) {
            if (option.size() < 2 ||
                (option.front() != '-' && option.front() != '+')) {
                step.status = 2;
                return step;
            }
            for (std::size_t i = 1; i < option.size(); ++i) {
                if (option[i] != 'e' && option[i] != 'u') {
                    step.status = 2;
                    return step;
                }
            }
        }
        for (const auto& option : operands) {
            const auto enable = option.front() == '-';
            for (std::size_t i = 1; i < option.size(); ++i) {
                if (option[i] == 'e') state_.core().errexit = enable;
                if (option[i] == 'u') state_.core().nounset = enable;
            }
        }
        return step;
    }
    if (name == "export") {
        for (const auto& operand : operands) {
            const auto equal = operand.find('=');
            if (equal == std::string::npos) {
                state_.export_name(operand);
                continue;
            }
            const auto variable = operand.substr(0, equal);
            if (!state_.core()
                     .assign(variable, operand.substr(equal + 1))
                     .ok()) {
                step.status = 1;
                return step;
            }
            state_.export_name(variable);
        }
        return step;
    }
    if (name == "trap") {
        std::vector<std::string_view> arguments;
        arguments.push_back(name);
        for (const auto& operand : operands) arguments.push_back(operand);
        const auto configured = configure_trap(state_, arguments,
                                               services_.signal);
        if (!configured.ok()) {
            (void)emit(command.streams.error,
                       "trap: bad condition " +
                           configured.bad_condition + "\n");
            step.status = 1;
        }
        return step;
    }
    if (name == "read") {
        auto raw = false;
        std::vector<std::string> variables;
        for (const auto& operand : operands) {
            if (operand == "-r") {
                raw = true;
                continue;
            }
            variables.push_back(operand);
        }
        (void)raw;
        if (variables.empty() || command.streams.input == invalid_handle ||
            services_.io.read == nullptr) {
            step.status = 1;
            return step;
        }
        std::string line;
        std::byte byte{};
        for (;;) {
            std::size_t moved = 0;
            const auto status = services_.io.read(
                services_.io.context, command.streams.input,
                std::span<std::byte>{&byte, 1}, moved);
            if (status == ServiceStatus::Interrupted) continue;
            if (status != ServiceStatus::Ok || moved == 0) break;
            const auto value = static_cast<char>(byte);
            if (value == '\n') break;
            line.push_back(value);
        }
        if (line.empty()) {
            step.status = 1;
            return step;
        }
        const auto ifs = state_.core().ifs();
        if (ifs.empty() || variables.size() == 1) {
            if (!state_.core().assign(variables[0], line).ok()) {
                step.status = 1;
            }
            return step;
        }
        std::size_t at = 0;
        for (std::size_t i = 0; i < variables.size(); ++i) {
            while (at < line.size() &&
                   ifs.find(line[at]) != std::string_view::npos) {
                ++at;
            }
            const auto start = at;
            if (i + 1 == variables.size()) {
                at = line.size();
            } else {
                while (at < line.size() &&
                       ifs.find(line[at]) == std::string_view::npos) {
                    ++at;
                }
            }
            if (!state_.core()
                     .assign(variables[i], line.substr(start, at - start))
                     .ok()) {
                step.status = 1;
                return step;
            }
        }
        return step;
    }
    if (name == "command") {
        if (operands.empty()) {
            step.status = 2;
            return step;
        }
        if (operands[0] == "-v") {
            if (operands.size() != 2) {
                step.status = 2;
                return step;
            }
            if (!emit(command.streams.output, operands[1] + "\n")) {
                step.status = 1;
            }
            return step;
        }
        Command inner = command;
        inner.arguments.assign(operands.begin(), operands.end());
        auto inner_handled = false;
        auto inner_step = builtin(inner, inner_handled);
        return inner_handled ? inner_step : external(inner);
    }
    if (name == "exec") {
        if (operands.empty()) {
            step.status = 2;
            return step;
        }
        // Abstract services cannot replace this process image, so spawn and exit.
        Command inner = command;
        inner.arguments.assign(operands.begin(), operands.end());
        step = external(inner);
        step.flow = Flow::Exit;
        return step;
    }
    handled = false;
    return step;
}

}  // namespace mm::shell::full
