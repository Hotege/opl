/**
 * @file test_vm.cpp
 * @brief End-to-end tests: source text goes through the lexer, the parser, the
 *        compiler and the vm, and what the program prints is compared.
 *
 * run() returns the text that the program printed. If it failed, "error: "
 * and the message of the vm (the message, and the frames) follow it.
 */

#include <gtest/gtest.h>
#include <opl/compiler.h>
#include <opl/vm.h>
#include <opl/object/function.h>
#include <opl/object/integer.h>
#include <opl/object/native_function.h>
#include <opl/object/string.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>

namespace {
    // Calls f and returns the message of the runtime_error that it throws, or "" if it does not.
    std::string fails(const std::function<void()>& f) {
        try {
            f();
        } catch (const opl::runtime_error& e) {
            return e.what();
        }
        return "";
    }

    // apply(f, x): calls the opl function f with x, from native code.
    opl::object* native_apply(opl::vm& m, opl::object** args, size_t) {
        opl::function* f = opl::object_cast<opl::function>(args[0]);
        opl::object* arg[] = { args[1] };
        return f->call(m, arg, 1);
    }

    // measure(f): calls the opl function f with no arguments and returns by how many objects the
    // heap grew while f ran. A native callback must not be interrupted by a collection, because
    // the native code may hold objects that nothing else refers to.
    opl::object* native_measure(opl::vm& m, opl::object** args, size_t) {
        opl::function* f = opl::object_cast<opl::function>(args[0]);
        const size_t before = m.heap().count();
        f->call(m, nullptr, 0);
        const size_t after = m.heap().count();
        return m.heap().make_integer(static_cast<int64_t>(after - before));
    }

    // change(): assigns the global x, as native code of an embedder may, and returns 5.
    opl::object* native_change(opl::vm& m, opl::object**, size_t) {
        m.set_global("x", m.heap().make_integer(100));
        return m.heap().make_integer(5);
    }

    class oplVmTest : public ::testing::Test {
    protected:
        opl::vm vm;
        std::string out;

        oplVmTest() {
            vm.set_output([](const char* text, size_t size, void* user) {
                static_cast<std::string*>(user)->append(text, size);
            }, &out);
        }
        std::string run(const std::string& source) {
            out.clear();
            opl::lexer lex(source.c_str());
            lex.scan();
            opl::parser par(lex);
            if (!par.parse()) {
                return std::string("parse error: ") + par.error_message();
            }
            opl::compiler comp(vm, lex, par);
            if (!comp.compile()) {
                return std::string("compile error: ") + comp.error_message() + " @" +
                    std::to_string(comp.error_position());
            }
            if (!vm.run(comp.result())) {
                return out + "error: " + vm.error_message();
            }
            return out;
        }
        // The first line of the error of a program (its message, without the frames), or "" if it ran.
        std::string error_of(const std::string& source) {
            const std::string result = run(source);
            const size_t at = result.find("error: ");
            if (at == std::string::npos) {
                return "";
            }
            const std::string text = result.substr(at + 7);
            return text.substr(0, text.find('\n'));
        }
        std::string show(opl::object* value) {
            const opl::string* text = opl::ops::to_string(vm, value);
            return std::string(text->data(), text->size());
        }
    };
}

// ---- Output ----

TEST_F(oplVmTest, print_separates_with_spaces_and_ends_the_line) {
    EXPECT_EQ(run("print(\"hello\", 1, 2.5, true)\nprint()\nprint(\"a\\tb\")\n"), "hello 1 2.5 true\n\na\tb\n");
    // null is what a function without a return gives; a function prints as its name.
    EXPECT_EQ(run("function f()\nend\nprint(f(), f)\n"), "null <function f>\n");
    // A dict that contains itself.
    EXPECT_EQ(run("d = {\"a\": 1}\nd[\"self\"] = d\nprint(d)\n"), "{\"a\": 1, \"self\": {...}}\n");
}

TEST_F(oplVmTest, print_goes_to_the_standard_output_by_default) {
    opl::vm plain;
    opl::lexer lex("print(\"to stdout\")\n");
    lex.scan();
    opl::parser par(lex);
    ASSERT_TRUE(par.parse());
    opl::compiler comp(plain, lex, par);
    ASSERT_TRUE(comp.compile());
    ::testing::internal::CaptureStdout();
    const bool ok = plain.run(comp.result());
    EXPECT_EQ(::testing::internal::GetCapturedStdout(), "to stdout\n");
    EXPECT_TRUE(ok);
}

// ---- Expressions ----

TEST_F(oplVmTest, arithmetic_and_bit_operators) {
    EXPECT_EQ(run("print(1 + 2 * 3, 7 / 2, 7 // 2, -7 // 2, -7 % 2, 2 ** 10, 1 << 4, 5 & 3, 5 | 3, 5 ^ 3, ~5)\n"),
        "7 3.5 3 -4 1 1024 16 1 7 6 -6\n");
    EXPECT_EQ(run("print(1 + 2.5, 2 ** -1, -2 ** 2, 10 - 2 - 3)\n"), "3.5 0.5 -4 5\n");
}

TEST_F(oplVmTest, integers_wrap_around) {
    EXPECT_EQ(run("print(9223372036854775807 + 1, -9223372036854775808 - 1, 9223372036854775808)\n"),
        "-9223372036854775808 9223372036854775807 -9223372036854775808\n");
}

TEST_F(oplVmTest, comparison_and_equality) {
    EXPECT_EQ(run("print(1 == 1.0, 1 != 2, \"a\" < \"b\", 1 < 2.5, true == 1, 3 >= 3, \"x\" == \"x\")\n"),
        "true true true true false true true\n");
}

TEST_F(oplVmTest, and_or_give_a_boolean_and_do_not_evaluate_what_is_not_needed) {
    EXPECT_EQ(run("print(1 && 2, 0 || \"\", 0 && 1, \"x\" || 0, !0, !\"\")\n"), "true false false true true true\n");
    EXPECT_EQ(run("function noisy(x)\n    print(\"called\", x)\n    return x\nend\n"
        "a = false && noisy(1)\nb = true || noisy(2)\nc = true && noisy(3)\nd = false || noisy(4)\nprint(a, b, c, d)\n"),
        "called 3\ncalled 4\nfalse true true true\n");
}

TEST_F(oplVmTest, compound_assignment) {
    EXPECT_EQ(run("a = 5\na += 3\na *= 2\na -= 1\na //= 4\na **= 2\nprint(a)\nb = 7\nb /= 2\nprint(b)\n"), "9\n3.5\n");
    EXPECT_EQ(run("a = 5\na &&= a > 3\nprint(a)\nb = 0\nb ||= \"x\"\nprint(b)\nc = 1\nc &&= 0\nprint(c)\n"),
        "true\ntrue\nfalse\n");
    EXPECT_EQ(run("d = {\"n\": 1, \"m\": {\"k\": 2}}\nd[\"n\"] += 4\nd[\"m\"][\"k\"] *= 10\nd[\"z\"] = 0\nd[\"z\"] ||= 7\n"
        "print(d[\"n\"], d[\"m\"][\"k\"], d[\"z\"])\n"), "5 20 true\n");
    // The object and the key are evaluated once.
    EXPECT_EQ(run("function key()\n    print(\"key\")\n    return \"n\"\nend\nd = {\"n\": 1}\nd[key()] += 1\nprint(d[\"n\"])\n"),
        "key\n2\n");
}

// ---- Strings and dicts ----

TEST_F(oplVmTest, a_string_is_mutable_and_a_name_is_another_name_for_the_same_string) {
    // b = a makes both names refer to the same string, and += appends in place.
    EXPECT_EQ(run("a = \"abc\"\nb = a\na += \"d\"\nprint(a, b)\n"), "abcd abcd\n");
    // a = a + x makes a new string.
    EXPECT_EQ(run("a = \"abc\"\nb = a\na = a + \"d\"\nprint(a, b)\n"), "abcd abc\n");
    EXPECT_EQ(run("a = \"abc\"\nb = a\na[0] = \"H\"\nprint(b)\n"), "Hbc\n");
    // A literal makes a new string every time it is evaluated.
    EXPECT_EQ(run("function mk()\n    return \"x\"\nend\na = mk()\nb = mk()\na += \"y\"\nprint(a, b)\n"), "xy x\n");
    // So a loop does not keep appending to one literal.
    EXPECT_EQ(run("i = 0\nwhile i < 3\n    s = \"-\"\n    s += \"x\"\n    print(s)\n    i += 1\nend\n"), "-x\n-x\n-x\n");
}

TEST_F(oplVmTest, a_dict_copies_a_string_key) {
    EXPECT_EQ(run("k = \"key\"\nd = {}\nd[k] = 1\nk += \"2\"\nprint(d.has(\"key\"), d.has(\"key2\"))\n"), "true false\n");
}

