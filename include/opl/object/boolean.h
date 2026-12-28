/**
 * @file boolean.h
 * @brief The boolean type: true and false.
 */

#ifndef _OPL_BOOLEAN_
#define _OPL_BOOLEAN_

#include "object.h"

namespace opl {
    /**
     * @brief true or false.
     *
     * There are exactly two instances, shared by the whole program, so they can
     * be compared by address. They are static and outside the collector, so
     * they are never freed. Not a number: true + 1 is a runtime error.
     */
    class OPL_EXPORT boolean final : public object {
    public:
        static constexpr object_type TYPE = object_type::_boolean;

        /** @brief The shared instance for the given value. */
        static boolean* get(bool _value);
        bool value() const;

        const char* type_name() const override;
        bool truthy() const override;
        size_t hash() const override;
        bool equals(const object* rhs) const override;
        bool eql(const object* rhs) const override;
        string* to_string(vm& m) const override;    // "true" or "false"
    private:
        explicit boolean(bool _value);
        bool val;
    };
}

#endif
