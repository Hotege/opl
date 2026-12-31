/**
 * @file string.h
 * @brief The string type: a mutable sequence of bytes.
 */

#ifndef _OPL_STRING_
#define _OPL_STRING_

#include "object.h"

namespace opl {
    /**
     * @brief A string such as "hello". Mutable, like std::string.
     *
     * The length and the index count bytes, not characters, so "ab" has size 2
     * and a UTF-8 character can take several positions. The text may contain
     * '\0', and data() is also null-terminated for convenience.
     *
     * Two names refer to the same object after b = a, so a change made through
     * one is seen through the other. Because of that:
     *   - evaluating a string literal creates a new string from the constant,
     *     it never hands out the constant itself;
     *   - a dict copies a string when it is used as a key.
     *
     * Operations:
     *   a + b       a new string; b must be a string
     *   a += b      appends to a in place and keeps the object; b must be a string
     *   s[i]        a new one-byte string. An index out of range is a runtime
     *               error, a negative index is out of range.
     *   s[i] = v    replaces the byte at i in place; v must be a string of
     *               exactly one byte
     *   < <= > >=   compare byte by byte, as unsigned values, against a string
     *   == != eql   same bytes
     *
     * Methods:
     *   s.size()    the number of bytes, as an integer
     *   s.clear()   removes all bytes, in place
     * These leave s alone. Their results are new objects.
     *   s.index(t) s.index(t, from)   where t is first found, or null
     *   s.has(t) s.start_with(t) s.end_with(t)     booleans
     *   s.slice(i) s.slice(i, n)      one byte or up to n, or null; a negative
     *                                 i counts from the end
     *   s.split() s.split(sep)        a list; at white space without sep
     *   s.strip()                     without the white space at both ends
     *   s.upcase() s.downcase()       ASCII letters only
     *   s.gsub(old, new)              every old replaced by new
     */
    class OPL_EXPORT string final : public object {
    public:
        static constexpr object_type TYPE = object_type::_string;

        /** @brief Copies a null-terminated text. nullptr is the empty string. */
        explicit string(const char* _data);
        /** @brief Copies size bytes, which may contain '\0'. */
        string(const char* _data, size_t _size);
        ~string() override;

        /** @brief The bytes, null-terminated. Invalid after the string changes. */
        const char* data() const;
        size_t size() const;
        /** @brief Appends size bytes in place. */
        void append(const char* _data, size_t _size);

        const char* type_name() const override;
        size_t memory_size() const override;
        bool truthy() const override;               // false when empty
        size_t hash() const override;               // of the bytes
        bool equals(const object* rhs) const override;
        bool eql(const object* rhs) const override;
        string* to_string(vm& m) const override;    // a copy
        object* binary(vm& m, binary_op op, object* rhs) override;      // _add only
        object* assign_op(vm& m, binary_op op, object* rhs) override;   // _add in place
        bool compare(compare_op op, const object* rhs) const override;
        object* get_index(vm& m, object* key) override;
        void set_index(vm& m, object* key, object* value) override;
        object* call_method(vm& m, const char* name, object** args, size_t argc) override;
    private:
        friend class _vm;
        // call_method() with the name already looked up, for the vm.
        object* call_builtin(vm& m, builtin_method method, const char* name, object** args, size_t argc);
        class _string* impl;      // pimpl: the actual state is defined in string.cpp
        // The state lives here, so that it needs no allocation of its own.
        static constexpr size_t ROOM = 48;
        alignas(void*) unsigned char room[ROOM];
    };
}

#endif
