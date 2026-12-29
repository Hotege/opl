/**
 * @file string.cpp
 * @brief Implementation of the string type.
 */

#include <opl/object/string.h>
#include <opl/object/integer.h>
#include <opl/object/null.h>
#include <opl/vm.h>

#include "util.h"

#include <cstring>
#include <new>
#include <functional>
#include <string>
#include <string_view>

namespace opl {
    // Internal state of a string (the pimpl implementation class).
    class _string {
    public:
        std::string bytes;
    };

    namespace {
        // The index of a string subscript, which must be an integer in range.
        size_t check_index(const string& s, object* key) {
            auto i = object_cast<integer>(key);
            if (!i) {
                tools::fail("string indices must be integers, not '%s'", key->type_name());
            }
            const int64_t v = i->value();
            if (v < 0 || static_cast<uint64_t>(v) >= s.size()) {
                tools::fail("string index %lld is out of range (size %zu)",
                    static_cast<long long>(v), s.size());
            }
            return static_cast<size_t>(v);
        }
        void check_no_arguments(const char* name, size_t argc) {
            if (argc != 0) {
                tools::fail("%s() takes no arguments but %zu were given", name, argc);
            }
        }
    }

    string::string(const char* _data) : object(object_type::_string), impl(new (room) _string()) {
        static_assert(sizeof(_string) <= ROOM && alignof(_string) <= alignof(void*), "ROOM in string.h is too small");
        if (_data) {
            impl->bytes = _data;
        }
    }
    string::string(const char* _data, size_t _size) : object(object_type::_string), impl(new (room) _string()) {
        if (_data) {
            impl->bytes.assign(_data, _size);
        }
    }
    string::~string() {
        impl->~_string();
    }
    const char* string::data() const {
        return impl->bytes.c_str();
    }
    size_t string::size() const {
        return impl->bytes.size();
    }
    void string::append(const char* _data, size_t _size) {
        if (!_data || _size == 0) {
            return;
        }
        // The source may be a part of this very string, which the append could
        // free while it is still copying. Take a copy first in that case.
        // std::less gives a defined order even for pointers into different arrays.
        const char* begin = impl->bytes.data();
        const char* end = begin + impl->bytes.size();
        if (std::less_equal<const char*>()(begin, _data) && std::less<const char*>()(_data, end)) {
            const std::string copy(_data, _size);
            impl->bytes.append(copy);
        } else {
            impl->bytes.append(_data, _size);
        }
    }
    size_t string::memory_size() const {
        return impl->bytes.capacity();
    }
    const char* string::type_name() const {
        return "string";
    }
    bool string::truthy() const {
        return !impl->bytes.empty();
    }
    size_t string::hash() const {
        return std::hash<std::string_view>()(impl->bytes);
    }
    bool string::equals(const object* rhs) const {
        auto s = object_cast<string>(rhs);
        return s && impl->bytes == s->impl->bytes;
    }
    bool string::eql(const object* rhs) const {
        return equals(rhs);
    }
    string* string::to_string(vm& m) const {
        return m.heap().make<string>(data(), size());
    }
    object* string::binary(vm& m, binary_op op, object* rhs) {
        auto s = object_cast<string>(rhs);
        if (op != binary_op::_add || !s) {
            return object::binary(m, op, rhs);
        }
        string* result = m.heap().make<string>("", size_t{ 0 });
        result->impl->bytes.reserve(size() + s->size());     // one allocation
        result->append(data(), size());
        result->append(s->data(), s->size());
        m.heap().account(size() + s->size());
        return result;
    }
    object* string::assign_op(vm& m, binary_op op, object* rhs) {
        auto s = object_cast<string>(rhs);
        if (op != binary_op::_add || !s) {
            // Not an append: the default turns it into binary(), which gives
            // the error for a wrong operand.
            return object::assign_op(m, op, rhs);
        }
        m.heap().account(s->size());        // before the append: s may be this
        append(s->data(), s->size());
        return this;
    }
    bool string::compare(compare_op op, const object* rhs) const {
        auto s = object_cast<string>(rhs);
        if (!s) {
            return object::compare(op, rhs);
        }
        // memcmp compares as unsigned bytes, so UTF-8 sorts by code point.
        const size_t n = size() < s->size() ? size() : s->size();
        int c = n ? std::memcmp(data(), s->data(), n) : 0;
        if (c == 0) {
            c = size() < s->size() ? -1 : (size() > s->size() ? 1 : 0);
        }
        return tools::satisfies(op, c < 0 ? -1 : (c > 0 ? 1 : 0));
    }
    object* string::get_index(vm& m, object* key) {
        const size_t i = check_index(*this, key);
        return m.heap().make<string>(data() + i, 1);
    }
    void string::set_index(vm&, object* key, object* value) {
        const size_t i = check_index(*this, key);
        auto s = object_cast<string>(value);
        if (!s) {
            tools::fail("a string item must be assigned a string, not '%s'", value->type_name());
        }
        if (s->size() != 1) {
            tools::fail("a string item must be assigned a string of one byte, not %zu bytes", s->size());
        }
        // Read before writing: value may be this very string.
        const char ch = s->data()[0];
        impl->bytes[i] = ch;
    }
    object* string::call_method(vm& m, const char* name, object** args, size_t argc) {
        return call_builtin(m, tools::builtin_of(name), name, args, argc);
    }
    object* string::call_builtin(vm& m, builtin_method method, const char* name, object** args, size_t argc) {
        switch (method) {
        case builtin_method::_size: {
            check_no_arguments(name, argc);
            return m.heap().make_integer(static_cast<int64_t>(size()));
        }
        case builtin_method::_clear: {
            check_no_arguments(name, argc);
            impl->bytes.clear();
            return null::get();
        }
        default:
            break;
        }
        return object::call_method(m, name, args, argc);
    }
}
