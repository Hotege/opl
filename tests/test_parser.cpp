/**
 * @file test_parser.cpp
 * @brief Unit tests for the parser.
 *
 * Most tests parse a small piece of source, print the syntax tree as an
 * S-expression and compare the text: "a = 1 + 2 * 3" prints as
 * "(= a (+ 1 (* 2 3)))". Failures print as "error: <message> @<offset>".
 */

#include <gtest/gtest.h>
#include <opl/parser.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {
    using nt = opl::parser::node_type;

    std::string dump(const opl::lexer& lex, const opl::parser& par, size_t id);

    // The children of a node, each preceded by a space.
    std::string dump_children(const opl::lexer& lex, const opl::parser& par, size_t id) {
        opl::parser::node n{};
        par.get_node(n, id);
        std::string out;
        for (size_t i = 0; i < n.child_count; ++i) {
            size_t child = 0;
            par.get_child(child, id, i);
            out += " " + dump(lex, par, child);
        }
        return out;
    }

    std::string dump(const opl::lexer& lex, const opl::parser& par, size_t id) {
        opl::parser::node n{};
        par.get_node(n, id);
        opl::lexer::token t{};
        lex.get_token(t, n.token);
        const std::string text(lex.source_data() + t.pos, t.len);
        const std::string kids = dump_children(lex, par, id);
        switch (n.type) {
        case nt::_literal:
        case nt::_name:         return text;
        case nt::_unary:
        case nt::_binary:
        case nt::_assign:       return "(" + text + kids + ")";
        case nt::_member:       return "(." + kids + " " + text + ")";
        case nt::_function:     return "(function " + text + kids + ")";
        case nt::_block:        return "(block" + kids + ")";
        case nt::_params:       return "(params" + kids + ")";
        case nt::_if:           return "(if" + kids + ")";
        case nt::_while:        return "(while" + kids + ")";
        case nt::_for:          return "(for" + kids + ")";
        case nt::_break:        return "(break)";
        case nt::_continue:     return "(continue)";
        case nt::_return:       return "(return" + kids + ")";
        case nt::_expr_stmt:    return "(expr" + kids + ")";
        case nt::_call:         return "(call" + kids + ")";
        case nt::_index:        return "(index" + kids + ")";
        case nt::_dict:         return "(dict" + kids + ")";
        case nt::_list:         return "(list" + kids + ")";
        case nt::_class:        return "(class " + text + kids + ")";
        case nt::_extends:      return "(extends" + kids + ")";
        case nt::_access:       return "(" + text + ")";
        case nt::_static:       return "(static" + kids + ")";
        case nt::_field:        return "(field " + text + kids + ")";
        case nt::_this:         return "this";
        case nt::_new:          return "(new" + kids + ")";
        case nt::_super_call:   return "(super " + text + kids + ")";
        case nt::_require:      return "(require" + kids + ")";
        }
        return "?";
    }

    // Parses src and returns its top-level statements, separated by spaces,
    // or the error.
    std::string parse(const std::string& src) {
        opl::lexer lex(src.c_str());
        lex.scan();
        opl::parser par(lex);
        if (!par.parse()) {
            return std::string("error: ") + par.error_message() +
                " @" + std::to_string(par.error_position());
        }
        std::string out = dump_children(lex, par, par.root());
        return out.empty() ? out : out.substr(1);
    }

    // Parses a single expression and returns its tree.
    std::string expr(const std::string& src) {
        const std::string prefix = "(= r ";
        const std::string out = parse("r = " + src);
        if (out.compare(0, prefix.size(), prefix) != 0) {
            return out;
        }
        return out.substr(prefix.size(), out.size() - prefix.size() - 1);
    }

    // Reads a sample from codes/, with CRLF normalized to LF.
    std::string sample(const std::string& filename) {
        std::ifstream file(std::filesystem::path(CODES) / filename, std::ios::binary);
        EXPECT_TRUE(file.is_open()) << filename;
        std::string source{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        source.erase(std::remove(source.begin(), source.end(), '\r'), source.end());
        return source;
    }

    std::string repeat(const std::string& s, size_t times) {
        std::string out;
        for (size_t i = 0; i < times; ++i) {
            out += s;
        }
        return out;
    }
}

// ---- Expressions ----

TEST(oplParserTest, literals_and_names) {
    EXPECT_EQ(expr("200"), "200");
    EXPECT_EQ(expr(".8964"), ".8964");
    EXPECT_EQ(expr("1e-3"), "1e-3");
    EXPECT_EQ(expr("'hi'"), "'hi'");
    EXPECT_EQ(expr("true"), "true");
    EXPECT_EQ(expr("false"), "false");
    EXPECT_EQ(expr("x_1"), "x_1");
}

TEST(oplParserTest, precedence) {
    EXPECT_EQ(expr("1 + 2 * 3"), "(+ 1 (* 2 3))");
    EXPECT_EQ(expr("1 * 2 + 3"), "(+ (* 1 2) 3)");
    EXPECT_EQ(expr("1 << 2 + 3"), "(<< 1 (+ 2 3))");
    EXPECT_EQ(expr("a & b << c"), "(& a (<< b c))");
    EXPECT_EQ(expr("a ^ b & c"), "(^ a (& b c))");
    EXPECT_EQ(expr("a | b ^ c"), "(| a (^ b c))");
    EXPECT_EQ(expr("a & 1 == 0"), "(== (& a 1) 0)");
    EXPECT_EQ(expr("a == b < c"), "(== a (< b c))");
    EXPECT_EQ(expr("a && b == c"), "(&& a (== b c))");
    EXPECT_EQ(expr("a || b && c"), "(|| a (&& b c))");
}

