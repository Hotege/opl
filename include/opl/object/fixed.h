/**
 * @file fixed.h
 * @brief The fixed type: a floating point number, implemented with double.
 */

#ifndef _OPL_FIXED_
#define _OPL_FIXED_

#include "object.h"

namespace opl {
    /**
     * @brief A number such as 3.14 or .5. Immutable.
     *
     * Despite the name it is a double. Literals are converted with std::strtod,
     * so a literal outside the range of a double (1e400) is inf and not an
     * error.
     *
     * Arithmetic follows IEEE 754: dividing by zero gives inf or nan, not a
     * runtime error. An integer operand is converted to a double first, so the
     * result of + - * / // % ** is always a fixed. // rounds down, and % takes
     * the sign of the right operand, as for integer. Bit operations and shifts
     * are not supported.
     */
    class OPL_EXPORT fixed final : public object {
    public:
        static constexpr object_type TYPE = object_type::_fixed;

        explicit fixed(double _value);
        double value() const {
            return val;
        }

        const char* type_name() const override;
        bool truthy() const override;               // false for 0.0
        size_t hash() const override;
        bool equals(const object* rhs) const override;  // fixed or integer, by value
        bool eql(const object* rhs) const override;     // fixed only
        string* to_string(vm& m) const override;
        object* unary(vm& m, unary_op op) override; // _neg only
        object* binary(vm& m, binary_op op, object* rhs) override;
        bool compare(compare_op op, const object* rhs) const override;
    private:
        friend class gc;            // gives a freed fixed a new value
        double val;
    };
}

#endif
