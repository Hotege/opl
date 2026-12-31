/**
 * @file test_compiler.cpp
 * @brief Unit tests for the compiler, the opcode tables and the disassembler.
 *
 * Most tests compile a small program and compare the disassembly with the
 * text that is expected. Every program that compiles is also run through
 * verify(), which checks the code the way a bytecode verifier would, without
 * trusting what the compiler computed: that the instructions tile the bytes,
 * that every operand is in range, that every jump lands on an instruction, and
 * that the depth of the operand stack is the same on every path that reaches
 * an instruction.
 */

#include <gtest/gtest.h>
#include <opl/compiler.h>
#include <opl/disasm.h>
#include <opl/opcode.h>
#include <opl/vm.h>
#include <opl/object/code.h>
#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/string.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
    using opl::opcode;

    // ---- A bytecode verifier ----

    // "" if the code is well formed, and otherwise what is wrong with it.
    std::string verify(opl::code* c) {
        const uint8_t* bytes = c->bytes();
        const size_t size = c->byte_count();
        const std::string who = std::string("in ") + c->name() + ": ";

        std::vector<size_t> offsets;
        for (size_t at = 0; at < size;) {
            if (bytes[at] >= static_cast<uint8_t>(opcode::_count)) {
                return who + "bad opcode at " + std::to_string(at);
            }
            offsets.push_back(at);
            at += opl::instruction_size(bytes + at);
            if (at > size) {
                return who + "the last instruction is cut off";
            }
        }
        if (offsets.empty() || static_cast<opcode>(bytes[offsets.back()]) != opcode::_return) {
            return who + "the code does not end with RETURN";
        }
        const auto index_of = [&](size_t offset) {
            const auto it = std::lower_bound(offsets.begin(), offsets.end(), offset);
            return (it != offsets.end() && *it == offset) ? static_cast<long>(it - offsets.begin()) : -1L;
        };

        std::vector<int> depth(offsets.size(), -1);
        std::vector<size_t> work;
        int deepest = 0;
        const auto reach = [&](long target, int d, std::string& problem) {
            if (target < 0 || static_cast<size_t>(target) >= offsets.size()) {
                problem = who + "control goes outside the code";
                return;
            }
            int& seen = depth[static_cast<size_t>(target)];
            if (seen == -1) {
                seen = d;
                work.push_back(static_cast<size_t>(target));
            } else if (seen != d) {
                problem = who + "instruction " + std::to_string(target) + " is reached with stack depths " +
                    std::to_string(seen) + " and " + std::to_string(d);
            }
        };
        std::string problem;
        reach(0, 0, problem);
        while (problem.empty() && !work.empty()) {
            const size_t i = work.back();
            work.pop_back();
            const uint8_t* p = bytes + offsets[i];
            const opcode op = static_cast<opcode>(p[0]);
            const int d = depth[i];
            const int after = d + opl::stack_effect(p);
            if (after < 0) {
                return who + "the stack underflows at instruction " + std::to_string(i);
            }
            deepest = std::max({ deepest, d, after });

            // Operands.
            switch (op) {
            case opcode::_load_const:
            case opcode::_load_string: {
                opl::object* k = nullptr;
                if (!c->get_constant(k, opl::read_u16(p + 1))) {
                    return who + "a constant is out of range at instruction " + std::to_string(i);
                }
                const bool text = opl::object_cast<opl::string>(k) != nullptr;
                const bool number = opl::ops::type(k) == opl::object_type::_integer || opl::object_cast<opl::fixed>(k);
                if (op == opcode::_load_string ? !text : !number) {
                    return who + "a constant has the wrong type at instruction " + std::to_string(i);
                }
                break;
            }
            case opcode::_load_literal: {
                opl::object* k = nullptr;
                if (!c->get_constant(k, opl::read_u16(p + 1)) || !opl::object_cast<opl::string>(k)) {
                    return who + "LOAD_LITERAL without a string at instruction " + std::to_string(i);
                }
                break;
            }
            case opcode::_binary_const:
            case opcode::_assign_const:
            case opcode::_compare_const:
            case opcode::_update_local: {
                const bool update = op == opcode::_update_local;
                opl::object* k = nullptr;
                if (!c->get_constant(k, opl::read_u16(p + (update ? 4 : 2))) || !(opl::object_cast<opl::string>(k) ||
                    opl::ops::type(k) == opl::object_type::_integer || opl::object_cast<opl::fixed>(k))) {
                    return who + "a bad constant operand at instruction " + std::to_string(i);
                }
                if (update && opl::read_u16(p + 1) >= c->local_count()) {
                    return who + "a slot is out of range at instruction " + std::to_string(i);
                }
                break;
            }
            case opcode::_load_local:
            case opcode::_store_local:
            case opcode::_new_cell:
            case opcode::_box_local:
            case opcode::_load_boxed:
            case opcode::_store_boxed:
                if (opl::read_u16(p + 1) >= c->local_count()) {
                    return who + "a slot is out of range at instruction " + std::to_string(i);
                }
                break;
            case opcode::_for_next:
                if (opl::read_u16(p + 1) + 1u >= c->local_count()) {
                    return who + "a slot is out of range at instruction " + std::to_string(i);
                }
                break;
            case opcode::_load_global:
            case opcode::_store_global:
            case opcode::_get_attr:
            case opcode::_set_attr:
            case opcode::_call_method:
            case opcode::_call_super:
                if (opl::read_u16(p + 1) >= c->name_count()) {
                    return who + "a name is out of range at instruction " + std::to_string(i);
                }
                break;
            case opcode::_build_class: {
                // u16 name, u8 has_base, u16 n, then n times { u8 flags, u16 name }
                if (opl::read_u16(p + 1) >= c->name_count() || p[3] > 1) {
                    return who + "BUILD_CLASS has a bad name or base at instruction " + std::to_string(i);
                }
                const size_t n = opl::read_u16(p + 4);
                if (opl::instruction_size(p) != 6 + 3 * n) {
                    return who + "BUILD_CLASS has the wrong size at instruction " + std::to_string(i);
                }
                for (size_t k = 0; k < n; ++k) {
                    const uint8_t* member = p + 6 + 3 * k;
                    if (opl::read_u16(member + 1) >= c->name_count() || (member[0] & 3) > 3 || (member[0] >> 2) > 2) {
                        return who + "BUILD_CLASS has a bad member at instruction " + std::to_string(i);
                    }
                }
                break;
            }
            case opcode::_make_function: {
                opl::object* k = nullptr;
                if (!c->get_constant(k, opl::read_u16(p + 1)) || !opl::object_cast<opl::code>(k)) {
                    return who + "MAKE_FUNCTION without code at instruction " + std::to_string(i);
                }
                for (size_t n = 0; n < p[3]; ++n) {
                    const uint8_t* capture = p + 4 + 3 * n;
                    if (capture[0] == static_cast<uint8_t>(opl::capture_kind::_boxed) &&
                        opl::read_u16(capture + 1) >= c->local_count()) {
                        return who + "a captured slot is out of range at instruction " + std::to_string(i);
                    }
                }
                break;
            }
            case opcode::_require: {
                opl::object* k = nullptr;
                if (!c->get_constant(k, opl::read_u16(p + 1)) || !opl::object_cast<opl::code>(k)) {
                    return who + "REQUIRE without code at instruction " + std::to_string(i);
                }
                break;
            }
            default:
                break;
            }

            // Successors.
            switch (op) {
            case opcode::_return:
                if (d != 1) {
                    return who + "RETURN with a stack depth of " + std::to_string(d);
                }
                break;
            case opcode::_jump:
                reach(index_of(opl::read_u32(p + 1)), d, problem);
                break;
            case opcode::_for_next:
                reach(index_of(opl::read_u32(p + 3)), d, problem);
                reach(static_cast<long>(i) + 1, after, problem);
                break;
            case opcode::_jump_if_false:
            case opcode::_jump_if_true:
                reach(index_of(opl::read_u32(p + 1)), after, problem);
                reach(static_cast<long>(i) + 1, after, problem);
                break;
            case opcode::_jump_if_false_or_pop:
            case opcode::_jump_if_true_or_pop:
                reach(index_of(opl::read_u32(p + 1)), d, problem);      // keeps the value
                reach(static_cast<long>(i) + 1, after, problem);        // pops it
                break;
            default:
                reach(static_cast<long>(i) + 1, after, problem);
                break;
            }
        }
        if (!problem.empty()) {
            return problem;
        }
        if (static_cast<size_t>(deepest) > c->stack_size()) {
            return who + "the stack gets " + std::to_string(deepest) + " deep, but stack_size is " +
                std::to_string(c->stack_size());
        }
        // The code of the functions that it defines.
        for (size_t k = 0; k < c->constant_count(); ++k) {
            opl::object* value = nullptr;
            c->get_constant(value, k);
            if (opl::code* inner = opl::object_cast<opl::code>(value)) {
                const std::string inner_problem = verify(inner);
                if (!inner_problem.empty()) {
                    return inner_problem;
                }
            }
        }
        return "";
    }

    // ---- Splitting up a disassembly ----

    // The instructions of the section called name, without their numbers, joined by "; ".
    std::string instructions_of(const std::string& text, const std::string& name) {
        const std::string head = "== " + name + " (";
        size_t at = text.find(head);
        if (at == std::string::npos) {
            return "<no section " + name + ">";
        }
        at = text.find('\n', at) + 1;
        std::string out;
        while (at < text.size() && text[at] != '\n') {
            const size_t end = text.find('\n', at);
            std::string line = text.substr(at, end - at);
            line = line.substr(line.find_first_not_of(' '));
            line = line.substr(line.find(' ') + 2);             // the number and two spaces
            out += (out.empty() ? "" : "; ") + line;
            at = end + 1;
        }
        return out;
    }
    // "params 1, locals 2, stack 3" of the section called name.
    std::string header_of(const std::string& text, const std::string& name) {
        const std::string head = "== " + name + " (";
        const size_t at = text.find(head);
        if (at == std::string::npos) {
            return "<no section " + name + ">";
        }
        const size_t from = at + head.size();
        return text.substr(from, text.find(") ==", from) - from);
    }

    class oplCompilerTest : public ::testing::Test {
    protected:
        opl::vm vm;
        std::string error;      // "<message> @<offset>" of the last compile that failed

        opl::code* compile(const std::string& source) {
            error.clear();
            opl::lexer lex(source.c_str());
            lex.scan();
            EXPECT_FALSE(lex.has_error()) << lex.error_message();
            opl::parser par(lex);
            EXPECT_TRUE(par.parse()) << par.error_message() << " in: " << source;
            opl::compiler comp(vm, lex, par);
            if (!comp.compile()) {
                EXPECT_TRUE(comp.has_error());
                EXPECT_EQ(comp.result(), nullptr);
                error = std::string(comp.error_message()) + " @" + std::to_string(comp.error_position());
                return nullptr;
            }
            EXPECT_FALSE(comp.has_error());
            EXPECT_STREQ(comp.error_message(), "");
            opl::code* c = comp.result();
            EXPECT_NE(c, nullptr);
            if (c) {
                EXPECT_EQ(verify(c), "") << "in: " << source;
            }
            return c;
        }
        std::string dis(const std::string& source) {
            opl::code* c = compile(source);
            if (!c) {
                return "error: " + error;
            }
            const opl::string* text = opl::disassemble(vm, c);
            return std::string(text->data(), text->size());
        }
        // The instructions of the program itself.
        std::string main_of(const std::string& source) {
            return instructions_of(dis(source), "<main>");
        }
        // The instructions of the function called name that the program defines.
        std::string func_of(const std::string& source, const std::string& name) {
            return instructions_of(dis(source), name);
        }
    };
}