TEST(oplParserTest, associativity) {
    EXPECT_EQ(expr("1 - 2 - 3"), "(- (- 1 2) 3)");
    EXPECT_EQ(expr("8 / 4 // 2 % 3"), "(% (// (/ 8 4) 2) 3)");
    EXPECT_EQ(expr("a >> 1 << 2"), "(<< (>> a 1) 2)");
    EXPECT_EQ(expr("a && b && c"), "(&& (&& a b) c)");
    EXPECT_EQ(expr("a || b || c"), "(|| (|| a b) c)");
    EXPECT_EQ(expr("2 ** 3 ** 2"), "(** 2 (** 3 2))");
}

TEST(oplParserTest, unary) {
    EXPECT_EQ(expr("-250"), "(- 250)");
    EXPECT_EQ(expr("!a"), "(! a)");
    EXPECT_EQ(expr("~2"), "(~ 2)");
    EXPECT_EQ(expr("!-~a"), "(! (- (~ a)))");
    EXPECT_EQ(expr("-a * b"), "(* (- a) b)");
    EXPECT_EQ(expr("a - -b"), "(- a (- b))");
    EXPECT_EQ(expr("-2 ** 2"), "(- (** 2 2))");
    EXPECT_EQ(expr("2 ** -1"), "(** 2 (- 1))");
    EXPECT_EQ(expr("2 ** -1 * 3"), "(* (** 2 (- 1)) 3)");
}

TEST(oplParserTest, parentheses) {
    EXPECT_EQ(expr("(1 + 2) * 3"), "(* (+ 1 2) 3)");
    EXPECT_EQ(expr("((a))"), "a");
    EXPECT_EQ(expr("(-2) ** 2"), "(** (- 2) 2)");
}

TEST(oplParserTest, postfix) {
    EXPECT_EQ(expr("f()"), "(call f)");
    EXPECT_EQ(expr("f(1, x + 1)"), "(call f 1 (+ x 1))");
    EXPECT_EQ(expr("s[0]"), "(index s 0)");
    EXPECT_EQ(expr("a.b.c"), "(. (. a b) c)");
    EXPECT_EQ(expr("s.size()"), "(call (. s size))");
    EXPECT_EQ(expr("a[0](1).b"), "(. (call (index a 0) 1) b)");
    EXPECT_EQ(expr("-s[0]"), "(- (index s 0))");
    EXPECT_EQ(expr("f()[0] ** 2"), "(** (index (call f) 0) 2)");
}

TEST(oplParserTest, comparisons_cannot_be_chained) {
    EXPECT_EQ(parse("a < b < c"), "error: Comparison operators cannot be chained @6");
    EXPECT_EQ(parse("a < b >= c"), "error: Comparison operators cannot be chained @6");
    EXPECT_EQ(parse("a == b != c"), "error: Comparison operators cannot be chained @7");
    EXPECT_EQ(parse("a == b < c == d"), "error: Comparison operators cannot be chained @11");
    EXPECT_EQ(parse("a < b + 1 < c"), "error: Comparison operators cannot be chained @10");
    EXPECT_EQ(parse("f(a < b < c)"), "error: Comparison operators cannot be chained @8");
}

TEST(oplParserTest, comparisons_that_are_not_chains) {
    EXPECT_EQ(expr("(a < b) < c"), "(< (< a b) c)");
    EXPECT_EQ(expr("a < (b < c)"), "(< a (< b c))");
    EXPECT_EQ(expr("a < b == c < d"), "(== (< a b) (< c d))");
    EXPECT_EQ(expr("a < b && b < c"), "(&& (< a b) (< b c))");
    EXPECT_EQ(expr("a == b || b == c"), "(|| (== a b) (== b c))");
}

// ---- Dictionaries ----

TEST(oplParserTest, dict_literals) {
    EXPECT_EQ(expr("{}"), "(dict)");
    EXPECT_EQ(expr("{\"x\": 1}"), "(dict \"x\" 1)");
    EXPECT_EQ(expr("{'x': 1, 'y': 2}"), "(dict 'x' 1 'y' 2)");
    EXPECT_EQ(expr("{1: 'one', true: .5}"), "(dict 1 'one' true .5)");
    EXPECT_EQ(expr("{'a': {'b': {}}}"), "(dict 'a' (dict 'b' (dict)))");
}

TEST(oplParserTest, dict_keys_and_values_are_expressions) {
    EXPECT_EQ(expr("{k: v}"), "(dict k v)");
    EXPECT_EQ(expr("{p + 1: -q * 2}"), "(dict (+ p 1) (* (- q) 2))");
    EXPECT_EQ(expr("{f(1): s[0], a.b: g()}"), "(dict (call f 1) (index s 0) (. a b) (call g))");
    // Each key and value is parsed on its own, so these are not chained comparisons.
    EXPECT_EQ(expr("{a < b: c < d, e < f: g < h}"), "(dict (< a b) (< c d) (< e f) (< g h))");
    EXPECT_EQ(parse("x = {a: b < c < d}"), "error: Comparison operators cannot be chained @14");
}

TEST(oplParserTest, dict_in_larger_expressions) {
    EXPECT_EQ(expr("{'a': 1}['a']"), "(index (dict 'a' 1) 'a')");
    EXPECT_EQ(expr("{'a': 1}.size()"), "(call (. (dict 'a' 1) size))");
    EXPECT_EQ(expr("f({}, {1: 2})"), "(call f (dict) (dict 1 2))");
    EXPECT_EQ(expr("d[{}]"), "(index d (dict))");
    EXPECT_EQ(expr("a == {} || b"), "(|| (== a (dict)) b)");
    EXPECT_EQ(parse("d['a']['b'] += 1"), "(+= (index (index d 'a') 'b') 1)");
    EXPECT_EQ(parse("function f()\n return {'a': 1}\nend"),
              "(function f (params) (block (return (dict 'a' 1))))");
}

