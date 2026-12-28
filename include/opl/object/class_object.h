/**
 * @file class_object.h
 * @brief The class type: what a class ... end statement makes.
 */

#ifndef _OPL_CLASS_OBJECT_
#define _OPL_CLASS_OBJECT_

#include "object.h"

#include <cstdint>

namespace opl {
    /** @brief What a member of a class is. The numbers are part of the bytecode. */
    enum class member_kind : uint8_t {
        _field = 0,         // an instance field: one slot in every instance
        _method = 1,        // a method, run with an instance as this
        _static_method = 2, // a method that belongs to the class, with no this
        _static_field = 3,  // one value that belongs to the class
    };
    /** @brief Who may use a member. The numbers are part of the bytecode. */
    enum class member_access : uint8_t {
        _public = 0,        // everyone
        _protected = 1,     // the class that declares it and the classes derived from it
        _private = 2,       // only the class that declares it
    };

    /**
     * @brief A class: its name, its base class and its members.
     *
     * A class is made by the vm when it runs a class statement. It is complete
     * at once: members are never added to it later. The member table holds the
     * members of the base classes too, so finding a member is one lookup, and
     * a method of a derived class that has the name of one of the base replaces
     * it (an override).
     *
     * The members of one class are:
     *   field          one slot in each instance, null until it is assigned
     *   method         a function that runs with an instance as this
     *   static method  a function that runs with no instance, called as
     *                  Name.method(...) (or through an instance)
     *   static field   one value shared by the class and its derived classes
     *
     * A name belongs to one kind of member: a derived class may override a
     * method with a method (or a static method with a static method), but it
     * cannot declare a field with a name that a base class already uses.
     *
     * Access follows C++. A private member is for the methods that were
     * written in the class that declares it, and the functions that are
     * defined inside them. A protected member is also for the methods of the
     * classes derived from it. The vm tells which class is running through
     * vm::running_class().
     *
     * A class cannot be called: an instance is made by new.
     *
     * A class refers to its base class, its methods and its static values.
     * A method refers back to its class (function::owner), so the collector
     * must handle the cycle.
     */
    class OPL_EXPORT class_object final : public object {
    public:
        static constexpr object_type TYPE = object_type::_class_object;

        /** @brief One entry of the member table. */
        struct member {
            member_kind kind;
            member_access access;
            class_object* declarer; // the class whose body declares it
            size_t index;           // field: slot in an instance; static field: slot in declarer
            function* fn;           // method and static method: the function; otherwise nullptr
        };

        /**
         * @param _name The name of the class, copied.
         * @param _base The base class, or nullptr.
         */
        class_object(const char* _name, class_object* _base);
        ~class_object() override;

        const char* name() const;
        class_object* base() const;
        /** @brief Whether this class is other, or has other as an ancestor. */
        bool derives_from(const class_object* other) const;
        /** @brief Number of slots of an instance: the fields of this class and of its bases. */
        size_t field_count() const;
        /** @brief The member with this name, or nullptr. Valid for as long as the class lives. */
        const member* find(const char* name) const;

        /**
         * @name Making the class
         * Each throws runtime_error if the name is already a member of this
         * class (a duplicate), or of a base class when it may not be replaced:
         * a field cannot replace anything, and a method can only replace a
         * method of the same kind.
         * @{
         */
        void add_field(const char* name, member_access access);
        /** @param fn The function of the method. The vm has set its owner to this class. */
        void add_method(const char* name, member_access access, function* fn, bool is_static);
        /** @param value The first value of the field. Not nullptr. */
        void add_static_field(const char* name, member_access access, object* value);
        /** @} */

        /**
         * @brief Throws a runtime_error unless code that runs in the class
         *        caller may use the member. caller is nullptr for code that
         *        was not written in a class.
         */
        static void check_access(const member& mem, const char* name, const class_object* caller);
        /** @brief The value of a static field. */
        static object* static_value(const member& mem);
        static void set_static_value(const member& mem, object* value);

        /**
         * @brief The function that a call of the method name runs.
         *
         * Throws if there is no such member, if it is a field, if caller may
         * not use it, or, when instance_methods is false, if it is a method that
         * needs an instance: a call on the class itself can only run a static
         * method.
         */
        function* lookup_method(const char* name, const class_object* caller, bool instance_methods) const;
        /**
         * @brief The method init that new runs, or nullptr if there is none.
         *        Throws if there is one that caller may not use.
         */
        function* constructor(const class_object* caller) const;

        const char* type_name() const override;        // "class"
        string* to_string(vm& m) const override;       // <class Name>
        object* call(vm& m, object** args, size_t argc) override;   // always an error: use new
        function* find_method(vm& m, const char* name) override;    // a static method
        object* get_attr(vm& m, const char* name) override;         // a static field
        void set_attr(vm& m, const char* name, object* value) override;
        void trace(gc& g) override;
    private:
        friend class _vm;
        uint64_t serial;            // never used by another class, for the caches of the vm
        class _class_object* impl;  // pimpl: no STL type in the class layout
    };
}

#endif
