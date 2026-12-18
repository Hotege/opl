/**
 * @file fixed.cpp
 * @brief Implementation of the fixed type (a double).
 */

#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <cmath>
#include <functional>
#include <string>

namespace opl {
    fixed::fixed(double _value) : val(_value) {
    }
    double fixed::value() const {
        return val;
    }
    const char* fixed::type_name() const {
        return "fixed";
    }
    bool fixed::truthy() const {
        return val != 0.0;
    }
    size_t fixed::hash() const {
        // 0.0 and -0.0 are eql, so they need one hash. So do all NaNs, see eql().
        if (val == 0.0) {
            return 0;
        }
        if (std::isnan(val)) {
            return 1;
        }
        return std::hash<double>()(val);
    }
    bool fixed::equals(const object* rhs) const {
        if (auto f = dynamic_cast<const fixed*>(rhs)) {
            return val == f->val;       // IEEE: NaN is not equal to anything
        }
        if (auto i = dynamic_cast<const integer*>(rhs)) {
            return tools::compare_int_double(i->value(), val) == 0;
        }
        return false;
    }
    bool fixed::eql(const object* rhs) const {
        auto f = dynamic_cast<const fixed*>(rhs);
        if (!f) {
            return false;
        }
        // Unlike ==, NaN is eql to NaN. Otherwise a NaN key could be stored
        // in a dict but never found again.
        return val == f->val || (std::isnan(val) && std::isnan(f->val));
    }
    string* fixed::to_string(vm& m) const {
        const std::string text = tools::format_double(val);
        return m.heap().make<string>(text.data(), text.size());
    }
    object* fixed::unary(vm& m, unary_op op) {
        if (op == unary_op::_neg) {
            return m.heap().make<fixed>(-val);
        }
        return object::unary(m, op);
    }
    object* fixed::binary(vm& m, binary_op op, object* rhs) {
        double b = 0.0;
        if (auto f = dynamic_cast<fixed*>(rhs)) {
            b = f->val;
        } else if (auto i = dynamic_cast<integer*>(rhs)) {
            b = static_cast<double>(i->value());
        } else {
            return object::binary(m, op, rhs);
        }
        switch (op) {
        case binary_op::_add:
        case binary_op::_sub:
        case binary_op::_mul:
        case binary_op::_div:
        case binary_op::_i_div:
        case binary_op::_mod:
        case binary_op::_pow:
            return tools::fixed_arith(m, op, val, b);
        default:
            // Bit operations and shifts.
            return object::binary(m, op, rhs);
        }
    }
    bool fixed::compare(compare_op op, const object* rhs) const {
        if (auto f = dynamic_cast<const fixed*>(rhs)) {
            return tools::satisfies(op, std::isnan(val) || std::isnan(f->val)
                ? tools::UNORDERED
                : (val < f->val ? -1 : (val > f->val ? 1 : 0)));
        }
        if (auto i = dynamic_cast<const integer*>(rhs)) {
            // Exact, and the sign flips because the operands are swapped.
            int c = tools::compare_int_double(i->value(), val);
            return tools::satisfies(op, c == tools::UNORDERED ? c : -c);
        }
        return object::compare(op, rhs);
    }
}
