/**
 * @file cell.cpp
 * @brief Implementation of the cell type.
 */

#include <opl/object/cell.h>
#include <opl/gc.h>

namespace opl {
    cell::cell(object* _value) : object(object_type::_cell), value(_value) {
    }
    object* cell::get() const {
        return value;
    }
    void cell::set(object* _value) {
        value = _value;
    }
    const char* cell::type_name() const {
        return "cell";
    }
    void cell::trace(gc& g) {
        g.mark(value);
    }
}
