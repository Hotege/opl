/**
 * @file opcode.h
 * @brief The instruction set shared by the compiler and the vm.
 *
 * The bytes of a code object (see object/code.h) are a sequence of
 * instructions. An instruction is one opcode byte followed by its operands.
 * Operands are little-endian: u8 is one byte, u16 two, u32 four.
 *
 * The vm is a stack machine. Every value is an object pointer. An instruction
 * pops its inputs from the operand stack and pushes its result. The stack
 * effects below are written as "inputs -> outputs", the top of the stack on
 * the right.
 *
 * Two invariants the compiler guarantees, and the vm relies on:
 *   - the operand stack is empty at every statement boundary, so break,
 *     continue and return never have to unwind it;
 *   - a local variable slot is never read before it has been written (the
 *     scope rules make it impossible), so a slot that holds nullptr is an
 *     unused one.
 *
 * Variables (see compiler.h for the scope rules):
 *   local    a slot of the frame, numbered from 0. The parameters are the first
 *            slots, in order. Every variable of a block has a slot of its own.
 *   boxed    a local that an inner function reads. Its slot holds a cell, not
 *            the value, and the cell is what the inner function captures.
 *   free     a variable of an outer function that this function reads. It is
 *            a cell kept by the function object, numbered from 0.
 *   global   a variable of the outermost block of the program, found by name.
 */

#ifndef _OPL_OPCODE_
#define _OPL_OPCODE_

#include "config.h"

#include <cstdint>

namespace opl {
    /**
     * @brief The opcodes. The comment on each one gives its operands, its
     *        stack effect and what it does.
     */
    enum class opcode : uint8_t {
        // ---- Constants ----
        _load_const,        // u16 index          -> value     the integer or fixed constant itself
        _load_string,       // u16 index          -> string    a new copy of the string constant
        _load_true,         //                    -> true
        _load_false,        //                    -> false
        _load_null,         //                    -> null

        // ---- Variables ----
        _load_local,        // u16 slot           -> value
        _store_local,       // u16 slot           value ->
        _new_cell,          // u16 slot           (nothing)    the slot gets a new, empty cell
        _box_local,         // u16 slot           (nothing)    the slot gets a new cell holding its value
        _load_boxed,        // u16 slot           -> value     the value of the cell in the slot
        _store_boxed,       // u16 slot           value ->     into the cell in the slot
        _load_free,         // u16 index          -> value     the value of the function's cell
        _load_global,       // u16 name           -> value     runtime error if there is no such global
        _store_global,      // u16 name           value ->
        _load_this,         //                    -> value     the object a method was called on,
                            //                                 from the callee slot of the frame

        // ---- Operators ----
        _unary,             // u8 unary_op        x -> -x or ~x
        _not,               //                    x -> boolean     the negation of truthy(x)
        _to_bool,           //                    x -> boolean     truthy(x)
        _binary,            // u8 binary_op       a b -> a op b
        _assign_op,         // u8 binary_op       a b -> a.assign_op(op, b)
        _eq,                //                    a b -> boolean   a == b
        _ne,                //                    a b -> boolean   a != b
        _compare,           // u8 compare_op      a b -> boolean

        // ---- Containers, indexing and members ----
        _build_dict,        // u16 n              k1 v1 ... kn vn -> dict
        _build_list,        // u16 n              v1 ... vn -> list
        _get_index,         //                    obj key -> value
        _set_index,         //                    obj key value ->
        _get_attr,          // u16 name           obj -> value     x.name without parentheses
        _set_attr,          // u16 name           obj value ->
        _dup,               //                    a -> a a
        _dup2,              //                    a b -> a b a b
        _pop,               //                    a ->

        // ---- Calls ----
        _call,              // u8 argc            callee a1 ... an -> result
        _call_method,       // u16 name, u8 argc  obj a1 ... an -> result
        _call_super,        // u16 name, u8 argc  this a1 ... an -> result   a method of the base class
        _new,               // u8 argc            class a1 ... an -> object  makes it, runs init
        _make_function,     // see below          -> function
        _build_class,       // see below          [base] v1 ... vk -> class
        _return,            //                    value ->         leaves the current frame
        _require,           // u16 code           -> value     runs the code of a required file,
                            //                                 once in a run; null after that

