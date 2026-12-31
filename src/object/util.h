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
        /** @brief The builtin method with this name, or _none. */
        builtin_method builtin_of(const char* name);

        /**
         * @brief The result of self.to_s(), to_i() or to_f(), or nullptr if
         *        name is none of these or self does not have it.
         */
        object* convert(vm& m, object* self, const char* name, size_t argc);

        /**
         * @brief The part that slice(start) or slice(start, length) takes of
         *        size items, as Ruby does: a negative start counts from the end.
         * @return false if slice gives null.
         */
        bool slice_range(object* const* args, size_t argc, size_t size, size_t& start, size_t& length);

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

        /**
         * @brief Counts one level of recursion into a dict or a list for as long
         *        as it is alive. equals() and to_string() of the containers call
         *        themselves through their items, and a container can contain
         *        itself. Throws runtime_error at 100 levels, counted over both.
         */
        class depth_guard {
        public:
            /** @param what For the message, e.g. "printing a list". */
            explicit depth_guard(const char* what);
            ~depth_guard();
            depth_guard(const depth_guard&) = delete;
            depth_guard& operator=(const depth_guard&) = delete;
        };
        /** @brief Marks a container as being printed for as long as it is alive. */
        class printing_guard {
        public:
            explicit printing_guard(const object* container);
            ~printing_guard();
            printing_guard(const printing_guard&) = delete;
            printing_guard& operator=(const printing_guard&) = delete;
        };
        /** @brief Whether to_string() is already busy with the container, i.e. a cycle. */
        bool is_printing(const object* container);
        /** @brief The text of an item inside a container: strings are quoted. */
        std::string element_text(vm& m, const object* o);
    }
}

#endif