// ---- The instruction tables ----

TEST(oplOpcodeTest, every_opcode_has_a_name_a_size_and_a_stack_effect) {
    EXPECT_STREQ(opl::opcode_name(opcode::_load_const), "LOAD_CONST");
    EXPECT_STREQ(opl::opcode_name(opcode::_jump_if_true_or_pop), "JUMP_IF_TRUE_OR_POP");
    EXPECT_STREQ(opl::opcode_name(opcode::_count), "?");
    for (size_t i = 0; i < static_cast<size_t>(opcode::_count); ++i) {
        const char* name = opl::opcode_name(static_cast<opcode>(i));
        EXPECT_STRNE(name, "?") << i;
        EXPECT_NE(std::string(name), "") << i;
    }
    const uint8_t load_const[] = { static_cast<uint8_t>(opcode::_load_const), 1, 0 };
    EXPECT_EQ(opl::instruction_size(load_const), 3u);
    EXPECT_EQ(opl::stack_effect(load_const), 1);
    const uint8_t pop[] = { static_cast<uint8_t>(opcode::_pop) };
    EXPECT_EQ(opl::instruction_size(pop), 1u);
    EXPECT_EQ(opl::stack_effect(pop), -1);
    const uint8_t jump[] = { static_cast<uint8_t>(opcode::_jump), 0, 0, 0, 0 };
    EXPECT_EQ(opl::instruction_size(jump), 5u);
    EXPECT_EQ(opl::stack_effect(jump), 0);
    const uint8_t jump_if_false[] = { static_cast<uint8_t>(opcode::_jump_if_false), 0, 0, 0, 0 };
    EXPECT_EQ(opl::stack_effect(jump_if_false), -1);
}

TEST(oplOpcodeTest, instructions_with_operands_that_change_the_size_or_the_effect) {
    // BUILD_DICT 3 takes 6 values and gives 1.
    const uint8_t build_dict[] = { static_cast<uint8_t>(opcode::_build_dict), 3, 0 };
    EXPECT_EQ(opl::stack_effect(build_dict), -5);
    // CALL with 2 arguments: callee and 2 arguments become 1 result.
    const uint8_t call[] = { static_cast<uint8_t>(opcode::_call), 2 };
    EXPECT_EQ(opl::instruction_size(call), 2u);
    EXPECT_EQ(opl::stack_effect(call), -2);
    // CALL_METHOD: u16 name, u8 argc.
    const uint8_t call_method[] = { static_cast<uint8_t>(opcode::_call_method), 7, 0, 1 };
    EXPECT_EQ(opl::instruction_size(call_method), 4u);
    EXPECT_EQ(opl::stack_effect(call_method), -1);
    // MAKE_FUNCTION: u16 code, u8 n, n captures of 3 bytes.
    const uint8_t no_captures[] = { static_cast<uint8_t>(opcode::_make_function), 0, 0, 0 };
    EXPECT_EQ(opl::instruction_size(no_captures), 4u);
    EXPECT_EQ(opl::stack_effect(no_captures), 1);
    const uint8_t two_captures[] = { static_cast<uint8_t>(opcode::_make_function), 0, 0, 2, 0, 1, 0, 1, 0, 0 };
    EXPECT_EQ(opl::instruction_size(two_captures), 10u);
    EXPECT_EQ(opl::stack_effect(two_captures), 1);
    // LOAD_THIS pushes the object. NEW u8 argc: class and arguments become the object.
    const uint8_t load_this[] = { static_cast<uint8_t>(opcode::_load_this) };
    EXPECT_EQ(opl::instruction_size(load_this), 1u);
    EXPECT_EQ(opl::stack_effect(load_this), 1);
    const uint8_t new_object[] = { static_cast<uint8_t>(opcode::_new), 3 };
    EXPECT_EQ(opl::instruction_size(new_object), 2u);
    EXPECT_EQ(opl::stack_effect(new_object), -3);
    // CALL_SUPER u16 name, u8 argc: this and the arguments become the result.
    const uint8_t call_super[] = { static_cast<uint8_t>(opcode::_call_super), 7, 0, 2 };
    EXPECT_EQ(opl::instruction_size(call_super), 4u);
    EXPECT_EQ(opl::stack_effect(call_super), -2);
}

TEST(oplOpcodeTest, build_class_has_a_size_and_an_effect_that_depend_on_its_members) {
    const uint8_t op = static_cast<uint8_t>(opcode::_build_class);
    // No base and no members: gives the class.
    const uint8_t empty[] = { op, 0, 0, 0, 0, 0 };
    EXPECT_EQ(opl::instruction_size(empty), 6u);
    EXPECT_EQ(opl::stack_effect(empty), 1);
    // A base takes one value from the stack.
    const uint8_t with_base[] = { op, 0, 0, 1, 0, 0 };
    EXPECT_EQ(opl::instruction_size(with_base), 6u);
    EXPECT_EQ(opl::stack_effect(with_base), 0);
    // Members of 3 bytes. A field (kind 0) has no value, the other kinds have one each:
    // a field, a method, a static method and a static field, with a base.
    const uint8_t members[] = { op, 0, 0, 1, 4, 0, 0, 1, 0, 1, 2, 0, 2, 3, 0, 3, 4, 0 };
    EXPECT_EQ(opl::instruction_size(members), 6u + 3 * 4);
    EXPECT_EQ(opl::stack_effect(members), 1 - (1 + 3));
    // The access is in the bits above the kind and does not change a thing.
    const uint8_t private_field[] = { op, 0, 0, 0, 1, 0, static_cast<uint8_t>(0 | (2 << 2)), 1, 0 };
    EXPECT_EQ(opl::instruction_size(private_field), 9u);
    EXPECT_EQ(opl::stack_effect(private_field), 1);
    const uint8_t private_method[] = { op, 0, 0, 0, 1, 0, static_cast<uint8_t>(1 | (2 << 2)), 1, 0 };
    EXPECT_EQ(opl::stack_effect(private_method), 0);
    // The member count is a u16, so more than 255 members still count.
    std::vector<uint8_t> many = { op, 0, 0, 0, 0x2c, 0x01 };        // 300 members
    for (int i = 0; i < 300; ++i) {
        many.insert(many.end(), { 1, 0, 0 });
    }
    EXPECT_EQ(opl::instruction_size(many.data()), 6u + 3 * 300);
    EXPECT_EQ(opl::stack_effect(many.data()), 1 - 300);
    EXPECT_STREQ(opl::opcode_name(opcode::_build_class), "BUILD_CLASS");
    EXPECT_STREQ(opl::opcode_name(opcode::_new), "NEW");
    EXPECT_STREQ(opl::opcode_name(opcode::_call_super), "CALL_SUPER");
    EXPECT_STREQ(opl::opcode_name(opcode::_load_this), "LOAD_THIS");
}

