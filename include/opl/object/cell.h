/**
 * @file cell.h
 * @brief The cell type: a variable shared between a function and the
 *        functions defined inside it. Internal, not reachable from opl source.
 */

#ifndef _OPL_CELL_
#define _OPL_CELL_

#include "object.h"

namespace opl {
    /**
     * @brief A box around one variable.
     *
     * A function defined inside another function reads the local variables of
     * the outer one through cells. The variable lives in the cell, not in the
     * stack frame, so it stays alive after the outer function returns. The cell
     * is also what lets an inner function call itself or a function defined
     * after it: the variable is filled in after the function object is made,
     * and the function sees the new value.
     *
     * Assignment inside a function always creates a local variable, so an inner
     * function can read an outer variable but never assign to it.
     */
    class OPL_EXPORT cell final : public object {
    public:
        static constexpr object_type TYPE = object_type::_cell;

        /** @brief nullptr means the variable has not been assigned yet. */
        explicit cell(object* _value = nullptr);
        /** @brief The value, or nullptr if the variable has not been assigned yet. */
        object* get() const;
        void set(object* _value);

        const char* type_name() const override;
        void trace(gc& g) override;                 // the value
    private:
        object* value;
    };
}

#endif
