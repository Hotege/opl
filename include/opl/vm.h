/**
 * @file vm.h
 * @brief The virtual machine. Only the part the object classes need exists for
 *        now: it owns the collector.
 */

#ifndef _OPL_VM_
#define _OPL_VM_

#include "gc.h"

namespace opl {
    /**
     * @brief Runs opl programs. The interpreter itself is not written yet.
     *
     * Every operation of an object that can allocate takes the vm, and
     * allocates through heap().
     */
    class OPL_EXPORT vm final {
    public:
        vm();
        ~vm();
        vm(const vm&) = delete;
        vm& operator=(const vm&) = delete;

        /** @brief The collector that owns every object of this vm. */
        gc& heap();
    private:
        class _vm* impl;        // pimpl: the actual state is defined in vm.cpp
    };
}

#endif
