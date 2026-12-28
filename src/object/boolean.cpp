/**
 * @file boolean.cpp
 * @brief Implementation of the boolean type.
 */

#include <opl/object/boolean.h>
#include <opl/object/string.h>
#include <opl/vm.h>

namespace opl {
    boolean::boolean(bool _value) : object(object_type::_boolean), val(_value) {
    }
    boolean* boolean::get(bool _value) {
        // Local statics: made on first use, so there is no order problem with
        // other statics, and the two instances live until the program ends.
        static boolean instance_false(false);
        static boolean instance_true(true);
        return _value ? &instance_true : &instance_false;
    }
    bool boolean::value() const {
        return val;
    }
    const char* boolean::type_name() const {
        return "boolean";
    }
    bool boolean::truthy() const {
        return val;
    }
    size_t boolean::hash() const {
        return val ? 1 : 0;
    }
    bool boolean::equals(const object* rhs) const {
        // There are only two instances, so the address is enough.
        return this == rhs;
    }
    bool boolean::eql(const object* rhs) const {
        return this == rhs;
    }
    string* boolean::to_string(vm& m) const {
        return val ? m.heap().make<string>("true", 4) : m.heap().make<string>("false", 5);
    }
}
