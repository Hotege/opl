/**
 * @file dict.h
 * @brief The dict type: a hash table that remembers the order of insertion.
 */

#ifndef _OPL_DICT_
#define _OPL_DICT_

#include "object.h"

namespace opl {
    /**
     * @brief A dictionary such as {"x": 1, "y": 2.5}. Mutable.
     *
     * Entries are read and written with d["x"], and only like that: d.x is not
     * a key access. Entries are kept in the order they were first inserted.
     * Setting a key that is already there changes its value and keeps its place.
     *
     * Keys are compared with eql(), not ==, so 1 and 1.0 are two different
     * keys. Any object except a dict can be a key; hash() of a dict throws. A
     * key is added as a copy when it is a string, so changing the original
     * afterwards cannot break the table.
     *
     * Operations:
     *   d[k]        the value. A key that is not there is a runtime error.
     *   d[k] = v    adds or replaces an entry, in place
     *   == !=       same keys (by eql) with equal values (by ==), in any order.
     *               Must not recurse forever on a dict that contains itself.
     *   truthy      false when empty
     *
     * Methods:
     *   d.size()    the number of entries, as an integer
     *   d.has(k)    whether the key is there, as a boolean
     *   d.remove(k) removes the entry, and is a runtime error if it is not there
     *   d.clear()   removes all entries
     *   d.keys()      a new list of the keys, in insertion order; strings are copies
     */
    class OPL_EXPORT dict final : public object {
    public:
        static constexpr object_type TYPE = object_type::_dict;

        dict();
        ~dict() override;

        /** @brief Number of entries. */
        size_t size() const;
        /** @brief The value of the key, or nullptr if it is not there. */
        object* get(const object* key) const;
        /**
         * @brief Adds or replaces an entry. A string key is copied through the vm.
         *        Throws runtime_error if the key cannot be hashed.
         */
        void set(vm& m, object* key, object* value);
        /** @brief Removes an entry. Returns false if the key was not there. */
        bool remove(const object* key);
        void clear();
        /**
         * @brief Reads an entry by its position in insertion order.
         * @param key   Receives the key on success; left unchanged on failure.
         * @param value Receives the value on success; left unchanged on failure.
         * @param index 0-based, below size().
         * @return true if the index is valid.
         */
        bool get_entry(object*& key, object*& value, size_t index) const;

        const char* type_name() const override;
        size_t memory_size() const override;
        bool truthy() const override;               // false when empty
        size_t hash() const override;               // always throws
        bool equals(const object* rhs) const override;
        string* to_string(vm& m) const override;    // e.g. {"x": 1}; must handle a dict that contains itself
        object* get_index(vm& m, object* key) override;
        void set_index(vm& m, object* key, object* value) override;
        object* call_method(vm& m, const char* name, object** args, size_t argc) override;
        void trace(gc& g) override;                 // every key and every value
    private:
        friend class _vm;
        // call_method() with the name already looked up, for the vm.
        object* call_builtin(vm& m, builtin_method method, const char* name, object** args, size_t argc);
        class _dict* impl;      // pimpl: the actual state is defined in dict.cpp
        // The state lives here, so that it needs no allocation of its own.
        static constexpr size_t ROOM = 96;
        alignas(void*) unsigned char room[ROOM];
    };
}

#endif
