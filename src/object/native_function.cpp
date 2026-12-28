/**
 * @file native_function.cpp
 * @brief Implementation of the native_function type.
 */

#include <opl/object/native_function.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <string>

namespace opl {
    native_function::native_function(const char* _name, callback _fn) : object(object_type::_native_function), fn_name(_name ? _name : ""), fn(_fn) {
    }
    const char* native_function::name() const {
        return fn_name;
    }
    const char* native_function::type_name() const {
        return "native_function";
    }
    string* native_function::to_string(vm& m) const {
        const std::string text = std::string("<native_function ") + fn_name + ">";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* native_function::call(vm& m, object** args, size_t argc) {
        object* result = fn(m, args, argc);
        if (!result) {
            // A native function that forgets to return null::get() is a bug in
            // the C++ code. Report it instead of passing nullptr to the vm.
            tools::fail("native function '%s' returned no value", fn_name);
        }
        return result;
    }
}
