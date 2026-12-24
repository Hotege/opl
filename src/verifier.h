/**
 * @file verifier.h
 * @brief Internal: checks code that was read from a file.
 */

#ifndef _OPL_VERIFIER_
#define _OPL_VERIFIER_

#include <string>
#include <vector>

namespace opl {
    class code;

    /**
     * @brief Checks a code table before the vm may run it.
     *
     * A code constant must refer to an earlier entry of the table, and the last
     * entry is the program. Checked: that the instructions tile the bytes and
     * end with RETURN, that every operand is in range, that every jump lands on
     * an instruction, and that the stack depth is the same on every path and
     * within stack_size. The types of run time values are not checked.
     *
     * @return An empty string, or what is wrong.
     */
    std::string verify_code(const std::vector<code*>& table);
}

#endif
