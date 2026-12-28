/**
 * @file null.cpp
 * @brief Implementation of the null type.
 */

#include <opl/object/null.h>
#include <opl/object/string.h>
#include <opl/vm.h>

namespace opl {
    null::null() : object(object_type::_null) {
    }
    null* null::get() {
        static null instance;
        return &instance;
    }
    const char* null::type_name() const {
        return "null";
    }
    bool null::truthy() const {
        return false;
    }
    size_t null::hash() const {
        return 0;
    }
    bool null::equals(const object* rhs) const {
        // There is only one instance, so the address is enough.
        return this == rhs;
    }
    bool null::eql(const object* rhs) const {
        return this == rhs;
    }
    string* null::to_string(vm& m) const {
        return m.heap().make<string>("null", 4);
    }
}
