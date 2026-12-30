// Pawel Wodnicki (C) 2026
// 32bitmicro LLC (C) 2026
module;

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module mm.shell.full:interpret;

import :function;
import :service;
import :state;
import :syntax;
import mm.shell;

export namespace mm::shell::full {

struct ExternalRecord {
    std::vector<std::string> arguments;
    std::vector<std::string> environment;
    std::string directory;
};

struct RunOutcome {
    int status = 0;
    ServiceStatus service = ServiceStatus::Ok;
    Diagnostic diagnostic;
    bool exited = false;

    [[nodiscard]] bool ok() const {
        return service == ServiceStatus::Ok &&
               diagnostic.status == ParseStatus::Complete;
    }
};

struct Streams {
    Handle input = invalid_handle;
    Handle output = invalid_handle;
    Handle error = invalid_handle;
};

class Interpreter {
public:
    Interpreter(FullState& state, Services services);
    Interpreter(const Interpreter&) = delete;
    Interpreter& operator=(const Interpreter&) = delete;
    Interpreter(Interpreter&&) = delete;
    Interpreter& operator=(Interpreter&&) = delete;

    void set_streams(Streams streams);
    [[nodiscard]] Status set_arguments(
        std::string_view name, std::span<const std::string_view> arguments);

    [[nodiscard]] RunOutcome run(const FullScript& script);
    [[nodiscard]] RunOutcome run_text(std::string_view text,
                                      std::size_t line_base = 0);

    [[nodiscard]] FullFunctionLibrary& functions() { return functions_; }
    [[nodiscard]] const std::vector<ExternalRecord>& externals() const {
        return externals_;
    }
    [[nodiscard]] std::size_t spawn_count() const { return spawns_; }

private:
    enum class Flow { Normal, Break, Continue, Return, Exit };

    struct Step {
        Flow flow = Flow::Normal;
        int status = 0;
        ServiceStatus service = ServiceStatus::Ok;
        Diagnostic diagnostic;
        std::size_t levels = 0;

        [[nodiscard]] bool ok() const {
            return service == ServiceStatus::Ok &&
                   diagnostic.status == ParseStatus::Complete;
        }
    };

    struct Command {
        std::vector<std::string> arguments;
        std::vector<std::string> assignments;
        Streams streams;
        std::vector<Handle> opened;
        std::size_t line = 0;
        bool error_to_output_pipe = false;
        bool here_document_failed = false;
    };

    [[nodiscard]] Step run_node(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_compound(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_redirected(const FullScript& script,
                                      std::size_t node);
    [[nodiscard]] Step run_list(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_and_or(const FullScript& script,
                                  std::size_t node, bool tested);
    [[nodiscard]] Step run_pipeline_node(const FullScript& script,
                                         std::size_t node, bool tested);
    [[nodiscard]] Step run_simple(const FullScript& script,
                                  std::size_t node, bool tested);
    [[nodiscard]] Step run_if(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_while(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_for(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_case(const FullScript& script, std::size_t node);
    [[nodiscard]] Step run_subshell(const FullScript& script,
                                    std::size_t node);
    [[nodiscard]] Step define(const FullScript& script, std::size_t node);

    [[nodiscard]] Step builtin(const Command& command, bool& handled);
    [[nodiscard]] Step external(const Command& command);
    [[nodiscard]] Step call(const FullScript& body, const Command& command);
    [[nodiscard]] Step dot(const Command& command);
    [[nodiscard]] bool read_script(const std::string& path, std::string& text);

    [[nodiscard]] bool expand_fields(const FullScript& script,
                                     std::size_t token, bool split,
                                     bool pathname,
                                     std::vector<std::string>& out,
                                     Step& failure);
    [[nodiscard]] bool apply_redirections(const FullScript& script,
                                          std::size_t node, Command& command,
                                          Step& failure);
    void release(Command& command);
    void release(std::vector<Command>& commands);
    [[nodiscard]] long save_mask();
    void restore_mask(long mask);
    [[nodiscard]] bool emit(Handle stream, std::string_view text);
    void diagnose(std::size_t line, std::string_view text);
    [[nodiscard]] std::size_t line_at(const char* where) const;
    [[nodiscard]] Step arithmetic_failure(std::size_t line,
                                          std::string_view message);
    [[nodiscard]] Step fire_traps(int status);
    [[nodiscard]] Step poll_signals();

    static ServiceStatus substitute(void* context, std::string_view source,
                                    std::string& out, int& status);

    FullState& state_;
    Services services_;
    Streams streams_;
    FullFunctionLibrary functions_;
    std::vector<ExternalRecord> externals_;
    std::size_t spawns_ = 0;
    const FullScript* walking_ = nullptr;
    std::size_t current_line_ = 1;
    int last_substitution_ = 0;
    unsigned int depth_ = 0;
    unsigned int tested_ = 0;
    bool in_function_ = false;
};

}  // namespace mm::shell::full