TEST_F(oplVmTest, dicts_and_the_methods_of_strings_and_dicts) {
    EXPECT_EQ(run("d = {\"b\": 1, \"a\": 2}\nd[\"c\"] = 3\nprint(d)\nprint(d.size(), d.has(\"a\"), d.has(\"z\"))\n"
        "print(d.remove(\"a\"))\nprint(d)\nd.clear()\nprint(d, d.size())\nprint(\"abc\".size())\n"),
        "{\"b\": 1, \"a\": 2, \"c\": 3}\n3 true false\nnull\n{\"b\": 1, \"c\": 3}\n{} 0\n3\n");
    // 1 and 1.0 are different keys.
    EXPECT_EQ(run("d = {1: \"int\", 1.0: \"fixed\"}\nprint(d.size(), d[1], d[1.0])\n"), "2 int fixed\n");
}

// ---- Control flow and functions ----

TEST_F(oplVmTest, while_break_and_continue) {
    EXPECT_EQ(run("i = 0\ntotal = 0\nwhile i < 10\n    i += 1\n    if i % 2 == 0\n        continue\n"
        "    else if i > 7\n        break\n    end\n    total += i\nend\nprint(i, total)\n"), "9 16\n");
    EXPECT_EQ(run("i = 0\nwhile i < 3\n    j = 0\n    while true\n        j += 1\n        if j == 2\n            break\n"
        "        end\n    end\n    print(i, j)\n    i += 1\nend\n"), "0 2\n1 2\n2 2\n");
}

TEST_F(oplVmTest, if_else_if_else_chain) {
    const std::string chain = "function sign(x)\n    if x < 0\n        return \"neg\"\n    else if x == 0\n"
        "        return \"zero\"\n    else\n        return \"pos\"\n    end\nend\nprint(sign(-5), sign(0), sign(9))\n";
    EXPECT_EQ(run(chain), "neg zero pos\n");
}

TEST_F(oplVmTest, recursion) {
    EXPECT_EQ(run("function fib(n)\n    if n < 2\n        return n\n    end\n    return fib(n - 1) + fib(n - 2)\nend\n"
        "print(fib(20))\n"), "6765\n");
    // 5000 frames deep is fine.
    EXPECT_EQ(run("function down(n)\n    if n == 0\n        return 0\n    end\n    return 1 + down(n - 1)\nend\n"
        "print(down(5000))\n"), "5000\n");
}

TEST_F(oplVmTest, a_function_defined_later_can_be_called_when_it_is_a_global) {
    EXPECT_EQ(run("function a()\n    return b() + 1\nend\nfunction b()\n    return 10\nend\nprint(a())\n"), "11\n");
}

TEST_F(oplVmTest, a_function_is_a_value) {
    EXPECT_EQ(run("function twice(f, x)\n    return f(f(x))\nend\nfunction inc(n)\n    return n + 1\nend\n"
        "print(twice(inc, 5))\ng = inc\nprint(g(1))\nfs = {\"f\": inc}\nprint(fs[\"f\"](41))\n"), "7\n2\n42\n");
}

// ---- Scope ----

TEST_F(oplVmTest, a_block_is_a_scope) {
    EXPECT_EQ(run("x = 1\nif true\n    x = 2\n    y = 3\n    print(y)\nend\nprint(x)\nprint(y)\n"),
        "3\n2\nerror: undefined variable 'y'\n  at <main>, line 8");
    // The body of a loop too, and a new variable is made in every round.
    EXPECT_EQ(run("i = 0\nwhile i < 2\n    n = i * 10\n    i += 1\nend\nprint(n)\n"),
        "error: undefined variable 'n'\n  at <main>, line 6");
    // A function sees only what was made before it is defined.
    EXPECT_EQ(run("function f()\n    function g()\n        return q\n    end\n    q = 1\n    return g()\nend\nf()\n"),
        "error: undefined variable 'q'\n  at g, line 3\n  at f, line 6\n  at <main>, line 8");
}

TEST_F(oplVmTest, assignment_in_a_function_makes_a_local_variable) {
    EXPECT_EQ(run("a = 1\nfunction f()\n    a = 2\n    return a\nend\nprint(f(), a)\n"), "2 1\n");
    // The name means the global until the local is made.
    EXPECT_EQ(run("x = 10\nfunction f()\n    y = x\n    x = 20\n    return y\nend\nprint(f(), x)\n"), "10 10\n");
    // A parameter is a local variable.
    EXPECT_EQ(run("function f(n)\n    n += 1\n    return n\nend\nm = 1\nprint(f(m), m)\n"), "2 1\n");
}

TEST_F(oplVmTest, a_compound_assignment_on_a_global_in_a_function_is_not_allowed) {
    EXPECT_EQ(run("n = 0\nfunction bump()\n    n += 1\nend\nbump()\n"),
        "compile error: Cannot apply '+=' to 'n': it is not a variable of this function "
        "(an assignment in a function creates a local variable) @26");
    // A global changes through the dict that it refers to.
    EXPECT_EQ(run("state = {\"n\": 0}\nfunction bump()\n    state[\"n\"] += 1\nend\nbump()\nbump()\nprint(state[\"n\"])\n"),
        "2\n");
}

TEST_F(oplVmTest, a_closure_keeps_the_variables_of_the_function_that_made_it) {
    EXPECT_EQ(run("function make()\n    state = {\"n\": 0}\n    function next()\n        state[\"n\"] += 1\n"
        "        return state[\"n\"]\n    end\n    return next\nend\nc = make()\nprint(c(), c(), c())\n"
        "d = make()\nprint(d(), c())\n"), "1 2 3\n1 4\n");
    // The outer function can change a variable after the closure is made.
    EXPECT_EQ(run("function f(n)\n    function g()\n        return n\n    end\n    n = n + 1\n    return g\nend\n"
        "print(f(1)())\n"), "2\n");
    // The variable of a function outlives the call that made it, through several levels.
    EXPECT_EQ(run("function f(p)\n    function g()\n        function h()\n            return p\n        end\n"
        "        return h\n    end\n    return g\nend\nprint(f(\"deep\")()())\n"), "deep\n");
}

TEST_F(oplVmTest, a_variable_made_in_a_loop_is_a_new_variable_in_every_round) {
    EXPECT_EQ(run("function make()\n    fs = {}\n    i = 0\n    while i < 3\n        j = i * 10\n"
        "        function g()\n            return j\n        end\n        fs[i] = g\n        i += 1\n    end\n"
        "    return fs\nend\nfs = make()\nprint(fs[0](), fs[1](), fs[2]())\n"), "0 10 20\n");
    // A variable made before the loop is the same one in every round.
    EXPECT_EQ(run("function make()\n    shared = {\"n\": 0}\n    fs = {}\n    i = 0\n    while i < 2\n"
        "        function g()\n            shared[\"n\"] += 1\n            return shared[\"n\"]\n        end\n"
        "        fs[i] = g\n        i += 1\n    end\n    return fs\nend\nfs = make()\nprint(fs[0](), fs[1](), fs[0]())\n"),
        "1 2 3\n");
}

TEST_F(oplVmTest, a_function_made_in_a_block_of_the_program_reads_the_variables_of_the_block) {
    EXPECT_EQ(run("if true\n    t = 5\n    function show()\n        return t\n    end\n    t = 6\n    print(show())\nend\n"),
        "6\n");
}

TEST_F(oplVmTest, mutual_recursion_between_inner_functions_needs_the_name_to_exist_first) {
    // iseven calls isodd, which is not made yet where iseven is defined: unless the name was made before.
    EXPECT_EQ(run("function mutual(n)\n    isodd = 0\n    function iseven(k)\n        if k == 0\n            return true\n"
        "        end\n        return isodd(k - 1)\n    end\n    function isodd(k)\n        if k == 0\n"
        "            return false\n        end\n        return iseven(k - 1)\n    end\n    return iseven(n)\nend\n"
        "print(mutual(10), mutual(7))\n"), "true false\n");
    EXPECT_EQ(run("function mutual(n)\n    function iseven(k)\n        if k == 0\n            return true\n        end\n"
        "        return isodd(k - 1)\n    end\n    function isodd(k)\n        if k == 0\n            return false\n"
        "        end\n        return iseven(k - 1)\n    end\n    return iseven(n)\nend\nprint(mutual(2))\n"),
        "error: undefined variable 'isodd'\n  at iseven, line 6\n  at mutual, line 14\n  at <main>, line 16");
}

// ---- Runtime errors ----

TEST_F(oplVmTest, a_runtime_error_names_the_line_and_the_functions_that_were_running) {
    const std::string source = "function a(x)\n    return b(x) + 1\nend\nfunction b(y)\n    return 10 // y\nend\n"
        "print(\"start\")\nprint(a(2))\nprint(a(0))\nprint(\"not reached\")\n";
    EXPECT_EQ(run(source), "start\n6\nerror: integer division by zero\n  at b, line 5\n  at a, line 2\n  at <main>, line 9");
    EXPECT_EQ(vm.error_line(), 5u);
    EXPECT_STREQ(vm.error_message(), "integer division by zero\n  at b, line 5\n  at a, line 2\n  at <main>, line 9");
}

