/**
 * @file native_function.h
 * @brief The native_function type: a built-in function written in C++.
 */

#ifndef _OPL_NATIVE_FUNCTION_
#define _OPL_NATIVE_FUNCTION_

#include "object.h"

namespace opl {
    /**
     * @brief A function implemented in C++, e.g. print. It is stored in a global
     *        variable like any other function, and is called the same way.
     *
     * The syntax has no statement for output or input, so everything the
     * program does with the outside world goes through native functions.
     */
    class OPL_EXPORT native_function final : public object {
    public:
        static constexpr object_type TYPE = object_type::_native_function;

        /**
         * @brief Signature of the C++ function.
         *
         * Receives the arguments as they are, and must return an object, never
         * nullptr: return null::get() when there is nothing to return. It checks
         * argc itself and throws runtime_error on a wrong count or type.
         *
         * An argument may be an integer that is held in the pointer: use the
         * arguments through the class ops (object.h), and never dereference
         * one before its type is known. The same holds for every object* that
         * the library gives out.
         */
        using callback = object* (*)(vm& m, object** args, size_t argc);

        /**
         * @param _name Name for messages. Not copied: pass a string literal.
         * @param _fn   The C++ function.
         */
        native_function(const char* _name, callback _fn);

        const char* name() const;

        const char* type_name() const override;
        string* to_string(vm& m) const override;    // e.g. <native_function name>
        object* call(vm& m, object** args, size_t argc) override;
    private:
        const char* fn_name;
        callback fn;
    };
}

#endif
