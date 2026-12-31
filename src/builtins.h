/**
 * @file builtins.h
 * @brief The global function input of every vm. Internal.
 */

#ifndef _OPL_BUILTINS_
#define _OPL_BUILTINS_

#include <opl/vm.h>

namespace opl {
    /** @brief Defines input as a global of the vm. */
    void define_builtins(vm& m);
}

#endif
