/**
 * @file object.h
 * @brief Base class of every value in the opl language, plus the operator
 *        enums and the error type shared by all object classes.
 *
 * In opl every value is an object, including integers, floats and booleans.
 * Objects are created and owned by the garbage collector (mark and sweep), so
 * they are never copied and never deleted by hand.
 *
 * Every operation has a default implementation that reports "unsupported" by
 * throwing runtime_error. A concrete class overrides only what it supports,
 * so a missing override is a runtime error and not a compile error. The
 * exception is caught by the vm and never leaves the library.
 *
 * Operations that can allocate a new object take the vm, which owns the
 * collector. Predicates (truthy, hash, equals, eql, compare) never allocate.
 *
 * Classes:
 *   values      integer, fixed, boolean, string, dict, list, null
 *   callables   function, native_function
 *   user types  class_object (a class), instance (an object made by new)
 *   internal    code, cell   (not reachable from opl source code)
 */

#ifndef _OPL_OBJECT_
#define _OPL_OBJECT_

#include "../config.h"

#include <cstdint>

namespace opl {
    class OPL_EXPORT vm;        // owns the collector, see vm.h
    class OPL_EXPORT gc;        // mark and sweep collector, see gc.h
    class OPL_EXPORT string;
    class OPL_EXPORT integer;
    class OPL_EXPORT fixed;
    class OPL_EXPORT function;
    class OPL_EXPORT class_object;

    /** @brief Prefix operators. ! is not here: it is truthy() negated. */
    enum class unary_op {
        _neg,       // -x
        _b_not,     // ~x
    };
    /**
     * @brief Binary operators that take two operands and produce an object.
     *
     * Also used by compound assignment: += is _add, //= is _i_div, and so on.
     * && and || are not here: they short-circuit, so the compiler turns them
     * into jumps. The same goes for &&= and ||=.
     */
    enum class binary_op {
        _add,       // +
        _sub,       // -
        _mul,       // *
        _div,       // /
        _i_div,     // //
        _mod,       // %
        _pow,       // **
        _b_and,     // &
        _b_or,      // |
        _b_xor,     // ^
        _l_shift,   // <<
        _r_shift,   // >>
    };
    /** @brief Ordering operators. == and != use equals() instead. */
    enum class compare_op {
        _lt,        // <
        _le,        // <=
        _gt,        // >
        _ge,        // >=
    };

    /**
     * @brief A runtime error of the opl program: a type error, an index out
     *        of range, a division by zero, and so on.
     *
     * The message is copied into a fixed buffer and cut if it is too long, so
     * no STL type is part of the class layout. Thrown by the object classes
     * and caught by the vm.
     */
    class OPL_EXPORT runtime_error final {
    public:
        explicit runtime_error(const char* _message);
        const char* what() const;
    private:
        char message[256];
    };

    /**
     * @brief Which class an object is, to tell without run time type
     *        information. _other is a class that the library does not know.
     */
    /** @brief The methods of the builtin types, so that the vm need not compare names. */
    enum class builtin_method : uint8_t {
        _none = 0, _size, _append, _insert, _pop, _remove, _has, _clear,
    };

    enum class object_type : uint8_t {
        _other, _integer, _fixed, _boolean, _string, _dict, _list, _null,
        _function, _native_function, _class_object, _instance, _code, _cell,
    };

    /**
     * @brief Base class of all values.
     *
     * Not copyable. Allocate objects through the collector, never with a plain
     * new, or they will not be traced.
     */
    class OPL_EXPORT object {
    public:
        virtual ~object();
        object(const object&) = delete;
        object& operator=(const object&) = delete;

        /** @brief The class of this object, see object_cast(). */
        object_type type() const {
            return tag;
        }
        /** @brief Name of the type for error messages, e.g. "integer". Never null. */
        virtual const char* type_name() const = 0;

