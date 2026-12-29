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

#include <algorithm>
#include <new>

namespace opl {
    // Internal state of a list (the pimpl implementation class).
    // A short list keeps its items inside itself, so that it needs no memory of
    // its own.
    class _list {
    public:
        static constexpr size_t INLINE = 4;

        _list() = default;
        _list(const _list&) = delete;
        _list& operator=(const _list&) = delete;
        ~_list() {
            release();
        }
        size_t size() const {
            return count;
        }
        // Bytes that are allocated besides the object.
        size_t allocated() const {
            return data == small ? 0 : capacity * sizeof(object*);
        }
        object** begin() const {
            return data;
        }
        object** end() const {
            return data + count;
        }
        object*& operator[](size_t i) const {
            return data[i];
        }
        void reserve(size_t wanted) {
            if (wanted <= capacity) {
                return;
            }
            object** grown = new object*[wanted];
            std::copy(data, data + count, grown);
            release();
            data = grown;
            capacity = wanted;
        }
        void insert(size_t i, object* value) {
            if (count == capacity) {
                reserve(2 * capacity);
            }
            std::copy_backward(data + i, data + count, data + count + 1);
            data[i] = value;
            count++;
        }
        void erase(size_t i) {
            std::copy(data + i + 1, data + count, data + i);
            count--;
        }
        void assign(object* const* items, size_t n) {
            count = 0;
            reserve(n);
            std::copy(items, items + n, data);
            count = n;
        }
        void clear() {
            count = 0;
        }
    private:
        void release() {
            if (data != small) {
                delete[] data;
            }
        }
        object** data = small;
        size_t count = 0;
        size_t capacity = INLINE;
        object* small[INLINE];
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

    list::list() : object(object_type::_list), impl(new (room) _list()) {
        static_assert(sizeof(_list) <= ROOM && alignof(_list) <= alignof(void*), "ROOM in list.h is too small");
    }
    list::~list() {
        impl->~_list();
    }
    size_t list::size() const {
        return impl->size();
    }
    object* list::get(size_t index) const {
        return index < impl->size() ? (*impl)[index] : nullptr;
    }
    void list::assign(object* const* items, size_t count) {
        impl->assign(items, count);
    }
    void list::append(object* value) {
        impl->insert(impl->size(), value);
    }
    size_t list::memory_size() const {
        return impl->allocated();
    }
    const char* list::type_name() const {
        return "list";
    }
    bool list::truthy() const {
        return impl->size() != 0;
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
        for (size_t i = 0; i < impl->size() && i < other->impl->size(); ++i) {
            if (!(*impl)[i]->equals((*other->impl)[i])) {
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
        for (size_t i = 0; i < impl->size(); ++i) {
            if (i != 0) {
                text += ", ";
            }
            text += tools::element_text(m, (*impl)[i]);
        }
        text += "]";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* list::get_index(vm&, object* key) {
        return (*impl)[check_index(key, size())];
    }
    void list::set_index(vm&, object* key, object* value) {
        (*impl)[check_index(key, size())] = value;
    }
    object* list::call_method(vm& m, const char* name, object** args, size_t argc) {
        return call_builtin(m, tools::builtin_of(name), name, args, argc);
    }
    object* list::call_builtin(vm& m, builtin_method method, const char* name, object** args, size_t argc) {
        switch (method) {
        case builtin_method::_size: {
            check_arguments(name, argc, 0);
            return m.heap().make_integer(static_cast<int64_t>(size()));
        }
        case builtin_method::_append: {
            check_arguments(name, argc, 1);
            append(args[0]);
            m.heap().account(sizeof(object*));
            return null::get();
        }
        case builtin_method::_insert: {
            check_arguments(name, argc, 2);
            const size_t i = check_index(args[0], size() + 1);
            impl->insert(i, args[1]);
            m.heap().account(sizeof(object*));
            return null::get();
        }
        case builtin_method::_pop: {
            check_arguments(name, argc, 0);
            if (impl->size() == 0) {
                tools::fail("pop() from an empty list");
            }
            object* last = (*impl)[impl->size() - 1];
            impl->erase(impl->size() - 1);
            return last;
        }
        case builtin_method::_remove: {
            check_arguments(name, argc, 1);
            impl->erase(check_index(args[0], size()));
            return null::get();
        }
        case builtin_method::_has: {
            check_arguments(name, argc, 1);
            for (const object* item : *impl) {
                if (item->equals(args[0])) {
                    return boolean::get(true);
                }
            }
            return boolean::get(false);
        }
        case builtin_method::_clear: {
            check_arguments(name, argc, 0);
            impl->clear();
            return null::get();
        }
        default:
            break;
        }
        return object::call_method(m, name, args, argc);
    }
    void list::trace(gc& g) {
        for (object* item : *impl) {
            g.mark(item);
        }
    }
}
