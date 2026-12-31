/**
 * @file object.cpp
 * @brief The base class: defaults that report "unsupported" for everything an
 *        object does not override, and the runtime_error type.
 */

#include <opl/object/object.h>
#include <opl/object/integer.h>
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

    namespace {
        // Runs f with a real object: an integer held in a pointer gets one on
        // the C++ stack for as long as the operation takes. No operation keeps
        // or returns the integer it runs on.
        template<class F>
        auto with_object(const object* o, F f) {
            if (ops::is_small(o)) {
                integer box(ops::small_value(o));
                return f(static_cast<object*>(&box));
            }
            return f(const_cast<object*>(o));
        }
    }

    // The lambdas are inside members of ops, so they may use what ops may.
    size_t ops::hash(const object* o) {
        if (is_small(o)) {
            return std::hash<int64_t>{}(small_value(o));
        }
        return o->hash();
    }
    bool ops::equals(const object* lhs, const object* rhs) {
        if (both_small(lhs, rhs)) {
            return lhs == rhs;
        }
        return with_object(lhs, [&](object* a) { return a->equals(rhs); });
    }
    bool ops::eql(const object* lhs, const object* rhs) {
        if (both_small(lhs, rhs)) {
            return lhs == rhs;
        }
        return with_object(lhs, [&](object* a) { return a->eql(rhs); });
    }
    bool ops::compare(const object* lhs, compare_op op, const object* rhs) {
        return with_object(lhs, [&](object* a) { return a->compare(op, rhs); });
    }
    string* ops::to_string(vm& m, const object* o) {
        return with_object(o, [&](object* a) { return a->to_string(m); });
    }
    object* ops::unary(vm& m, unary_op op, object* o) {
        return with_object(o, [&](object* a) { return a->unary(m, op); });
    }
    object* ops::binary(vm& m, object* lhs, binary_op op, object* rhs) {
        return with_object(lhs, [&](object* a) { return a->binary(m, op, rhs); });
    }
    object* ops::assign_op(vm& m, object* target, binary_op op, object* rhs) {
        // An integer does not change in place: a op= b is a op b.
        return is_small(target) ? binary(m, target, op, rhs) : target->assign_op(m, op, rhs);
    }
    object* ops::get_index(vm& m, object* target, object* key) {
        return with_object(target, [&](object* a) { return a->get_index(m, key); });
    }
    void ops::set_index(vm& m, object* target, object* key, object* value) {
        with_object(target, [&](object* a) { a->set_index(m, key, value); });
    }
    object* ops::call(vm& m, object* callee, object** args, size_t argc) {
        return with_object(callee, [&](object* a) { return a->call(m, args, argc); });
    }
    object* ops::call_method(vm& m, object* receiver, const char* name, object** args, size_t argc) {
        return with_object(receiver, [&](object* a) { return a->call_method(m, name, args, argc); });
    }
    function* ops::find_method(vm& m, object* receiver, const char* name) {
        return with_object(receiver, [&](object* a) { return a->find_method(m, name); });
    }
    object* ops::get_attr(vm& m, object* target, const char* name) {
        return with_object(target, [&](object* a) { return a->get_attr(m, name); });
    }
    void ops::set_attr(vm& m, object* target, const char* name, object* value) {
        with_object(target, [&](object* a) { a->set_attr(m, name, value); });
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
            tools::symbol(op), type_name(), ops::type_name(rhs));
    }
    object* object::assign_op(vm& m, binary_op op, object* rhs) {
        return binary(m, op, rhs);
    }
    bool object::compare(compare_op op, const object* rhs) const {
        tools::fail("'%s' is not supported between '%s' and '%s'",
            tools::symbol(op), type_name(), ops::type_name(rhs));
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
    object* object::call_method(vm& m, const char* name, object**, size_t argc) {
        // to_s, to_i and to_f are not overridden by the types: they all end up here.
        if (object* converted = tools::convert(m, this, name, argc)) {
            return converted;
        }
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
