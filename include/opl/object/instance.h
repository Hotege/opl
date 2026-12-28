/**
 * @file instance.h
 * @brief The instance type: an object made by new.
 */

#ifndef _OPL_INSTANCE_
#define _OPL_INSTANCE_

#include "object.h"

namespace opl {
    /**
     * @brief An object of a user defined class.
     *
     * It is its class and one slot for each instance field of the class and of
     * its base classes. Every slot is null until it is assigned. Fields are
     * declared by the class, so reading or assigning a name that the class
     * does not declare is a runtime error: there are no fields made on the
     * fly.
     *
     * As with a dict, the parentheses decide what a name after a dot is.
     * x.name(...) runs the method name, and x.name is a field. A function that
     * is stored in a field cannot be called as x.name(...): read it into a
     * variable first.
     *
     * The type name, in error messages, is the name of the class. Instances
     * are compared by identity and are always true in a condition.
     */
    class OPL_EXPORT instance final : public object {
    public:
        static constexpr object_type TYPE = object_type::_instance;

        /** @param _cls The class. Every field starts as null. */
        explicit instance(class_object* _cls);
        ~instance() override;

        class_object* cls() const;

        const char* type_name() const override;     // the name of the class
        string* to_string(vm& m) const override;    // <Name object>
        function* find_method(vm& m, const char* name) override;
        object* get_attr(vm& m, const char* name) override;
        void set_attr(vm& m, const char* name, object* value) override;
        void trace(gc& g) override;                 // the class and every field
    private:
        class_object* klass;
        friend class _vm;
        static constexpr size_t INLINE_SLOTS = 4;
        object** slots;         // slot_total pointers, never nullptr inside: few, or an owned array
        size_t slot_total;
        object* few[INLINE_SLOTS];
    };
}

#endif