TEST_F(oplVmTest, errors_of_the_operations) {
    EXPECT_EQ(run("x = 1\nx()\n"), "error: 'integer' object is not callable\n  at <main>, line 2");
    EXPECT_EQ(run("function f(a)\nend\nf(1, 2)\n"), "error: f() takes 1 argument(s) but 2 were given\n  at <main>, line 3");
    EXPECT_EQ(run("function f(a)\nend\nf()\n"), "error: f() takes 1 argument(s) but 0 were given\n  at <main>, line 3");
    EXPECT_EQ(run("print(zzz)\n"), "error: undefined variable 'zzz'\n  at <main>, line 1");
    EXPECT_EQ(run("print(1 + \"a\")\n"),
        "error: unsupported operand types for +: 'integer' and 'string'\n  at <main>, line 1");
    EXPECT_EQ(run("d = {}\nprint(d[\"x\"])\n"), "error: key not found: \"x\"\n  at <main>, line 2");
    EXPECT_EQ(run("s = \"ab\"\ns[5] = \"x\"\n"), "error: string index 5 is out of range (size 2)\n  at <main>, line 2");
    EXPECT_EQ(run("x = {}\nx[{}] = 1\n"), "error: unhashable type: 'dict'\n  at <main>, line 2");
    EXPECT_EQ(run("print({\"a\": 1}.nope())\n"), "error: 'dict' object has no method 'nope'\n  at <main>, line 1");
}

TEST_F(oplVmTest, x_dot_name_without_parentheses_is_an_error_for_a_dict) {
    EXPECT_EQ(run("d = {\"v\": 1}\nprint(d.v)\n"), "error: 'dict' object has no attribute 'v'\n  at <main>, line 2");
    EXPECT_EQ(run("d = {}\nd.v = 1\n"), "error: 'dict' object has no attribute 'v'\n  at <main>, line 2");
    EXPECT_EQ(run("d = {}\nd.v += 1\n"), "error: 'dict' object has no attribute 'v'\n  at <main>, line 2");
    // Not for a call: the key is not a method either.
    EXPECT_EQ(run("d = {\"f\": 1}\nd.f()\n"), "error: 'dict' object has no method 'f'\n  at <main>, line 2");
    // Nothing is made before the error: the same name, with parentheses, works.
    EXPECT_EQ(run("d = {\"v\": 1}\nprint(d.size())\n"), "1\n");
}

TEST_F(oplVmTest, an_error_inside_a_call_in_an_expression_leaves_the_vm_usable) {
    EXPECT_EQ(run("print(1 + undefined_name)\n"), "error: undefined variable 'undefined_name'\n  at <main>, line 1");
    EXPECT_EQ(run("print(\"fine\")\n"), "fine\n");
    EXPECT_STREQ(vm.error_message(), "");
    EXPECT_EQ(vm.error_line(), 0u);
}

TEST_F(oplVmTest, a_runaway_recursion_is_an_error_with_a_short_trace) {
    const std::string result = run("function f(n)\n    return f(n + 1)\nend\nf(0)\n");
    // The message, the 10 innermost frames, the number that was left out, the 9 outermost functions and <main>.
    std::string expected = "error: maximum call depth exceeded";
    for (int i = 0; i < 10; ++i) {
        expected += "\n  at f, line 2";
    }
    expected += "\n  ... 9980 more frames ...";
    for (int i = 0; i < 9; ++i) {
        expected += "\n  at f, line 2";
    }
    expected += "\n  at <main>, line 4";
    EXPECT_EQ(result, expected);
    // The vm is fine afterwards.
    EXPECT_EQ(run("print(1)\n"), "1\n");
}

// ---- Calling from native code ----

TEST_F(oplVmTest, a_native_function_can_call_a_function_of_the_program) {
    vm.set_global("apply", vm.heap().make<opl::native_function>("apply", native_apply));
    EXPECT_EQ(run("function sq(x)\n    return x * x\nend\nprint(apply(sq, 7))\n"
        "function wrap(x)\n    return apply(sq, x) + 1\nend\nprint(apply(wrap, 3))\n"), "49\n10\n");
}

TEST_F(oplVmTest, an_error_that_passes_through_native_code_collects_the_frames_of_both_sides) {
    vm.set_global("apply", vm.heap().make<opl::native_function>("apply", native_apply));
    EXPECT_EQ(run("function boom(x)\n    return 1 // x\nend\nprint(apply(boom, 1))\nprint(apply(boom, 0))\n"),
        "1\nerror: integer division by zero\n  at boom, line 2\n  at <main>, line 5");
    // And it can go through two levels.
    EXPECT_EQ(run("function boom(x)\n    return 1 // x\nend\nfunction mid(x)\n    return apply(boom, x)\nend\n"
        "print(apply(mid, 0))\n"),
        "error: integer division by zero\n  at boom, line 2\n  at mid, line 5\n  at <main>, line 7");
    EXPECT_EQ(run("print(2)\n"), "2\n");
}

TEST_F(oplVmTest, no_collection_runs_while_native_code_is_in_the_middle_of_a_call) {
    vm.set_global("measure", vm.heap().make<opl::native_function>("measure", native_measure));
    // The loop makes 30000 dicts that nothing refers to. Inside the callback every one of them stays.
    EXPECT_EQ(run("function churn()\n    i = 0\n    while i < 30000\n        d = {\"a\": i}\n        i += 1\n    end\nend\n"
        "grown = measure(churn)\nprint(grown >= 30000)\n"), "true\n");
    // Outside of it the collections go on, and what the callback left is freed.
    EXPECT_EQ(run("i = 0\nwhile i < 30000\n    d = {\"a\": i}\n    i += 1\nend\n"), "");
    EXPECT_LT(vm.heap().count(), 5000u);
}

TEST_F(oplVmTest, a_function_of_the_program_can_be_called_from_the_host) {
    ASSERT_EQ(run("function add(a, b)\n    return a + b\nend\nfunction div(a, b)\n    return a // b\nend\n"), "");
    opl::function* add = opl::object_cast<opl::function>(vm.get_global("add"));
    opl::function* div = opl::object_cast<opl::function>(vm.get_global("div"));
    ASSERT_NE(add, nullptr);
    ASSERT_NE(div, nullptr);
    opl::object* args[] = { vm.heap().make_integer(7), vm.heap().make_integer(0) };
    EXPECT_EQ(show(add->call(vm, args, 2)), "7");
    EXPECT_EQ(fails([&] { div->call(vm, args, 2); }), "integer division by zero");
    EXPECT_EQ(fails([&] { add->call(vm, args, 1); }), "add() takes 2 argument(s) but 1 were given");
    EXPECT_EQ(show(add->call(vm, args, 2)), "7");           // still works after the errors
}

// ---- Globals ----

TEST_F(oplVmTest, globals_are_shared_with_the_host_and_stay_between_runs) {
    EXPECT_EQ(vm.get_global("answer"), nullptr);
    vm.set_global("answer", vm.heap().make_integer(42));
    EXPECT_EQ(run("print(answer)\nanswer = answer + 1\nx = \"set by the program\"\n"), "42\n");
    EXPECT_EQ(show(vm.get_global("answer")), "43");
    EXPECT_EQ(show(vm.get_global("x")), "set by the program");
    // A second program sees the globals of the first, and a function that it defined.
    EXPECT_EQ(run("function f()\n    return x\nend\n"), "");
    EXPECT_EQ(run("print(f())\n"), "set by the program\n");
    // print is a global too.
    EXPECT_NE(vm.get_global("print"), nullptr);
    EXPECT_EQ(run("p = print\np(\"through p\")\n"), "through p\n");
}

TEST_F(oplVmTest, the_globals_that_a_program_made_stay_after_an_error) {
    EXPECT_EQ(run("kept = 1\nprint(missing)\n"), "error: undefined variable 'missing'\n  at <main>, line 2");
    EXPECT_EQ(show(vm.get_global("kept")), "1");
}

// ---- Garbage collection ----

TEST_F(oplVmTest, garbage_is_collected_while_the_program_runs) {
    EXPECT_EQ(run("i = 0\nwhile i < 30000\n    d = {\"a\": \"x\" + \"y\"}\n    d[\"self\"] = d\n    i += 1\nend\nprint(i)\n"),
        "30000\n");
    EXPECT_LT(vm.heap().count(), 5000u);        // not 90000 objects
}

TEST_F(oplVmTest, what_is_in_use_survives_the_collections) {
    // keep, the closures in it and the strings that they read stay alive through the churn in the loop.
    EXPECT_EQ(run(
        "keep = {}\n"
        "function mk(k)\n    label = \"n\" + \"o\"\n    function get()\n        return label + k\n    end\n    return get\nend\n"
        "i = 0\n"
        "while i < 20000\n    junk = {\"i\": i, \"s\": \"a\" + \"b\"}\n    junk[\"self\"] = junk\n"
        "    if i % 5000 == 0\n        keep[i] = mk(\"-\" + \"x\")\n    end\n    i += 1\nend\n"
        "print(keep[0](), keep[5000](), keep[15000]())\n"), "no-x no-x no-x\n");
    // In deep recursion, the values of every frame are roots.
    EXPECT_EQ(run("function deep(n, acc)\n    if n == 0\n        return acc.size()\n    end\n    t = acc\n    t += \"ab\"\n"
        "    junk = {\"x\": n, \"y\": \"str\" + \"ing\"}\n    junk[\"self\"] = junk\n    return deep(n - 1, t)\nend\n"
        "print(deep(3000, \"\"))\n"), "6000\n");
}

