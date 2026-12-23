/**
 * @file loader.cpp
 * @brief Loader implementation.
 *
 * A require statement is met while the file that contains it is compiled, and
 * the compiler asks the loader for the other file right then. So the files are
 * compiled depth first, and the files that are being compiled form a stack: a
 * require of a file that is on that stack closes a circle.
 *
 * Whether two paths are one file is asked of the file system, not decided by
 * comparing the text, so links and file systems that ignore case are handled.
 */

#include <opl/loader.h>
#include <opl/compiler.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

namespace opl {
    namespace {
        namespace fs = std::filesystem;

        // Compiling a required file happens inside the compiling of the file
        // that requires it, so the length of a chain is limited by the C++ stack.
        constexpr size_t MAX_REQUIRE_DEPTH = 100;

        // A file that has been compiled.
        struct module_file {
            fs::path path;
            code* body = nullptr;
            std::vector<std::string> globals;
        };

        bool same_file(const fs::path& a, const fs::path& b) {
            std::error_code ec;
            return a == b || fs::equivalent(a, b, ec);
        }

        // "line:column" of a byte offset, both 1-based.
        std::string location(const std::string& text, size_t pos) {
            size_t line = 1;
            size_t start = 0;
            for (size_t i = 0; i < pos && i < text.size(); ++i) {
                // A line ends with \n, with \r\n, or with a lone \r.
                if (text[i] == '\n' || (text[i] == '\r' && (i + 1 >= text.size() || text[i + 1] != '\n'))) {
                    ++line;
                    start = i + 1;
                }
            }
            return std::to_string(line) + ":" + std::to_string(pos - start + 1);
        }
    }

    // Internal state of the loader (the pimpl implementation class).
    class _loader {
    private:
        vm& machine;
        fs::path root;                                  // directory of the file of the program
        std::vector<fs::path> loading;                  // the files being compiled, outermost first
        std::vector<std::unique_ptr<module_file>> done;
    public:
        std::string error;                              // error message; empty means no error
    public:
        explicit _loader(vm& _vm) : machine(_vm) {
        }
        code* load(const char* path) {
            error.clear();
            loading.clear();
            done.clear();
            std::error_code ec;
            const fs::path given(path ? path : "");
            const fs::path file = fs::canonical(given, ec);
            if (ec || !fs::is_regular_file(file, ec)) {
                error = given.generic_string() + ": cannot open the file";
                return nullptr;
            }
            root = file.parent_path();
            const module_file* program = compile(file, true);
            return program ? program->body : nullptr;
        }
    private:
        // How a file is called in messages.
        std::string name_of(const fs::path& file) const {
            const fs::path relative = file.lexically_relative(root);
            return (relative.empty() ? file : relative).generic_string();
        }
        // Keeps the first error, which is the one of the innermost file.
        void set_error(const std::string& message) {
            if (error.empty()) {
                error = message;
            }
        }
        const module_file* compile(const fs::path& file, bool is_program) {
            const std::string name = name_of(file);
            std::ifstream in(file, std::ios::binary);
            if (!in) {
                set_error(name + ": cannot open the file");
                return nullptr;
            }
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (text.find('\0') != std::string::npos) {
                set_error(name + ": the file contains a NUL byte");
                return nullptr;
            }
            lexer lex(text.c_str());
            lex.scan();
            parser par(lex);
            if (!par.parse()) {
                set_error(name + ":" + location(text, par.error_position()) + ": " + par.error_message());
                return nullptr;
            }

            compiler comp(machine, lex, par);
            // What the handler needs to know about the file being compiled.
            context here{ this, file, std::string(), {} };
            comp.set_require_handler(&_loader::require, &here);
            if (!is_program) {
                comp.set_module_file(name.c_str());
            }
            loading.push_back(file);
            const bool ok = comp.compile();
            loading.pop_back();
            if (!ok) {
                // A failed require has said why; the compiler only knows where.
                const std::string at = name + ":" + location(text, comp.error_position()) + ": ";
                set_error(at + (here.reason.empty() ? comp.error_message() : here.reason));
                return nullptr;
            }

            auto made = std::make_unique<module_file>();
            made->path = file;
            made->body = comp.result();
            for (size_t i = 0; i < comp.global_count(); ++i) {
                made->globals.push_back(comp.global_name(i));
            }
            done.push_back(std::move(made));
            return done.back().get();
        }

        struct context {
            _loader* self;
            const fs::path& file;           // the file that has the require statement
            std::string reason;             // why a require of this file failed
            std::vector<const char*> names; // for required_file::globals
        };
        // The require handler of the compiler.
        static bool require(const char* path, void* user, compiler::required_file& out) {
            context& from = *static_cast<context*>(user);
            const module_file* found = from.self->find(path, from);
            if (!found) {
                return false;
            }
            from.names.clear();
            for (const std::string& name : found->globals) {
                from.names.push_back(name.c_str());
            }
            out = { found->body, from.names.data(), from.names.size() };
            return true;
        }
        // The compiled file that path means in the file from.
        const module_file* find(const char* path, context& from) {
            std::error_code ec;
            const fs::path file = fs::canonical(from.file.parent_path() / fs::path(path), ec);
            if (ec || !fs::is_regular_file(file, ec)) {
                from.reason = std::string("Cannot require '") + path + "': there is no such file";
                return nullptr;
            }
            const auto first = std::find_if(loading.begin(), loading.end(),
                [&](const fs::path& p) { return same_file(p, file); });
            if (first != loading.end()) {
                from.reason = "Circular require: ";
                for (auto it = first; it != loading.end(); ++it) {
                    from.reason += name_of(*it) + " -> ";
                }
                from.reason += name_of(*first);
                return nullptr;
            }
            for (const auto& m : done) {
                if (same_file(m->path, file)) {
                    return m.get();
                }
            }
            if (loading.size() >= MAX_REQUIRE_DEPTH) {
                from.reason = "Too many files require one another in a chain";
                return nullptr;
            }
            return compile(file, false);
        }
    };

    loader::loader(vm& _vm) : impl(new _loader(_vm)) {
    }
    loader::~loader() {
        delete impl;
    }
    code* loader::load_file(const char* path) {
        return impl->load(path);
    }
    const char* loader::error_message() const {
        return impl->error.c_str();
    }
}
