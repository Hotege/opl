#include <gtest/gtest.h>

#include <opl/compiler.h>
#include <opl/lexer.h>
#include <opl/parser.h>
#include <opl/vm.h>
#include <opl/object/code.h>

#include <string>

namespace {
    struct feed {
        std::string text;
        size_t at = 0;
    };
    int next_byte(void* user) {
        feed& f = *static_cast<feed*>(user);
        return f.at < f.text.size() ? static_cast<unsigned char>(f.text[f.at++]) : -1;
    }
    void collect_output(const char* text, size_t size, void* user) {
        static_cast<std::string*>(user)->append(text, size);
    }
    // The output of a program, followed by the error if it failed.
    std::string run(const std::string& source, const std::string& input = "") {
        opl::vm m;
        std::string out;
        feed f{ input };
        m.set_output(collect_output, &out);
        m.set_input(next_byte, &f);
        opl::lexer lex(source.c_str());
        lex.scan();
        opl::parser par(lex);
        if (!par.parse()) {
            return std::string("parse: ") + par.error_message();
        }
        opl::compiler c(m, lex, par);
        if (!c.compile()) {
            return std::string("compile: ") + c.error_message();
        }
        if (!m.run(c.result())) {
            const std::string message = m.error_message();
            out += "error: " + message.substr(0, message.find('\n'));
        }
        return out;
    }
}

TEST(builtins, str) {
    EXPECT_EQ(run("print(\"n=\" + str(1) + str(2.5) + str(true) + str(null))"), "n=12.5truenull\n");
    EXPECT_EQ(run("a = \"x\"\nb = str(a)\nb += \"y\"\nprint(a, b)"), "x xy\n");
}

TEST(builtins, int_converts) {
    EXPECT_EQ(run("print(int(7.9), int(-7.9), int(5), int(\" -12\\n\"), int(\"+3\"), int(\"010\"))"),
        "7 -7 5 -12 3 10\n");
    EXPECT_EQ(run("print(int(\"9223372036854775807\"), int(\"-9223372036854775808\"))"),
        "9223372036854775807 -9223372036854775808\n");
}

TEST(builtins, int_rejects) {
    for (const char* arg : { "\"\"", "\"  \"", "\"abc\"", "\"1.5\"", "\"0x10\"", "\"1 2\"", "\"1\\0\"",
            "\"9223372036854775808\"", "1e19", "fixed(\"nan\")", "fixed(\"inf\")", "true", "null", "[1]" }) {
        const std::string out = run(std::string("int(") + arg + ")");
        EXPECT_EQ(out.rfind("error: int() cannot convert", 0), 0u) << arg << " gave " << out;
    }
    EXPECT_EQ(run("int()"), "error: int() takes 1 argument(s) but 0 were given");
}

TEST(builtins, fixed) {
    EXPECT_EQ(run("print(fixed(1), fixed(2.5), fixed(\" 3.14 \"), fixed(\"1e3\"), fixed(\"-inf\"))"),
        "1.0 2.5 3.14 1000.0 -inf\n");
    for (const char* arg : { "\"\"", "\"1.2.3\"", "\"0x10\"", "false", "{}" }) {
        const std::string out = run(std::string("fixed(") + arg + ")");
        EXPECT_EQ(out.rfind("error: fixed() cannot convert", 0), 0u) << arg << " gave " << out;
    }
}

TEST(builtins, input) {
    EXPECT_EQ(run("print(input(\"name? \"))\nprint(input())\nprint(input().size())\nprint(input(), input())",
        "Ann\r\n\nabc\nlast"), "name? Ann\n\n3\nlast null\n");
    EXPECT_EQ(run("input(1, 2)"), "error: input() takes at most 1 argument but 2 were given");
    EXPECT_EQ(run("n = 0\nline = input()\nwhile line != null\n  n += int(line)\n  line = input()\nend\nprint(n)",
        "1\n2\n39\n"), "42\n");
}

TEST(builtins, keys) {
    EXPECT_EQ(run("d = {\"b\": 1, \"a\": 2, 3: 4}\nd.remove(\"a\")\nd[\"a\"] = 5\nprint(d.keys(), {}.keys())"),
        "[\"b\", 3, \"a\"] []\n");
    // Changing a returned key does not change the dict.
    EXPECT_EQ(run("d = {\"k\": 1}\nx = d.keys()\nx[0] += \"z\"\nprint(d, d.has(\"k\"), x)"),
        "{\"k\": 1} true [\"kz\"]\n");
    EXPECT_EQ(run("{}.keys(1)"), "error: keys() takes 0 argument(s) but 1 were given");
}
