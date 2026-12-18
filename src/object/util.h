/**
 * @file util.h
 * @brief Helpers shared by the object classes. Internal: not installed with
 *        the public headers.
 */

#ifndef _OPL_OBJECT_UTIL_
#define _OPL_OBJECT_UTIL_

#include <opl/object/object.h>

#include <cstdint>
#include <string>

namespace opl {
    namespace tools {
        /** @brief Throws runtime_error with a printf style message. */
        [[noreturn]] void fail(const char* format, ...);

        /** @brief The source text of an operator, for messages: "+", "//", "~". */
        const char* symbol(unary_op op);
        const char* symbol(binary_op op);
        const char* symbol(compare_op op);

        /** @brief Result of compare_int_double() when the double is NaN. */
        constexpr int UNORDERED = 2;
        /**
         * @brief Compares an integer with a double exactly, without first
         *        rounding the integer to a double.
         * @return -1, 0 or 1 for a less than, equal to or greater than b, or
         *         UNORDERED if b is NaN.
         */
        int compare_int_double(int64_t a, double b);
        /** @brief Whether a three-way result c satisfies op. UNORDERED never does. */
        bool satisfies(compare_op op, int c);

        /**
         * @brief a op b for two doubles, as a new fixed. op must be one of
         *        _add, _sub, _mul, _div, _i_div, _mod and _pow.
         */
        object* fixed_arith(vm& m, binary_op op, double a, double b);

        /**
         * @brief The text of a double: the shortest digits that read back as the
         *        same value, and always looking like a float: 3.0, not 3.
         *        Gives "inf", "-inf" and "nan" for the special values.
         */
        std::string format_double(double v);
        /** @brief The text of a string as a literal: in double quotes, with escapes. */
        std::string quote(const char* data, size_t size);
    }
}

#endif
