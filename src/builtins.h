/**
 * @file builtins.h
 * @brief The global functions of every vm, besides print. Internal.
 */

#ifndef _OPL_BUILTINS_
#define _OPL_BUILTINS_

#include <opl/vm.h>

namespace opl {
    /** @brief Defines input, str, int and fixed as globals of the vm. */
    void define_builtins(vm& m);
}

#endif