TEST(oplOpcodeTest, operands_are_little_endian) {
    const uint8_t two[] = { 0x34, 0x12 };
    EXPECT_EQ(opl::read_u16(two), 0x1234);
    const uint8_t four[] = { 0x78, 0x56, 0x34, 0x12 };
    EXPECT_EQ(opl::read_u32(four), 0x12345678u);
    const uint8_t high[] = { 0xff, 0xff, 0xff, 0xff };
    EXPECT_EQ(opl::read_u32(high), 0xffffffffu);
}

TEST(oplCodeLines, a_line_applies_until_the_next_record) {
    opl::vm vm;
    opl::code* c = vm.heap().make<opl::code>("f");
    EXPECT_EQ(c->line_at(0), 0u);                   // nothing recorded
    c->add_line(0, 3);
    c->add_line(4, 3);                              // the same line: not a new record
    c->add_line(6, 5);
    c->add_line(10, 4);                             // lines may go back, for a loop or a call
    EXPECT_EQ(c->line_at(0), 3u);
    EXPECT_EQ(c->line_at(5), 3u);
    EXPECT_EQ(c->line_at(6), 5u);
    EXPECT_EQ(c->line_at(9), 5u);
    EXPECT_EQ(c->line_at(10), 4u);
    EXPECT_EQ(c->line_at(1000), 4u);
    c->set_stack_size(7);
    EXPECT_EQ(c->stack_size(), 7u);
}

// ---- Literals and operators ----

TEST_F(oplCompilerTest, an_empty_program_returns_null) {
    EXPECT_EQ(dis(""), "== <main> (params 0, locals 0, stack 1) ==\n  0  LOAD_NULL\n  1  RETURN\n");
}

