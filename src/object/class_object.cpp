/**
 * @file class_object.cpp
 * @brief Implementation of the class type.
 */

#include <opl/object/class_object.h>
#include <opl/object/function.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <atomic>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace opl {
    // The state of a class (the pimpl implementation class).
    class _class_object {
    public:
        std::string name;
        class_object* base = nullptr;
        // Every member, those of the base classes included.
        std::unordered_map<std::string, class_object::member> members;
        // The entry of members that was last found for a name at an address.
        // The vm asks with the same address every time, the one of the name in
        // the code, so a lookup need not make a string and hash it.
        using entry = std::unordered_map<std::string, class_object::member>::value_type;
        std::unordered_map<const char*, const entry*> found;
        std::vector<object*> statics;   // the static fields that this class declares
        // The member "init", looked up for the first new and kept.
        const class_object::member* init = nullptr;
        bool init_known = false;
        size_t field_total = 0;         // the slots of an instance
    };

    namespace {
        std::atomic<uint64_t> next_serial{ 1 };
    }

    class_object::class_object(const char* _name, class_object* _base) : object(object_type::_class_object), serial(next_serial++), impl(new _class_object()) {
        impl->name = _name ? _name : "";
        impl->base = _base;
        if (_base) {
            impl->members = _base->impl->members;
            impl->field_total = _base->impl->field_total;
        }
    }
    class_object::~class_object() {
        delete impl;
    }
    const char* class_object::name() const {
        return impl->name.c_str();
    }
    class_object* class_object::base() const {
        return impl->base;
    }
    bool class_object::derives_from(const class_object* other) const {
        for (const class_object* c = this; c; c = c->impl->base) {
            if (c == other) {
                return true;
            }
        }
        return false;
    }
    size_t class_object::field_count() const {
        return impl->field_total;
    }
    const class_object::member* class_object::find(const char* name) const {
        // The text is compared too: code that was freed can have left its
        // address to a different name. An entry of members never moves.
        const auto cached = impl->found.find(name);
        if (cached != impl->found.end() && std::strcmp(cached->second->first.c_str(), name) == 0) {
            return &cached->second->second;
        }
        const auto it = impl->members.find(name);
        if (it == impl->members.end()) {
            return nullptr;
        }
        impl->found[name] = &*it;
        return &it->second;
    }

    void class_object::add_field(const char* name, member_access access) {
        impl->init_known = false;
        const auto it = impl->members.find(name);
        if (it != impl->members.end()) {
            if (it->second.declarer == this) {
                tools::fail("duplicate member '%s' in class '%s'", name, this->name());
            }
            tools::fail("class '%s' cannot declare '%s', which is already a member of class '%s'",
                this->name(), name, it->second.declarer->name());
        }
        impl->members[name] = member{ member_kind::_field, access, this, impl->field_total++, nullptr };
    }
    void class_object::add_method(const char* name, member_access access, function* fn, bool is_static) {
        impl->init_known = false;
        const member_kind kind = is_static ? member_kind::_static_method : member_kind::_method;
        const auto it = impl->members.find(name);
        if (it != impl->members.end()) {
            if (it->second.declarer == this) {
                tools::fail("duplicate member '%s' in class '%s'", name, this->name());
            }
            if (it->second.kind != kind) {
                tools::fail("class '%s' cannot override '%s' of class '%s' with a %smethod",
                    this->name(), name, it->second.declarer->name(), is_static ? "static " : "");
            }
        }
        impl->members[name] = member{ kind, access, this, 0, fn };
    }
    void class_object::add_static_field(const char* name, member_access access, object* value) {
        impl->init_known = false;
        const auto it = impl->members.find(name);
        if (it != impl->members.end()) {
            if (it->second.declarer == this) {
                tools::fail("duplicate member '%s' in class '%s'", name, this->name());
            }
            tools::fail("class '%s' cannot declare '%s', which is already a member of class '%s'",
                this->name(), name, it->second.declarer->name());
        }
        impl->members[name] = member{ member_kind::_static_field, access, this, impl->statics.size(), nullptr };
        impl->statics.push_back(value);
    }

    void class_object::check_access(const member& mem, const char* name, const class_object* caller) {
        switch (mem.access) {
        case member_access::_public:
            return;
        case member_access::_protected:
            if (caller && caller->derives_from(mem.declarer)) {
                return;
            }
            tools::fail("'%s' is a protected member of class '%s'", name, mem.declarer->name());
        case member_access::_private:
            if (caller == mem.declarer) {
                return;
            }
            tools::fail("'%s' is a private member of class '%s'", name, mem.declarer->name());
        }
    }
    object* class_object::static_value(const member& mem) {
        return mem.declarer->impl->statics[mem.index];
    }
    void class_object::set_static_value(const member& mem, object* value) {
        mem.declarer->impl->statics[mem.index] = value;
    }

    function* class_object::lookup_method(const char* name, const class_object* caller, bool instance_methods) const {
        const member* mem = find(name);
        if (!mem) {
            tools::fail("class '%s' has no method '%s'", this->name(), name);
        }
        check_access(*mem, name, caller);
        if (mem->kind == member_kind::_field || mem->kind == member_kind::_static_field) {
            tools::fail("'%s' is a field, not a method", name);
        }
        if (mem->kind == member_kind::_method && !instance_methods) {
            tools::fail("'%s' is a method of the instances of class '%s': call it on an instance",
                name, this->name());
        }
        return mem->fn;
    }
    function* class_object::constructor(const class_object* caller) const {
        if (!impl->init_known) {
            impl->init = find("init");
            impl->init_known = true;
        }
        const member* mem = impl->init;
        if (!mem) {
            return nullptr;
        }
        check_access(*mem, "init", caller);
        // The compiler only lets init be a method, so this is the function.
        return mem->fn;
    }

    const char* class_object::type_name() const {
        return "class";
    }
    string* class_object::to_string(vm& m) const {
        const std::string text = "<class " + impl->name + ">";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* class_object::call(vm&, object**, size_t) {
        tools::fail("class '%s' must be created with 'new'", name());
    }
    function* class_object::find_method(vm& m, const char* name) {
        return lookup_method(name, m.running_class(), false);
    }
    object* class_object::get_attr(vm& m, const char* name) {
        const member* mem = find(name);
        if (!mem) {
            tools::fail("class '%s' has no attribute '%s'", this->name(), name);
        }
        check_access(*mem, name, m.running_class());
        if (mem->kind == member_kind::_field) {
            tools::fail("'%s' is a field of the instances of class '%s': read it on an instance",
                name, this->name());
        }
        if (mem->kind != member_kind::_static_field) {
            tools::fail("'%s' is a method: call it with parentheses", name);
        }
        return static_value(*mem);
    }
    void class_object::set_attr(vm& m, const char* name, object* value) {
        const member* mem = find(name);
        if (!mem) {
            tools::fail("class '%s' has no attribute '%s'", this->name(), name);
        }
        check_access(*mem, name, m.running_class());
        if (mem->kind == member_kind::_field) {
            tools::fail("'%s' is a field of the instances of class '%s': assign it on an instance",
                name, this->name());
        }
        if (mem->kind != member_kind::_static_field) {
            tools::fail("'%s' is a method and cannot be assigned", name);
        }
        set_static_value(*mem, value);
    }
    void class_object::trace(gc& g) {
        g.mark(impl->base);
        for (object* value : impl->statics) {
            g.mark(value);
        }
        // The methods of the base classes are in the table too. They are
        // marked again by their own class, which is harmless.
        for (const auto& entry : impl->members) {
            g.mark(entry.second.fn);
        }
    }
}
