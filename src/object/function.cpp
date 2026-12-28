/**
 * @file function.cpp
 * @brief Implementation of the function type.
 */

#include <opl/object/function.h>
#include <opl/object/cell.h>
#include <opl/object/class_object.h>
#include <opl/object/code.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <string>

namespace opl {
    function::function(code* _body, cell* const* _cells, size_t _count) : object(object_type::_function), body_code(_body), cells(nullptr), cell_total(_cells ? _count : 0), owner_class(nullptr) {
        if (cell_total) {
            cells = new cell*[cell_total];
            for (size_t i = 0; i < cell_total; ++i) {
                cells[i] = _cells[i];
            }
        }
    }
    function::~function() {
        delete[] cells;
    }
    code* function::body() const {
        return body_code;
    }
    size_t function::cell_count() const {
        return cell_total;
    }
    cell* function::get_cell(size_t index) const {
        return index < cell_total ? cells[index] : nullptr;
    }
    class_object* function::owner() const {
        return owner_class;
    }
    void function::set_owner(class_object* _owner) {
        owner_class = _owner;
    }
    const char* function::type_name() const {
        return "function";
    }
    string* function::to_string(vm& m) const {
        const std::string text = std::string("<function ") + body_code->name() + ">";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* function::call(vm& m, object** args, size_t argc) {
        // The vm checks the number of arguments, and runs the body.
        return m.call_function(this, args, argc);
    }
    void function::trace(gc& g) {
        g.mark(body_code);
        g.mark(owner_class);
        for (size_t i = 0; i < cell_total; ++i) {
            g.mark(cells[i]);
        }
    }
}
