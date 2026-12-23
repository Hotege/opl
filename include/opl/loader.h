/**
 * @file loader.h
 * @brief Loader interface: compiles a program that is made of several files.
 */

#ifndef _OPL_LOADER_
#define _OPL_LOADER_

#include "config.h"

namespace opl {
    class vm;
    class code;

    /**
     * @brief Compiles a source file and every file that it requires.
     *
     * The path of a require statement is relative to the directory of the file
     * that contains it (an absolute path is used as it is), and it is the full
     * name of the file, extension included. Each file is compiled once, however
     * many files require it and however its path is written.
     *
     * A file must not require itself, directly or through other files. Such a
     * circle is a compile error that names the files in it, so nothing of the
     * program runs.
     *
     * Typical usage:
     * @code
     *   opl::vm m;
     *   opl::loader load(m);
     *   opl::code* program = load.load_file("main.opl");
     *   if (!program) {
     *       // see load.error_message()
     *   } else if (!m.run(program)) {
     *       // see m.error_message()
     *   }
     * @endcode
     */
    class OPL_EXPORT loader final {
    public:
        /** @param _vm The vm that makes the code. It must outlive the loader. */
        explicit loader(vm& _vm);
        ~loader();
        loader(const loader&) = delete;
        loader& operator=(const loader&) = delete;

        /**
         * @brief Reads and compiles a file and the files that it requires.
         *
         * Each call reads the files again. As with compiler::result(), the vm
         * does not keep the code alive until it runs it.
         * @param path The file of the program.
         * @return The code of the program, or nullptr on an error.
         */
        code* load_file(const char* path);
        /**
         * @brief The error of the last load_file(), or an empty string.
         *
         * It starts with the file, and for an error in the source also the line
         * and the column (both 1-based, the column in bytes), like
         * "lib/a.opl:3:5: message". Files are named relative to the directory of
         * the file of the program.
         * @return Pointer to an internal string, valid until the next load_file().
         */
        const char* error_message() const;
    private:
        class _loader* impl;    // pimpl: the actual state is defined in loader.cpp
    };
}

#endif