TEST_F(oplVmTest, a_function_outlives_the_code_of_the_program_that_defined_it) {
    EXPECT_EQ(run("function kept(x)\n    return x + 1\nend\n"), "");
    // A program that makes enough garbage for several collections. Its own code is not kept by the vm.
    EXPECT_EQ(run("i = 0\nwhile i < 30000\n    d = {\"a\": i}\n    i += 1\nend\n"), "");
    EXPECT_EQ(run("print(kept(1))\n"), "2\n");
}

// ---- The result of a function that has no return, and the parser's restrictions ----

TEST_F(oplVmTest, a_function_without_a_return_gives_null_and_return_without_a_value_does_too) {
    EXPECT_EQ(run("function a()\nend\nfunction b()\n    return\nend\nfunction c(x)\n    if x\n        return 1\n    end\nend\n"
        "print(a(), b(), c(true), c(false))\n"), "null null 1 null\n");
}

// ---- null ----

TEST_F(oplVmTest, null_is_a_literal) {
    EXPECT_EQ(run("print(null)\nx = null\nprint(x == null, x != null, x)\n"), "null\ntrue false null\n");
    // It is the value that a function without a return gives, and it is false in a condition.
    EXPECT_EQ(run("function f()\nend\nprint(f() == null)\nif null\n    print(1)\nelse\n    print(2)\nend\n"), "true\n2\n");
    EXPECT_EQ(run("d = {\"k\": null}\nprint(d[\"k\"], d.has(\"k\"))\n"), "null true\n");
    EXPECT_EQ(error_of("print(null + 1)\n"), "unsupported operand types for +: 'null' and 'integer'");
    EXPECT_EQ(error_of("null.f()\n"), "'null' object has no method 'f'");
}

// ---- Classes: instances, fields and methods ----

TEST_F(oplVmTest, a_class_makes_instances_with_fields_and_methods) {
    const std::string point = R"opl(
class Point
public:
    x
    y
    function init(x, y)
        this.x = x
        this.y = y
    end
    function sum()
        return this.x + this.y
    end
end
)opl";
    EXPECT_EQ(run(point + "p = new Point(3, 4)\nprint(p.x, p.y, p.sum())\np.x = 10\nprint(p.sum())\nprint(p)\nprint(Point)\n"),
        "3 4 7\n14\n<Point object>\n<class Point>\n");
    // Two instances do not share their fields.
    EXPECT_EQ(run(point + "a = new Point(1, 2)\nb = new Point(5, 6)\na.x += 100\nprint(a.x, b.x)\nprint(a == a, a == b)\n"),
        "101 5\ntrue false\n");
    // A field that was not assigned is null.
    EXPECT_EQ(run("class A\npublic:\nx\nend\nprint(new A().x)\n"), "null\n");
    // What init returns does not matter: new gives the object.
    EXPECT_EQ(run("class A\npublic:\nfunction init()\nreturn 5\nend\nend\nprint(new A())\n"), "<A object>\n");
    // A class without init takes no arguments. new can be a statement.
    EXPECT_EQ(run("class A\nend\nprint(new A())\n"), "<A object>\n");
    EXPECT_EQ(run("class A\npublic:\nfunction init(n)\nprint(\"init\", n)\nend\nend\nnew A(1)\nnew A(2)\n"), "init 1\ninit 2\n");
    // A class is made when its statement runs, not before. (A name that no run has used yet, as globals stay between runs.)
    std::string later = point;
    later.replace(later.find("Point"), 5, "Later");
    EXPECT_EQ(run("print((new Later(1, 2)).sum())\n" + later), "error: undefined variable 'Later'\n  at <main>, line 1");
    // Instances can be dict keys, by identity.
    EXPECT_EQ(run("class A\nend\na = new A()\nd = {}\nd[a] = 1\nd[new A()] = 2\nprint(d[a], d.size())\n"), "1 2\n");
}

TEST_F(oplVmTest, the_class_sample_runs) {
    std::ifstream file(std::filesystem::path(CODES) / "class.opl", std::ios::binary);
    ASSERT_TRUE(file.is_open());
    std::string source{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    EXPECT_EQ(run(source), "Rex says woof!\n2\nTom says meow\n2\n2 2\ntrue\n");
}

TEST_F(oplVmTest, the_errors_of_new_and_of_calling_a_class) {
    EXPECT_EQ(run("class A\nend\nnew A(1)\n"), "error: A() takes 0 argument(s) but 1 were given\n  at <main>, line 3");
    EXPECT_EQ(run("class A\npublic:\nfunction init(a)\nend\nend\nnew A(1, 2)\n"),
        "error: A.init() takes 1 argument(s) but 2 were given\n  at <main>, line 6");
    EXPECT_EQ(error_of("class A\nend\nA()\n"), "class 'A' must be created with 'new'");
    EXPECT_EQ(error_of("function f()\nend\nnew f()\n"), "'function' object is not a class");
    EXPECT_EQ(error_of("new 5()\n"), "'integer' object is not a class");
    EXPECT_EQ(error_of("class A\nend\nnew A()()\n"), "'A' object is not callable");
    EXPECT_EQ(error_of("class A\nend\nx = new A() + 1\n"), "unsupported operand types for +: 'A' and 'integer'");
}

TEST_F(oplVmTest, a_method_must_be_called_and_a_field_must_not_be) {
    const std::string a = "class A\npublic:\nx\nfunction f()\nreturn 1\nend\nend\na = new A()\n";
    EXPECT_EQ(error_of(a + "print(a.zzz)\n"), "'A' object has no attribute 'zzz'");
    EXPECT_EQ(error_of(a + "a.zzz = 1\n"), "'A' object has no attribute 'zzz'");
    EXPECT_EQ(error_of(a + "a.zzz()\n"), "class 'A' has no method 'zzz'");
    EXPECT_EQ(error_of(a + "print(a.f)\n"), "'f' is a method: call it with parentheses");
    EXPECT_EQ(error_of(a + "a.f = 1\n"), "'f' is a method and cannot be assigned");
    // A field is not a method, even when it holds a function: the parentheses decide, as for a dict.
    EXPECT_EQ(error_of(a + "a.x()\n"), "'x' is a field, not a method");
    EXPECT_EQ(run(a + "function g()\nreturn 7\nend\na.x = g\nh = a.x\nprint(h())\n"), "7\n");
    // The trace shows the class of a method.
    EXPECT_EQ(run("class A\npublic:\nfunction boom()\nreturn 1 // 0\nend\nend\nnew A().boom()\n"),
        "error: integer division by zero\n  at A.boom, line 4\n  at <main>, line 7");
    EXPECT_EQ(run("class A\npublic:\nfunction init()\nreturn 1 // 0\nend\nend\nnew A()\n"),
        "error: integer division by zero\n  at A.init, line 4\n  at <main>, line 7");
}

// ---- Classes: access ----

TEST_F(oplVmTest, private_members_are_for_the_methods_of_their_own_class) {
    const std::string account = R"opl(
class Account
private:
    balance
    function check(n)
        return n <= this.balance
    end
public:
    function init(b)
        this.balance = b
    end
    function can_pay(n)
        return this.check(n)
    end
    function same_balance(other)
        return this.balance == other.balance
    end
end
a = new Account(10)
)opl";
    // The methods of the class can use them, also on another instance of it.
    EXPECT_EQ(run(account + "print(a.can_pay(5), a.can_pay(50))\nprint(a.same_balance(new Account(10)))\n"),
        "true false\ntrue\n");
    // Nobody else can.
    EXPECT_EQ(error_of(account + "print(a.balance)\n"), "'balance' is a private member of class 'Account'");
    EXPECT_EQ(error_of(account + "a.balance = 0\n"), "'balance' is a private member of class 'Account'");
    EXPECT_EQ(error_of(account + "a.check(1)\n"), "'check' is a private member of class 'Account'");
    // Also not a function that is not in a class, or the methods of another class.
    EXPECT_EQ(error_of(account + "function peek(x)\nreturn x.balance\nend\npeek(a)\n"),
        "'balance' is a private member of class 'Account'");
    EXPECT_EQ(error_of(account + "class Thief\npublic:\nfunction steal(x)\nreturn x.balance\nend\nend\nnew Thief().steal(a)\n"),
        "'balance' is a private member of class 'Account'");
    // A function that is defined in a method is in the class too, wherever it is called.
    EXPECT_EQ(run(R"opl(
class A
private:
    x
public:
    function init()
        this.x = 7
    end
    function getter()
        function get()
            return this.x
        end
        return get
    end
end
g = new A().getter()
print(g())
)opl"), "7\n");
}

TEST_F(oplVmTest, what_comes_before_the_first_specifier_is_private) {
    const std::string a = "class A\nx\nfunction f()\nreturn 1\nend\npublic:\nfunction init()\nthis.x = 1\nend\nfunction g()\nreturn this.f() + this.x\nend\nend\n";
    // The class itself can use what it declared, and what is public is for everyone.
    EXPECT_EQ(run(a + "print(new A().g())\n"), "2\n");
    EXPECT_EQ(error_of(a + "new A().f()\n"), "'f' is a private member of class 'A'");
    EXPECT_EQ(error_of(a + "print(new A().x)\n"), "'x' is a private member of class 'A'");
    // Without a public init, a class cannot be made from outside, as in C++.
    EXPECT_EQ(error_of("class A\nfunction init()\nend\nend\nnew A()\n"), "'init' is a private member of class 'A'");
    // The specifier holds until the next one.
    EXPECT_EQ(error_of("class A\npublic:\nx\nprivate:\ny\nz\nend\na = new A()\nprint(a.x)\nprint(a.y)\n"),
        "'y' is a private member of class 'A'");
    EXPECT_EQ(error_of("class A\npublic:\nx\nprivate:\ny\nz\npublic:\nw\nend\na = new A()\nprint(a.w, a.x)\nprint(a.z)\n"),
        "'z' is a private member of class 'A'");
}

TEST_F(oplVmTest, protected_members_are_for_the_class_and_the_classes_derived_from_it) {
    const std::string classes = R"opl(
class A
protected:
    secret
    function peek()
        return this.secret
    end
public:
    function init()
        this.secret = 42
    end
end
class B extends A
public:
    function reveal()
        return this.secret + this.peek()
    end
end
)opl";
    EXPECT_EQ(run(classes + "print(new B().reveal())\n"), "84\n");
    EXPECT_EQ(error_of(classes + "new B().peek()\n"), "'peek' is a protected member of class 'A'");
    EXPECT_EQ(error_of(classes + "print(new B().secret)\n"), "'secret' is a protected member of class 'A'");
    EXPECT_EQ(error_of(classes + "class C\npublic:\nfunction f(a)\nreturn a.secret\nend\nend\nnew C().f(new A())\n"),
        "'secret' is a protected member of class 'A'");
}

