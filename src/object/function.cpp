/**
 * @file function.cpp
 * @brief Implementation of the function type.
 */

#include <opl/object/function.h>
#include <opl/object/cell.h>
#include <opl/object/code.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <string>

namespace opl {
    function::function(code* _body, cell* const* _cells, size_t _count)
        : body_code(_body), cells(nullptr), cell_total(_cells ? _count : 0) {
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
    const char* function::type_name() const {
        return "function";
    }
    string* function::to_string(vm& m) const {
        const std::string text = std::string("<function ") + body_code->name() + ">";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* function::call(vm&, object**, size_t argc) {
        if (argc != body_code->parameter_count()) {
            tools::fail("%s() takes %zu argument(s) but %zu were given",
                body_code->name(), body_code->parameter_count(), argc);
        }
        // TODO: run the body. This needs the interpreter, which does not exist
        // yet; it will push a frame for body_code with the arguments and the
        // cells, and run it. Until then there is nothing to call.
        tools::fail("cannot call '%s': the interpreter is not written yet", body_code->name());
    }
    void function::trace(gc& g) {
        g.mark(body_code);
        for (size_t i = 0; i < cell_total; ++i) {
            g.mark(cells[i]);
        }
    }
}
