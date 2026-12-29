/**
 * @file object.cpp
 * @brief The base class: defaults that report "unsupported" for everything an
 *        object does not override, and the runtime_error type.
 */

#include <opl/object/object.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <cstring>
#include <functional>
#include <string>

namespace opl {
    runtime_error::runtime_error(const char* _message) {
        // strncpy does not terminate when the text is cut, so do it by hand.
        std::strncpy(message, _message ? _message : "", sizeof(message) - 1);
        message[sizeof(message) - 1] = '\0';
    }
    const char* runtime_error::what() const {
        return message;
    }

    object::object(object_type _kind) : gc_next(nullptr), gc_marked(false), tag(_kind), gc_block(0) {
    }
    object::~object() {
    }
    bool object::truthy() const {
        return true;
    }
    size_t object::hash() const {
        return std::hash<const object*>()(this);
    }
    bool object::equals(const object* rhs) const {
        return this == rhs;
    }
    bool object::eql(const object* rhs) const {
        return this == rhs;
    }
    string* object::to_string(vm& m) const {
        const std::string text = std::string("<") + type_name() + ">";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* object::unary(vm&, unary_op op) {
        tools::fail("bad operand type for unary %s: '%s'", tools::symbol(op), type_name());
    }
    object* object::binary(vm&, binary_op op, object* rhs) {
        tools::fail("unsupported operand types for %s: '%s' and '%s'",
            tools::symbol(op), type_name(), rhs->type_name());
    }
    object* object::assign_op(vm& m, binary_op op, object* rhs) {
        return binary(m, op, rhs);
    }
    bool object::compare(compare_op op, const object* rhs) const {
        tools::fail("'%s' is not supported between '%s' and '%s'",
            tools::symbol(op), type_name(), rhs->type_name());
    }
    object* object::get_index(vm&, object*) {
        tools::fail("'%s' object is not subscriptable", type_name());
    }
    void object::set_index(vm&, object*, object*) {
        tools::fail("'%s' object does not support item assignment", type_name());
    }
    object* object::call(vm&, object**, size_t) {
        tools::fail("'%s' object is not callable", type_name());
    }
    object* object::call_method(vm&, const char* name, object**, size_t) {
        tools::fail("'%s' object has no method '%s'", type_name(), name);
    }
    function* object::find_method(vm&, const char*) {
        return nullptr;
    }
    object* object::get_attr(vm&, const char* name) {
        tools::fail("'%s' object has no attribute '%s'", type_name(), name);
    }
    void object::set_attr(vm&, const char* name, object*) {
        tools::fail("'%s' object has no attribute '%s'", type_name(), name);
    }
    size_t object::memory_size() const {
        return 0;
    }
    void object::trace(gc&) {
    }
}
