/**
 * @file list.cpp
 * @brief Implementation of the list type.
 */

#include <opl/object/list.h>
#include <opl/object/boolean.h>
#include <opl/object/integer.h>
#include <opl/object/null.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <cstring>
#include <vector>

namespace opl {
    // Internal state of a list (the pimpl implementation class).
    class _list {
    public:
        std::vector<object*> items;
    };

    namespace {
        void check_arguments(const char* name, size_t argc, size_t expected) {
            if (argc != expected) {
                tools::fail("%s() takes %zu argument(s) but %zu were given", name, expected, argc);
            }
        }
        // The position that key names. It must be an integer below limit.
        size_t check_index(const object* key, size_t limit) {
            auto i = object_cast<integer>(key);
            if (!i) {
                tools::fail("list index must be an integer, not '%s'", key->type_name());
            }
            const int64_t v = i->value();
            if (v < 0 || static_cast<uint64_t>(v) >= limit) {
                tools::fail("list index out of range: %lld", static_cast<long long>(v));
            }
            return static_cast<size_t>(v);
        }
    }

    list::list() : object(object_type::_list), impl(new _list()) {
    }
    list::~list() {
        delete impl;
    }
    size_t list::size() const {
        return impl->items.size();
    }
    object* list::get(size_t index) const {
        return index < impl->items.size() ? impl->items[index] : nullptr;
    }
    void list::assign(object* const* items, size_t count) {
        impl->items.assign(items, items + count);
    }
    void list::append(object* value) {
        impl->items.push_back(value);
    }
    size_t list::memory_size() const {
        return impl->items.capacity() * sizeof(object*);
    }
    const char* list::type_name() const {
        return "list";
    }
    bool list::truthy() const {
        return !impl->items.empty();
    }
    size_t list::hash() const {
        tools::fail("unhashable type: 'list'");
    }
    bool list::equals(const object* rhs) const {
        auto other = object_cast<list>(rhs);
        if (!other) {
            return false;
        }
        if (other == this) {
            return true;
        }
        if (size() != other->size()) {
            return false;
        }
        tools::depth_guard guard("comparing a list");
        for (size_t i = 0; i < impl->items.size(); ++i) {
            if (!impl->items[i]->equals(other->impl->items[i])) {
                return false;
            }
        }
        return true;
    }
    string* list::to_string(vm& m) const {
        if (tools::is_printing(this)) {
            return m.heap().make<string>("[...]", 5);
        }
        tools::depth_guard guard("printing a list");
        tools::printing_guard cycle(this);
        std::string text = "[";
        for (size_t i = 0; i < impl->items.size(); ++i) {
            if (i != 0) {
                text += ", ";
            }
            text += tools::element_text(m, impl->items[i]);
        }
        text += "]";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* list::get_index(vm&, object* key) {
        return impl->items[check_index(key, size())];
    }
    void list::set_index(vm&, object* key, object* value) {
        impl->items[check_index(key, size())] = value;
    }
    object* list::call_method(vm& m, const char* name, object** args, size_t argc) {
        if (std::strcmp(name, "size") == 0) {
            check_arguments(name, argc, 0);
            return m.heap().make_integer(static_cast<int64_t>(size()));
        }
        if (std::strcmp(name, "append") == 0) {
            check_arguments(name, argc, 1);
            append(args[0]);
            m.heap().account(sizeof(object*));
            return null::get();
        }
        if (std::strcmp(name, "insert") == 0) {
            check_arguments(name, argc, 2);
            const size_t i = check_index(args[0], size() + 1);
            impl->items.insert(impl->items.begin() + i, args[1]);
            m.heap().account(sizeof(object*));
            return null::get();
        }
        if (std::strcmp(name, "pop") == 0) {
            check_arguments(name, argc, 0);
            if (impl->items.empty()) {
                tools::fail("pop() from an empty list");
            }
            object* last = impl->items.back();
            impl->items.pop_back();
            return last;
        }
        if (std::strcmp(name, "remove") == 0) {
            check_arguments(name, argc, 1);
            impl->items.erase(impl->items.begin() + check_index(args[0], size()));
            return null::get();
        }
        if (std::strcmp(name, "has") == 0) {
            check_arguments(name, argc, 1);
            for (const object* item : impl->items) {
                if (item->equals(args[0])) {
                    return boolean::get(true);
                }
            }
            return boolean::get(false);
        }
        if (std::strcmp(name, "clear") == 0) {
            check_arguments(name, argc, 0);
            impl->items.clear();
            return null::get();
        }
        return object::call_method(m, name, args, argc);
    }
    void list::trace(gc& g) {
        for (object* item : impl->items) {
            g.mark(item);
        }
    }
}