TEST(oplParserTest, line_breaks_inside_braces) {
    EXPECT_EQ(parse("d = {\n}"), "(= d (dict))");
    EXPECT_EQ(parse("d = {\n 'a': 1,\n 'b': 2\n}"), "(= d (dict 'a' 1 'b' 2))");
    EXPECT_EQ(parse("d = {'a'\n :\n 1\n , 'b': 2\n + 3}"), "(= d (dict 'a' 1 'b' (+ 2 3)))");
    EXPECT_EQ(parse("d = {'a': f\n(1), 'b': s\n[0]}"), "(= d (dict 'a' (call f 1) 'b' (index s 0)))");
    EXPECT_EQ(parse("d = { # one\n 'a': 1 # two\n}"), "(= d (dict 'a' 1))");
    // Back outside of the braces, a line break ends the expression again.
    EXPECT_EQ(parse("d = {}\n(g)()"), "(= d (dict)) (expr (call g))");
    EXPECT_EQ(parse("d = {1: 2}\n[0].f()"), "(= d (dict 1 2)) (expr (call (. (list 0) f)))");
}

TEST(oplParserTest, dict_as_a_statement) {
    const std::string message = "error: Only a function call can be used as a statement @0";
    EXPECT_EQ(parse("{}"), message);
    EXPECT_EQ(parse("{'a': f()}"), message);
    EXPECT_EQ(parse("{'a': 1}['a']"), message);
    EXPECT_EQ(parse("{'a': 1}.clear()"), "(expr (call (. (dict 'a' 1) clear)))");
    EXPECT_EQ(parse("{} = 1"), "error: Invalid assignment target @0");
}

TEST(oplParserTest, malformed_dicts) {
    EXPECT_EQ(parse("d = {"), "error: Expected an expression @5");
    EXPECT_EQ(parse("d = {1"), "error: Expected ':' after the dictionary key @6");
    EXPECT_EQ(parse("d = {1}"), "error: Expected ':' after the dictionary key @6");
    EXPECT_EQ(parse("d = {1, 2}"), "error: Expected ':' after the dictionary key @6");
    EXPECT_EQ(parse("d = {a = 1}"), "error: Expected ':' after the dictionary key @7");
    EXPECT_EQ(parse("d = {: 1}"), "error: Expected an expression @5");
    EXPECT_EQ(parse("d = {1: }"), "error: Expected an expression @8");
    EXPECT_EQ(parse("d = {1: 2,}"), "error: Expected an expression @10");
    EXPECT_EQ(parse("d = {1: 2"), "error: Expected '}' to close the dictionary @9");
    EXPECT_EQ(parse("d = {1: 2 3: 4}"), "error: Expected '}' to close the dictionary @10");
    EXPECT_EQ(parse("d = {1: 2: 3}"), "error: Expected '}' to close the dictionary @9");
    EXPECT_EQ(parse("d = {1: 2)"), "error: Expected '}' to close the dictionary @9");
    EXPECT_EQ(parse("d = {1: 2\nx = 3"), "error: Expected '}' to close the dictionary @10");
    EXPECT_EQ(parse("d = f({1: 2)"), "error: Expected '}' to close the dictionary @11");
    EXPECT_EQ(parse("d = {1: (2}"), "error: Expected ')' @10");
}

TEST(oplParserTest, stray_braces_and_colons) {
    EXPECT_EQ(parse("}"), "error: Unmatched '}' @0");
    EXPECT_EQ(parse("a = 1}"), "error: Unmatched '}' @5");
    EXPECT_EQ(parse("d = {}\n}"), "error: Unmatched '}' @7");
    EXPECT_EQ(parse("if a\n}\nend"), "error: Unmatched '}' @5");
    EXPECT_EQ(parse("a: 1"), "error: ':' can only be used in a dictionary @1");
    EXPECT_EQ(parse("a = 1 : 2"), "error: ':' can only be used in a dictionary @6");
}

// ---- Assignments ----

TEST(oplParserTest, assignment_operators) {
    for (const char* op : { "=", "+=", "-=", "*=", "/=", "%=", "**=", "//=",
                            "&&=", "||=", "&=", "|=", "^=", "<<=", ">>=" }) {
        EXPECT_EQ(parse(std::string("a ") + op + " 1"), std::string("(") + op + " a 1)");
    }
}

TEST(oplParserTest, assignment_targets) {
    EXPECT_EQ(parse("a[0] = 1"), "(= (index a 0) 1)");
    EXPECT_EQ(parse("a.b += 1"), "(+= (. a b) 1)");
    EXPECT_EQ(parse("f().x = 1"), "(= (. (call f) x) 1)");
    EXPECT_EQ(parse("1 = 2"), "error: Invalid assignment target @0");
    EXPECT_EQ(parse("f() = 1"), "error: Invalid assignment target @0");
    EXPECT_EQ(parse("a + b = 1"), "error: Invalid assignment target @0");
    EXPECT_EQ(parse("-a = 1"), "error: Invalid assignment target @0");
}

TEST(oplParserTest, assignment_is_not_an_expression) {
    EXPECT_EQ(parse("a = b = 1"), "error: Assignment cannot be used as an expression @6");
    EXPECT_EQ(parse("if a = 1\nend"), "error: Assignment cannot be used as an expression @5");
}

// ---- Control flow ----

TEST(oplParserTest, if_statement) {
    EXPECT_EQ(parse("if a\n x = 1\nend"), "(if a (block (= x 1)))");
    EXPECT_EQ(parse("if a\nend"), "(if a (block))");
    EXPECT_EQ(parse("if a\n x = 1\nelse\n x = 2\nend"),
              "(if a (block (= x 1)) (block (= x 2)))");
}

TEST(oplParserTest, else_if_on_one_line_shares_the_end) {
    EXPECT_EQ(parse("if a\n x = 1\nelse if b\n x = 2\nend"),
              "(if a (block (= x 1)) b (block (= x 2)))");
    EXPECT_EQ(parse("if a\nelse if b\nelse if c\nelse\nend"),
              "(if a (block) b (block) c (block) (block))");
}

