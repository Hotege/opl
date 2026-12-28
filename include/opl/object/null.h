/**
 * @file null.h
 * @brief The null type: the absence of a value.
 */

#ifndef _OPL_NULL_
#define _OPL_NULL_

#include "object.h"

namespace opl {
    /**
     * @brief The result of a function that returns without a value, either by a
     *        bare return or by reaching its end. The literal null is the same
     *        value.
     *
     * There is exactly one instance, shared by the whole program. It is static
     * and outside the collector, so it is never freed. Always false in a
     * condition.
     */
    class OPL_EXPORT null final : public object {
    public:
        static constexpr object_type TYPE = object_type::_null;

        /** @brief The shared instance. */
        static null* get();

        const char* type_name() const override;
        bool truthy() const override;               // always false
        size_t hash() const override;
        bool equals(const object* rhs) const override;
        bool eql(const object* rhs) const override;
        string* to_string(vm& m) const override;    // "null"
    private:
        null();
    };
}

#endif
