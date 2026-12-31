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

TEST(builtins, to_s) {
    EXPECT_EQ(run("print(\"n=\" + 1.to_s() + 2.5.to_s() + true.to_s() + [1].to_s() + {}.to_s())"), "n=12.5true[1]{}\n");
    EXPECT_EQ(run("print(null.to_s().size())\na = \"x\"\nb = a.to_s()\nb += \"y\"\nprint(a)"), "0\nxy\n");
    EXPECT_EQ(run("class A\nend\nclass B\npublic:\nfunction to_s()\nreturn \"mine\"\nend\nend\n"
        "print(new A().to_s(), new B().to_s())"), "<A object> mine\n");
    EXPECT_EQ(run("1.to_s(2)"), "error: to_s() takes 0 argument(s) but 1 were given");
}

TEST(builtins, to_i) {
    EXPECT_EQ(run("x = -7.9\nprint(7.9.to_i(), x.to_i(), 5.to_i(), null.to_i())"), "7 -7 5 0\n");
    EXPECT_EQ(run("print(\" -12\\n\".to_i(), \"+3\".to_i(), \"010\".to_i(), \"1_000\".to_i(), \"12abc\".to_i(), "
        "\"1.9\".to_i(), \"abc\".to_i(), \"\".to_i(), \"1__0\".to_i())"), "-12 3 10 1000 12 1 0 0 1\n");
    for (const char* source : { "\"9223372036854775808\".to_i()", "1e19.to_i()", "\"nan\".to_f().to_i()\nx = 1e400\nx.to_i()" }) {
        EXPECT_EQ(run(source).find("error: to_i() cannot convert") == std::string::npos, false) << source;
    }
    EXPECT_EQ(run("true.to_i()"), "error: 'boolean' object has no method 'to_i'");
}

TEST(builtins, to_f) {
    EXPECT_EQ(run("print(1.to_f(), 2.5.to_f(), \" 3.14x\".to_f(), \"1e3\".to_f(), \"1.\".to_f(), \"inf\".to_f(), "
        "\"0x10\".to_f(), null.to_f())"), "1.0 2.5 3.14 1000.0 1.0 0.0 0.0 0.0\n");
    EXPECT_EQ(run("print(1.e2, 1.)"), "100.0 1.0\n");
}

TEST(builtins, input) {
    EXPECT_EQ(run("print(input(\"name? \"))\nprint(input())\nprint(input().size())\nprint(input(), input())",
        "Ann\r\n\nabc\nlast"), "name? Ann\n\n3\nlast null\n");
    EXPECT_EQ(run("input(1, 2)"), "error: input() takes at most 1 argument but 2 were given");
    EXPECT_EQ(run("n = 0\nline = input()\nwhile line != null\n  n += line.to_i()\n  line = input()\nend\nprint(n)",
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