TEST_F(oplCompilerTest, literals_and_the_constants_they_share) {
    EXPECT_EQ(main_of("a = 1\nb = 1\nc = 2.5\nd = 2.5\n"),
        "LOAD_CONST 1; STORE_GLOBAL a; LOAD_CONST 1; STORE_GLOBAL b; "
        "LOAD_CONST 2.5; STORE_GLOBAL c; LOAD_CONST 2.5; STORE_GLOBAL d; LOAD_NULL; RETURN");
    // 1, 2.5 and "x" once each, however often they are written.
    opl::code* c = compile("a = 1\nb = 1\nc = 2.5\nd = 2.5\ne = \"x\"\nf = 'x'\ng = 1\n");
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->constant_count(), 3u);
    // 0.0 and -0.0 are different constants, and so are 1 and 1.0.
    c = compile("a = 0.0\nb = -0.0\nc = 1\nd = 1.0\n");
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->constant_count(), 4u);
    EXPECT_EQ(main_of("a = true\nb = false\n"), "LOAD_TRUE; STORE_GLOBAL a; LOAD_FALSE; STORE_GLOBAL b; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_minus_in_front_of_a_number_is_folded_into_it) {
    EXPECT_EQ(main_of("x = -5\ny = -2 ** 2\nz = -0.5\nw = ~1\nv = !true\n"),
        "LOAD_CONST -5; STORE_GLOBAL x; "
        "LOAD_CONST -4; STORE_GLOBAL y; "                                      // -(2 ** 2)
        "LOAD_CONST -0.5; STORE_GLOBAL z; "
        "LOAD_CONST -2; STORE_GLOBAL w; "
        "LOAD_FALSE; STORE_GLOBAL v; LOAD_NULL; RETURN");
    // A variable is not a constant.
    EXPECT_EQ(main_of("a = print\nb = -a\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; UNARY -; STORE_GLOBAL b; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, integer_literals_wrap_around_and_fixed_literals_do_not_fail) {
    EXPECT_EQ(main_of("a = 9223372036854775807\nb = 9223372036854775808\nc = -9223372036854775808\n"
        "d = 18446744073709551616\n"),
        "LOAD_CONST 9223372036854775807; STORE_GLOBAL a; "
        "LOAD_CONST -9223372036854775808; STORE_GLOBAL b; "      // 2 ** 63 wraps to the smallest integer
        "LOAD_CONST -9223372036854775808; STORE_GLOBAL c; "      // and so does its negation
        "LOAD_CONST 0; STORE_GLOBAL d; LOAD_NULL; RETURN");       // 2 ** 64 wraps to 0
    EXPECT_EQ(main_of("a = 1e400\nb = 1e-400\nc = .5\nd = 1.\n"),
        "LOAD_CONST inf; STORE_GLOBAL a; LOAD_CONST 0.0; STORE_GLOBAL b; "
        "LOAD_CONST 0.5; STORE_GLOBAL c; LOAD_CONST 1.0; STORE_GLOBAL d; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, string_literals_are_decoded) {
    EXPECT_EQ(main_of("s = \"a\\n\\t\\x41\\0\"\nt = 'q\"'\nu = \"\\\\ \\' \\\" \\r\"\n"),
        "LOAD_STRING \"a\\n\\tA\\x00\"; STORE_GLOBAL s; LOAD_STRING \"q\\\"\"; STORE_GLOBAL t; "
        "LOAD_STRING \"\\\\ ' \\\" \\r\"; STORE_GLOBAL u; LOAD_NULL; RETURN");
    // The two hexadecimal digits can be in either case, and the escape can end the string.
    opl::code* c = compile("s = \"\\xfF\\x7e\"\n");
    ASSERT_NE(c, nullptr);
    opl::object* k = nullptr;
    ASSERT_TRUE(c->get_constant(k, 0));
    const opl::string* text = opl::object_cast<opl::string>(k);
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(std::string(text->data(), text->size()), "\xff~");
}

TEST_F(oplCompilerTest, a_bad_escape_is_an_error_at_the_backslash) {
    EXPECT_EQ(dis("s = \"\\q\"\n"), "error: Invalid escape sequence '\\q' @5");
    EXPECT_EQ(dis("s = \"ab\\x4\"\n"), "error: Invalid escape sequence '\\x': two hexadecimal digits must follow @7");
    EXPECT_EQ(dis("s = \"\\xzz\"\n"), "error: Invalid escape sequence '\\x': two hexadecimal digits must follow @5");
    EXPECT_EQ(dis("s = 'a\\1'\n"), "error: Invalid escape sequence '\\1' @6");
}

TEST_F(oplCompilerTest, every_binary_operator_has_its_instruction) {
    EXPECT_EQ(main_of("a = print\nb = a + 1\nb = a - 1\nb = a * 1\nb = a / 1\nb = a // 1\nb = a % 1\nb = a ** 1\n"
        "b = a & 1\nb = a | 1\nb = a ^ 1\nb = a << 1\nb = a >> 1\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; BINARY_CONST + 1; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; BINARY_CONST - 1; STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST * 1; "
        "STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST / 1; STORE_GLOBAL b; LOAD_GLOBAL a; "
        "BINARY_CONST // 1; STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST % 1; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; BINARY_CONST ** 1; STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST & 1; "
        "STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST | 1; STORE_GLOBAL b; LOAD_GLOBAL a; "
        "BINARY_CONST ^ 1; STORE_GLOBAL b; LOAD_GLOBAL a; BINARY_CONST << 1; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; BINARY_CONST >> 1; STORE_GLOBAL b; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("a = print\nb = a == 1\nb = a != 1\nb = a < 1\nb = a <= 1\nb = a > 1\nb = a >= 1\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; LOAD_CONST 1; EQ; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; LOAD_CONST 1; NE; STORE_GLOBAL b; LOAD_GLOBAL a; COMPARE_CONST < 1; "
        "STORE_GLOBAL b; LOAD_GLOBAL a; COMPARE_CONST <= 1; STORE_GLOBAL b; LOAD_GLOBAL a; "
        "COMPARE_CONST > 1; STORE_GLOBAL b; LOAD_GLOBAL a; COMPARE_CONST >= 1; STORE_GLOBAL b; "
        "LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, precedence_decides_the_order_of_the_instructions) {
    EXPECT_EQ(main_of("a = print\nb = a + 2 * 3\nc = a % 3 // 2 ** 2\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; BINARY_CONST + 6; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; BINARY_CONST % 3; BINARY_CONST // 4; STORE_GLOBAL c; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, and_or_short_circuit_and_give_a_boolean) {
    // The left value stays when it decides, and TO_BOOL turns whichever value is left into a boolean.
    EXPECT_EQ(main_of("a = print\nb = print\nc = a && b\nd = a || b || c\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL print; STORE_GLOBAL b; "
        "LOAD_GLOBAL a; JUMP_IF_FALSE_OR_POP ->7; LOAD_GLOBAL b; TO_BOOL; STORE_GLOBAL c; "
        "LOAD_GLOBAL a; JUMP_IF_TRUE_OR_POP ->12; LOAD_GLOBAL b; TO_BOOL; "
        "JUMP_IF_TRUE_OR_POP ->15; LOAD_GLOBAL c; TO_BOOL; STORE_GLOBAL d; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, an_operator_on_constants_is_applied_while_compiling) {
    EXPECT_EQ(main_of("a = (2 + 3) * 4 - 7 // 2\nb = 1 / 4\nc = 1 + 0.5\nd = 1 << 4 | 3\n"),
        "LOAD_CONST 17; STORE_GLOBAL a; LOAD_CONST 0.25; STORE_GLOBAL b; "
        "LOAD_CONST 1.5; STORE_GLOBAL c; LOAD_CONST 19; STORE_GLOBAL d; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("a = 1 < 2 && \"x\" == \"x\"\nb = !null || 0\nc = 1 != 1.0\ns = \"ab\" + \"c\" + \"d\"\n"),
        "LOAD_TRUE; STORE_GLOBAL a; LOAD_TRUE; STORE_GLOBAL b; LOAD_FALSE; STORE_GLOBAL c; "
        "LOAD_STRING \"abcd\"; STORE_GLOBAL s; LOAD_NULL; RETURN");
    // Only the result is a constant of the code, not the operands on the way to it.
    opl::code* c = compile("a = \"x\" + \"y\" + \"z\"\nb = 1 + 2 + 3\n");
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->constant_count(), 2u);
    // The constant part of an expression is folded inside the rest of it.
    EXPECT_EQ(main_of("a = print\nb = a * (60 * 60)\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; BINARY_CONST * 3600; STORE_GLOBAL b; "
        "LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, an_operation_that_would_fail_is_left_for_the_run) {
    EXPECT_EQ(main_of("a = 1 // 0\nb = 1 << 64\nc = -\"s\"\nd = \"s\" + 1\n"),
        "LOAD_CONST 1; BINARY_CONST // 0; STORE_GLOBAL a; LOAD_CONST 1; BINARY_CONST << 64; "
        "STORE_GLOBAL b; LOAD_STRING \"s\"; UNARY -; STORE_GLOBAL c; LOAD_LITERAL \"s\"; "
        "BINARY_CONST + 1; STORE_GLOBAL d; LOAD_NULL; RETURN");
    // A part that does not fail is still folded.
    EXPECT_EQ(main_of("a = (2 + 3) % (1 - 1)\n"),
        "LOAD_CONST 5; BINARY_CONST % 0; STORE_GLOBAL a; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_known_variable_is_a_constant) {
    EXPECT_EQ(main_of("a = 2\nb = a * 3\nc = -b\n"),
        "LOAD_CONST 2; STORE_GLOBAL a; LOAD_CONST 6; STORE_GLOBAL b; LOAD_CONST -6; STORE_GLOBAL c; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("a = 2\na += 3\nb = a\n"),
        "LOAD_CONST 2; STORE_GLOBAL a; LOAD_CONST 5; STORE_GLOBAL a; LOAD_CONST 5; STORE_GLOBAL b; LOAD_NULL; RETURN");
    EXPECT_EQ(func_of("function f()\n    x = 4\n    print(x)\n    return x * x\nend\n", "f"),
        "LOAD_CONST 4; STORE_LOCAL 0; LOAD_GLOBAL print; LOAD_CONST 4; CALL 1; POP; LOAD_CONST 16; RETURN");
}

TEST_F(oplCompilerTest, a_value_is_followed_through_eight_variables) {
    std::string source = "v0 = 1\n";
    for (int i = 1; i <= 9; ++i) {
        source += "v" + std::to_string(i) + " = v" + std::to_string(i - 1) + " + 1\n";
    }
    const std::string text = main_of(source);
    // v7 is the eighth variable: what is made of it is still folded, and no more.
    EXPECT_NE(text.find("LOAD_CONST 9; STORE_GLOBAL v8; LOAD_GLOBAL v8; BINARY_CONST + 1; STORE_GLOBAL v9"),
        std::string::npos) << text;
}

TEST_F(oplCompilerTest, only_the_latest_256_variables_are_known) {
    std::string source;
    for (int i = 0; i <= 256; ++i) {
        source += "v" + std::to_string(i) + " = 1\n";
    }
    const std::string text = main_of(source + "a = v0\nb = v256\n");
    // v0 made room for v256.
    EXPECT_NE(text.find("LOAD_GLOBAL v0; STORE_GLOBAL a; LOAD_CONST 1; STORE_GLOBAL b"), std::string::npos) << text;
}

// ---- Assignment ----

TEST_F(oplCompilerTest, a_compound_assignment_is_not_a_plain_assignment_of_a_sum) {
    EXPECT_EQ(main_of("a = print\na += 2\na **= 2\na //= 3\na <<= 1\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; ASSIGN_CONST + 2; STORE_GLOBAL a; "
        "LOAD_GLOBAL a; ASSIGN_CONST ** 2; STORE_GLOBAL a; LOAD_GLOBAL a; ASSIGN_CONST // 3; "
        "STORE_GLOBAL a; LOAD_GLOBAL a; ASSIGN_CONST << 1; STORE_GLOBAL a; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, logical_compound_assignment_assigns_a_boolean) {
    EXPECT_EQ(main_of("a = print\na &&= false\na ||= 1\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; "
        "LOAD_GLOBAL a; JUMP_IF_FALSE_OR_POP ->5; LOAD_FALSE; TO_BOOL; STORE_GLOBAL a; "
        "LOAD_GLOBAL a; JUMP_IF_TRUE_OR_POP ->10; LOAD_CONST 1; TO_BOOL; STORE_GLOBAL a; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, index_and_member_targets_evaluate_the_object_and_key_once) {
    EXPECT_EQ(main_of("d = {\"a\": 1, \"b\": {}}\nx = d[\"a\"]\nd[\"a\"] = 2\nd[\"a\"] += 3\nd[\"a\"] &&= 4\n"
        "y = d.size()\nz = d.has(\"a\")\n"),
        "LOAD_STRING \"a\"; LOAD_CONST 1; LOAD_STRING \"b\"; BUILD_DICT 0; BUILD_DICT 2; STORE_GLOBAL d; "
        "LOAD_GLOBAL d; LOAD_LITERAL \"a\"; GET_INDEX; STORE_GLOBAL x; LOAD_GLOBAL d; "
        "LOAD_LITERAL \"a\"; LOAD_CONST 2; SET_INDEX; LOAD_GLOBAL d; LOAD_LITERAL \"a\"; DUP2; "
        "GET_INDEX; ASSIGN_CONST + 3; SET_INDEX; LOAD_GLOBAL d; LOAD_LITERAL \"a\"; DUP2; GET_INDEX; "
        "JUMP_IF_FALSE_OR_POP ->26; LOAD_CONST 4; TO_BOOL; SET_INDEX; LOAD_GLOBAL d; CALL_METHOD size 0; "
        "STORE_GLOBAL y; LOAD_GLOBAL d; LOAD_STRING \"a\"; CALL_METHOD has 1; STORE_GLOBAL z; LOAD_NULL; "
        "RETURN");
    // x.name without parentheses is a member access, which fails when it runs.
    EXPECT_EQ(main_of("o = {}\no.v = 1\no.v += 2\no.v ||= 3\nu = o.v\n"),
        "BUILD_DICT 0; STORE_GLOBAL o; LOAD_GLOBAL o; LOAD_CONST 1; SET_ATTR v; LOAD_GLOBAL o; DUP; "
        "GET_ATTR v; ASSIGN_CONST + 2; SET_ATTR v; LOAD_GLOBAL o; DUP; GET_ATTR v; "
        "JUMP_IF_TRUE_OR_POP ->15; LOAD_CONST 3; TO_BOOL; SET_ATTR v; LOAD_GLOBAL o; GET_ATTR v; "
        "STORE_GLOBAL u; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, calls_and_method_calls) {
    EXPECT_EQ(main_of("print()\nprint(1, 2)\nf = print\nf(3)\n"),
        "LOAD_GLOBAL print; CALL 0; POP; "
        "LOAD_GLOBAL print; LOAD_CONST 1; LOAD_CONST 2; CALL 2; POP; "
        "LOAD_GLOBAL print; STORE_GLOBAL f; "
        "LOAD_GLOBAL f; LOAD_CONST 3; CALL 1; POP; LOAD_NULL; RETURN");
    // A method name is not looked up as a variable, so it is not a global.
    EXPECT_EQ(main_of("s = \"x\"\ns.size()\n"),
        "LOAD_STRING \"x\"; STORE_GLOBAL s; LOAD_GLOBAL s; CALL_METHOD size 0; POP; LOAD_NULL; RETURN");
}

// ---- Control flow ----

TEST_F(oplCompilerTest, if_else_if_else) {
    EXPECT_EQ(main_of("x = print\nif x\n    x = 2\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; JUMP_IF_FALSE ->6; LOAD_CONST 2; STORE_GLOBAL x; "
        "LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("x = print\nif x\n    x = 2\nelse\n    x = 3\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; JUMP_IF_FALSE ->7; LOAD_CONST 2; STORE_GLOBAL x; "
        "JUMP ->9; LOAD_CONST 3; STORE_GLOBAL x; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("x = print\nif x == 1\n    x = 2\nelse if x == 2\n    x = 3\nelse if x == 3\n    x = 4\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; "
        "LOAD_GLOBAL x; LOAD_CONST 1; EQ; JUMP_IF_FALSE ->9; LOAD_CONST 2; STORE_GLOBAL x; JUMP ->22; "
        "LOAD_GLOBAL x; LOAD_CONST 2; EQ; JUMP_IF_FALSE ->16; LOAD_CONST 3; STORE_GLOBAL x; JUMP ->22; "
        "LOAD_GLOBAL x; LOAD_CONST 3; EQ; JUMP_IF_FALSE ->22; LOAD_CONST 4; STORE_GLOBAL x; "
        "LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, while_with_break_and_continue) {
    EXPECT_EQ(main_of("x = 0\nwhile x < 3\n    x += 1\n    if x == 2\n        continue\n    end\n"
        "    if x == 3\n        break\n    end\nend\n"),
        "LOAD_CONST 0; STORE_GLOBAL x; "
        "LOAD_GLOBAL x; COMPARE_CONST < 3; JUMP_IF_FALSE ->19; "               // 2..4: the condition
        "LOAD_GLOBAL x; ASSIGN_CONST + 1; STORE_GLOBAL x; "
        "LOAD_GLOBAL x; LOAD_CONST 2; EQ; JUMP_IF_FALSE ->13; JUMP ->2; "      // continue: to the condition
        "LOAD_GLOBAL x; LOAD_CONST 3; EQ; JUMP_IF_FALSE ->18; JUMP ->19; "     // break: past the loop
        "JUMP ->2; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, break_leaves_the_innermost_loop_only) {
    EXPECT_EQ(main_of("i = 0\nwhile i < 2\n    j = 0\n    while j < 2\n        if j == 1\n            break\n"
        "        end\n        j += 1\n    end\n    i += 1\nend\n"),
        "LOAD_CONST 0; STORE_GLOBAL i; LOAD_GLOBAL i; COMPARE_CONST < 2; JUMP_IF_FALSE ->21; "
        "LOAD_CONST 0; STORE_LOCAL 0; LOAD_LOCAL 0; COMPARE_CONST < 2; JUMP_IF_FALSE ->17; LOAD_LOCAL 0; "
        "LOAD_CONST 1; EQ; JUMP_IF_FALSE ->15; JUMP ->17; UPDATE_LOCAL 0 + 1; JUMP ->7; LOAD_GLOBAL i; "
        "ASSIGN_CONST + 1; STORE_GLOBAL i; JUMP ->2; LOAD_NULL; RETURN");
}

// ---- Functions ----

TEST_F(oplCompilerTest, a_function_statement_makes_and_stores_a_function) {
    const std::string source = "function add(a, b)\n    return a + b\nend\nfunction nothing()\nend\n"
        "function early(x)\n    if x\n        return\n    end\n    return 1\nend\n";
    EXPECT_EQ(main_of(source),
        "MAKE_FUNCTION add []; STORE_GLOBAL add; MAKE_FUNCTION nothing []; STORE_GLOBAL nothing; "
        "MAKE_FUNCTION early []; STORE_GLOBAL early; LOAD_NULL; RETURN");
    // Every body ends with LOAD_NULL; RETURN, which is dead code after a return.
    EXPECT_EQ(func_of(source, "add"), "LOAD_LOCAL 0; LOAD_LOCAL 1; BINARY +; RETURN");
    EXPECT_EQ(func_of(source, "nothing"), "LOAD_NULL; RETURN");
    EXPECT_EQ(func_of(source, "early"),
        "LOAD_LOCAL 0; JUMP_IF_FALSE ->4; LOAD_NULL; RETURN; LOAD_CONST 1; RETURN");
    const std::string text = dis(source);
    EXPECT_EQ(header_of(text, "<main>"), "params 0, locals 0, stack 1");
    EXPECT_EQ(header_of(text, "add"), "params 2, locals 2, stack 2");
    EXPECT_EQ(header_of(text, "nothing"), "params 0, locals 0, stack 1");
}

TEST_F(oplCompilerTest, the_code_of_a_function_is_a_constant_of_the_code_that_defines_it) {
    opl::code* c = compile("function f()\nend\nfunction g()\nend\n");
    ASSERT_NE(c, nullptr);
    EXPECT_STREQ(c->name(), "<main>");
    ASSERT_EQ(c->constant_count(), 2u);
    opl::object* k = nullptr;
    ASSERT_TRUE(c->get_constant(k, 1));
    opl::code* g = opl::object_cast<opl::code>(k);
    ASSERT_NE(g, nullptr);
    EXPECT_STREQ(g->name(), "g");
    EXPECT_EQ(g->parameter_count(), 0u);
    c = compile("function f(a, b, c)\nend\n");
    ASSERT_TRUE(c->get_constant(k, 0));
    opl::code* f = static_cast<opl::code*>(k);
    ASSERT_EQ(f->parameter_count(), 3u);
    EXPECT_STREQ(f->get_parameter(0), "a");
    EXPECT_STREQ(f->get_parameter(2), "c");
}

TEST_F(oplCompilerTest, an_argument_that_an_inner_function_reads_moves_into_a_cell) {
    const std::string source = "function outer(n)\n    function inner()\n        return n\n    end\n"
        "    return inner\nend\n";
    EXPECT_EQ(func_of(source, "outer"),
        "BOX_LOCAL 0; MAKE_FUNCTION inner [boxed 0]; STORE_LOCAL 1; LOAD_LOCAL 1; RETURN");
    EXPECT_EQ(func_of(source, "inner"), "LOAD_FREE 0; RETURN");
}

TEST_F(oplCompilerTest, a_local_that_an_inner_function_reads_gets_its_cell_where_it_is_made) {
    const std::string source = "function outer()\n    total = 0\n    function add(k)\n        return total + k\n"
        "    end\n    return add\nend\n";
    EXPECT_EQ(func_of(source, "outer"),
        "NEW_CELL 0; LOAD_CONST 0; STORE_BOXED 0; MAKE_FUNCTION add [boxed 0]; STORE_LOCAL 1; "
        "LOAD_LOCAL 1; RETURN");
    EXPECT_EQ(func_of(source, "add"), "LOAD_FREE 0; LOAD_LOCAL 0; BINARY +; RETURN");
}

TEST_F(oplCompilerTest, a_function_can_see_itself_in_its_own_body) {
    // The cell exists before MAKE_FUNCTION captures it, and is filled after.
    const std::string source = "function outer()\n    function fact(m)\n        return fact(m - 1)\n    end\n"
        "    return fact\nend\n";
    EXPECT_EQ(func_of(source, "outer"),
        "NEW_CELL 0; MAKE_FUNCTION fact [boxed 0]; STORE_BOXED 0; LOAD_BOXED 0; RETURN");
    EXPECT_EQ(func_of(source, "fact"),
        "LOAD_FREE 0; LOAD_LOCAL 0; BINARY_CONST - 1; CALL 1; RETURN");
}

TEST_F(oplCompilerTest, a_variable_of_an_outer_function_passes_through_the_functions_in_between) {
    const std::string source = "function f(p)\n    function g()\n        function h()\n            return p\n"
        "        end\n        return h\n    end\n    return g\nend\n";
    EXPECT_EQ(func_of(source, "f"),
        "BOX_LOCAL 0; MAKE_FUNCTION g [boxed 0]; STORE_LOCAL 1; LOAD_LOCAL 1; RETURN");
    EXPECT_EQ(func_of(source, "g"), "MAKE_FUNCTION h [free 0]; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
    EXPECT_EQ(func_of(source, "h"), "LOAD_FREE 0; RETURN");
}

TEST_F(oplCompilerTest, free_variables_are_numbered_in_the_order_of_their_first_use) {
    const std::string source = "function f(a, b)\n    function g()\n        return b + a + b\n    end\n"
        "    return g\nend\n";
    EXPECT_EQ(func_of(source, "f"),
        "BOX_LOCAL 0; BOX_LOCAL 1; MAKE_FUNCTION g [boxed 1, boxed 0]; STORE_LOCAL 2; LOAD_LOCAL 2; "
        "RETURN");
    EXPECT_EQ(func_of(source, "g"),
        "LOAD_FREE 0; LOAD_FREE 1; BINARY +; LOAD_FREE 0; BINARY +; RETURN");
}

TEST_F(oplCompilerTest, a_variable_made_in_a_loop_gets_a_new_cell_in_every_round) {
    const std::string source = "function f()\n    i = 0\n    while i < 2\n        j = i\n"
        "        function g()\n            return j\n        end\n        i += 1\n    end\nend\n";
    EXPECT_EQ(func_of(source, "f"),
        "LOAD_CONST 0; STORE_LOCAL 0; LOAD_LOCAL 0; COMPARE_CONST < 2; JUMP_IF_FALSE ->12; NEW_CELL 1; "
        "LOAD_LOCAL 0; STORE_BOXED 1; MAKE_FUNCTION g [boxed 1]; STORE_LOCAL 2; UPDATE_LOCAL 0 + 1; "
        "JUMP ->2; LOAD_NULL; RETURN");
}

// ---- Scope ----

TEST_F(oplCompilerTest, variables_of_the_outermost_block_are_globals) {
    EXPECT_EQ(main_of("a = print\nb = a\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; LOAD_GLOBAL a; STORE_GLOBAL b; LOAD_NULL; RETURN");
    // A function reads them by name, and the cell machinery is not used.
    const std::string source = "a = 1\nfunction f()\n    return a\nend\n";
    EXPECT_EQ(func_of(source, "f"), "LOAD_GLOBAL a; RETURN");
    EXPECT_EQ(main_of(source), "LOAD_CONST 1; STORE_GLOBAL a; MAKE_FUNCTION f []; STORE_GLOBAL f; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_variable_made_in_a_block_ends_with_the_block) {
    const std::string source = "if true\n    t = 5\n    function show()\n        return t\n    end\nend\nu = t\n";
    // t and show are locals of the program, and show reads t through a cell.
    EXPECT_EQ(main_of(source),
        "NEW_CELL 0; LOAD_CONST 5; STORE_BOXED 0; MAKE_FUNCTION show [boxed 0]; "
        "STORE_LOCAL 1; LOAD_GLOBAL t; STORE_GLOBAL u; LOAD_NULL; RETURN");      // after the block, t is a global
    EXPECT_EQ(header_of(dis(source), "<main>"), "params 0, locals 2, stack 1");
    // An assignment to a name that is visible changes it, in a nested block too.
    EXPECT_EQ(main_of("a = 1\nif true\n    a = 2\nend\n"),
        "LOAD_CONST 1; STORE_GLOBAL a; LOAD_CONST 2; STORE_GLOBAL a; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_variable_is_visible_from_the_statement_after_its_first_assignment) {
    // x = y: y is not made yet, so it means a global.
    EXPECT_EQ(func_of("function f()\n    x = y\n    y = print\n    return y\nend\n", "f"),
        "LOAD_GLOBAL y; STORE_LOCAL 0; LOAD_GLOBAL print; STORE_LOCAL 1; LOAD_LOCAL 1; RETURN");
    // The same inside g: q is made after g is defined, so g cannot see it.
    const std::string source = "function f()\n    function g()\n        return q\n    end\n    q = 1\n    return g\nend\n";
    EXPECT_EQ(func_of(source, "g"), "LOAD_GLOBAL q; RETURN");
    EXPECT_EQ(func_of(source, "f"),
        "MAKE_FUNCTION g []; STORE_LOCAL 0; LOAD_CONST 1; STORE_LOCAL 1; LOAD_LOCAL 0; RETURN");
    // The new variable is not visible in its own value.
    EXPECT_EQ(func_of("a = 1\nfunction f()\n    a = a + 1\n    return a\nend\n", "f"),
        "LOAD_GLOBAL a; BINARY_CONST + 1; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
}

TEST_F(oplCompilerTest, assignment_in_a_function_never_changes_an_outer_variable) {
    // It makes a local variable, which hides the global of the same name.
    EXPECT_EQ(func_of("a = 1\nfunction f()\n    a = 2\nend\n", "f"),
        "LOAD_CONST 2; STORE_LOCAL 0; LOAD_NULL; RETURN");
    // Also for the variable of an outer function: g gets its own n, and f's n is not captured.
    const std::string source = "function f(n)\n    function g()\n        n = print\n        return n\n    end\n    return g\nend\n";
    EXPECT_EQ(func_of(source, "g"), "LOAD_GLOBAL print; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
    EXPECT_EQ(func_of(source, "f"), "MAKE_FUNCTION g []; STORE_LOCAL 1; LOAD_LOCAL 1; RETURN");
}

TEST_F(oplCompilerTest, a_parameter_is_in_the_scope_of_the_body) {
    EXPECT_EQ(func_of("function f(x)\n    x = x + 1\n    return x\nend\n", "f"),
        "LOAD_LOCAL 0; BINARY_CONST + 1; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
}

TEST_F(oplCompilerTest, a_compound_assignment_needs_an_existing_variable) {
    EXPECT_EQ(dis("x += 1\n"), "error: Cannot apply '+=' to 'x': it has not been assigned yet @0");
    EXPECT_EQ(dis("a = 1\nb &&= a\n"), "error: Cannot apply '&&=' to 'b': it has not been assigned yet @6");
    // A variable of a block that has ended does not count.
    EXPECT_EQ(dis("if true\n    t = 1\nend\nt += 1\n"),
        "error: Cannot apply '+=' to 't': it has not been assigned yet @22");
    // In a function, a global or the variable of an outer function does not count either.
    EXPECT_EQ(dis("count = 0\nfunction f()\n    count += 1\nend\n"),
        "error: Cannot apply '+=' to 'count': it is not a variable of this function "
        "(an assignment in a function creates a local variable) @27");
    EXPECT_EQ(dis("function f()\n    n = 0\n    function g()\n        n += 1\n    end\nend\n"),
        "error: Cannot apply '+=' to 'n': it is not a variable of this function "
        "(an assignment in a function creates a local variable) @48");
    // These are fine.
    EXPECT_NE(dis("x = 1\nx += 1\n").substr(0, 5), "error");
    EXPECT_NE(dis("function f(a)\n    a += 1\n    b = a\n    b *= 2\nend\n").substr(0, 5), "error");
    EXPECT_NE(dis("x = 1\nif x\n    x += 1\nend\n").substr(0, 5), "error");
}

// ---- Classes ----

TEST_F(oplCompilerTest, null_is_loaded_with_its_own_instruction) {
    EXPECT_EQ(main_of("x = print\nif x == null\n    x = 1\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; LOAD_NULL; EQ; JUMP_IF_FALSE ->8; "
        "LOAD_CONST 1; STORE_GLOBAL x; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_class_statement_pushes_the_values_of_its_members_and_builds_the_class) {
    const std::string source =
        "class Base\n"
        "public:\n"
        "    x\n"
        "    static count = 1\n"
        "    static n\n"
        "    function init(v)\n"
        "        this.x = v\n"
        "    end\n"
        "    static function make()\n"
        "        return new Base(1)\n"
        "    end\n"
        "end\n"
        "class Derived extends Base\n"
        "protected:\n"
        "    function hi()\n"
        "        return super.init(2)\n"
        "    end\n"
        "private:\n"
        "    y\n"
        "end\n";
    // A field has no value. The first value of a static field is worked out in the code that makes the class.
    EXPECT_EQ(main_of(source),
        "LOAD_CONST 1; LOAD_NULL; MAKE_FUNCTION Base.init []; MAKE_FUNCTION Base.make []; "
        "BUILD_CLASS Base [public field x, public static_field count, public static_field n, "
        "public method init, public static_method make]; STORE_GLOBAL Base; "
        "LOAD_GLOBAL Base; MAKE_FUNCTION Derived.hi []; "
        "BUILD_CLASS Derived extends [protected method hi, private field y]; STORE_GLOBAL Derived; LOAD_NULL; RETURN");
    // A class without members, in a function, is a local variable: the class is its own variable.
    EXPECT_EQ(main_of("class A\nend\n"), "BUILD_CLASS A []; STORE_GLOBAL A; LOAD_NULL; RETURN");
    EXPECT_EQ(func_of("function f()\n    class K\n    end\n    return K\nend\n", "f"),
        "BUILD_CLASS K []; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
}

TEST_F(oplCompilerTest, the_default_access_of_a_member_is_private_and_a_specifier_holds_until_the_next) {
    EXPECT_EQ(main_of("class A\nx\nfunction f()\nend\npublic:\ny\nprotected:\nz\nprivate:\nw\nend\n"),
        "MAKE_FUNCTION A.f []; "
        "BUILD_CLASS A [private field x, private method f, public field y, protected field z, private field w]; "
        "STORE_GLOBAL A; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_method_keeps_this_in_a_local_variable_after_its_parameters) {
    const std::string source = "class A\npublic:\nfunction add(a, b)\nreturn this.n + a + b\nend\nstatic function s(a)\nreturn a\nend\nend\n";
    // this is local 2 here: params 0 and 1 come first.
    EXPECT_EQ(func_of(source, "A.add"),
        "LOAD_THIS; STORE_LOCAL 2; LOAD_LOCAL 2; GET_ATTR n; LOAD_LOCAL 0; BINARY +; LOAD_LOCAL 1; BINARY +; RETURN");
    EXPECT_EQ(header_of(dis(source), "A.add"), "params 2, locals 3, stack 2");
    // A static method has no this.
    EXPECT_EQ(func_of(source, "A.s"), "LOAD_LOCAL 0; RETURN");
    EXPECT_EQ(header_of(dis(source), "A.s"), "params 1, locals 1, stack 1");
}

TEST_F(oplCompilerTest, a_function_in_a_method_captures_this_like_any_other_variable) {
    const std::string source = "class C\npublic:\nfunction f()\nfunction inner()\nreturn this.x\nend\nreturn inner\nend\nend\n";
    EXPECT_EQ(func_of(source, "C.f"),
        "LOAD_THIS; STORE_LOCAL 0; BOX_LOCAL 0; MAKE_FUNCTION inner [boxed 0]; STORE_LOCAL 1; LOAD_LOCAL 1; RETURN");
    EXPECT_EQ(func_of(source, "inner"), "LOAD_FREE 0; GET_ATTR x; RETURN");
    // A method that does not use this in a function in it has it in a plain slot.
    EXPECT_EQ(func_of("class C\npublic:\nfunction f()\nreturn this\nend\nend\n", "C.f"),
        "LOAD_THIS; STORE_LOCAL 0; LOAD_LOCAL 0; RETURN");
}

TEST_F(oplCompilerTest, new_and_super_calls_have_their_own_instructions) {
    EXPECT_EQ(main_of("class A\nend\nx = new A()\nnew A()\ny = new A().a\nz = new A().f(1)\n"),
        "BUILD_CLASS A []; STORE_GLOBAL A; "
        "LOAD_GLOBAL A; NEW 0; STORE_GLOBAL x; "
        "LOAD_GLOBAL A; NEW 0; POP; "                        // a new as a statement: the object is dropped
        "LOAD_GLOBAL A; NEW 0; GET_ATTR a; STORE_GLOBAL y; "
        "LOAD_GLOBAL A; NEW 0; LOAD_CONST 1; CALL_METHOD f 1; STORE_GLOBAL z; LOAD_NULL; RETURN");
    // The class is any expression that is a name, an attribute or a subscript, as in new m.Shape(1, 2) .
    EXPECT_EQ(main_of("d = {}\nx = new d.K(1, 2)\ny = new d[\"K\"]()\n"),
        "BUILD_DICT 0; STORE_GLOBAL d; LOAD_GLOBAL d; GET_ATTR K; LOAD_CONST 1; LOAD_CONST 2; NEW 2; "
        "STORE_GLOBAL x; LOAD_GLOBAL d; LOAD_LITERAL \"K\"; GET_INDEX; NEW 0; STORE_GLOBAL y; LOAD_NULL; "
        "RETURN");
    const std::string source = "class A\npublic:\nfunction f()\nend\nend\nclass B extends A\npublic:\nfunction f()\nsuper.f()\nreturn super.f()\nend\nend\n";
    EXPECT_EQ(func_of(source, "B.f"),
        "LOAD_THIS; STORE_LOCAL 0; LOAD_LOCAL 0; CALL_SUPER f 0; POP; LOAD_LOCAL 0; CALL_SUPER f 0; RETURN");
}

TEST_F(oplCompilerTest, scope_errors_in_classes) {
    EXPECT_EQ(dis("class A\npublic:\nx\nx\nend\n"), "error: Duplicate member 'x' in class 'A' @18");
    EXPECT_EQ(dis("class A\npublic:\nx\nfunction x()\nend\nend\n"), "error: Duplicate member 'x' in class 'A' @27");
    EXPECT_EQ(dis("class A\npublic:\ninit\nend\n"),
        "error: 'init' is the constructor: it must be a method that is not static @16");
    EXPECT_EQ(dis("class A\npublic:\nstatic function init()\nend\nend\n"),
        "error: 'init' is the constructor: it must be a method that is not static @32");
    EXPECT_EQ(dis("class A\nfunction f(a, a)\nend\nend\n"), "error: Duplicate parameter 'a' @22");
    // The name of the class is not yet there in its base and in the first value of a static field, but a method sees it.
    EXPECT_EQ(main_of("class A extends A\nend\n"), "LOAD_GLOBAL A; BUILD_CLASS A extends []; STORE_GLOBAL A; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("class A\npublic:\nstatic me = A\nend\n"),
        "LOAD_GLOBAL A; BUILD_CLASS A [public static_field me]; STORE_GLOBAL A; LOAD_NULL; RETURN");
    EXPECT_EQ(func_of("class A\npublic:\nfunction f()\nreturn A\nend\nend\n", "A.f"),
        "LOAD_THIS; STORE_LOCAL 0; LOAD_GLOBAL A; RETURN");
    // A compound assignment to a class name is an assignment to a variable like any other.
    EXPECT_EQ(dis("class A\nend\nA += 1\n").substr(0, 8), "== <main");
}

TEST_F(oplCompilerTest, a_class_with_too_many_members_is_an_error) {
    std::string source = "class A\npublic:\n";
    for (int i = 0; i < 70000; ++i) {
        source += "f" + std::to_string(i) + "\n";
    }
    EXPECT_EQ(dis(source + "end\n").substr(0, 11), "error: Too ");
    // The same for the line count of the methods: the verifier is happy with 300 members.
    std::string some = "class A\npublic:\n";
    for (int i = 0; i < 300; ++i) {
        some += (i % 2 ? "f" : "static g") + std::to_string(i) + "\n";
    }
    opl::code* c = compile(some + "end\n");
    ASSERT_NE(c, nullptr);
}

// ---- Errors and limits ----

TEST_F(oplCompilerTest, a_parameter_name_cannot_be_used_twice) {
    EXPECT_EQ(dis("function f(a, b, a)\nend\n"), "error: Duplicate parameter 'a' @17");
    EXPECT_NE(dis("function f(a, b)\nend\n").substr(0, 5), "error");
}

TEST_F(oplCompilerTest, limits_of_the_operands_are_errors) {
    // 255 parameters is the most.
    std::string params;
    for (int i = 0; i < 256; ++i) {
        params += (i ? ", p" : "p") + std::to_string(i);
    }
    EXPECT_EQ(dis("function f(" + params.substr(0, params.rfind(',')) + ")\nend\n").substr(0, 5), "== <m");
    EXPECT_EQ(dis("function f(" + params + ")\nend\n").substr(0, 22), "error: Too many parame");
    // 255 arguments is the most.
    std::string args;
    for (int i = 0; i < 256; ++i) {
        args += (i ? ", " : "") + std::to_string(i);
    }
    EXPECT_EQ(dis("f(" + args.substr(0, args.rfind(',')) + ")\n").substr(0, 5), "== <m");
    EXPECT_EQ(dis("f(" + args + ")\n").substr(0, 28), "error: Too many arguments in");
    // 255 variables of outer functions in one function is the most.
    const auto captures = [](int count) {
        std::string source = "function outer()\n";
        for (int i = 0; i < count; ++i) {
            source += "    v" + std::to_string(i) + " = 0\n";
        }
        source += "    function inner()\n";
        for (int i = 0; i < count; ++i) {
            source += "        print(v" + std::to_string(i) + ")\n";
        }
        return source + "    end\nend\n";
    };
    EXPECT_EQ(dis(captures(255)).substr(0, 5), "== <m");
    EXPECT_EQ(dis(captures(256)).substr(0, 41), "error: Too many variables of outer functi");
}

TEST_F(oplCompilerTest, more_than_65536_constants_in_one_function_is_an_error) {
    const auto many = [](int count) {
        std::string source;
        for (int i = 0; i < count; ++i) {
            source += "a = " + std::to_string(i) + "\n";
        }
        return source;
    };
    opl::code* c = compile(many(65536));
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->constant_count(), 65536u);
    EXPECT_EQ(dis(many(65537)).substr(0, 39), "error: Too many constants in one functi");
}

TEST_F(oplCompilerTest, more_than_65536_variables_in_one_function_is_an_error) {
    const auto many = [](int count) {
        std::string source = "function f()\n";
        for (int i = 0; i < count; ++i) {
            source += "    v" + std::to_string(i) + " = 0\n";
        }
        return source + "end\n";
    };
    EXPECT_EQ(dis(many(65536)).substr(0, 5), "== <m");
    EXPECT_EQ(dis(many(65537)).substr(0, 38), "error: Too many variables in one funct");
}

TEST_F(oplCompilerTest, the_compiler_can_be_used_again_and_reports_a_missing_parse) {
    opl::lexer lex("x += 1\n");
    lex.scan();
    opl::parser par(lex);
    opl::compiler unparsed(vm, lex, par);               // parse() has not been called
    EXPECT_FALSE(unparsed.compile());
    EXPECT_TRUE(unparsed.has_error());
    EXPECT_STREQ(unparsed.error_message(), "The parser has not parsed a program");
    EXPECT_EQ(unparsed.result(), nullptr);

    ASSERT_TRUE(par.parse());
    opl::compiler comp(vm, lex, par);
    EXPECT_EQ(comp.result(), nullptr);                  // nothing compiled yet
    EXPECT_FALSE(comp.has_error());
    EXPECT_FALSE(comp.compile());
    EXPECT_EQ(comp.error_position(), 0u);
    EXPECT_FALSE(comp.compile());                       // the same again, not a different result
    EXPECT_STREQ(comp.error_message(), "Cannot apply '+=' to 'x': it has not been assigned yet");

    opl::lexer ok_lex("x = 1\n");
    ok_lex.scan();
    opl::parser ok_par(ok_lex);
    ASSERT_TRUE(ok_par.parse());
    opl::compiler ok(vm, ok_lex, ok_par);
    ASSERT_TRUE(ok.compile());
    opl::code* first = ok.result();
    ASSERT_TRUE(ok.compile());                          // a new result each time
    EXPECT_NE(ok.result(), first);
    EXPECT_FALSE(ok.has_error());
}

// ---- Source lines ----

namespace {
    // The source line of every instruction of a code object, in order.
    std::vector<size_t> lines_of(const opl::code* c) {
        std::vector<size_t> lines;
        for (size_t at = 0; at < c->byte_count(); at += opl::instruction_size(c->bytes() + at)) {
            lines.push_back(c->line_at(at));
        }
        return lines;
    }
}

TEST_F(oplCompilerTest, every_instruction_has_the_line_it_comes_from) {
    opl::code* c = compile("a = print\n\nb = a +\n    2\nprint(\n    a,\n    b)\n");
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(main_of("a = print\n\nb = a +\n    2\nprint(\n    a,\n    b)\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL a; "                                    // line 1
        "LOAD_GLOBAL a; BINARY_CONST + 2; STORE_GLOBAL b; "                  // lines 3, 3, 3
        "LOAD_GLOBAL print; LOAD_GLOBAL a; LOAD_GLOBAL b; CALL 2; POP; "    // lines 5, 6, 7, 5, 5
        "LOAD_NULL; RETURN");
    // The + is on line 3 with its left side, and so is the store, although the constant is on line 4.
    // The call is on the line of its parenthesis, and each argument is on its own line.
    EXPECT_EQ(lines_of(c), (std::vector<size_t>{ 1, 1, 3, 3, 3, 5, 6, 7, 5, 5, 5, 5 }));
}

TEST_F(oplCompilerTest, lines_are_counted_for_all_kinds_of_line_ends) {
    // \n, \r\n and a lone \r each end a line.
    opl::code* c = compile("a = 1\nb = 2\r\nc = 3\rd = 4\n");
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(lines_of(c), (std::vector<size_t>{ 1, 1, 2, 2, 3, 3, 4, 4, 4, 4 }));
}

TEST_F(oplCompilerTest, the_lines_of_a_function_are_those_of_its_own_code) {
    opl::code* c = compile("function f(x)\n    y = x\n\n    return y\nend\n");
    ASSERT_NE(c, nullptr);
    opl::object* k = nullptr;
    ASSERT_TRUE(c->get_constant(k, 0));
    // LOAD_LOCAL x, STORE_LOCAL y (line 2), LOAD_LOCAL y, RETURN (line 4)
    EXPECT_EQ(lines_of(static_cast<opl::code*>(k)), (std::vector<size_t>{ 2, 2, 4, 4 }));
}

// ---- Jumps and code that is left out ----

TEST_F(oplCompilerTest, conditions_jump_without_making_a_boolean) {
    EXPECT_EQ(main_of("x = print\nif x && x\n    x = 2\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; JUMP_IF_FALSE ->8; LOAD_GLOBAL x; "
        "JUMP_IF_FALSE ->8; LOAD_CONST 2; STORE_GLOBAL x; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("x = print\nif x || !x\n    x = 2\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; JUMP_IF_TRUE ->6; LOAD_GLOBAL x; "
        "JUMP_IF_TRUE ->8; LOAD_CONST 2; STORE_GLOBAL x; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, a_constant_condition_leaves_no_test_and_no_dead_branch) {
    EXPECT_EQ(main_of("if false\n    print(1)\nelse if true\n    print(2)\nelse\n    print(3)\nend\n"),
        "LOAD_GLOBAL print; LOAD_CONST 2; CALL 1; POP; LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("while false\n    print(1)\nend\n"), "LOAD_NULL; RETURN");
    EXPECT_EQ(main_of("while true\nend\n"), "JUMP ->0; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, code_follows_an_if_with_more_than_one_true_condition) {
    EXPECT_EQ(main_of("if true\nelse if true\nend\nx = 1\n"), "LOAD_CONST 1; STORE_GLOBAL x; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, nothing_is_written_after_a_jump_or_return) {
    // Neither branch goes on, so nothing comes after the if.
    EXPECT_EQ(func_of("function f(x)\n    if x\n        return 1\n    else\n        return 2\n    end\nend\n", "f"),
        "LOAD_LOCAL 0; JUMP_IF_FALSE ->4; LOAD_CONST 1; RETURN; LOAD_CONST 2; RETURN");
}

TEST_F(oplCompilerTest, a_jump_to_a_jump_goes_to_its_target) {
    // The end of the first branch goes back to the condition at once.
    EXPECT_EQ(main_of("x = print\nwhile x\n    if x\n        x = 1\n    else\n        x = 2\n    end\nend\n"),
        "LOAD_GLOBAL print; STORE_GLOBAL x; LOAD_GLOBAL x; JUMP_IF_FALSE ->12; LOAD_GLOBAL x; "
        "JUMP_IF_FALSE ->9; LOAD_CONST 1; STORE_GLOBAL x; JUMP ->2; LOAD_CONST 2; STORE_GLOBAL x; "
        "JUMP ->2; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, short_circuits_subscripts_and_sizes_of_constants_are_constants) {
    EXPECT_EQ(main_of("a = false && print()\nb = true || print()\nc = \"abc\"[1]\nd = (\"ab\" + \"c\").size()\n"),
        "LOAD_FALSE; STORE_GLOBAL a; LOAD_TRUE; STORE_GLOBAL b; LOAD_STRING \"b\"; STORE_GLOBAL c; "
        "LOAD_CONST 3; STORE_GLOBAL d; LOAD_NULL; RETURN");
    // What fails is left for the run.
    EXPECT_EQ(main_of("c = \"abc\"[3]\n"),
        "LOAD_STRING \"abc\"; LOAD_CONST 3; GET_INDEX; STORE_GLOBAL c; LOAD_NULL; RETURN");
}

TEST_F(oplCompilerTest, code_that_is_left_out_still_has_its_errors) {
    for (const char* source : { "if false\n    x = \"\\q\"\nend\n", "x = false && \"\\q\"\n",
        "while false\n    x = \"\\q\"\nend\n", "x = true || print(\"\\q\")\n" }) {
        EXPECT_EQ(compile(source), nullptr) << source;
    }
}

// ---- The disassembler ----

TEST_F(oplCompilerTest, the_disassembly_lists_the_main_code_and_then_each_function) {
    const std::string source = "function f(x)\n    function g()\n        return 1\n    end\n    return g\nend\n"
        "function h()\nend\n";
    const std::string text = dis(source);
    const size_t main_at = text.find("== <main>");
    const size_t f_at = text.find("== f (");
    const size_t g_at = text.find("== g (");
    const size_t h_at = text.find("== h (");
    ASSERT_NE(main_at, std::string::npos);
    ASSERT_NE(f_at, std::string::npos);
    ASSERT_NE(g_at, std::string::npos);
    ASSERT_NE(h_at, std::string::npos);
    EXPECT_LT(main_at, f_at);
    EXPECT_LT(f_at, g_at);      // g is in f, so it follows f at once
    EXPECT_LT(g_at, h_at);
    EXPECT_EQ(text.find("== <main> (params 0, locals 0, stack 1) ==\n  0  MAKE_FUNCTION f []\n"), 0u);
}

TEST_F(oplCompilerTest, require_without_a_handler_is_an_error) {
    EXPECT_EQ(compile("require \"a.opl\""), nullptr);
    EXPECT_EQ(error, "'require' is not available: no handler was set @8");
}

TEST_F(oplCompilerTest, require_runs_the_code_that_the_handler_gives) {
    static const char* const names[] = { "n" };
    opl::code* library = compile("n = 1");
    ASSERT_NE(library, nullptr);
    opl::lexer lex("require \"a.opl\"\nn += 1");
    lex.scan();
    opl::parser par(lex);
    ASSERT_TRUE(par.parse());
    opl::compiler comp(vm, lex, par);
    comp.set_require_handler([](const char* path, void* user, opl::compiler::required_file& out) {
        EXPECT_STREQ(path, "a.opl");
        out = { static_cast<opl::code*>(user), names, 1 };
        return true;
    }, library);
    ASSERT_TRUE(comp.compile()) << comp.error_message();
    EXPECT_EQ(verify(comp.result()), "");
    ASSERT_EQ(comp.global_count(), 1u);
    EXPECT_STREQ(comp.global_name(0), "n");
    EXPECT_EQ(comp.global_name(1), nullptr);
    const uint8_t* bytes = comp.result()->bytes();
    EXPECT_EQ(static_cast<opcode>(bytes[0]), opcode::_require);
    EXPECT_EQ(opl::instruction_size(bytes), 3u);
    EXPECT_EQ(opl::stack_effect(bytes), 1);
    EXPECT_STREQ(opl::opcode_name(opcode::_require), "REQUIRE");
}

TEST_F(oplCompilerTest, the_disassembly_of_every_sample_program_is_well_formed) {
    // The verifier runs inside compile(), so this only needs to compile them.
    size_t found = 0;
    for (const auto& entry : std::filesystem::directory_iterator(CODES)) {
        if (entry.path().extension() != ".opl") {
            continue;
        }
        std::ifstream file(entry.path(), std::ios::binary);
        const std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::string text = dis(source);
        EXPECT_EQ(text.substr(0, 9), "== <main>") << entry.path() << ": " << text.substr(0, 200);
        found++;
    }
    EXPECT_GE(found, 1u);
}

TEST_F(oplCompilerTest, list_literals) {
    EXPECT_EQ(main_of("a = []\nb = [1, \"s\", a]\n"),
        "BUILD_LIST 0; STORE_GLOBAL a; LOAD_CONST 1; LOAD_STRING \"s\"; LOAD_GLOBAL a; BUILD_LIST 3; "
        "STORE_GLOBAL b; LOAD_NULL; RETURN");
}
