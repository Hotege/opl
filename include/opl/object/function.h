/**
 * @file function.h
 * @brief The function type: a function defined in opl code.
 */

#ifndef _OPL_FUNCTION_
#define _OPL_FUNCTION_

#include "object.h"

namespace opl {
    class OPL_EXPORT code;
    class OPL_EXPORT cell;

    /**
     * @brief A function made by a function ... end statement.
     *
     * It is the code of the body plus the cells of the outer variables the body
     * reads, which is empty for a function defined at the top level. Executing
     * the statement creates a new function object each time, so a function
     * defined inside a loop or inside another function gets its own cells.
     *
     * Calling it with the wrong number of arguments is a runtime error.
     *
     * A function refers to its code and its cells, and a cell can refer back to
     * the function (a nested function that calls itself), so reference counting
     * would leak here. The collector must handle such cycles.
     *
     * A method, and a function defined inside a method, also knows the class
     * in which it was written (owner()). The vm uses it to decide who may use
     * a private or protected member, and to find the base class for super.
     * A function that was not written in a class has no owner.
     */
    class OPL_EXPORT function final : public object {
    public:
        static constexpr object_type TYPE = object_type::_function;

        /**
         * @param _body  The compiled body.
         * @param _cells The captured cells, copied. May be nullptr if count is 0.
         * @param _count Number of cells.
         */
        function(code* _body, cell* const* _cells, size_t _count);
        ~function() override;

        code* body() const {
            return body_code;
        }
        size_t cell_count() const;
        /** @brief Reads a captured cell, or returns nullptr if the index is invalid. */
        cell* get_cell(size_t index) const {
            return index < cell_total ? cells[index] : nullptr;
        }
        /** @brief The class in which the function was written, or nullptr. */
        class_object* owner() const {
            return owner_class;
        }
        void set_owner(class_object* _owner);

        const char* type_name() const override;
        string* to_string(vm& m) const override;    // e.g. <function name>
        object* call(vm& m, object** args, size_t argc) override;
        void trace(gc& g) override;                 // the code, every cell and the owner
    private:
        code* body_code;
        static constexpr size_t INLINE_CELLS = 2;
        cell** cells;           // cell_total pointers: few, or an owned array
        cell* few[INLINE_CELLS];
        size_t cell_total;
        class_object* owner_class;
    };
}

#endif
