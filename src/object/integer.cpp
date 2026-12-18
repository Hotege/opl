/**
 * @file integer.cpp
 * @brief Implementation of the integer type.
 *
 * Signed overflow is undefined in C++, so + - * and ** are computed on
 * uint64_t, which wraps, and converted back. Division and shifts have inputs
 * that trap or are undefined, and are checked first.
 */

#include <opl/object/integer.h>
#include <opl/object/fixed.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <cmath>
#include <functional>
#include <limits>
#include <string>

namespace opl {
    namespace {
        using u64 = uint64_t;

        int64_t wrap(u64 v) {
            return static_cast<int64_t>(v);
        }
        // Rounds down, as // does: -7 // 2 is -4.
        int64_t floor_div(int64_t a, int64_t b) {
            if (b == 0) {
                tools::fail("integer division by zero");
            }
            // INT64_MIN / -1 does not fit, and traps on x86. It wraps.
            if (b == -1) {
                return wrap(u64(0) - static_cast<u64>(a));
            }
            int64_t q = a / b;
            if (a % b != 0 && ((a < 0) != (b < 0))) {
                q--;
            }
            return q;
        }
        // The result has the sign of b: -7 % 2 is 1.
        int64_t floor_mod(int64_t a, int64_t b) {
            if (b == 0) {
                tools::fail("integer modulo by zero");
            }
            // INT64_MIN % -1 traps on x86. The result is 0 for any a.
            if (b == -1) {
                return 0;
            }
            int64_t r = a % b;
            if (r != 0 && ((r < 0) != (b < 0))) {
                r += b;
            }
            return r;
        }
        // Exponentiation by squaring, wrapping around on overflow.
        int64_t power(int64_t base, int64_t exponent) {
            u64 result = 1;
            u64 b = static_cast<u64>(base);
            u64 e = static_cast<u64>(exponent);
            while (e) {
                if (e & 1) {
                    result *= b;
                }
                b *= b;
                e >>= 1;
            }
            return wrap(result);
        }
        int64_t shift(binary_op op, int64_t a, int64_t count) {
            if (count < 0 || count > 63) {
                tools::fail("shift count %lld is out of range 0..63", static_cast<long long>(count));
            }
            if (op == binary_op::_l_shift) {
                return wrap(static_cast<u64>(a) << count);
            }
            // Right shift of a negative number keeps the sign. Right shift of a
            // negative signed value is implementation defined before C++20, so
            // shift the complement, which is not negative, and complement again.
            return a < 0 ? ~(~a >> count) : a >> count;
        }
    }

    integer::integer(int64_t _value) : val(_value) {
    }
    int64_t integer::value() const {
        return val;
    }
    const char* integer::type_name() const {
        return "integer";
    }
    bool integer::truthy() const {
        return val != 0;
    }
    size_t integer::hash() const {
        return std::hash<int64_t>()(val);
    }
    bool integer::equals(const object* rhs) const {
        if (auto i = dynamic_cast<const integer*>(rhs)) {
            return val == i->val;
        }
        if (auto f = dynamic_cast<const fixed*>(rhs)) {
            return tools::compare_int_double(val, f->value()) == 0;
        }
        return false;
    }
    bool integer::eql(const object* rhs) const {
        auto i = dynamic_cast<const integer*>(rhs);
        return i && val == i->val;
    }
    string* integer::to_string(vm& m) const {
        const std::string text = std::to_string(val);
        return m.heap().make<string>(text.data(), text.size());
    }
    object* integer::unary(vm& m, unary_op op) {
        switch (op) {
        case unary_op::_neg:
            return m.heap().make<integer>(wrap(u64(0) - static_cast<u64>(val)));
        case unary_op::_b_not:
            return m.heap().make<integer>(~val);
        }
        return object::unary(m, op);
    }
    object* integer::binary(vm& m, binary_op op, object* rhs) {
        if (auto f = dynamic_cast<fixed*>(rhs)) {
            // Mixed with a fixed, the integer is converted to a double. Bit
            // operations have no meaning for a fixed, and fall through to the error.
            if (op != binary_op::_b_and && op != binary_op::_b_or && op != binary_op::_b_xor &&
                op != binary_op::_l_shift && op != binary_op::_r_shift) {
                return tools::fixed_arith(m, op, static_cast<double>(val), f->value());
            }
            return object::binary(m, op, rhs);
        }
        auto i = dynamic_cast<integer*>(rhs);
        if (!i) {
            return object::binary(m, op, rhs);
        }
        const int64_t b = i->val;
        switch (op) {
        case binary_op::_add:
            return m.heap().make<integer>(wrap(static_cast<u64>(val) + static_cast<u64>(b)));
        case binary_op::_sub:
            return m.heap().make<integer>(wrap(static_cast<u64>(val) - static_cast<u64>(b)));
        case binary_op::_mul:
            return m.heap().make<integer>(wrap(static_cast<u64>(val) * static_cast<u64>(b)));
        case binary_op::_div:
            return m.heap().make<fixed>(static_cast<double>(val) / static_cast<double>(b));
        case binary_op::_i_div:
            return m.heap().make<integer>(floor_div(val, b));
        case binary_op::_mod:
            return m.heap().make<integer>(floor_mod(val, b));
        case binary_op::_pow:
            if (b < 0) {
                return m.heap().make<fixed>(std::pow(static_cast<double>(val), static_cast<double>(b)));
            }
            return m.heap().make<integer>(power(val, b));
        case binary_op::_b_and:
            return m.heap().make<integer>(val & b);
        case binary_op::_b_or:
            return m.heap().make<integer>(val | b);
        case binary_op::_b_xor:
            return m.heap().make<integer>(val ^ b);
        case binary_op::_l_shift:
        case binary_op::_r_shift:
            return m.heap().make<integer>(shift(op, val, b));
        }
        return object::binary(m, op, rhs);
    }
    bool integer::compare(compare_op op, const object* rhs) const {
        if (auto i = dynamic_cast<const integer*>(rhs)) {
            return tools::satisfies(op, val < i->val ? -1 : (val > i->val ? 1 : 0));
        }
        if (auto f = dynamic_cast<const fixed*>(rhs)) {
            return tools::satisfies(op, tools::compare_int_double(val, f->value()));
        }
        return object::compare(op, rhs);
    }
}