        /**
         * @brief Truth value, used by if, while, ! && and ||.
         *
         * Default: true. integer and fixed are false for 0, string and dict
         * for empty, boolean for false, and null is always false.
         */
        virtual bool truthy() const;
        /**
         * @brief Hash for use as a dict key. Must agree with eql(): objects
         *        that are eql() have the same hash.
         *
         * Default: the address of the object. dict throws, because it cannot
         * be a key.
         */
        virtual size_t hash() const;
        /**
         * @brief The == operator. Default: same object.
         *
         * Never throws for a different type, it just returns false. integer
         * and fixed compare by value with each other, so 1 == 1.0.
         */
        virtual bool equals(const object* rhs) const;
        /**
         * @brief Key equality of a dict, like Ruby's eql?. Default: same object.
         *
         * Stricter than equals(): the type must match too, so 1 and 1.0 are two
         * different keys although 1 == 1.0.
         */
        virtual bool eql(const object* rhs) const;
        /** @brief Text of the value, as a new string. */
        virtual string* to_string(vm& m) const;

        /** @brief -x and ~x. Returns a new object. */
        virtual object* unary(vm& m, unary_op op);
        /** @brief a op b for every binary_op. Returns a new object. */
        virtual object* binary(vm& m, binary_op op, object* rhs);
        /**
         * @brief a op= b. Returns the object that the target must refer to
         *        afterwards.
         *
         * Default: binary(m, op, rhs), which gives a new object and leaves this
         * one alone. string overrides it for += to append in place and return
         * this. The compiler must not turn a op= b into a = a op b.
         */
        virtual object* assign_op(vm& m, binary_op op, object* rhs);
        /** @brief a < b, a <= b, a > b and a >= b. */
        virtual bool compare(compare_op op, const object* rhs) const;

        /** @brief a[key] */
        virtual object* get_index(vm& m, object* key);
        /** @brief a[key] = value. Changes this object in place. */
        virtual void set_index(vm& m, object* key, object* value);

        /** @brief a(args...). Returns the result, never null. */
        virtual object* call(vm& m, object** args, size_t argc);
        /**
         * @brief a.name(args...). The built-in methods of the type, looked up
         *        by name. Returns the result, never null.
         *
         * A name that is not a method is an error. There is no fallback to a
         * dict key: use d["name"]() for that.
         */
        virtual object* call_method(vm& m, const char* name, object** args, size_t argc);

        /**
         * @brief The method that a call a.name(args...) runs, when it is a
         *        function written in opl, or nullptr when the method is a
         *        built-in one that call_method() runs.
         *
         * The vm asks this first. A method written in opl must run in the vm's
         * own loop, as a new frame, and not through call_method(): a call of
         * call_method() would run it on the C++ stack, where a recursive method
         * would overflow it, and where the collector must not run. The object
         * itself is the first operand of the call: the method reads it as this.
         *
         * Default: nullptr. instance and class_object throw when the name is
         * not a method they can run.
         */
        virtual function* find_method(vm& m, const char* name);

        /**
         * @brief x.name without parentheses: a field of an instance or a static
         *        field of a class. Default: a runtime error, which is what the
         *        other types do: a name after a dot is only a method when it is
         *        called, and is never a dict key.
         */
        virtual object* get_attr(vm& m, const char* name);
        /** @brief x.name = value. Default: a runtime error, like get_attr(). */
        virtual void set_attr(vm& m, const char* name, object* value);

        /**
         * @brief Bytes that the contents of this object take besides the object
         *        itself, roughly. Default: 0. The collector uses it to decide
         *        when to run.
         */
        virtual size_t memory_size() const;
        /**
         * @brief Tells the collector about every object this one refers to,
         *        by calling g.mark() on each. Default: refers to nothing.
         */
        virtual void trace(gc& g);
    protected:
        explicit object(object_type _kind = object_type::_other);
    private:
        friend class gc;
        object* gc_next;    // next object in the collector's list of all objects
        bool gc_marked;     // reached during the current collection
        const object_type tag;
        uint16_t gc_block;  // size of the pooled memory block it is in, or 0
    };

    /**
     * @brief o as a T, or nullptr if it is null or of another class. Like
     *        dynamic_cast, but it only reads the type of the object. T is one
     *        of the classes of the library.
     */
    template<class T>
    T* object_cast(object* o) {
        return o && o->type() == T::TYPE ? static_cast<T*>(o) : nullptr;
    }
    template<class T>
    const T* object_cast(const object* o) {
        return o && o->type() == T::TYPE ? static_cast<const T*>(o) : nullptr;
    }
}

#endif