TEST(oplParserTest, if_on_the_line_after_else_is_nested) {
    EXPECT_EQ(parse("if a\n x = 1\nelse\n if b\n  x = 2\n end\nend"),
              "(if a (block (= x 1)) (block (if b (block (= x 2)))))");
    // With only one end, the outer if is left unclosed.
    EXPECT_EQ(parse("if a\n x = 1\nelse\n if b\n  x = 2\nend"),
              "error: Expected 'end' to close 'if' @0");
}

TEST(oplParserTest, while_statement) {
    EXPECT_EQ(parse("while a\n a -= 1\nend"), "(while a (block (-= a 1)))");
    EXPECT_EQ(parse("while a\n if b\n  break\n end\n continue\nend"),
              "(while a (block (if b (block (break))) (continue)))");
}

TEST(oplParserTest, function_statement) {
    EXPECT_EQ(parse("function f()\nend"), "(function f (params) (block))");
    EXPECT_EQ(parse("function f(x, y)\n return x + y\nend"),
              "(function f (params x y) (block (return (+ x y))))");
    EXPECT_EQ(parse("function f()\n function g()\n end\nend"),
              "(function f (params) (block (function g (params) (block))))");
}

TEST(oplParserTest, return_value_must_start_on_the_same_line) {
    // The 1 is not taken as the value, so it is a statement after the return.
    EXPECT_EQ(parse("function f()\n return\n 1\nend"),
              "error: 'return' must be the last statement in a block @22");
    EXPECT_EQ(parse("function f()\n return\nend"),
              "(function f (params) (block (return)))");
    EXPECT_EQ(parse("function f()\n return end"),
              "(function f (params) (block (return)))");
}

TEST(oplParserTest, return_must_be_the_last_statement_in_a_block) {
    // Each source is split right before the statement that follows the return,
    // which is where the error is expected.
    const char* cases[][2] = {
        { "function g(x)\n return\n    ",           "f(x)\nend" },
        { "function g()\n return\n    ",            "a + b\nend" },
        { "function g()\n return 1\n ",             "a = 2\nend" },
        { "function g()\n return\n ",               "return 1\nend" },
        { "function g()\n return\n ",               "function h()\n end\nend" },
        { "function g()\n if x\n  return\n  ",      "f()\n end\nend" },
        { "function g()\n if x\n else\n  return\n  ", "f()\n end\nend" },
        { "function g()\n while x\n  return\n  ",   "break\n end\nend" },
    };
    for (const auto& c : cases) {
        const std::string before = c[0];
        const std::string src = before + c[1];
        EXPECT_EQ(parse(src), "error: 'return' must be the last statement in a block @" +
                              std::to_string(before.size())) << src;
    }
}

TEST(oplParserTest, return_at_the_end_of_a_block) {
    // Statements may follow the nested block that a return ends.
    EXPECT_EQ(parse("function f()\n if x\n  return 1\n end\n g()\n return 2\nend"),
              "(function f (params) (block (if x (block (return 1))) (expr (call g)) (return 2)))");
    EXPECT_EQ(parse("function f()\n if x\n  return 1\n else if y\n  return 2\n else\n  return 3\n end\nend"),
              "(function f (params) (block (if x (block (return 1)) y (block (return 2)) (block (return 3)))))");
    // Comments and blank lines are not statements.
    EXPECT_EQ(parse("function f()\n return 1 # done\n\n # nothing else\nend"),
              "(function f (params) (block (return 1)))");
}

// ---- Line breaks ----

TEST(oplParserTest, one_statement_per_line) {
    EXPECT_EQ(parse("a = 1\nb = 2"), "(= a 1) (= b 2)");
    EXPECT_EQ(parse("a = 1 b = 2"), "error: Expected a new line before the statement @6");
    EXPECT_EQ(parse("a = 123abc"), "error: Expected a new line before the statement @7");
    EXPECT_EQ(parse("if a x = 1\nend"), "error: Expected a new line before the statement @5");
}

TEST(oplParserTest, line_break_ends_an_expression) {
    EXPECT_EQ(parse("a = b\n(c + 1).f()"), "(= a b) (expr (call (. (+ c 1) f)))");
    EXPECT_EQ(parse("a = b\n[0].f()"), "(= a b) (expr (call (. (list 0) f)))");
}

TEST(oplParserTest, a_call_can_be_a_statement) {
    EXPECT_EQ(parse("f()"), "(expr (call f))");
    EXPECT_EQ(parse("s.clear()"), "(expr (call (. s clear)))");
    EXPECT_EQ(parse("a[0](1)"), "(expr (call (index a 0) 1))");
    EXPECT_EQ(parse("f()()"), "(expr (call (call f)))");
    EXPECT_EQ(parse("(f())"), "(expr (call f))");
    EXPECT_EQ(parse("if x\n f() end"), "(if x (block (expr (call f))))");
}

TEST(oplParserTest, other_expressions_cannot_be_statements) {
    const std::string message = "error: Only a function call can be used as a statement @";
    // A line that was meant to continue the previous one.
    EXPECT_EQ(parse("total = a\n    - b"), message + "14");
    EXPECT_EQ(parse("a = b\n.5"), message + "6");
    for (const char* src : { "a", "1", "'s'", "true", "a.b", "a[0]", "a + b", "a == 1",
                             "-f()", "!f()", "f() + 1", "f().x", "f()[0]", "f() && g()" }) {
        EXPECT_EQ(parse(src), message + "0") << src;
    }
    // Also when the statement is ended by end, else or a line break inside a block.
    EXPECT_EQ(parse("if x\n a end"), message + "6");
    EXPECT_EQ(parse("if x\n a else\nend"), message + "6");
    EXPECT_EQ(parse("while x\n a\nend"), message + "9");
}

