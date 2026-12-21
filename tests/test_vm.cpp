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

#include <functional>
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
        opl::function* f = dynamic_cast<opl::function*>(args[0]);
        opl::object* arg[] = { args[1] };
        return f->call(m, arg, 1);
    }

    // measure(f): calls the opl function f with no arguments and returns by how many objects the
    // heap grew while f ran. A native callback must not be interrupted by a collection, because
    // the native code may hold objects that nothing else refers to.
    opl::object* native_measure(opl::vm& m, opl::object** args, size_t) {
        opl::function* f = dynamic_cast<opl::function*>(args[0]);
        const size_t before = m.heap().count();
        f->call(m, nullptr, 0);
        const size_t after = m.heap().count();
        return m.heap().make<opl::integer>(static_cast<int64_t>(after - before));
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
        std::string show(opl::object* value) {
            const opl::string* text = value->to_string(vm);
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
    opl::function* add = dynamic_cast<opl::function*>(vm.get_global("add"));
    opl::function* div = dynamic_cast<opl::function*>(vm.get_global("div"));
    ASSERT_NE(add, nullptr);
    ASSERT_NE(div, nullptr);
    opl::object* args[] = { vm.heap().make<opl::integer>(7), vm.heap().make<opl::integer>(0) };
    EXPECT_EQ(show(add->call(vm, args, 2)), "7");
    EXPECT_EQ(fails([&] { div->call(vm, args, 2); }), "integer division by zero");
    EXPECT_EQ(fails([&] { add->call(vm, args, 1); }), "add() takes 2 argument(s) but 1 were given");
    EXPECT_EQ(show(add->call(vm, args, 2)), "7");           // still works after the errors
}

// ---- Globals ----

TEST_F(oplVmTest, globals_are_shared_with_the_host_and_stay_between_runs) {
    EXPECT_EQ(vm.get_global("answer"), nullptr);
    vm.set_global("answer", vm.heap().make<opl::integer>(42));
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
