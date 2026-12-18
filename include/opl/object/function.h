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
     */
    class OPL_EXPORT function final : public object {
    public:
        /**
         * @param _body  The compiled body.
         * @param _cells The captured cells, copied. May be nullptr if count is 0.
         * @param _count Number of cells.
         */
        function(code* _body, cell* const* _cells, size_t _count);
        ~function() override;

        code* body() const;
        size_t cell_count() const;
        /** @brief Reads a captured cell, or returns nullptr if the index is invalid. */
        cell* get_cell(size_t index) const;

        const char* type_name() const override;
        string* to_string(vm& m) const override;    // e.g. <function name>
        object* call(vm& m, object** args, size_t argc) override;
        void trace(gc& g) override;                 // the code and every cell
    private:
        code* body_code;
        cell** cells;           // owned array of cell_total pointers
        size_t cell_total;
    };
}

#endif
