/**
 * @file opcode.cpp
 * @brief The names, sizes and stack effects of the instructions.
 */

#include <opl/opcode.h>

namespace opl {
    namespace {
        // One row per opcode, in the order of the enum. A size of 0 and an
        // effect of INT8_MIN mean that the value depends on the operands, see
        // instruction_size() and stack_effect().
        struct info {
            const char* name;
            uint8_t size;       // bytes, opcode included
            int8_t effect;      // net change of the stack depth
        };
        constexpr int8_t DYNAMIC = -128;

        constexpr info TABLE[] = {
            { "LOAD_CONST",             3, +1 },
            { "LOAD_STRING",            3, +1 },
            { "LOAD_TRUE",              1, +1 },
            { "LOAD_FALSE",             1, +1 },
            { "LOAD_NULL",              1, +1 },

            { "LOAD_LOCAL",             3, +1 },
            { "STORE_LOCAL",            3, -1 },
            { "NEW_CELL",               3,  0 },
            { "BOX_LOCAL",              3,  0 },
            { "LOAD_BOXED",             3, +1 },
            { "STORE_BOXED",            3, -1 },
            { "LOAD_FREE",              3, +1 },
            { "LOAD_GLOBAL",            3, +1 },
            { "STORE_GLOBAL",           3, -1 },
            { "LOAD_THIS",              1, +1 },

            { "UNARY",                  2,  0 },
            { "NOT",                    1,  0 },
            { "TO_BOOL",                1,  0 },
            { "BINARY",                 2, -1 },
            { "ASSIGN_OP",              2, -1 },
            { "EQ",                     1, -1 },
            { "NE",                     1, -1 },
            { "COMPARE",                2, -1 },

            { "BUILD_DICT",             3, DYNAMIC },
            { "BUILD_LIST",             3, DYNAMIC },
            { "GET_INDEX",              1, -1 },
            { "SET_INDEX",              1, -3 },
            { "GET_ATTR",               3,  0 },
            { "SET_ATTR",               3, -2 },
            { "DUP",                    1, +1 },
            { "DUP2",                   1, +2 },
            { "POP",                    1, -1 },

            { "CALL",                   2, DYNAMIC },
            { "CALL_METHOD",            4, DYNAMIC },
            { "CALL_SUPER",             4, DYNAMIC },
            { "NEW",                    2, DYNAMIC },
            { "MAKE_FUNCTION",          0, +1 },
            { "BUILD_CLASS",            0, DYNAMIC },
            { "RETURN",                 1, -1 },
            { "REQUIRE",                3, +1 },

            { "JUMP",                   5,  0 },
            { "JUMP_IF_FALSE",          5, -1 },
            { "JUMP_IF_FALSE_OR_POP",   5, -1 },
            { "JUMP_IF_TRUE_OR_POP",    5, -1 },
            { "JUMP_IF_TRUE",           5, -1 },

            { "LOAD_LITERAL",           3, +1 },
            { "BINARY_CONST",           4,  0 },
            { "ASSIGN_CONST",           4,  0 },
            { "COMPARE_CONST",          4,  0 },
            { "UPDATE_LOCAL",           6,  0 },
            { "FOR_PREP",               1,  0 },
            { "FOR_NEXT",               7, +1 },
        };
        static_assert(sizeof(TABLE) / sizeof(TABLE[0]) == static_cast<size_t>(opcode::_count),
            "TABLE must have one row per opcode");

        const info& row(opcode op) {
            return TABLE[static_cast<size_t>(op)];
        }
    }

    const char* opcode_name(opcode op) {
        return static_cast<size_t>(op) < static_cast<size_t>(opcode::_count) ? row(op).name : "?";
    }
    size_t instruction_size(const uint8_t* ins) {
        const opcode op = static_cast<opcode>(ins[0]);
        if (op == opcode::_make_function) {
            return 4 + 3 * static_cast<size_t>(ins[3]);     // opcode, u16 code, u8 n, n captures
        }
        if (op == opcode::_build_class) {
            // opcode, u16 name, u8 has_base, u16 n, n members of 3 bytes
            return 6 + 3 * static_cast<size_t>(read_u16(ins + 4));
        }
        return row(op).size;
    }
    int stack_effect(const uint8_t* ins) {
        const opcode op = static_cast<opcode>(ins[0]);
        switch (op) {
        case opcode::_build_dict:
            return 1 - 2 * static_cast<int>(read_u16(ins + 1));
        case opcode::_build_list:
            return 1 - static_cast<int>(read_u16(ins + 1));
        case opcode::_call:
            return -static_cast<int>(ins[1]);
        case opcode::_call_method:
        case opcode::_call_super:
            return -static_cast<int>(ins[3]);
        case opcode::_new:
            return -static_cast<int>(ins[1]);
        case opcode::_build_class: {
            // The base class, if any, and a value for every member except a field (kind 0).
            int values = ins[3] != 0 ? 1 : 0;
            for (size_t i = 0; i < read_u16(ins + 4); ++i) {
                values += (ins[6 + 3 * i] & 3) != 0 ? 1 : 0;
            }
            return 1 - values;
        }
        default:
            return row(op).effect;
        }
    }
}
