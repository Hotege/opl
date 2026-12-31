/**
 * @file disasm.cpp
 * @brief Implementation of the disassembler.
 */

#include <opl/disasm.h>
#include <opl/opcode.h>
#include <opl/vm.h>
#include <opl/object/code.h>
#include <opl/object/string.h>

#include "object/util.h"

#include <algorithm>
#include <string>
#include <vector>

namespace opl {
    namespace {
        std::string text_of(vm& m, object* value) {
            if (const string* s = object_cast<string>(value)) {
                return tools::quote(s->data(), s->size());
            }
            const string* t = ops::to_string(m, value);
            return std::string(t->data(), t->size());
        }

        std::string name_of(const code* c, size_t index) {
            const char* name = c->get_name(index);
            return name ? name : "?";
        }

        // The operands of the instruction at ins, as text, or "" if it has none.
        // offsets holds the byte offset of every instruction, in order, so a jump
        // target can be shown as the position of the instruction it goes to.
        std::string operands(vm& m, code* c, const uint8_t* ins, const std::vector<size_t>& offsets) {
            const auto target = [&](size_t offset) {
                const auto it = std::lower_bound(offsets.begin(), offsets.end(), offset);
                if (it == offsets.end() || *it != offset) {
                    // Not the start of an instruction. A well-formed program never does this.
                    return "->@" + std::to_string(offset);
                }
                return "->" + std::to_string(it - offsets.begin());
            };
            switch (static_cast<opcode>(ins[0])) {
            case opcode::_load_const:
            case opcode::_load_string:
            case opcode::_load_literal: {
                object* value = nullptr;
                if (!c->get_constant(value, read_u16(ins + 1))) {
                    return "?";
                }
                return text_of(m, value);
            }
            case opcode::_load_local:
            case opcode::_store_local:
            case opcode::_new_cell:
            case opcode::_box_local:
            case opcode::_load_boxed:
            case opcode::_store_boxed:
            case opcode::_load_free:
            case opcode::_build_dict:
            case opcode::_build_list:
                return std::to_string(read_u16(ins + 1));
            case opcode::_require: {
                object* value = nullptr;
                c->get_constant(value, read_u16(ins + 1));
                const code* body = object_cast<code>(value);
                return body ? body->file() : "?";
            }
            case opcode::_load_global:
            case opcode::_store_global:
            case opcode::_get_attr:
            case opcode::_set_attr:
                return name_of(c, read_u16(ins + 1));
            case opcode::_unary:
                return tools::symbol(static_cast<unary_op>(ins[1]));
            case opcode::_binary:
            case opcode::_assign_op:
                return tools::symbol(static_cast<binary_op>(ins[1]));
            case opcode::_compare:
                return tools::symbol(static_cast<compare_op>(ins[1]));
            case opcode::_binary_const:
            case opcode::_assign_const:
            case opcode::_compare_const: {
                object* value = nullptr;
                c->get_constant(value, read_u16(ins + 2));
                const char* symbol = static_cast<opcode>(ins[0]) == opcode::_compare_const
                    ? tools::symbol(static_cast<compare_op>(ins[1]))
                    : tools::symbol(static_cast<binary_op>(ins[1]));
                return std::string(symbol) + " " + (value ? text_of(m, value) : "?");
            }
            case opcode::_update_local: {
                object* value = nullptr;
                c->get_constant(value, read_u16(ins + 4));
                return std::to_string(read_u16(ins + 1)) + " " + tools::symbol(static_cast<binary_op>(ins[3])) +
                    " " + (value ? text_of(m, value) : "?");
            }
            case opcode::_call:
            case opcode::_new:
                return std::to_string(ins[1]);
            case opcode::_call_method:
            case opcode::_call_super:
                return name_of(c, read_u16(ins + 1)) + " " + std::to_string(ins[3]);
            case opcode::_build_class: {
                // Name, "extends" for a base class, then the members: "[public method f, private field x]".
                static const char* const kinds[] = { "field", "method", "static_method", "static_field" };
                static const char* const accesses[] = { "public", "protected", "private", "?" };
                std::string text = name_of(c, read_u16(ins + 1)) + (ins[3] ? " extends [" : " [");
                for (size_t i = 0; i < read_u16(ins + 4); ++i) {
                    const uint8_t* entry = ins + 6 + 3 * i;
                    text += i ? ", " : "";
                    text += std::string(accesses[(entry[0] >> 2) & 3]) + " " + kinds[entry[0] & 3] + " " +
                        name_of(c, read_u16(entry + 1));
                }
                return text + "]";
            }
            case opcode::_make_function: {
                object* value = nullptr;
                std::string text = "?";
                if (c->get_constant(value, read_u16(ins + 1))) {
                    if (const code* body = object_cast<code>(value)) {
                        text = body->name();
                    }
                }
                text += " [";
                for (size_t i = 0; i < ins[3]; ++i) {
                    const uint8_t* capture = ins + 4 + 3 * i;
                    text += i ? ", " : "";
                    text += capture[0] == static_cast<uint8_t>(capture_kind::_boxed) ? "boxed " : "free ";
                    text += std::to_string(read_u16(capture + 1));
                }
                return text + "]";
            }
            case opcode::_for_next:
                return std::to_string(read_u16(ins + 1)) + " " + target(read_u32(ins + 3));
            case opcode::_jump:
            case opcode::_jump_if_false:
            case opcode::_jump_if_true:
            case opcode::_jump_if_false_or_pop:
            case opcode::_jump_if_true_or_pop:
                return target(read_u32(ins + 1));
            default:
                return "";
            }
        }

        void dump(vm& m, code* c, std::string& out) {
            out += "== " + std::string(c->name()) +
                " (params " + std::to_string(c->parameter_count()) +
                ", locals " + std::to_string(c->local_count()) +
                ", stack " + std::to_string(c->stack_size()) + ") ==\n";

            const uint8_t* bytes = c->bytes();
            std::vector<size_t> offsets;
            for (size_t at = 0; at < c->byte_count(); at += instruction_size(bytes + at)) {
                offsets.push_back(at);
            }
            for (size_t i = 0; i < offsets.size(); ++i) {
                const uint8_t* ins = bytes + offsets[i];
                std::string number = std::to_string(i);
                out += std::string(number.size() < 3 ? 3 - number.size() : 0, ' ') + number + "  ";
                out += opcode_name(static_cast<opcode>(ins[0]));
                const std::string args = operands(m, c, ins, offsets);
                if (!args.empty()) {
                    out += " " + args;
                }
                out += "\n";
            }
            // The functions defined in this one, in the order of the constants.
            // A required file is left out: it is not a part of this code, and
            // the same one can be required from many places.
            for (size_t i = 0; i < c->constant_count(); ++i) {
                object* value = nullptr;
                c->get_constant(value, i);
                code* body = object_cast<code>(value);
                if (body && std::string(body->name()) != "<module>") {
                    out += "\n";
                    dump(m, body, out);
                }
            }
        }
    }

    string* disassemble(vm& m, code* c) {
        std::string out;
        dump(m, c, out);
        return m.heap().make<string>(out.data(), out.size());
    }
}
