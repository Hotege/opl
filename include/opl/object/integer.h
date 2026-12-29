/**
 * @file integer.h
 * @brief The integer type: a 64-bit signed integer.
 *
 * On a 64-bit machine an integer from -2^62 to 2^62 - 1 is held in the pointer
 * and has no object (see ops). This class holds the others.
 */

#ifndef _OPL_INTEGER_
#define _OPL_INTEGER_

#include "object.h"

#include <cstdint>

namespace opl {
    /**
     * @brief An integer such as 200. Immutable.
     *
     * Overflow is not an error: + - * and ** wrap around. Do the arithmetic in
     * uint64_t, because signed overflow is undefined in C++.
     *
     * With another integer the result is an integer, with a fixed it is a
     * fixed. The exceptions:
     *   /    always gives a fixed, so 7 / 2 is 3.5
     *   //   rounds down, so -7 // 2 is -4
     *   %    takes the sign of the right operand, so -7 % 2 is 1
     *   **   gives a fixed when the exponent is negative
     *
     * // and % by zero are runtime errors. INT64_MIN // -1 is INT64_MIN and
     * INT64_MIN % -1 is 0, so the processor never traps.
     *
     * & | ^ ~ << >> work on integers only. A shift count outside 0..63 is a
     * runtime error.
     */
    class OPL_EXPORT integer final : public object {
    public:
        static constexpr object_type TYPE = object_type::_integer;

        explicit integer(int64_t _value);
        int64_t value() const {
            return val;
        }

        const char* type_name() const override;
        bool truthy() const override;               // false for 0
        size_t hash() const override;
        bool equals(const object* rhs) const override;  // integer or fixed, by value
        bool eql(const object* rhs) const override;     // integer only
        string* to_string(vm& m) const override;
        object* unary(vm& m, unary_op op) override;
        object* binary(vm& m, binary_op op, object* rhs) override;
        bool compare(compare_op op, const object* rhs) const override;
    private:
        int64_t val;
    };

    inline bool ops::to_integer(const object* o, int64_t& value) {
        if (is_small(o)) {
            value = small_value(o);
            return true;
        }
        if (o && o->tag == object_type::_integer) {
            value = static_cast<const integer*>(o)->value();
            return true;
        }
        return false;
    }
}

#endif
