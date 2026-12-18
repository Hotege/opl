/**
 * @file vm.cpp
 * @brief Implementation of the virtual machine. For now it only owns the collector.
 */

#include <opl/vm.h>

namespace opl {
    // Internal state of the vm (the pimpl implementation class).
    class _vm {
    public:
        gc heap;
    };

    vm::vm() : impl(new _vm()) {
    }
    vm::~vm() {
        delete impl;
    }
    gc& vm::heap() {
        return impl->heap;
    }
}
