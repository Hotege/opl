/**
 * @file serializer.h
 * @brief Serializer interface: writes compiled code to a bytecode file and
 *        reads it back.
 */

#ifndef _OPL_SERIALIZER_
#define _OPL_SERIALIZER_

#include "config.h"

#include <cstdint>

namespace opl {
    class vm;
    class code;

    /**
     * @brief Version of the file format and of the instruction set.
     *
     * A file of another version is rejected. Raise it whenever the layout below
     * changes, or an opcode, its operands or the numbering of the opcodes, of
     * the operators or of the member flags changes.
     */
    constexpr uint16_t BYTECODE_VERSION = 1;

    /**
     * @brief Saves a compiled program as one file, and loads it again.
     *
     * The file holds the program, every function in it and every required
     * file, so running it needs no source.
     *
     * Layout. All integers are little-endian.
     * @code
     *   header   u8[4] magic 7F 4F 50 4C, u16 version, u16 flags (bit 0: lines),
     *            u32 payload size, u32 CRC-32 of the payload
     *   payload  u32 n, n times { u32 length, bytes }       the string table
     *            u32 n, n times code                        the code table
     *   code     u32 name, u32 file                         string indices
     *            u32 local_count, u32 stack_size
     *            u16 n, n times u32                         parameters
     *            u32 n, n times u32                         names
     *            u32 n, n times { u8 tag, value }           constants
     *            u32 n, bytes                               instructions
     *            u32 n, n times { u32 offset, u32 line }    only with flag bit 0
     *   value    tag 1 integer: i64; tag 2 fixed: the 64 bits of the double;
     *            tag 3 string: u32 string index; tag 4 code: u32 code index
     * @endcode
     *
     * The code table is flat: a code object that is referred to from several
     * places (a file that is required twice) is stored once, which is what
     * makes it run once. A code constant refers to an earlier entry only, and
     * the last entry is the program.
     *
     * Trust. load_file() checks the checksum, the layout and every operand,
     * jump and stack depth. It does not check the types of the values that
     * instructions meet at run time, so a file made by hand can still crash
     * the vm. Only run bytecode files from sources that you trust.
     */
    class OPL_EXPORT serializer final {
    public:
        /** @param _vm The vm that makes the loaded code. It must outlive the serializer. */
        explicit serializer(vm& _vm);
        ~serializer();
        serializer(const serializer&) = delete;
        serializer& operator=(const serializer&) = delete;

        /** @brief Whether the file can be read and starts with the magic number. */
        static bool is_bytecode_file(const char* path);

        /**
         * @brief Writes a compiled program to a file, replacing it if it exists.
         *
         * The bytes go to a temporary file beside it first, so a failure leaves
         * an existing file as it was.
         * @param strip Leave out the line numbers.
         * @return false on an error, see error_message().
         */
        bool save_file(const code* program, const char* path, bool strip = false);
        /**
         * @brief Reads a bytecode file.
         *
         * As with loader::load_file(), the vm does not keep the code alive
         * until it runs it.
         * @return The code of the program, or nullptr on an error.
         */
        code* load_file(const char* path);
        /**
         * @brief The error of the last save_file() or load_file(), starting
         *        with the path, or an empty string.
         * @return Pointer to an internal string, valid until the next call.
         */
        const char* error_message() const;
    private:
        class _serializer* impl;    // pimpl: the actual state is defined in serializer.cpp
    };
}

#endif
