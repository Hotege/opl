/**
 * @file string.cpp
 * @brief Implementation of the string type.
 */

#include <opl/object/string.h>
#include <opl/object/boolean.h>
#include <opl/object/integer.h>
#include <opl/object/list.h>
#include <opl/object/null.h>
#include <opl/vm.h>

#include "util.h"

#include <cstring>
#include <new>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace opl {
    namespace {
        constexpr const char* SPACE = " \t\r\n\v\f";
        constexpr size_t MAX_GSUB = size_t(1) << 30;

        void check_count(const char* name, size_t argc, size_t expected) {
            if (argc != expected) {
                tools::fail("%s() takes %zu argument(s) but %zu were given", name, expected, argc);
            }
        }
        std::string_view text_argument(const char* name, const object* o) {
            const string* s = object_cast<string>(o);
            if (!s) {
                tools::fail("%s() takes a string", name);
            }
            return std::string_view(s->data(), s->size());
        }
        string* new_string(vm& m, std::string_view text) {
            return m.heap().make<string>(text.data(), text.size());
        }
    }

    // Internal state of a string (the pimpl implementation class).
    class _string {
    public:
        std::string bytes;
    };

    namespace {
        // The index of a string subscript, which must be an integer in range.
        size_t check_index(const string& s, object* key) {
            int64_t v = 0;
            if (!ops::to_integer(key, v)) {
                tools::fail("string indices must be integers, not '%s'", ops::type_name(key));
            }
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
            tools::fail("a string item must be assigned a string, not '%s'", ops::type_name(value));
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
        case builtin_method::_index: {
            if (argc != 1 && argc != 2) {
                tools::fail("index() takes 1 or 2 arguments but %zu were given", argc);
            }
            const std::string_view text(data(), size());
            const std::string_view part = text_argument(name, args[0]);
            int64_t from = 0;
            if (argc == 2 && !ops::to_integer(args[1], from)) {
                tools::fail("index() takes an integer position");
            }
            if (from < 0) {
                from += static_cast<int64_t>(size());
            }
            if (from < 0 || static_cast<uint64_t>(from) > size()) {
                return null::get();
            }
            const size_t found = text.find(part, static_cast<size_t>(from));
            return found == std::string_view::npos ? static_cast<object*>(null::get())
                : m.heap().make_integer(static_cast<int64_t>(found));
        }
        case builtin_method::_has:
        case builtin_method::_start_with:
        case builtin_method::_end_with: {
            check_count(name, argc, 1);
            const std::string_view text(data(), size());
            const std::string_view part = text_argument(name, args[0]);
            bool found = false;
            if (method == builtin_method::_has) {
                found = text.find(part) != std::string_view::npos;
            } else if (part.size() <= text.size()) {
                found = text.substr(method == builtin_method::_start_with ? 0 : text.size() - part.size(),
                    part.size()) == part;
            }
            return boolean::get(found);
        }
        case builtin_method::_slice: {
            size_t start = 0, length = 0;
            if (!tools::slice_range(args, argc, size(), start, length)) {
                return null::get();
            }
            return new_string(m, std::string_view(data() + start, length));
        }
        case builtin_method::_split: {
            if (argc > 1) {
                tools::fail("split() takes at most 1 argument but %zu were given", argc);
            }
            const std::string_view text(data(), size());
            const std::string_view separator = argc == 1 ? text_argument(name, args[0]) : std::string_view(" ");
            list* parts = m.heap().make<list>();
            const auto add = [&](std::string_view part) {
                parts->append(new_string(m, part));
                m.heap().account(sizeof(object*));
            };
            if (separator == " ") {
                // At runs of white space, with no empty parts.
                for (size_t at = text.find_first_not_of(SPACE); at != std::string_view::npos;) {
                    const size_t end = text.find_first_of(SPACE, at);
                    add(text.substr(at, end == std::string_view::npos ? end : end - at));
                    at = text.find_first_not_of(SPACE, end);
                }
            } else if (separator.empty()) {
                for (size_t i = 0; i < text.size(); ++i) {
                    add(text.substr(i, 1));
                }
            } else {
                std::vector<std::string_view> found;
                size_t at = 0;
                for (size_t end; (end = text.find(separator, at)) != std::string_view::npos; at = end + separator.size()) {
                    found.push_back(text.substr(at, end - at));
                }
                found.push_back(text.substr(at));
                // As in Ruby, the empty parts at the end are dropped.
                while (!found.empty() && found.back().empty()) {
                    found.pop_back();
                }
                for (const std::string_view part : found) {
                    add(part);
                }
            }
            return parts;
        }
        case builtin_method::_strip: {
            check_count(name, argc, 0);
            const std::string_view text(data(), size());
            const size_t first = text.find_first_not_of(SPACE);
            return new_string(m, first == std::string_view::npos ? std::string_view()
                : text.substr(first, text.find_last_not_of(SPACE) - first + 1));
        }
        case builtin_method::_upcase:
        case builtin_method::_downcase: {
            check_count(name, argc, 0);
            std::string text(data(), size());
            const char from = method == builtin_method::_upcase ? 'a' : 'A';
            const char to = method == builtin_method::_upcase ? 'A' : 'a';
            for (char& c : text) {
                if (c >= from && c <= from + 25) {
                    c = static_cast<char>(c - from + to);
                }
            }
            return new_string(m, text);
        }
        case builtin_method::_gsub: {
            check_count(name, argc, 2);
            const std::string_view text(data(), size());
            const std::string_view part = text_argument(name, args[0]);
            const std::string_view with = text_argument(name, args[1]);
            std::string result;
            const auto add = [&](std::string_view piece) {
                if (piece.size() > MAX_GSUB - result.size()) {
                    tools::fail("gsub() would make a string that is too large");
                }
                result += piece;
            };
            if (part.empty()) {
                // Before every byte and at the end.
                for (size_t i = 0; i < text.size(); ++i) {
                    add(with);
                    add(text.substr(i, 1));
                }
                add(with);
            } else {
                size_t at = 0;
                for (size_t end; (end = text.find(part, at)) != std::string_view::npos; at = end + part.size()) {
                    add(text.substr(at, end - at));
                    add(with);
                }
                add(text.substr(at));
            }
            return new_string(m, result);
        }
        default:
            break;
        }
        return object::call_method(m, name, args, argc);
    }
}
