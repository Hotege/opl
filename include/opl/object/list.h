/**
 * @file list.h
 * @brief The list type: a sequence of objects that can grow and shrink.
 */

#ifndef _OPL_LIST_
#define _OPL_LIST_

#include "object.h"

#include <vector>

namespace opl {
    /**
     * @brief A list such as [1, "s", obj]. Mutable.
     *
     * The items can be of any type, mixed freely. They are references: putting
     * an object into a list does not copy it, so a later change of a string, a
     * dict, a list or an instance is seen through the list too.
     *
     * Operations:
     *   a[i]        the item. i is an integer from 0 to size() - 1; anything
     *               else is a runtime error.
     *   a[i] = v    replaces an item, in place
     *   == !=       same size with equal items (by ==), in the same order.
     *               Must not recurse forever on a list that contains itself.
     *   truthy      false when empty
     *
     * A list cannot be a dict key, because it can change.
     *
     * Methods:
     *   a.size()        the number of items, as an integer
     *   a.append(v)     adds v at the end
     *   a.insert(i, v)  adds v before position i, from 0 to size()
     *   a.pop()         removes the last item and returns it; a runtime error
     *                   if the list is empty
     *   a.remove(i)     removes the item at position i
     *   a.has(v)        whether an item is == v, as a boolean
     *   a.clear()       removes all items
     *   a.index(v)      the position of the first item == v, or null
     *   a.slice(i)      the item at i, or null; a negative i counts from the end
     *   a.slice(i, n)   a new list of up to n items from i, or null
     *   a.join(sep)     the items as text with sep ("" without it) between
     *                   them; a list inside is joined too, null is empty
     *   a.sort()        a new list in ascending order, of numbers or of strings
     *   a.reverse()     a new list in the opposite order
     *   a + b           a new list with the items of both
     */
    class OPL_EXPORT list final : public object {
    public:
        static constexpr object_type TYPE = object_type::_list;

        list();
        ~list() override;

        /** @brief Number of items. */
        size_t size() const;
        /** @brief The item at the position, or nullptr if it is out of range. */
        object* get(size_t index) const;
        /** @brief Adds an item at the end. */
        void append(object* value);

        const char* type_name() const override;
        size_t memory_size() const override;
        bool truthy() const override;               // false when empty
        size_t hash() const override;               // always throws
        bool equals(const object* rhs) const override;
        string* to_string(vm& m) const override;    // e.g. [1, "s"]; must handle a list that contains itself
        object* get_index(vm& m, object* key) override;
        void set_index(vm& m, object* key, object* value) override;
        object* binary(vm& m, binary_op op, object* rhs) override;     // + only
        object* call_method(vm& m, const char* name, object** args, size_t argc) override;
        void trace(gc& g) override;                 // every item
    private:
        friend class _vm;
        static object* new_list(vm& m, const std::vector<object*>& items);
        // Makes these the items, with one allocation: for a list literal.
        void assign(object* const* items, size_t count);
        // call_method() with the name already looked up, for the vm.
        object* call_builtin(vm& m, builtin_method method, const char* name, object** args, size_t argc);
        class _list* impl;      // pimpl: the actual state is defined in list.cpp
        // The state lives here, so that it needs no allocation of its own.
        static constexpr size_t ROOM = 56;
        alignas(void*) unsigned char room[ROOM];
    };
}

#endif
