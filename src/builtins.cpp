/**
 * @file builtins.cpp
 * @brief Implementation of input, str, int and fixed. See vm.h.
 */

#include "builtins.h"

#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/native_function.h>
#include <opl/object/null.h>
#include <opl/object/string.h>

#include "object/util.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>

namespace opl {
    namespace {
        void check_one(const char* name, size_t argc) {
            if (argc != 1) {
                tools::fail("%s() takes 1 argument(s) but %zu were given", name, argc);
            }
        }
        [[noreturn]] void bad_type(const char* name, const object* o) {
            const string* shown = object_cast<string>(o);
            tools::fail("%s() cannot convert %s", name,
                shown ? tools::quote(shown->data(), shown->size()).c_str() : "a value of this type");
        }
        // The text without the white space around it. Empty if it holds a '\0',
        // which would hide what follows from the C functions.
        std::string trimmed(const string* s) {
            const std::string text(s->data(), s->size());
            const char* const SPACE = " \t\r\n\v\f";
            const size_t first = text.find_first_not_of(SPACE);
            if (first == std::string::npos || text.find('\0') != std::string::npos) {
                return std::string();
            }
            return text.substr(first, text.find_last_not_of(SPACE) - first + 1);
        }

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

        object* native_str(vm& m, object** args, size_t argc) {
            check_one("str", argc);
            return ops::to_string(m, args[0]);
        }

        object* native_int(vm& m, object** args, size_t argc) {
            check_one("int", argc);
            int64_t value = 0;
            if (ops::to_integer(args[0], value)) {
                return args[0];                         // an integer is immutable
            }
            if (const fixed* f = object_cast<fixed>(args[0])) {
                const double d = std::trunc(f->value());
                // The range of int64_t. false for NaN.
                if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0)) {
                    tools::fail("int() cannot convert %s", tools::format_double(f->value()).c_str());
                }
                return m.heap().make_integer(static_cast<int64_t>(d));
            }
            if (const string* s = object_cast<string>(args[0])) {
                const std::string text = trimmed(s);
                char* end = nullptr;
                errno = 0;
                const long long parsed = std::strtoll(text.c_str(), &end, 10);
                if (text.empty() || *end != '\0' || errno == ERANGE) {
                    bad_type("int", args[0]);
                }
                return m.heap().make_integer(static_cast<int64_t>(parsed));
            }
            bad_type("int", args[0]);
        }

        object* native_fixed(vm& m, object** args, size_t argc) {
            check_one("fixed", argc);
            if (object_cast<fixed>(args[0])) {
                return args[0];                         // a fixed is immutable
            }
            int64_t value = 0;
            if (ops::to_integer(args[0], value)) {
                return m.heap().make_fixed(static_cast<double>(value));
            }
            if (const string* s = object_cast<string>(args[0])) {
                // As for a literal, a number out of range gives inf or 0.
                const std::string text = trimmed(s);
                char* end = nullptr;
                const double parsed = std::strtod(text.c_str(), &end);
                // strtod also reads hexadecimal, which opl does not have.
                if (text.empty() || *end != '\0' || text.find_first_of("xX") != std::string::npos) {
                    bad_type("fixed", args[0]);
                }
                return m.heap().make_fixed(parsed);
            }
            bad_type("fixed", args[0]);
        }
    }

    void define_builtins(vm& m) {
        // Shared by all vms and outside the collector, like print.
        static native_function input_function("input", native_input);
        static native_function str_function("str", native_str);
        static native_function int_function("int", native_int);
        static native_function fixed_function("fixed", native_fixed);
        m.set_global("input", &input_function);
        m.set_global("str", &str_function);
        m.set_global("int", &int_function);
        m.set_global("fixed", &fixed_function);
    }
}