TEST(oplParserTest, more_specific_errors_come_first) {
    EXPECT_EQ(parse("a b"), "error: Expected a new line before the statement @2");
    EXPECT_EQ(parse("a )"), "error: Unmatched ')' @2");
    EXPECT_EQ(parse("a ]"), "error: Unmatched ']' @2");
    EXPECT_EQ(parse("function f()\n return 1 2\nend"),
              "error: Expected a new line before the statement @23");
    EXPECT_EQ(parse("function f()\n return 1 )\nend"), "error: Unmatched ')' @23");
}

TEST(oplParserTest, expression_continues_after_an_operator) {
    EXPECT_EQ(parse("a = 1 +\n 2"), "(= a (+ 1 2))");
    EXPECT_EQ(parse("a =\n 1"), "(= a 1)");
    EXPECT_EQ(parse("a = -\n 1"), "(= a (- 1))");
}

TEST(oplParserTest, line_breaks_inside_brackets) {
    EXPECT_EQ(parse("a = f(1,\n 2)"), "(= a (call f 1 2))");
    EXPECT_EQ(parse("a = (1\n + 2)"), "(= a (+ 1 2))");
    EXPECT_EQ(parse("a = s[\n i\n + 1\n]"), "(= a (index s (+ i 1)))");
    // Back outside of the brackets, a line break ends the expression again.
    EXPECT_EQ(parse("a = f(1)\n(g)()"), "(= a (call f 1)) (expr (call g))");
    EXPECT_EQ(parse("a = (b)\n(c)()"), "(= a b) (expr (call c))");
}

TEST(oplParserTest, comments_and_empty_input) {
    EXPECT_EQ(parse(""), "");
    EXPECT_EQ(parse("\n\n  \n"), "");
    EXPECT_EQ(parse("# only a comment"), "");
    EXPECT_EQ(parse("a = 1 # one\n# between\nb = 2"), "(= a 1) (= b 2)");
}

// ---- Errors ----

TEST(oplParserTest, break_and_continue_need_a_loop) {
    EXPECT_EQ(parse("break"), "error: 'break' outside of a loop @0");
    EXPECT_EQ(parse("continue"), "error: 'continue' outside of a loop @0");
    EXPECT_EQ(parse("if a\nbreak\nend"), "error: 'break' outside of a loop @5");
    EXPECT_EQ(parse("while a\nfunction f()\nbreak\nend\nend"),
              "error: 'break' outside of a loop @21");
    // The loop context is restored after a nested function definition.
    EXPECT_EQ(parse("while a\nfunction f()\nend\nbreak\nend"),
              "(while a (block (function f (params) (block)) (break)))");
}

TEST(oplParserTest, return_needs_a_function) {
    EXPECT_EQ(parse("return 1"), "error: 'return' outside of a function @0");
    EXPECT_EQ(parse("function f()\nend\nreturn"), "error: 'return' outside of a function @17");
    EXPECT_EQ(parse("function f()\nwhile a\nreturn\nend\nend"),
              "(function f (params) (block (while a (block (return)))))");
}

TEST(oplParserTest, unclosed_blocks_point_at_the_keyword) {
    EXPECT_EQ(parse("x = 1\nif a\n x = 2"), "error: Expected 'end' to close 'if' @6");
    EXPECT_EQ(parse("x = 1\nwhile a\n x = 2"), "error: Expected 'end' to close 'while' @6");
    EXPECT_EQ(parse("x = 1\nfunction f()\n x = 2"), "error: Expected 'end' to close 'function' @6");
}

TEST(oplParserTest, stray_end_and_else) {
    EXPECT_EQ(parse("end"), "error: 'end' without a matching 'if', 'while', 'function' or 'class' @0");
    EXPECT_EQ(parse("else"), "error: 'else' without a matching 'if' @0");
    EXPECT_EQ(parse("while a\nelse\nend"), "error: 'else' without a matching 'if' @8");
    EXPECT_EQ(parse("function f()\nelse\nend"), "error: 'else' without a matching 'if' @13");
    EXPECT_EQ(parse("if a\nelse\nelse\nend"), "error: 'else' after the final 'else' branch @10");
}

TEST(oplParserTest, condition_must_be_on_the_same_line) {
    EXPECT_EQ(parse("if\na\nend"), "error: Expected a condition on the same line @3");
    EXPECT_EQ(parse("while\na\nend"), "error: Expected a condition on the same line @6");
    EXPECT_EQ(parse("if a\nelse if\nb\nend"), "error: Expected a condition on the same line @13");
}

TEST(oplParserTest, malformed_expressions) {
    EXPECT_EQ(parse("a ="), "error: Expected an expression @3");
    EXPECT_EQ(parse("a = 1 +"), "error: Expected an expression @7");
    EXPECT_EQ(parse("a = (1"), "error: Expected ')' @6");
    EXPECT_EQ(parse("a = f(1"), "error: Expected ')' to close the argument list @7");
    EXPECT_EQ(parse("a = f(1,)"), "error: Expected an expression @8");
    EXPECT_EQ(parse("a = s[1"), "error: Expected ']' to close the subscript @7");
    EXPECT_EQ(parse("a = s[]"), "error: Expected an expression @6");
    EXPECT_EQ(parse("a = s."), "error: Expected a member name after '.' @6");
    EXPECT_EQ(parse("a = 1)"), "error: Unmatched ')' @5");
    EXPECT_EQ(parse("a = 1]"), "error: Unmatched ']' @5");
}

TEST(oplParserTest, malformed_functions) {
    EXPECT_EQ(parse("function (x)\nend"), "error: Expected a function name @9");
    EXPECT_EQ(parse("function f\nend"), "error: Expected '(' after the function name @11");
    EXPECT_EQ(parse("function f(1)\nend"), "error: Expected a parameter name @11");
    EXPECT_EQ(parse("function f(x,)\nend"), "error: Expected a parameter name @13");
    EXPECT_EQ(parse("function f(x y)\nend"), "error: Expected ')' after the parameters @13");
}

