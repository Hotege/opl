
#ifndef _OPL_CONFIG_
#define _OPL_CONFIG_

#if defined(_WIN32)
    #if defined(OPL_BUILD_SHARED)
        #define OPL_EXPORT __declspec(dllexport)
    #elif defined(OPL_USE_SHARED)
        #define OPL_EXPORT __declspec(dllimport)
    #else
        #define OPL_EXPORT
    #endif
    #define OPL_LOCAL
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(OPL_BUILD_SHARED) || defined(OPL_USE_SHARED)
        #define OPL_EXPORT __attribute__((visibility("default")))
        #define OPL_LOCAL __attribute__((visibility("hidden")))
    #else
        #define OPL_EXPORT
        #define OPL_LOCAL
    #endif
#else
    #define OPL_EXPORT
    #define OPL_LOCAL
#endif

#endif
