/**
 * @file verifier.cpp
 * @brief Implementation of the check of loaded code.
 */

#include "verifier.h"

#include <opl/opcode.h>
#include <opl/object/class_object.h>
#include <opl/object/code.h>
#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/object.h>
#include <opl/object/string.h>

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace opl {
    namespace {
        constexpr size_t NOT_REFERRED = SIZE_MAX;

        // What the instructions that refer to a code object allow it to do.
        struct use {
            size_t captures = NOT_REFERRED;     // the fewest cells any MAKE_FUNCTION gives it
            bool required = false;
        };

        // The size of the instruction at p, or 0 if it does not fit in the bytes left.
        size_t checked_size(const uint8_t* p, size_t left) {
            if (p[0] >= static_cast<uint8_t>(opcode::_count)) {
                return 0;
            }
            // These two need their count to be there before their size is known.
            const opcode op = static_cast<opcode>(p[0]);
            if ((op == opcode::_make_function && left < 4) || (op == opcode::_build_class && left < 6)) {
                return 0;
            }
            const size_t size = instruction_size(p);
            return size <= left ? size : 0;
        }

        class checker {
        private:
            const std::vector<code*>& table;
            std::unordered_map<const code*, size_t> index_of;
            std::vector<use> uses;
        public:
            explicit checker(const std::vector<code*>& _table) : table(_table), uses(_table.size()) {
                for (size_t i = 0; i < table.size(); ++i) {
                    index_of[table[i]] = i;
                }
            }
            std::string run() {
                if (table.empty()) {
                    return "there is no code";
                }
                if (table.back()->parameter_count() != 0) {
                    return "the program has parameters";
                }
                // Everything that refers to an entry comes after it, so going
                // backwards knows the captures of a code before checking it.
                for (size_t i = table.size(); i-- > 0;) {
                    const std::string problem = check(i);
                    if (!problem.empty()) {
                        return "code " + std::to_string(i) + ": " + problem;
                    }
                }
                return std::string();
            }
        private:
            // The entry that constant k of c is, if it is one before entry self.
            bool code_constant(const code* c, size_t k, size_t self, size_t& out) const {
                object* value = nullptr;
                if (!c->get_constant(value, k)) {
                    return false;
                }
                const auto it = index_of.find(object_cast<code>(value));
                if (it == index_of.end() || it->second >= self) {
                    return false;
                }
                out = it->second;
                return true;
            }
            std::string check(size_t self) {
                const code* c = table[self];
                const uint8_t* bytes = c->bytes();
                const size_t size = c->byte_count();
                const size_t free_count = uses[self].captures == NOT_REFERRED ? 0 : uses[self].captures;
                if (uses[self].required && c->parameter_count() != 0) {
                    return "a required file has parameters";
                }
                if (c->parameter_count() > c->local_count()) {
                    return "more parameters than locals";
                }

                std::vector<size_t> offsets;
                for (size_t at = 0; at < size;) {
                    const size_t n = checked_size(bytes + at, size - at);
                    if (n == 0) {
                        return "bad instruction at offset " + std::to_string(at);
                    }
                    offsets.push_back(at);
                    at += n;
                }
                if (offsets.empty() || static_cast<opcode>(bytes[offsets.back()]) != opcode::_return) {
                    return "the code does not end with RETURN";
                }
                for (size_t offset : offsets) {
                    if (!operands_ok(self, bytes + offset, free_count)) {
                        return "bad operand at offset " + std::to_string(offset);
                    }
                }
                return flow(c, offsets);
            }
            bool operands_ok(size_t self, const uint8_t* p, size_t free_count) {
                const code* c = table[self];
                const auto slot = [&](size_t i) { return i < c->local_count(); };
                const auto name = [&](size_t i) { return i < c->name_count(); };
                object* value = nullptr;
                // A constant that an instruction may take as its right operand.
                const auto operand = [&](size_t i) {
                    return c->get_constant(value, i) &&
                        (ops::type(value) == object_type::_integer || object_cast<fixed>(value) || object_cast<string>(value));
                };
                switch (static_cast<opcode>(p[0])) {
                case opcode::_load_const:
                    return c->get_constant(value, read_u16(p + 1)) &&
                        (ops::type(value) == object_type::_integer || object_cast<fixed>(value));
                case opcode::_load_string:
                case opcode::_load_literal:
                    return c->get_constant(value, read_u16(p + 1)) && object_cast<string>(value);
                case opcode::_load_local:
                case opcode::_store_local:
                case opcode::_new_cell:
                case opcode::_box_local:
                case opcode::_load_boxed:
                case opcode::_store_boxed:
                    return slot(read_u16(p + 1));
                case opcode::_for_next:
                    return slot(static_cast<size_t>(read_u16(p + 1)) + 1);
                case opcode::_load_free:
                    return read_u16(p + 1) < free_count;
                case opcode::_load_global:
                case opcode::_store_global:
                case opcode::_get_attr:
                case opcode::_set_attr:
                case opcode::_call_method:
                case opcode::_call_super:
                    return name(read_u16(p + 1));
                case opcode::_load_this:
                    return self + 1 != table.size();    // the program is not a method
                case opcode::_unary:
                    return p[1] <= static_cast<uint8_t>(unary_op::_b_not);
                case opcode::_binary:
                case opcode::_assign_op:
                    return p[1] <= static_cast<uint8_t>(binary_op::_r_shift);
                case opcode::_compare:
                    return p[1] <= static_cast<uint8_t>(compare_op::_ge);
                case opcode::_binary_const:
                case opcode::_assign_const:
                    return p[1] <= static_cast<uint8_t>(binary_op::_r_shift) && operand(read_u16(p + 2));
                case opcode::_compare_const:
                    return p[1] <= static_cast<uint8_t>(compare_op::_ge) && operand(read_u16(p + 2));
                case opcode::_update_local:
                    return slot(read_u16(p + 1)) && p[3] <= static_cast<uint8_t>(binary_op::_r_shift) &&
                        operand(read_u16(p + 4));
                case opcode::_build_class: {
                    if (!name(read_u16(p + 1)) || p[3] > 1) {
                        return false;
                    }
                    for (size_t i = 0; i < read_u16(p + 4); ++i) {
                        const uint8_t* member = p + 6 + 3 * i;
                        if (!name(read_u16(member + 1)) ||
                            (member[0] >> 2) > static_cast<uint8_t>(member_access::_private)) {
                            return false;
                        }
                    }
                    return true;
                }
                case opcode::_make_function: {
                    size_t inner = 0;
                    if (!code_constant(c, read_u16(p + 1), self, inner)) {
                        return false;
                    }
                    uses[inner].captures = std::min<size_t>(uses[inner].captures, p[3]);
                    for (size_t i = 0; i < p[3]; ++i) {
                        const uint8_t* capture = p + 4 + 3 * i;
                        const size_t from = read_u16(capture + 1);
                        if (capture[0] == static_cast<uint8_t>(capture_kind::_boxed)) {
                            if (!slot(from)) {
                                return false;
                            }
                        } else if (capture[0] != static_cast<uint8_t>(capture_kind::_free) || from >= free_count) {
                            return false;
                        }
                    }
                    return true;
                }
                case opcode::_require: {
                    size_t inner = 0;
                    if (!code_constant(c, read_u16(p + 1), self, inner)) {
                        return false;
                    }
                    uses[inner].required = true;
                    uses[inner].captures = 0;
                    return true;
                }
                default:
                    return true;
                }
            }
            // Follows every path and keeps track of the depth of the operand stack.
            static std::string flow(const code* c, const std::vector<size_t>& offsets) {
                const uint8_t* bytes = c->bytes();
                std::vector<long> depth(offsets.size(), -1);
                std::vector<size_t> work;
                std::string problem;
                const auto reach = [&](size_t target, long d) {
                    if (target >= offsets.size()) {
                        problem = "control goes outside the code";
                    } else if (depth[target] == -1) {
                        depth[target] = d;
                        work.push_back(target);
                    } else if (depth[target] != d) {
                        problem = "an instruction is reached with two stack depths";
                    }
                };
                // The position of the instruction at a byte offset, or one past the end.
                const auto position = [&](size_t offset) {
                    const auto it = std::lower_bound(offsets.begin(), offsets.end(), offset);
                    return (it != offsets.end() && *it == offset)
                        ? static_cast<size_t>(it - offsets.begin()) : offsets.size();
                };
                reach(0, 0);
                while (problem.empty() && !work.empty()) {
                    const size_t i = work.back();
                    work.pop_back();
                    const uint8_t* p = bytes + offsets[i];
                    const opcode op = static_cast<opcode>(p[0]);
                    const long d = depth[i];
                    const long after = d + stack_effect(p);
                    // What the instruction takes from the stack. The result is
                    // never deeper than what it took plus what it added.
                    if (d < inputs(p) || after < 0) {
                        return "the stack underflows";
                    }
                    if (static_cast<size_t>(std::max(d, after)) > c->stack_size()) {
                        return "the stack gets deeper than stack_size";
                    }
                    switch (op) {
                    case opcode::_return:
                        if (d != 1) {
                            return "RETURN with a wrong stack depth";
                        }
                        break;
                    case opcode::_jump:
                        reach(position(read_u32(p + 1)), d);
                        break;
                    case opcode::_for_next:
                        reach(position(read_u32(p + 3)), d);    // pushes nothing
                        reach(i + 1, after);
                        break;
                    case opcode::_jump_if_false:
                    case opcode::_jump_if_true:
                        reach(position(read_u32(p + 1)), after);
                        reach(i + 1, after);
                        break;
                    case opcode::_jump_if_false_or_pop:
                    case opcode::_jump_if_true_or_pop:
                        reach(position(read_u32(p + 1)), d);    // keeps the value
                        reach(i + 1, after);                    // pops it
                        break;
                    default:
                        reach(i + 1, after);
                        break;
                    }
                }
                return problem;
            }
            // The number of values an instruction reads from the operand stack.
            static long inputs(const uint8_t* p) {
                switch (static_cast<opcode>(p[0])) {
                case opcode::_store_local:
                case opcode::_store_boxed:
                case opcode::_store_global:
                case opcode::_unary:
                case opcode::_not:
                case opcode::_to_bool:
                case opcode::_get_attr:
                case opcode::_dup:
                case opcode::_pop:
                case opcode::_return:
                case opcode::_jump_if_false:
                case opcode::_jump_if_true:
                case opcode::_jump_if_false_or_pop:
                case opcode::_jump_if_true_or_pop:
                case opcode::_binary_const:
                case opcode::_assign_const:
                case opcode::_compare_const:
                case opcode::_for_prep:
                    return 1;
                case opcode::_binary:
                case opcode::_assign_op:
                case opcode::_eq:
                case opcode::_ne:
                case opcode::_compare:
                case opcode::_get_index:
                case opcode::_set_attr:
                case opcode::_dup2:
                    return 2;
                case opcode::_set_index:
                    return 3;
                case opcode::_build_dict:
                case opcode::_build_list:
                case opcode::_build_class:
                    return 1 - stack_effect(p);         // they push one value
                case opcode::_call:
                case opcode::_call_method:
                case opcode::_call_super:
                case opcode::_new:
                    return 1 - stack_effect(p);         // the callee and the arguments
                default:
                    return 0;
                }
            }
        };
    }

    std::string verify_code(const std::vector<code*>& table) {
        return checker(table).run();
    }
}