TEST(oplParserTest, lexer_errors_are_reported) {
    EXPECT_EQ(parse("a = \"oops"), "error: Unterminated string @4");
    EXPECT_EQ(parse("a = @"), "error: Unexpected character @4");
    EXPECT_EQ(parse("a = 1e+"), "error: Invalid number exponent @5");
}

TEST(oplParserTest, deep_nesting_is_rejected) {
    auto too_deep = [](const std::string& src) {
        return parse(src).find("error: Nesting is too deep @") == 0;
    };
    EXPECT_TRUE(too_deep("a = " + repeat("(", 100000) + "1" + repeat(")", 100000)));
    EXPECT_TRUE(too_deep("a = " + repeat("-", 100000) + "1"));
    EXPECT_TRUE(too_deep("a = " + repeat("2 ** ", 100000) + "2"));
    EXPECT_TRUE(too_deep(repeat("if a\n", 100000) + repeat("end\n", 100000)));
    EXPECT_TRUE(too_deep("a = " + repeat("{1: ", 100000) + "1" + repeat("}", 100000)));
    EXPECT_TRUE(too_deep("a = " + repeat("{", 100000)));
    EXPECT_TRUE(too_deep("a = " + repeat("new ", 100000) + "A()"));
    // Reasonable nesting is fine, and so are long flat expressions.
    EXPECT_EQ(expr(repeat("(", 100) + "1" + repeat(")", 100)), "1");
    opl::lexer lex(("a = 1" + repeat(" + 1", 10000)).c_str());
    lex.scan();
    opl::parser par(lex);
    EXPECT_TRUE(par.parse()) << par.error_message();
}

// ---- Object behavior ----

TEST(oplParserTest, lexer_not_scanned) {
    opl::lexer lex("a = 1");
    opl::parser par(lex);
    EXPECT_FALSE(par.parse());
    EXPECT_TRUE(par.has_error());
    EXPECT_STREQ(par.error_message(), "The lexer has not been scanned");
}

TEST(oplParserTest, parse_can_be_repeated) {
    opl::lexer lex("a = 1");
    opl::parser par(lex);
    EXPECT_FALSE(par.parse());
    lex.scan();
    ASSERT_TRUE(par.parse());
    EXPECT_FALSE(par.has_error());
    const size_t count = par.node_count();
    ASSERT_TRUE(par.parse());
    EXPECT_EQ(par.node_count(), count);
}

TEST(oplParserTest, no_tree_after_an_error) {
    opl::lexer lex("a = 1\nb = ");
    lex.scan();
    opl::parser par(lex);
    EXPECT_FALSE(par.parse());
    EXPECT_EQ(par.node_count(), 0u);
    opl::parser::node n{};
    EXPECT_FALSE(par.get_node(n, par.root()));
}

TEST(oplParserTest, out_of_range_access) {
    opl::lexer lex("a = 1");
    lex.scan();
    opl::parser par(lex);
    ASSERT_TRUE(par.parse());
    opl::parser::node n{};
    EXPECT_FALSE(par.get_node(n, par.node_count()));
    size_t child = 12345;
    EXPECT_FALSE(par.get_child(child, par.root(), 1));
    EXPECT_FALSE(par.get_child(child, par.node_count(), 0));
    EXPECT_EQ(child, 12345u);
}

// ---- Sample programs ----

TEST(oplParserTest, sample_assign) {
    EXPECT_EQ(parse(sample("assign.opl")),
        "(= a 200) (= b 3.14) (= bb .8964) (= c true) (= s \"hello\")");
}

TEST(oplParserTest, sample_assign_full) {
    EXPECT_EQ(parse(sample("assign_full.opl")),
        "(= a 200)"
        " (= b 3.14)"
        " (= bb .8964)"
        " (= c true)"
        " (= s \"hello # world\")"
        " (if (== a 200) (block (+= a 1)))"
        " (if (< b 0) (block (+= a 10)) (block (= a (- a 1))))"
        " (while (>= a 190) (block"
            " (-= a 1)"
            " (if (> a 196) (block (continue)) (<= a 194) (block (break)))))"
        " (function my_f (params x y) (block"
            " (if (!= x 10) (block (return (- 250))))"
            " (return (+ 188 y))))"
        " (= d (* 2 (call my_f 0 0)))"
        " (= e (/ (call my_f 10 4) 2))"
        " (*= a 2)"
        " (/= b 2)"
        " (= f (&& (> a 0) (> b 2)))"
        " (= g (|| (> a 0) (> b 2)))"
        " (= h (! (> a 0)))"
        " (= i (& 2 3))"
        " (= j (| 2 3))"
        " (= k (^ 2 3))"
        " (= l (~ 2))"
        " (&&= f g)"
        " (||= g h)"
        " (&= i j)"
        " (|= j k)"
        " (^= k l)"
        " (= m (<< i 2))"
        " (= n (>> j 1))"
        " (<<= m 1)"
        " (>>= n 1)"
        " (= o (** 2 4))"
        " (**= o 3)"
        " (= p (// o 13))"
        " (//= p 13)"
        " (= q (% p 13))"
        " (%= q 5)"
        " (= empty (dict))"
        " (= point (dict \"x\" 1 \"y\" 2.5))"
        " (= keys (dict 1 \"one\" true \"yes\" (+ p 1) \"computed\"))"
        " (= config (dict"
            " \"name\" \"opl\""
            " \"note\" \"{ } : # are plain text in a string\""
            " \"size\" (dict \"w\" 640 \"h\" 480)))"
        " (= w (index (index config \"size\") \"w\"))"
        " (+= (index (index config \"size\") \"h\") (index point \"y\"))"
        " (function wrap (params v) (block"
            " (return (dict \"value\" v))))"
        " (= u (index (call wrap (dict \"ok\" (! false))) \"value\"))"
        " (= n (call (. s size)))"
        " (= ch (index s 0))");
}

