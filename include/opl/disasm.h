/**
 * @file disasm.h
 * @brief A text dump of compiled code, for the tests and for debugging.
 */

#ifndef _OPL_DISASM_
#define _OPL_DISASM_

#include "config.h"

namespace opl {
    class vm;
    class code;
    class string;

    /**
     * @brief Prints a code object, and then the code of every function defined
     *        in it, as text.
     *
     * One section per code object:
     * @code
     *   == my_f (params 2, locals 3, stack 2) ==
     *     0  LOAD_LOCAL 0
     *     1  LOAD_CONST 188
     *     2  BINARY +
     *     3  RETURN
     * @endcode
     *
     * The number in front of an instruction is its position in the list, and a
     * jump shows the position it goes to as ->N, so the output does not depend
     * on how many bytes an instruction takes. Constants are shown as their
     * value (a string with quotes), names as they are, and the operator of
     * UNARY, BINARY, ASSIGN_OP and COMPARE as its symbol. MAKE_FUNCTION shows
     * the name of the function and the cells it captures.
     *
     * @return A new string that belongs to the vm's collector.
     */
    OPL_EXPORT string* disassemble(vm& m, code* c);
}

#endif
