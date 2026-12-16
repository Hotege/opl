/**
 * @file opl.h
 * @brief Base header of the opl library, providing version queries.
 *
 * lexer.h, parser.h and compiler.h all include this file, directly or
 * indirectly. The version number comes from project(opl VERSION ...) in the
 * root CMakeLists.txt; the functions below are implemented by a file that
 * CMake generates from src/version.cpp.in at configure time.
 */

#ifndef _OPL_H_
#define _OPL_H_

#include "config.h"

namespace opl {
    /**
     * @brief Returns the full version string, e.g. "1.0.0".
     * @return Pointer to a static string. The caller must not free it.
     */
    OPL_EXPORT const char* version(void);
    /** @brief Returns the major version number, e.g. 1 in "1.2.3". */
    OPL_EXPORT int version_major(void);
    /** @brief Returns the minor version number, e.g. 2 in "1.2.3". */
    OPL_EXPORT int version_minor(void);
    /** @brief Returns the patch version number, e.g. 3 in "1.2.3". */
    OPL_EXPORT int version_patch(void);
}

#endif