// ---- null, classes, new, this and super ----

TEST(oplParserTest, null_is_a_literal) {
    EXPECT_EQ(expr("null"), "null");
    EXPECT_EQ(parse("x = null\nx = x == null"), "(= x null) (= x (== x null))");
    // A word that only starts with a keyword is a name.
    EXPECT_EQ(expr("nullable + classy + newer + this_one + superb + statics"),
        "(+ (+ (+ (+ (+ nullable classy) newer) this_one) superb) statics)");
}

TEST(oplParserTest, a_class_and_its_base) {
    EXPECT_EQ(parse("class A\nend"), "(class A)");
    EXPECT_EQ(parse("class B extends A\nend"), "(class B (extends A))");
    EXPECT_EQ(parse("class B extends mod.A\nend"), "(class B (extends (. mod A)))");
    EXPECT_EQ(parse("class B extends make(1)\nend"), "(class B (extends (call make 1)))");
    // A class is a statement like a function: it can be in a block or in a function.
    EXPECT_EQ(parse("if a\nclass A\nend\nend"), "(if a (block (class A)))");
    EXPECT_EQ(parse("function f()\nclass A\nend\nend"), "(function f (params) (block (class A)))");
}

TEST(oplParserTest, the_members_of_a_class) {
    EXPECT_EQ(parse(
        "class A\n"
        "public:\n"
        "    x\n"
        "    static count = 0\n"
        "    static y\n"
        "private:\n"
        "    function f(a)\n"
        "        return this.x\n"
        "    end\n"
        "protected:\n"
        "    static function make()\n"
        "        return new A()\n"
        "    end\n"
        "end"),
        "(class A (public) (field x) (static (field count 0)) (static (field y)) (private)"
        " (function f (params a) (block (return (. this x))))"
        " (protected)"
        " (static (function make (params) (block (return (new A))))))");
    // The specifiers are members of the list, in source order, with nothing in between.
    EXPECT_EQ(parse("class A\nprivate:\nprotected:\npublic:\nend"), "(class A (private) (protected) (public))");
    // A static field can have any expression for its first value.
    EXPECT_EQ(parse("class A\nstatic k = 1 + 2 * f(3)\nend"), "(class A (static (field k (+ 1 (* 2 (call f 3))))))");
    // A comment and blank lines can be anywhere.
    EXPECT_EQ(parse("class A # the class\n\n  # nothing yet\n  x\n\nend"), "(class A (field x))");
}

TEST(oplParserTest, new_this_and_super) {
    EXPECT_EQ(expr("new A()"), "(new A)");
    EXPECT_EQ(expr("new A(1, 2)"), "(new A 1 2)");
    EXPECT_EQ(expr("new mod.A(1)"), "(new (. mod A) 1)");
    EXPECT_EQ(expr("new classes[\"A\"](1)"), "(new (index classes \"A\") 1)");
    EXPECT_EQ(expr("new (pick())(1)"), "(new (call pick) 1)");
    // What follows the arguments applies to the new object.
    EXPECT_EQ(expr("new A(1).f(2)"), "(call (. (new A 1) f) 2)");
    EXPECT_EQ(expr("new A().x"), "(. (new A) x)");
    EXPECT_EQ(expr("-new A().x"), "(- (. (new A) x))");
    EXPECT_EQ(expr("new new A()()"), "(new (new A))");
    // A new can stand alone as a statement, and so can a call of super.
    EXPECT_EQ(parse("new A()"), "(expr (new A))");
    EXPECT_EQ(parse(
        "class B extends A\n"
        "public:\n"
        "    function f(x)\n"
        "        super.f(x)\n"
        "        return super.g(1) + this.y\n"
        "    end\n"
        "end"),
        "(class B (extends A) (public)"
        " (function f (params x) (block (expr (super f x)) (return (+ (super g 1) (. this y))))))");
    // this is the target of an assignment through a member, but is not one itself.
    EXPECT_EQ(parse("class A\nfunction f()\nthis.x = 1\nthis.x += 2\nend\nend"),
        "(class A (function f (params) (block (= (. this x) 1) (+= (. this x) 2))))");
}

TEST(oplParserTest, this_and_super_are_only_valid_where_there_is_an_object) {
    // Inside a method, and inside a function that is defined in a method, at any depth.
    EXPECT_EQ(parse("class A\nfunction f()\nfunction g()\nfunction h()\nreturn this\nend\nreturn h\nend\nreturn g\nend\nend"),
        "(class A (function f (params) (block (function g (params) (block"
        " (function h (params) (block (return this))) (return h))) (return g))))");
    const std::string no_this = "error: 'this' can only be used inside a method @";
    EXPECT_EQ(parse("x = this"), no_this + "4");
    EXPECT_EQ(parse("function f()\nreturn this\nend"), no_this + "20");
    EXPECT_EQ(parse("class A\nstatic function f()\nreturn this\nend\nend"), no_this + "35");
    // A static function does not get one from the method it is inside, or from a class around it.
    EXPECT_EQ(parse("class A\nfunction f()\nclass B\nstatic function g()\nreturn this\nend\nend\nend\nend"),
        no_this + "56");
    // Nor does the first value of a static field: it is worked out when the class is made.
    EXPECT_EQ(parse("class A\nstatic x = this\nend"), no_this + "19");
    EXPECT_EQ(parse("class A\nfunction f()\nclass B\nstatic x = this\nend\nend\nend"), no_this + "40");

    const std::string no_super = "error: 'super' can only be used inside a method of a class that has a base class @";
    EXPECT_EQ(parse("x = super.f()"), no_super + "4");
    EXPECT_EQ(parse("class A\nfunction f()\nsuper.f()\nend\nend"), no_super + "21");
    EXPECT_EQ(parse("class B extends A\nstatic function f()\nsuper.f()\nend\nend"), no_super + "38");
    // The base of the inner class is what counts inside it.
    EXPECT_EQ(parse("class B extends A\nfunction f()\nclass C\nfunction g()\nsuper.g()\nend\nend\nend\nend"),
        no_super + "52");
}