TEST_F(oplVmTest, a_private_member_of_a_base_class_is_not_for_the_derived_class) {
    const std::string classes = R"opl(
class A
private:
    x
    function hidden()
        return 1
    end
public:
    function init()
        this.x = 1
    end
    function through_base()
        return this.x + this.hidden()
    end
end
class B extends A
public:
    function read()
        return this.x
    end
    function call_hidden()
        return this.hidden()
    end
    function call_super_hidden()
        return super.hidden()
    end
end
)opl";
    // The methods of A still work on a B.
    EXPECT_EQ(run(classes + "print(new B().through_base())\n"), "2\n");
    EXPECT_EQ(error_of(classes + "new B().read()\n"), "'x' is a private member of class 'A'");
    EXPECT_EQ(error_of(classes + "new B().call_hidden()\n"), "'hidden' is a private member of class 'A'");
    EXPECT_EQ(error_of(classes + "new B().call_super_hidden()\n"), "'hidden' is a private member of class 'A'");
}

TEST_F(oplVmTest, a_private_constructor_can_be_used_by_a_static_method_of_the_class) {
    const std::string single = R"opl(
class Single
private:
    function init()
        print("made")
    end
public:
    static function make()
        return new Single()
    end
end
)opl";
    EXPECT_EQ(run(single + "print(Single.make())\n"), "made\n<Single object>\n");
    EXPECT_EQ(error_of(single + "new Single()\n"), "'init' is a private member of class 'Single'");
}

// ---- Classes: static members ----

TEST_F(oplVmTest, static_methods_and_fields_belong_to_the_class) {
    const std::string counter = R"opl(
class Counter
public:
    static count = 10
    static unset
    static function make()
        Counter.count += 1
        return new Counter()
    end
    function get()
        return Counter.count
    end
end
)opl";
    EXPECT_EQ(run(counter + "c = Counter.make()\nprint(Counter.count, c.get(), Counter.make().get())\n"), "11 11 12\n");
    // They can be reached through an instance too, as in C++.
    EXPECT_EQ(run(counter + "c = new Counter()\nCounter.count = 100\nprint(c.count)\nc.count = 5\nprint(Counter.count)\nprint(c.make().get())\n"),
        "100\n5\n6\n");
    EXPECT_EQ(run(counter + "print(Counter.unset)\n"), "null\n");
    // The first value of a static field is worked out once, when the class is made, and can be any expression.
    EXPECT_EQ(run("n = {\"v\": 0}\nfunction next()\nn[\"v\"] += 1\nreturn n[\"v\"]\nend\nclass Once\npublic:\nstatic k = next() * 10\nend\nnew Once()\nnew Once()\nprint(Once.k, n[\"v\"])\n"),
        "10 1\n");
    // Derived classes share the static members of the base, and a write goes to the one that declares it.
    EXPECT_EQ(run("class A\npublic:\nstatic n = 1\nstatic function twice()\nreturn A.n * 2\nend\nend\nclass B extends A\nend\n"
        "B.n = 5\nprint(A.n, B.n, B.twice())\n"), "5 5 10\n");
    // A static method has no instance, and a method needs one.
    EXPECT_EQ(error_of(counter + "Counter.get()\n"), "'get' is a method of the instances of class 'Counter': call it on an instance");
    EXPECT_EQ(error_of("class A\npublic:\nx\nend\nprint(A.x)\n"), "'x' is a field of the instances of class 'A': read it on an instance");
    EXPECT_EQ(error_of("class A\npublic:\nx\nend\nA.x = 1\n"), "'x' is a field of the instances of class 'A': assign it on an instance");
    EXPECT_EQ(error_of(counter + "Counter.nope()\n"), "class 'Counter' has no method 'nope'");
    EXPECT_EQ(error_of(counter + "print(Counter.nope)\n"), "class 'Counter' has no attribute 'nope'");
    EXPECT_EQ(error_of(counter + "Counter.nope = 1\n"), "class 'Counter' has no attribute 'nope'");
    EXPECT_EQ(error_of(counter + "print(Counter.get)\n"), "'get' is a method: call it with parentheses");
    EXPECT_EQ(error_of(counter + "Counter.get = 1\n"), "'get' is a method and cannot be assigned");
}

TEST_F(oplVmTest, static_members_follow_the_access_rules) {
    const std::string a = "class A\nprivate:\nstatic secret = 1\nstatic function helper()\nreturn A.secret\nend\n"
        "public:\nstatic function open()\nreturn A.helper() + A.secret\nend\nend\n";
    EXPECT_EQ(run(a + "print(A.open())\n"), "2\n");
    EXPECT_EQ(error_of(a + "A.helper()\n"), "'helper' is a private member of class 'A'");
    EXPECT_EQ(error_of(a + "print(A.secret)\n"), "'secret' is a private member of class 'A'");
    EXPECT_EQ(error_of(a + "A.secret = 2\n"), "'secret' is a private member of class 'A'");
}

// ---- Classes: inheritance ----

TEST_F(oplVmTest, a_derived_class_overrides_and_reaches_the_base_with_super) {
    const std::string chain = R"opl(
class A
public:
    function who()
        return "A"
    end
    function hello()
        return "hello from " + this.who()
    end
end
class B extends A
public:
    function who()
        return "B>" + super.who()
    end
end
class C extends B
public:
    function who()
        return "C>" + super.who()
    end
end
)opl";
    // super starts from the base of the class in which the method was written, so the
    // call in B.who goes to A and not back to B, whatever the class of the object is.
    EXPECT_EQ(run(chain + "print(new C().who())\nprint(new C().hello())\nprint(new B().who())\nprint(new A().who())\n"),
        "C>B>A\nhello from C>B>A\nB>A\nA\n");
    // A method that is not overridden is inherited from further up.
    EXPECT_EQ(run(chain + "class D extends C\nend\nprint(new D().hello())\n"), "hello from C>B>A\n");
}

TEST_F(oplVmTest, fields_and_the_constructor_are_inherited) {
    const std::string classes = R"opl(
class Shape
public:
    name
    function init(name)
        this.name = name
    end
    function describe()
        return this.name
    end
end
class Rect extends Shape
public:
    w
    h
    function init(w, h)
        super.init("rect")
        this.w = w
        this.h = h
    end
    function area()
        return this.w * this.h
    end
end
class Square extends Rect
public:
    function init(side)
        super.init(side, side)
    end
end
class Plain extends Shape
end
)opl";
    EXPECT_EQ(run(classes + "r = new Rect(2, 3)\nprint(r.describe(), r.area(), r.name, r.w)\n"), "rect 6 rect 2\n");
    EXPECT_EQ(run(classes + "s = new Square(4)\nprint(s.describe(), s.area())\n"), "rect 16\n");
    // A class without an init of its own uses the one of its base.
    EXPECT_EQ(run(classes + "p = new Plain(\"p\")\nprint(p.describe())\n"), "p\n");
    EXPECT_EQ(error_of(classes + "new Plain()\n"), "Shape.init() takes 1 argument(s) but 0 were given");
    // super is for a method that exists.
    EXPECT_EQ(error_of("class A\nend\nclass B extends A\npublic:\nfunction init()\nsuper.init()\nend\nend\nnew B()\n"),
        "class 'A' has no method 'init'");
    EXPECT_EQ(error_of("class A\npublic:\nx\nend\nclass B extends A\npublic:\nfunction f()\nsuper.x()\nend\nend\nnew B().f()\n"),
        "'x' is a field, not a method");
}

