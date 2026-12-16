/**
 * @file config.h
 * @brief Symbol export / visibility macros that hide the platform differences
 *        in building and consuming a shared library.
 *
 * Provided macros:
 *   - OPL_EXPORT: marks classes and functions exposed to users of the library
 *   - OPL_LOCAL : marks symbols that are internal to the library
 *
 * Their values depend on two build switches:
 *   - OPL_BUILD_SHARED: the opl shared library itself is being compiled
 *                       (already defined in src/CMakeLists.txt)
 *   - OPL_USE_SHARED  : code that links against the opl shared library is
 *                       being compiled
 */

#ifndef _OPL_CONFIG_
#define _OPL_CONFIG_

#include <cstddef>  // size_t, used by the public headers

#if defined(_WIN32)
    // Windows: DLL symbols must be explicitly exported or imported.
    #if defined(OPL_BUILD_SHARED)
        // Building the DLL: export the symbols.
        #define OPL_EXPORT __declspec(dllexport)
    #elif defined(OPL_USE_SHARED)
        // Using the DLL: import the symbols from it.
        #define OPL_EXPORT __declspec(dllimport)
    #else
        // Neither switch is defined (e.g. static linking): no decoration.
        #define OPL_EXPORT
    #endif
    // Symbols are not exported by default on Windows, so nothing is needed.
    #define OPL_LOCAL
#elif defined(__GNUC__) || defined(__clang__)
    // GCC / Clang: symbol visibility is controlled by the visibility attribute.
    #if defined(OPL_BUILD_SHARED) || defined(OPL_USE_SHARED)
        #define OPL_EXPORT __attribute__((visibility("default")))
        #define OPL_LOCAL __attribute__((visibility("hidden")))
    #else
        #define OPL_EXPORT
        #define OPL_LOCAL
    #endif
#else
    // Other compilers: no special handling.
    #define OPL_EXPORT
    #define OPL_LOCAL
#endif

#endif