        // ---- Jumps. The target is an absolute byte offset in the same code. ----
        _jump,              // u32 target
        _jump_if_false,     // u32 target         x ->             jumps when x is not truthy
        _jump_if_false_or_pop,  // u32 target     x -> x or ->     jumps and keeps x when it is not
                                //                                 truthy, otherwise pops it
        _jump_if_true_or_pop,   // u32 target     x -> x or ->     the same for a truthy x

        _jump_if_true,      // u32 target         x ->             jumps when x is truthy

        // ---- Constant operands ----
        // They save the copy or the instruction that a constant would need.
        // k is an integer, fixed or string constant, used as it is: nothing
        // may keep or change it.
        _load_literal,      // u16 index          -> string    the string constant itself. The compiler
                            //                                 writes it only where the next user of
                            //                                 the value just reads it.
        _binary_const,      // u8 binary_op, u16 k    a -> a op k
        _assign_const,      // u8 binary_op, u16 k    a -> a.assign_op(op, k)
        _compare_const,     // u8 compare_op, u16 k   a -> boolean
        _update_local,      // u16 slot, u8 binary_op, u16 k    (nothing)
                            //                                 slot = slot.assign_op(op, k)

        // ---- for loops ----
        _for_prep,          //                    x -> seq         what to go over: a list or a string
                            //                                 itself, the keys of a dict
        _for_next,          // u16 slot, u32 target  -> item   the slot holds seq and the next one the
                            //                                 position. Pushes the next item, or
                            //                                 jumps (and pushes nothing) at the end

        _count,             // number of opcodes, not an instruction
    };

    /**
     * @brief Where a captured cell comes from, in a _make_function operand.
     */
    enum class capture_kind : uint8_t {
        _boxed = 0,         // the cell in a boxed slot of the current frame
        _free = 1,          // a cell the current function has itself
    };

    /*
     * _make_function  u16 code, u8 n, then n times { u8 capture_kind, u16 index }
     *
     * code is the index of a code constant. A new function object is made for
     * it, and the cells it captures are listed in the order of its free
     * variables: entry i is what the body reads with _load_free i. The index
     * is a slot number for _boxed and a free variable number for _free.
     */

    /*
     * _build_class  u16 name, u8 has_base, u16 n, then n times { u8 flags, u16 name }
     *
     * The first name is the name of the class and the others are those of its
     * members, in source order. The operands on the stack are the base class,
     * when has_base is not 0, and then one value for each member that has one:
     * the function of a method or a static method, and the first value of a
     * static field. A field has none. flags is the member_kind of the member
     * (see object/class_object.h) in the two low bits and its member_access
     * shifted left by 2 above them. The vm makes the class and gives it each
     * function as a method that belongs to it.
     *
     * _new does not look at the arguments: it replaces the class by the new
     * object, which is this for init, and runs init as a frame whose result is
     * that object. A class without init takes no arguments.
     */

    /** @brief The name of an opcode in capitals, e.g. "LOAD_CONST". */
    OPL_EXPORT const char* opcode_name(opcode op);
    /**
     * @brief The size in bytes of the instruction at ins, opcode included.
     *        ins must point at a well-formed instruction.
     */
    OPL_EXPORT size_t instruction_size(const uint8_t* ins);
    /**
     * @brief The change of the operand stack depth made by the instruction at
     *        ins when execution goes on with the next one. For the two
     *        or_pop jumps that is the case where the value is popped.
     */
    OPL_EXPORT int stack_effect(const uint8_t* ins);

    /** @brief Reads a little-endian u16 operand. */
    inline uint16_t read_u16(const uint8_t* p) {
        return static_cast<uint16_t>(p[0] | (p[1] << 8));
    }
    /** @brief Reads a little-endian u32 operand. */
    inline uint32_t read_u32(const uint8_t* p) {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
            (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
    }
}

#endif
