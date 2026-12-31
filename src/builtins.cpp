/**
 * @file builtins.cpp
 * @brief Implementation of input. See vm.h.
 */

#include "builtins.h"

#include <opl/object/native_function.h>
#include <opl/object/null.h>
#include <opl/object/string.h>

#include "object/util.h"

#include <string>

namespace opl {
    namespace {
        object* native_input(vm& m, object** args, size_t argc) {
            if (argc > 1) {
                tools::fail("input() takes at most 1 argument but %zu were given", argc);
            }
            if (argc == 1) {
                const string* prompt = ops::to_string(m, args[0]);
                m.write(prompt->data(), prompt->size());
            }
            std::string line;
            int c = m.read();
            if (c < 0) {
                return null::get();
            }
            while (c >= 0 && c != '\n') {
                line += static_cast<char>(c);
                c = m.read();
            }
            if (c == '\n' && !line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return m.heap().make<string>(line.data(), line.size());
        }
    }

    void define_builtins(vm& m) {
        // Shared by all vms and outside the collector, like print.
        static native_function input_function("input", native_input);
        m.set_global("input", &input_function);
    }
}