TEST(oplParserTest, errors_in_classes) {
    EXPECT_EQ(parse("class\nend"), "error: Expected a class name @6");
    EXPECT_EQ(parse("class A extends\nB\nend"), "error: Expected a base class on the same line as 'extends' @16");
    EXPECT_EQ(parse("class A\nx = 1\nend"), "error: An instance field cannot have an initial value; assign it in a method @10");
    EXPECT_EQ(parse("class A\nstatic x =\nend"), "error: Expected a value after '=' @19");
    EXPECT_EQ(parse("class A\n1\nend"),
        "error: Expected a member of the class: 'function', a field name or an access specifier @8");
    EXPECT_EQ(parse("class A\nstatic 1\nend"), "error: Expected 'function' or a field name after 'static' @15");
    EXPECT_EQ(parse("class A\nstatic\nx\nend"), "error: Expected 'function' or a field name after 'static' @15");
    EXPECT_EQ(parse("class A\npublic\nend"), "error: Expected ':' after the access specifier @15");
    EXPECT_EQ(parse("class A\nx y\nend"), "error: Expected a new line before the member @10");
    EXPECT_EQ(parse("class A function f()\nend\nend"), "error: Expected a new line before the member @8");
    EXPECT_EQ(parse("class A\nx"), "error: Expected 'end' to close 'class' @0");
    EXPECT_EQ(parse("class A\nelse\nend"), "error: 'else' without a matching 'if' @8");
    // A statement is not a member.
    EXPECT_EQ(parse("class A\nreturn 1\nend"),
        "error: Expected a member of the class: 'function', a field name or an access specifier @8");
    // A class body can only be in a statement position, and the words are only for a class.
    EXPECT_EQ(parse("public:"), "error: Access specifiers and 'static' can only be used in a class body @0");
    EXPECT_EQ(parse("x = 1\nprivate:"), "error: Access specifiers and 'static' can only be used in a class body @6");
    EXPECT_EQ(parse("static x"), "error: Access specifiers and 'static' can only be used in a class body @0");
    EXPECT_EQ(parse("extends A"), "error: 'extends' can only be used in a class header @0");
    EXPECT_EQ(parse("x = class"), "error: Expected an expression @4");
}

TEST(oplParserTest, errors_in_new_and_super) {
    EXPECT_EQ(parse("x = new"), "error: Expected a class after 'new' @7");
    EXPECT_EQ(parse("x = new\nA()"), "error: Expected a class after 'new' @8");
    EXPECT_EQ(parse("x = new A"), "error: Expected '(' after the class in 'new' @9");
    EXPECT_EQ(parse("x = new A\n()"), "error: Expected '(' after the class in 'new' @10");
    EXPECT_EQ(parse("x = new A(1"), "error: Expected ')' to close the argument list @11");
    // Whether the class is one is only known when the program runs, as for a call.
    EXPECT_EQ(parse("x = new 1()"), "(= x (new 1))");
    EXPECT_EQ(parse("x = new 1"), "error: Expected '(' after the class in 'new' @9");
    const std::string head = "class B extends A\nfunction f()\n";
    EXPECT_EQ(parse(head + "super\nend\nend"), "error: Expected '.' after 'super' @" + std::to_string(head.size() + 6));
    EXPECT_EQ(parse(head + "super.\nend\nend"),
        "error: Expected a method name after 'super.' @" + std::to_string(head.size() + 7));
    // Through super only a method can be reached, so it has to be called.
    EXPECT_EQ(parse(head + "x = super.g\nend\nend"),
        "error: A method reached through 'super' must be called @" + std::to_string(head.size() + 12));
    // this is not something that can be assigned.
    EXPECT_NE(parse("class A\nfunction f()\nthis = 1\nend\nend").find("error: "), std::string::npos);
}

TEST(oplParserTest, the_class_sample_parses) {
    const std::string tree = parse(sample("class.opl"));
    EXPECT_EQ(tree.find("error"), std::string::npos) << tree;
    EXPECT_NE(tree.find("(class Animal"), std::string::npos);
    EXPECT_NE(tree.find("(class Dog (extends Animal)"), std::string::npos);
}

TEST(oplParserTest, require_takes_a_string_at_the_top_level) {
    EXPECT_EQ(parse("require \"a.opl\"\nrequire 'b'"), "(require \"a.opl\") (require 'b')");
    const char* const sources[] = {
        "if true\n    require \"a\"\nend", "while true\n    require \"a\"\nend",
        "function f()\n    require \"a\"\nend", "class C\n    require \"a\"\nend",
        "require a", "require\n\"a\"", "require(\"a\")", "x = require \"a\"", "require \"a\" + \"b\"",
    };
    for (const char* source : sources) {
        EXPECT_EQ(parse(source).find("error: "), 0u) << source;
    }
}

TEST(oplParserTest, list_literals) {
    EXPECT_EQ(expr("[]"), "(list)");
    EXPECT_EQ(expr("[1, 's', obj]"), "(list 1 's' obj)");
    EXPECT_EQ(expr("[[], {1: [2]}]"), "(list (list) (dict 1 (list 2)))");
    EXPECT_EQ(expr("[\n1,\n2\n]"), "(list 1 2)");
    EXPECT_EQ(expr("[1, 2][0]"), "(index (list 1 2) 0)");
    EXPECT_EQ(parse("a = [1"), "error: Expected ']' to close the list @6");
    EXPECT_EQ(parse("a = [1 2]"), "error: Expected ']' to close the list @7");
}
