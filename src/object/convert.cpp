/**
 * @file convert.cpp
 * @brief Implementation of to_s, to_i and to_f. See vm.h.
 */

#include "util.h"

#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace opl {
    namespace {
        bool is_digit(char c) {
            return c >= '0' && c <= '9';
        }
        // Moves the digits at p to out. A single '_' between two digits is skipped.
        void take_digits(const char*& p, std::string& out) {
            while (is_digit(*p)) {
                out += *p++;
                if (*p == '_' && is_digit(p[1])) {
                    p++;
                }
            }
        }
        // The number at the start of the text, as Ruby's to_i and to_f read it:
        // white space, a sign, digits and, with fraction, a point and an
        // exponent. What follows is ignored. Empty if there are no digits.
        std::string leading_number(const char* p, bool fraction) {
            while (*p != '\0' && std::strchr(" \t\r\n\v\f", *p)) {
                p++;
            }
            std::string out;
            if (*p == '+' || *p == '-') {
                out += *p++;
            }
            const size_t sign = out.size();
            take_digits(p, out);
            if (fraction && *p == '.' && is_digit(p[1])) {
                out += *p++;
                take_digits(p, out);
            }
            if (out.size() == sign) {
                return std::string();
            }
            if (fraction && (*p == 'e' || *p == 'E')) {
                const size_t skip = (p[1] == '+' || p[1] == '-') ? 2 : 1;
                if (is_digit(p[skip])) {
                    out.append(p, skip);
                    p += skip;
                    take_digits(p, out);
                }
            }
            return out;
        }
    }

    namespace tools {
        object* convert(vm& m, object* self, const char* name, size_t argc) {
            const bool to_s = std::strcmp(name, "to_s") == 0;
            const bool to_i = std::strcmp(name, "to_i") == 0;
            const bool to_f = std::strcmp(name, "to_f") == 0;
            if (!to_s && !to_i && !to_f) {
                return nullptr;
            }
            const object_type type = ops::type(self);
            if (!to_s && type != object_type::_integer && type != object_type::_fixed &&
                    type != object_type::_string && type != object_type::_null) {
                return nullptr;
            }
            if (argc != 0) {
                fail("%s() takes 0 argument(s) but %zu were given", name, argc);
            }
            if (to_s) {
                if (type == object_type::_string) {
                    return self;
                }
                if (type == object_type::_null) {
                    return m.heap().make<string>("");
                }
                return ops::to_string(m, self);
            }
            int64_t integer_value = 0;          // stays 0 for null
            if (ops::to_integer(self, integer_value) || type == object_type::_null) {
                return to_i ? m.heap().make_integer(integer_value)
                    : m.heap().make_fixed(static_cast<double>(integer_value));
            }
            if (const fixed* f = object_cast<fixed>(self)) {
                if (to_f) {
                    return self;
                }
                const double d = std::trunc(f->value());
                // The range of int64_t. false for NaN.
                if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0)) {
                    fail("to_i() cannot convert %s", format_double(f->value()).c_str());
                }
                return m.heap().make_integer(static_cast<int64_t>(d));
            }
            const string* s = object_cast<string>(self);
            const std::string number = leading_number(s->data(), to_f);
            if (to_f) {
                return m.heap().make_fixed(std::strtod(number.c_str(), nullptr));
            }
            errno = 0;
            const long long parsed = std::strtoll(number.c_str(), nullptr, 10);
            if (errno == ERANGE) {
                fail("to_i() cannot convert %s: it does not fit", quote(number.data(), number.size()).c_str());
            }
            return m.heap().make_integer(static_cast<int64_t>(parsed));
        }
    }
}
