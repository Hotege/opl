/**
 * @file util.cpp
 * @brief Implementation of the helpers shared by the object classes.
 */

#include "util.h"

#include <cstring>
#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace opl {
    namespace {
        constexpr size_t MAX_DEPTH = 100;
        thread_local size_t depth = 0;

        // The containers that to_string() is busy with.
        thread_local std::vector<const object*> printing;
    }

    namespace tools {
        builtin_method builtin_of(const char* name) {
            static const struct {
                const char* name;
                builtin_method method;
            } TABLE[] = {
                { "size", builtin_method::_size }, { "append", builtin_method::_append },
                { "insert", builtin_method::_insert }, { "pop", builtin_method::_pop },
                { "remove", builtin_method::_remove }, { "has", builtin_method::_has },
                { "clear", builtin_method::_clear }, { "keys", builtin_method::_keys },
                { "index", builtin_method::_index },
                { "slice", builtin_method::_slice },
                { "split", builtin_method::_split },
                { "strip", builtin_method::_strip },
                { "upcase", builtin_method::_upcase },
                { "downcase", builtin_method::_downcase },
                { "start_with", builtin_method::_start_with },
                { "end_with", builtin_method::_end_with },
                { "gsub", builtin_method::_gsub },
                { "join", builtin_method::_join },
                { "sort", builtin_method::_sort },
                { "reverse", builtin_method::_reverse },
            };
            for (const auto& entry : TABLE) {
                if (std::strcmp(name, entry.name) == 0) {
                    return entry.method;
                }
            }
            return builtin_method::_none;
        }
        bool slice_range(object* const* args, size_t argc, size_t size, size_t& start, size_t& length) {
            if (argc != 1 && argc != 2) {
                fail("slice() takes 1 or 2 arguments but %zu were given", argc);
            }
            int64_t first = 0, count = 1;
            if (!ops::to_integer(args[0], first) || (argc == 2 && !ops::to_integer(args[1], count))) {
                fail("slice() takes integers");
            }
            const int64_t n = static_cast<int64_t>(size);
            if (first < 0) {
                first += n;
            }
            // slice(size) is null, slice(size, 1) is empty.
            if (first < 0 || first > n || count < 0 || (argc == 1 && first == n)) {
                return false;
            }
            start = static_cast<size_t>(first);
            length = static_cast<size_t>(count < n - first ? count : n - first);
            return true;
        }
        depth_guard::depth_guard(const char* what) {
            if (depth >= MAX_DEPTH) {
                fail("maximum nesting depth exceeded while %s", what);
            }
            depth++;
        }
        depth_guard::~depth_guard() {
            depth--;
        }
        printing_guard::printing_guard(const object* container) {
            printing.push_back(container);
        }
        printing_guard::~printing_guard() {
            printing.pop_back();
        }
        bool is_printing(const object* container) {
            for (const object* o : printing) {
                if (o == container) {
                    return true;
                }
            }
            return false;
        }
        std::string element_text(vm& m, const object* o) {
            if (auto s = object_cast<string>(o)) {
                return quote(s->data(), s->size());
            }
            const string* text = ops::to_string(m, o);
            return std::string(text->data(), text->size());
        }

        void fail(const char* format, ...) {
            char buffer[256];
            va_list args;
            va_start(args, format);
            std::vsnprintf(buffer, sizeof(buffer), format, args);
            va_end(args);
            throw runtime_error(buffer);
        }

        const char* symbol(unary_op op) {
            switch (op) {
            case unary_op::_neg:        return "-";
            case unary_op::_b_not:      return "~";
            }
            return "?";
        }
        const char* symbol(binary_op op) {
            switch (op) {
            case binary_op::_add:       return "+";
            case binary_op::_sub:       return "-";
            case binary_op::_mul:       return "*";
            case binary_op::_div:       return "/";
            case binary_op::_i_div:     return "//";
            case binary_op::_mod:       return "%";
            case binary_op::_pow:       return "**";
            case binary_op::_b_and:     return "&";
            case binary_op::_b_or:      return "|";
            case binary_op::_b_xor:     return "^";
            case binary_op::_l_shift:   return "<<";
            case binary_op::_r_shift:   return ">>";
            }
            return "?";
        }
        const char* symbol(compare_op op) {
            switch (op) {
            case compare_op::_lt:       return "<";
            case compare_op::_le:       return "<=";
            case compare_op::_gt:       return ">";
            case compare_op::_ge:       return ">=";
            }
            return "?";
        }

        int compare_int_double(int64_t a, double b) {
            if (std::isnan(b)) {
                return UNORDERED;
            }
            // 2^63 is exactly representable as a double. At or above it, b is
            // greater than every integer; below -2^63 it is less than every one.
            if (b >= 9223372036854775808.0) {
                return -1;
            }
            if (b < -9223372036854775808.0) {
                return 1;
            }
            // Now floor(b) fits in an int64_t, so the integer parts can be
            // compared exactly, and what is left of b decides a tie.
            const double floor_b = std::floor(b);
            const int64_t f = static_cast<int64_t>(floor_b);
            if (a < f) {
                return -1;
            }
            if (a > f) {
                return 1;
            }
            return b > floor_b ? -1 : 0;
        }
        bool satisfies(compare_op op, int c) {
            if (c == UNORDERED) {
                return false;
            }
            switch (op) {
            case compare_op::_lt:       return c < 0;
            case compare_op::_le:       return c <= 0;
            case compare_op::_gt:       return c > 0;
            case compare_op::_ge:       return c >= 0;
            }
            return false;
        }

        // Python's rule for a floor modulo: the result has the sign of b.
        static double floor_mod(double a, double b) {
            double m = std::fmod(a, b);
            if (m != 0.0) {
                if ((b < 0.0) != (m < 0.0)) {
                    m += b;
                }
            } else {
                m = std::copysign(0.0, b);
            }
            return m;
        }
        // Floor division that stays consistent with floor_mod, so that
        // a == floor_div(a, b) * b + floor_mod(a, b) holds as well as it can for
        // doubles. Plain floor(a / b) does not: 1 // 0.1 would be 10, but 0.1 is
        // slightly more than one tenth, so the exact answer is 9.
        static double floor_div(double a, double b) {
            const double m = std::fmod(a, b);
            double d = (a - m) / b;
            if (m != 0.0 && ((b < 0.0) != (m < 0.0))) {
                d -= 1.0;
            }
            if (d == 0.0) {
                return std::copysign(0.0, a / b);
            }
            double r = std::floor(d);
            if (d - r > 0.5) {
                r += 1.0;
            }
            return r;
        }

        object* fixed_arith(vm& m, binary_op op, double a, double b) {
            double r = 0.0;
            switch (op) {
            case binary_op::_add:       r = a + b; break;
            case binary_op::_sub:       r = a - b; break;
            case binary_op::_mul:       r = a * b; break;
            case binary_op::_div:       r = a / b; break;
            case binary_op::_i_div:     r = floor_div(a, b); break;
            case binary_op::_mod:       r = floor_mod(a, b); break;
            case binary_op::_pow:       r = std::pow(a, b); break;
            default:
                fail("operator %s does not work on numbers with a fraction", symbol(op));
            }
            return m.heap().make_fixed(r);
        }

        std::string format_double(double v) {
            if (std::isnan(v)) {
                return "nan";
            }
            if (std::isinf(v)) {
                return v < 0 ? "-inf" : "inf";
            }
            // Find the fewest significant digits that read back as v. %e gives
            // d.ddde+XX, and a precision p means p + 1 digits. 16 is enough for
            // every double (17 digits), so the loop always ends by break.
            char buffer[48];
            for (int precision = 0; precision <= 16; ++precision) {
                std::snprintf(buffer, sizeof(buffer), "%.*e", precision, v);
                if (std::strtod(buffer, nullptr) == v) {
                    break;
                }
            }
            // Take the text apart: sign, digits (without the point), exponent.
            // The decimal point may be a comma in some locales; skip any non-digit.
            std::string digits;
            const char* p = buffer;
            for (; *p && *p != 'e'; ++p) {
                if (*p >= '0' && *p <= '9') {
                    digits += *p;
                }
            }
            const int exponent = *p == 'e' ? std::atoi(p + 1) : 0;
            std::string out = std::signbit(v) ? "-" : "";
            if (exponent >= -4 && exponent < 16) {
                // Plain notation.
                if (exponent < 0) {
                    out += "0." + std::string(static_cast<size_t>(-exponent - 1), '0') + digits;
                } else {
                    const size_t int_len = static_cast<size_t>(exponent) + 1;
                    if (digits.size() <= int_len) {
                        out += digits + std::string(int_len - digits.size(), '0') + ".0";
                    } else {
                        out += digits.substr(0, int_len) + "." + digits.substr(int_len);
                    }
                }
            } else {
                // Scientific notation: 1e+20, 1.5e-07.
                out += digits.substr(0, 1);
                if (digits.size() > 1) {
                    out += "." + digits.substr(1);
                }
                char tail[16];
                std::snprintf(tail, sizeof(tail), "e%c%02d", exponent < 0 ? '-' : '+', std::abs(exponent));
                out += tail;
            }
            return out;
        }

        std::string quote(const char* data, size_t size) {
            std::string out = "\"";
            for (size_t i = 0; i < size; ++i) {
                const unsigned char ch = static_cast<unsigned char>(data[i]);
                switch (ch) {
                case '"':   out += "\\\""; break;
                case '\\':  out += "\\\\"; break;
                case '\n':  out += "\\n"; break;
                case '\r':  out += "\\r"; break;
                case '\t':  out += "\\t"; break;
                default:
                    if (ch < 0x20 || ch == 0x7f) {
                        char hex[8];
                        std::snprintf(hex, sizeof(hex), "\\x%02x", ch);
                        out += hex;
                    } else {
                        out += static_cast<char>(ch);
                    }
                    break;
                }
            }
            return out + "\"";
        }
    }
}