TEST_F(oplVmTest, super_and_this_work_inside_a_function_in_a_method) {
    EXPECT_EQ(run(R"opl(
class A
public:
    function f()
        return 1
    end
end
class B extends A
public:
    function f()
        function inner()
            return super.f() + 10
        end
        return inner()
    end
end
print(new B().f())
)opl"), "11\n");
    // this lives on in a function that is returned, and the instance with it.
    EXPECT_EQ(run(R"opl(
class Counter
public:
    n
    function init()
        this.n = 0
    end
    function incrementer()
        function inc()
            this.n += 1
            return this.n
        end
        return inc
    end
end
c = new Counter()
f = c.incrementer()
f()
f()
print(f(), c.n)
)opl"), "3 3\n");
}

TEST_F(oplVmTest, a_derived_class_cannot_redeclare_what_its_base_has) {
    EXPECT_EQ(error_of("class A\npublic:\nx\nend\nclass B extends A\npublic:\nx\nend\n"),
        "class 'B' cannot declare 'x', which is already a member of class 'A'");
    EXPECT_EQ(error_of("class A\npublic:\nfunction f()\nend\nend\nclass B extends A\npublic:\nf\nend\n"),
        "class 'B' cannot declare 'f', which is already a member of class 'A'");
    EXPECT_EQ(error_of("class A\npublic:\nstatic n\nend\nclass B extends A\npublic:\nstatic n\nend\n"),
        "class 'B' cannot declare 'n', which is already a member of class 'A'");
    EXPECT_EQ(error_of("class A\npublic:\nx\nend\nclass B extends A\npublic:\nfunction x()\nend\nend\n"),
        "class 'B' cannot override 'x' of class 'A' with a method");
    EXPECT_EQ(error_of("class A\npublic:\nfunction f()\nend\nend\nclass B extends A\npublic:\nstatic function f()\nend\nend\n"),
        "class 'B' cannot override 'f' of class 'A' with a static method");
    // A method may override a method, and a static method a static method.
    EXPECT_EQ(run("class A\npublic:\nfunction f()\nreturn 1\nend\nstatic function g()\nreturn 1\nend\nend\n"
        "class B extends A\npublic:\nfunction f()\nreturn 2\nend\nstatic function g()\nreturn 2\nend\nend\n"
        "print(new B().f(), B.g(), A.g())\n"), "2 2 1\n");
    EXPECT_EQ(error_of("class B extends 5\nend\n"), "'integer' object cannot be a base class");
    EXPECT_EQ(error_of("x = null\nclass B extends x\nend\n"), "'null' object cannot be a base class");
    EXPECT_EQ(error_of("class A\nend\nclass B extends new A()\nend\n"), "'A' object cannot be a base class");
}

// ---- Classes: scope ----

TEST_F(oplVmTest, a_class_can_use_the_variables_around_it) {
    EXPECT_EQ(run(R"opl(
function make(prefix)
    class Greeter
    public:
        function greet(n)
            return prefix + n
        end
    end
    return new Greeter()
end
print(make("hi ").greet("bob"), make("yo ").greet("al"))
)opl"), "hi bob yo al\n");
    // A method can make instances of its own class, when the class is a local variable too.
    EXPECT_EQ(run(R"opl(
function make()
    class K
    public:
        function me()
            return new K()
        end
    end
    return new K()
end
print(make().me().me())
)opl"), "<K object>\n");
    // A method can use a class that is made after it, which is found by name when it runs.
    EXPECT_EQ(run("class A\npublic:\nfunction make()\nreturn new B()\nend\nend\nclass B\nend\nprint(new A().make())\n"),
        "<B object>\n");
    // Each round of a loop makes a class of its own.
    EXPECT_EQ(run(R"opl(
function make(n)
    class K
    public:
        function value()
            return n
        end
    end
    return new K()
end
i = 0
keep = {}
while i < 3
    keep[i] = make(i * 10)
    i += 1
end
print(keep[0].value(), keep[1].value(), keep[2].value())
)opl"), "0 10 20\n");
    // The base class and the first value of a static field cannot see the name of the class.
    EXPECT_EQ(error_of("class Selfish extends Selfish\nend\n"), "undefined variable 'Selfish'");
    EXPECT_EQ(error_of("class Me\npublic:\nstatic me = Me\nend\n"), "undefined variable 'Me'");
    // A class in a block of the program is local to it, like a function.
    EXPECT_EQ(run("if true\n    class Inner\n    end\n    print(new Inner())\nend\nprint(new Inner())\n"),
        "<Inner object>\nerror: undefined variable 'Inner'\n  at <main>, line 6");
}

TEST_F(oplVmTest, errors_that_the_compiler_finds_in_classes) {
    EXPECT_EQ(run("class A\npublic:\nx\nx\nend\n"), "compile error: Duplicate member 'x' in class 'A' @18");
    EXPECT_EQ(run("class A\npublic:\nx\nfunction x()\nend\nend\n"), "compile error: Duplicate member 'x' in class 'A' @27");
    EXPECT_EQ(run("class A\npublic:\nfunction f()\nend\nstatic function f()\nend\nend\n"),
        "compile error: Duplicate member 'f' in class 'A' @49");
    EXPECT_EQ(run("class A\npublic:\ninit\nend\n"),
        "compile error: 'init' is the constructor: it must be a method that is not static @16");
    EXPECT_EQ(run("class A\npublic:\nstatic init\nend\n"),
        "compile error: 'init' is the constructor: it must be a method that is not static @23");
    EXPECT_EQ(run("class A\npublic:\nstatic function init()\nend\nend\n"),
        "compile error: 'init' is the constructor: it must be a method that is not static @32");
    EXPECT_EQ(run("class A\nfunction f(a, a)\nend\nend\n"), "compile error: Duplicate parameter 'a' @22");
}

// ---- Classes: the machine ----

TEST_F(oplVmTest, methods_and_constructors_do_not_use_the_c_stack) {
    EXPECT_EQ(run("class R\npublic:\nfunction down(n)\nif n == 0\nreturn 0\nend\nreturn 1 + this.down(n - 1)\nend\nend\n"
        "print(new R().down(5000))\n"), "5000\n");
    // The same for a method that goes through super, and a constructor that makes another object.
    EXPECT_EQ(run("class A\npublic:\nfunction down(n)\nif n == 0\nreturn 0\nend\nreturn 1 + this.down(n - 1)\nend\nend\n"
        "class B extends A\npublic:\nfunction down(n)\nreturn super.down(n)\nend\nend\nprint(new B().down(4000))\n"), "4000\n");
    EXPECT_EQ(run("class N\npublic:\ndepth\nfunction init(n)\nif n > 0\nthis.depth = new N(n - 1).depth + 1\nelse\nthis.depth = 0\nend\nend\nend\n"
        "print(new N(4000).depth)\n"), "4000\n");
    // A runaway recursion is an error, not a crash.
    EXPECT_EQ(error_of("class A\npublic:\nfunction forever()\nreturn this.forever()\nend\nend\nnew A().forever()\n"),
        "maximum call depth exceeded");
    EXPECT_EQ(error_of("class A\npublic:\nfunction init()\nnew A()\nend\nend\nnew A()\n"), "maximum call depth exceeded");
    EXPECT_EQ(error_of("class A\npublic:\nfunction forever()\nreturn this.forever()\nend\nend\nclass B extends A\npublic:\n"
        "function forever()\nreturn super.forever()\nend\nend\nnew B().forever()\n"), "maximum call depth exceeded");
}

TEST_F(oplVmTest, instances_and_classes_survive_the_collections) {
    // Only the fields lead to the inner box, and the callee slot of a method to its object.
    EXPECT_EQ(run(R"opl(
class Box
public:
    item
    function init(item)
        this.item = item
    end
    function churn()
        i = 0
        while i < 30000
            junk = {"i": i}
            junk["self"] = junk
            i += 1
        end
        return this.item.item
    end
end
keep = new Box(new Box("a" + "b"))
i = 0
while i < 30000
    junk = {"i": i}
    junk["self"] = junk
    b = new Box(junk)
    i += 1
end
print(keep.item.item)
print(new Box(new Box("x" + "y")).churn())
)opl"), "ab\nxy\n");
    // A linked list of instances.
    EXPECT_EQ(run(R"opl(
class Node
public:
    next
    value
    function init(v, next)
        this.value = v
        this.next = next
    end
end
head = null
i = 0
while i < 5000
    head = new Node(i, head)
    junk = {"i": i}
    i += 1
end
sum = 0
n = head
while n != null
    sum += n.value
    n = n.next
end
print(sum)
)opl"), "12497500\n");
    // A class that is only known by its instances, with its methods and their code.
    EXPECT_EQ(run(R"opl(
function make()
    class Temp
    public:
        static tag = "t" + "g"
        function hi()
            return "hi " + Temp.tag
        end
    end
    return new Temp()
end
t = make()
i = 0
while i < 30000
    junk = {"i": i}
    i += 1
end
print(t.hi())
)opl"), "hi tg\n");
}

TEST_F(oplVmTest, instances_that_refer_to_themselves_are_garbage_like_any_other_cycle) {
    EXPECT_EQ(run("class A\npublic:\nme\nend\ni = 0\nwhile i < 100000\n    a = new A()\n    a.me = a\n    i += 1\nend\n"), "");
    EXPECT_LT(vm.heap().count(), 5000u);
}

TEST_F(oplVmTest, a_list_holds_references_of_any_type) {
    EXPECT_EQ(run("obj = {\"k\": 1}\na = [1, \"s\", obj]\nprint(a)\nobj[\"k\"] = 2\nprint(a[2])\n"
        "b = a\nb[0] = 9\nprint(a[0], a.size())\n"),
        "[1, \"s\", {\"k\": 1}]\n{\"k\": 2}\n9 3\n");
}

TEST_F(oplVmTest, list_methods) {
    EXPECT_EQ(run("a = []\na.append(1)\na.append(3)\na.insert(1, 2)\na.insert(3, 4)\nprint(a)\n"
        "print(a.pop(), a)\na.remove(0)\nprint(a, a.has(3), a.has(1))\na.clear()\nprint(a, a.size())\n"),
        "[1, 2, 3, 4]\n4 [1, 2, 3]\n[2, 3] true false\n[] 0\n");
}

TEST_F(oplVmTest, list_comparison_truth_and_cycles) {
    EXPECT_EQ(run("print([1, [2]] == [1.0, [2]], [1, 2] == [2, 1], [] != {})\n"
        "if []\nprint(\"no\")\nend\na = [1]\na.append(a)\nd = {\"a\": a}\na.append(d)\nprint(a)\nprint(a == a)\n"),
        "true false true\n[1, [...], {\"a\": [...]}]\ntrue\n");
}

TEST_F(oplVmTest, list_errors) {
    const std::string at = "\n  at <main>, line 1";
    EXPECT_EQ(run("print([1][1])"), "error: list index out of range: 1" + at);
    EXPECT_EQ(run("print([1][-1])"), "error: list index out of range: -1" + at);
    EXPECT_EQ(run("print([1][\"0\"])"), "error: list index must be an integer, not 'string'" + at);
    EXPECT_EQ(run("[].pop()"), "error: pop() from an empty list" + at);
    EXPECT_EQ(run("[].insert(1, 0)"), "error: list index out of range: 1" + at);
    EXPECT_EQ(run("d = {}\nd[[]] = 1"), "error: unhashable type: 'list'\n  at <main>, line 2");
    EXPECT_EQ(run("a = []\nb = []\na.append(a)\nb.append(b)\nprint(a == b)"),
        "error: maximum nesting depth exceeded while comparing a list\n  at <main>, line 5");
}

TEST_F(oplVmTest, list_items_survive_the_collections) {
    EXPECT_EQ(run("a = []\ni = 0\nwhile i < 5000\na.append([i, \"x\"])\ni += 1\nend\nprint(a[0], a[4999])\n"),
        "[0, \"x\"] [4999, \"x\"]\n");
}

TEST_F(oplVmTest, a_global_is_the_same_variable_however_it_is_reached) {
    // The second print uses the places that the first one found, after many more
    // globals have made the table of the vm grow.
    std::string more;
    for (int i = 0; i < 2000; ++i) {
        more += "g" + std::to_string(i) + " = " + std::to_string(i) + "\n";
    }
    EXPECT_EQ(run("x = 1\nfunction get()\nreturn x\nend\nprint(get(), x)\n"
        + more + "x += 1\nprint(get(), x, g1999)\n"),
        "1 1\n2 2 1999\n");
}

TEST_F(oplVmTest, code_that_two_vms_run_uses_the_globals_of_the_one_that_runs_it) {
    opl::lexer lex("n = n + 1\nprint(n)\n");
    lex.scan();
    opl::parser par(lex);
    ASSERT_TRUE(par.parse());
    opl::compiler comp(vm, lex, par);
    ASSERT_TRUE(comp.compile());
    opl::vm other;
    other.set_output([](const char* text, size_t size, void* user) {
        static_cast<std::string*>(user)->append(text, size);
    }, &out);
    vm.set_global("n", vm.heap().make_integer(1));
    other.set_global("n", other.heap().make_integer(100));
    ASSERT_TRUE(vm.run(comp.result()));
    ASSERT_TRUE(other.run(comp.result()));
    ASSERT_TRUE(vm.run(comp.result()));
    EXPECT_EQ(out, "2\n101\n3\n");
}

TEST_F(oplVmTest, one_place_in_the_code_can_meet_members_of_several_classes) {
    EXPECT_EQ(run("class A\npublic:\nx\nfunction init()\nthis.x = 1\nend\nfunction f()\nreturn \"A\"\nend\nend\n"
        "class B\npublic:\ny\nx\nfunction init()\nthis.x = 2\nend\nfunction f()\nreturn \"B\"\nend\nend\n"
        "a = [new A(), new B()]\ni = 0\nwhile i < 4\no = a[i % 2]\nprint(o.f(), o.x)\ni += 1\nend\n"),
        "A 1\nB 2\nA 1\nB 2\n");
}

TEST_F(oplVmTest, a_folded_expression_has_the_value_it_would_have_at_run_time) {
    const char* values[] = { "0", "1", "-7", "3", "64", "9223372036854775807", "0.0", "-0.0", "2.5", "1e400",
        "true", "false", "null", "\"\"", "\"ab\"" };
    const char* operators[] = { "+", "-", "*", "/", "//", "%", "**", "&", "|", "^", "<<", ">>",
        "==", "!=", "<", "<=", ">", ">=", "&&", "||" };
    for (const std::string a : values) {
        for (const std::string b : values) {
            for (const std::string op : operators) {
                const std::string folded = run("print((" + a + ") " + op + " (" + b + "))");
                const std::string computed = run("function f(a, b)\nprint(a " + op + " b)\nend\nf(" + a + ", " + b + ")");
                // An error is on a different line, so only the first line is compared.
                EXPECT_EQ(folded.substr(0, folded.find('\n')), computed.substr(0, computed.find('\n')))
                    << a << " " << op << " " << b;
            }
        }
    }
}

TEST_F(oplVmTest, a_folded_string_is_a_new_string_every_time) {
    EXPECT_EQ(run("i = 0\nwhile i < 3\ns = \"a\" + \"b\"\ns += \"c\"\nprint(s)\ni += 1\nend\n"),
        "abc\nabc\nabc\n");
}

TEST_F(oplVmTest, a_constant_operation_that_fails_does_so_only_when_it_is_reached) {
    EXPECT_EQ(run("print(1)\nif false\nx = 1 // 0\nend\nprint(2)\nx = 1 // 0\n"),
        "1\n2\nerror: integer division by zero\n  at <main>, line 6");
}

// Each of these is a place where a value that was known may not be used.
TEST_F(oplVmTest, a_loop_does_not_keep_what_it_changes) {
    EXPECT_EQ(run("x = 0\ny = 7\ni = 0\nwhile i < 3\nprint(x, y)\nif true\nx += 1\nend\ni += 1\nend\nprint(x, i)\n"),
        "0 7\n1 7\n2 7\n3 3\n");
    EXPECT_EQ(run("function f()\nx = 1\ni = 0\nwhile i < 9\ni += 1\nif i == 2\nx = 5\ncontinue\nend\n"
        "if i == 3\nbreak\nend\nend\nreturn x + i\nend\nprint(f())\n"), "8\n");
}

TEST_F(oplVmTest, branches_keep_only_what_they_agree_on) {
    const std::string source = "function f(c, d)\nx = 1\ny = 1\nif c\nx = 2\ny = 3\nelse if d\ny = 3\nelse\n"
        "y = 3\nend\nprint(x + 0, y + 0)\nend\nf(true, false)\nf(false, true)\nf(false, false)\n";
    EXPECT_EQ(run(source), "2 3\n1 3\n1 3\n");
    EXPECT_EQ(run("function f(c)\nx = 1\nif c\nx = 2\nend\nreturn x * 10\nend\nprint(f(true), f(false))\n"),
        "20 10\n");
    EXPECT_EQ(run("function f(c)\nx = 0.0\nif c\nx = -0.0\nend\nreturn x\nend\nprint(f(true), f(false))\n"),
        "-0.0 0.0\n");
}

TEST_F(oplVmTest, native_code_can_change_a_global_during_a_call) {
    vm.set_global("change", vm.heap().make<opl::native_function>("change", native_change));
    EXPECT_EQ(run("x = 1\nchange()\nprint(x)\n"), "100\n");
    EXPECT_EQ(run("x = 1\nprint(x, change(), x)\n"), "1 5 100\n");
    EXPECT_EQ(run("x = 1\ni = 0\nwhile i < 2\nprint(x)\nchange()\ni += 1\nend\n"), "1\n100\n");
    EXPECT_EQ(run("x = 1\nx += change()\nprint(x)\n"), "6\n");
}

TEST_F(oplVmTest, an_outer_variable_and_a_string_are_never_taken_for_known) {
    EXPECT_EQ(run("function f()\nn = 1\nfunction g()\nreturn n + 1\nend\nn = 10\nreturn g()\nend\nprint(f())\n"),
        "11\n");
    EXPECT_EQ(run("s = \"ab\"\nt = s\nt += \"c\"\nu = s + \"d\"\ns[0] = \"x\"\nprint(s, t, u)\n"),
        "xbc xbc abcd\n");
}

// The parser builds these chains in a loop, so no limit on nesting applies to them.
TEST_F(oplVmTest, a_very_long_chain_does_not_exhaust_the_stack) {
    const auto repeat = [](const std::string& part, size_t times) {
        std::string text;
        text.reserve(part.size() * times);
        for (size_t i = 0; i < times; ++i) {
            text += part;
        }
        return text;
    };
    constexpr size_t N = 200000;
    EXPECT_EQ(run("a = 1\nprint(a" + repeat(" + a", N) + ")"), "200001\n");
    EXPECT_EQ(run("print(1" + repeat(" + 1", N) + ")"), "200001\n");
    EXPECT_EQ(run("a = true\nprint(a" + repeat(" && a", N) + ")"), "true\n");
    EXPECT_EQ(run("a = [0]\na[0] = a\nb = a" + repeat("[0]", N) + "\nprint(b == a)"), "true\n");
    EXPECT_EQ(run("function f()\n  return f\nend\nb = f" + repeat("()", N) + "\nprint(b == f)"), "true\n");
    EXPECT_EQ(run("class A\npublic:\n  x\n  function me()\n    return this\n  end\nend\n"
        "a = new A()\na.x = a\nb = a" + repeat(".x.me()", N) + "\na" + repeat(".x", N) + ".x = 2\nprint(a.x, b)"),
        "2 <A object>\n");
}

TEST_F(oplVmTest, a_reused_fixed_does_not_change_one_that_is_alive) {
    // Far more dead fixeds than one collection needs, around live ones.
    EXPECT_EQ(run("kept = []\nx = 0.5\ni = 0\nwhile i < 20000\nt = x * 2.0\nif i % 5000 == 0\n"
        "kept.append(t + i)\nend\ni += 1\nend\nprint(kept, x, [], [x])\n"),
        "[1.0, 5001.0, 10001.0, 15001.0] 0.5 [] [0.5]\n");
}

TEST_F(oplVmTest, one_call_site_finds_the_member_of_each_class) {
    // a and b keep x and f in different places, and the classes of make() are
    // made anew each time, some of them after others were collected.
    EXPECT_EQ(run("class A\npublic:\nx\nfunction f()\nreturn 1\nend\nend\n"
        "class B\npublic:\ny\nz\nw\nv\nu\nx\nfunction f()\nreturn 2\nend\nend\n"
        "function use(o, v)\no.x = v\nreturn o.x + o.f() * 100\nend\n"
        "print(use(new A(), 5), use(new B(), 6), use(new A(), 7))\n"
        "function make(n)\nclass C\npublic:\nx\nfunction f()\nreturn n\nend\nend\nreturn new C()\nend\n"
        "i = 0\nt = 0\nwhile i < 3000\nt += use(make(i), i)\ni += 1\nend\nprint(t)\n"),
        "105 206 107\n454348500\n");
}

TEST_F(oplVmTest, a_cached_member_still_checks_access) {
    const char* source = "class A\nprivate:\nx\npublic:\nfunction get(o)\nreturn read(o)\nend\nend\n"
        "function read(o)\nreturn o.x\nend\nprint(read(new A()))\n";
    EXPECT_EQ(run(source), "error: 'x' is a private member of class 'A'\n  at read, line 10\n  at <main>, line 12");
}

TEST_F(oplVmTest, a_builtin_method_of_another_type_is_an_error) {
    EXPECT_EQ(run("a = []\na.append(1)\nprint(a.size(), \"ab\".size(), {}.has(1))\n"), "1 2 false\n");
    EXPECT_EQ(run("\"ab\".append(1)\n"), "error: 'string' object has no method 'append'\n  at <main>, line 1");
}

TEST_F(oplVmTest, integer_division_and_shifts_in_the_vm_follow_the_objects) {
    EXPECT_EQ(run("function f(a, b)\nprint(a // b, a % b)\nend\nf(7, 2)\nf(-7, 2)\nf(7, -2)\nf(-7, -2)\n"
        "f(6, -1)\nf(-9223372036854775808, -1)\n"),
        "3 1\n-4 1\n-4 -1\n3 -1\n-6 0\n-9223372036854775808 0\n");
    EXPECT_EQ(run("function f(a, n)\nprint(a << n, a >> n)\nend\nf(-5, 0)\nf(-5, 1)\nf(1, 63)\n"),
        "-5 -5\n-10 -3\n-9223372036854775808 0\n");
    EXPECT_EQ(run("x = 1\nprint(x % 0)\n"), "error: integer modulo by zero\n  at <main>, line 2");
    EXPECT_EQ(run("x = 1\nprint(x << 64)\n"), "error: shift count 64 is out of range 0..63\n  at <main>, line 2");
}

TEST_F(oplVmTest, a_string_can_be_concatenated_with_itself) {
    EXPECT_EQ(run("function f(s)\nt = s + s\nt += t\nreturn t + \"\"\nend\nprint(f(\"ab\"), f(\"\"))\n"), "abababab \n");
}

TEST_F(oplVmTest, large_strings_are_collected_long_before_there_are_many_objects) {
    EXPECT_EQ(run("base = \"x\"\ni = 0\nwhile i < 20\nbase += base\ni += 1\nend\n"
        "i = 0\nwhile i < 200\nt = base + \"y\"\ni += 1\nend\nprint(base.size())\n"), "1048576\n");
    // 200 strings of 1 MiB were made. Few of the dead ones may still be there.
    EXPECT_LT(vm.heap().count(), 60u);
}

TEST_F(oplVmTest, a_string_literal_that_is_not_copied_stays_as_written) {
    // Left operands, keys and constant operands use the constant itself.
    EXPECT_EQ(run("function f(d, x)\nd[\"k\"] = \"a\" + x\nd[\"k\"] += \"!\"\nt = \"\"\nt += \"b\"\n"
        "return d[\"k\"] + t\nend\nd = {}\ni = 0\nwhile i < 3\nprint(f(d, \"z\"), d)\n"
        "i += 1\nend\n"),
        "az!b {\"k\": \"az!\"}\naz!b {\"k\": \"az!\"}\naz!b {\"k\": \"az!\"}\n");
}

TEST_F(oplVmTest, constant_operands_work_as_loaded_values_do) {
    EXPECT_EQ(run("function f(a, s)\na += 3\na *= 2\ns += \"x\"\nprint(a, a - 1, a // 3, a % 3, a < 20, a >= 2.5, s,\n"
        "s + \"y\", s < \"b\", s == \"ax\", a != 16)\nend\nf(5, \"a\")\n"),
        "16 15 5 1 true true ax axy true true false\n");
    EXPECT_EQ(run("x = null\nx += 1\n"), "error: unsupported operand types for +: 'null' and 'integer'\n  at <main>, line 2");
    EXPECT_EQ(run("function f(x)\nx //= 0\nend\nf(1)\n"),
        "error: integer division by zero\n  at f, line 2\n  at <main>, line 4");
}

TEST_F(oplVmTest, integers_at_the_edge_of_what_a_pointer_holds) {
    // 2^62 - 1 is the largest that needs no object on a 64 bit machine.
    EXPECT_EQ(run("function f(a)\nb = a + 1\nc = b - 1\nd = {}\nd[b] = 1\nl = [b, c]\n"
        "print(a, b, c, b > a, a == c, d[a + 1], l, -b, b // 3, b % 7, b >> 1, b * b)\n"
        "b += 1\nb -= 2\nprint(b == a, b)\nend\nf(4611686018427387903)\n"),
        "4611686018427387903 4611686018427387904 4611686018427387903 true true 1 "
        "[4611686018427387904, 4611686018427387903] -4611686018427387904 1537228672809129301 "
        "4 2305843009213693952 0\ntrue 4611686018427387903\n");
    EXPECT_EQ(run("x = 5\nx.size()\n"), "error: 'integer' object has no method 'size'\n  at <main>, line 2");
    EXPECT_EQ(run("x = 5\nx[0] = 1\n"), "error: 'integer' object does not support item assignment\n  at <main>, line 2");
    EXPECT_EQ(run("x = 5\nx()\n"), "error: 'integer' object is not callable\n  at <main>, line 2");
}
