/**
 * @file instance.cpp
 * @brief Implementation of the instance type.
 */

#include <cstring>
#include <opl/object/instance.h>
#include <opl/object/class_object.h>
#include <opl/object/function.h>
#include <opl/object/null.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <string>

namespace opl {
    instance::instance(class_object* _cls) : object(object_type::_instance), klass(_cls), slots(nullptr), slot_total(_cls->field_count()) {
        if (slot_total) {
            slots = slot_total <= INLINE_SLOTS ? few : new object*[slot_total];
            for (size_t i = 0; i < slot_total; ++i) {
                slots[i] = null::get();
            }
        }
    }
    instance::~instance() {
        if (slots != few) {
            delete[] slots;
        }
    }
    class_object* instance::cls() const {
        return klass;
    }
    const char* instance::type_name() const {
        return klass->name();
    }
    string* instance::to_string(vm& m) const {
        const std::string text = std::string("<") + klass->name() + " object>";
        return m.heap().make<string>(text.data(), text.size());
    }
    function* instance::find_method(vm& m, const char* name) {
        // Every object has to_s(), unless its class declares the name itself.
        if (std::strcmp(name, "to_s") == 0 && !klass->find(name)) {
            return nullptr;
        }
        return klass->lookup_method(name, m.running_class(), true);
    }
    object* instance::get_attr(vm& m, const char* name) {
        const class_object::member* mem = klass->find(name);
        if (!mem) {
            tools::fail("'%s' object has no attribute '%s'", klass->name(), name);
        }
        class_object::check_access(*mem, name, m.running_class());
        switch (mem->kind) {
        case member_kind::_field:
            return slots[mem->index];
        case member_kind::_static_field:
            return class_object::static_value(*mem);
        default:
            tools::fail("'%s' is a method: call it with parentheses", name);
        }
    }
    void instance::set_attr(vm& m, const char* name, object* value) {
        const class_object::member* mem = klass->find(name);
        if (!mem) {
            tools::fail("'%s' object has no attribute '%s'", klass->name(), name);
        }
        class_object::check_access(*mem, name, m.running_class());
        switch (mem->kind) {
        case member_kind::_field:
            slots[mem->index] = value;
            return;
        case member_kind::_static_field:
            class_object::set_static_value(*mem, value);
            return;
        default:
            tools::fail("'%s' is a method and cannot be assigned", name);
        }
    }
    void instance::trace(gc& g) {
        g.mark(klass);
        for (size_t i = 0; i < slot_total; ++i) {
            g.mark(slots[i]);
        }
    }
}
