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

TEST(loops, for_over_list_dict_string) {
    EXPECT_EQ(run("for x in [1, 2, 3]\n  print(x)\nend\nfor k in {\"a\": 1, \"b\": 2}\n  print(k)\nend\n"
        "for c in \"hi\"\n  print(c)\nend\nfor x in []\n  print(x)\nend\nprint(\"end\")"),
        "1\n2\n3\na\nb\nh\ni\nend\n");
}

TEST(loops, break_continue_nesting_and_scope) {
    EXPECT_EQ(run("x = 0\nfor x in [1, 2, 3, 4]\n  if x == 2\n    continue\n  end\n  if x == 4\n    break\n  end\n"
        "  for y in [x, x]\n    print(x, y)\n  end\nend\nprint(x)"), "1 1\n1 1\n3 3\n3 3\n4\n");
    // Every round has a variable of its own for a closure.
    EXPECT_EQ(run("fs = []\nfunction make()\n  for i in [1, 2]\n    function f()\n      return i\n    end\n"
        "    fs.append(f)\n  end\nend\nmake()\nfor f in fs\n  print(f())\nend"), "1\n2\n");
    EXPECT_EQ(run("function first(a)\n  for x in a\n    return x\n  end\n  return null\nend\n"
        "print(first([7]), first([]))"), "7 null\n");
}

TEST(loops, changes_in_the_body) {
    EXPECT_EQ(run("a = [1, 2]\nfor x in a\n  if a.size() < 4\n    a.append(x)\n  end\nend\nprint(a)"), "[1, 2, 1, 2]\n");
    EXPECT_EQ(run("d = {\"a\": 1}\nfor k in d\n  d[k + \"x\"] = 2\nend\nprint(d.size())"), "2\n");
}

TEST(loops, errors) {
    EXPECT_EQ(run("for x in 1\nend"), "error: 'integer' object cannot be used in 'for'");
    EXPECT_EQ(run("for x [1]\nend").rfind("parse:", 0), 0u);
    EXPECT_EQ(run("for x in [1]\n").rfind("parse:", 0), 0u);
}

TEST(loops, collects_garbage) {
    EXPECT_EQ(run("a = []\ni = 0\nwhile i < 20000\n  a.append(\"item\")\n  i += 1\nend\nn = 0\n"
        "for r in [1, 2, 3, 4, 5]\n  for s in a\n    for c in s\n      t = c + \"!\"\n      n += t.size()\n"
        "    end\n  end\nend\nprint(n)"), "800000\n");
}

TEST(methods, string) {
    EXPECT_EQ(run("s = \"hello\"\nprint(s.index(\"l\"), s.index(\"l\", 3), s.index(\"z\"), s.has(\"ell\"), "
        "s.start_with(\"he\"), s.end_with(\"lo\"), s.end_with(\"hello!\"))"), "2 3 null true true true false\n");
    EXPECT_EQ(run("s = \"hello\"\nprint([s.slice(1), s.slice(1, 3), s.slice(-3, 2), s.slice(5), s.slice(5, 1), s.slice(6, 1)])"),
        "[\"e\", \"ell\", \"ll\", null, \"\", null]\n");
    EXPECT_EQ(run("print(\" a  b \".split(), \"a,b,,\".split(\",\"), \",a\".split(\",\"), \"ab\".split(\"\"), \"\".split(\",\"))"),
        "[\"a\", \"b\"] [\"a\", \"b\"] [\"\", \"a\"] [\"a\", \"b\"] []\n");
    EXPECT_EQ(run("s = \" aB \"\nprint([s.strip(), s.upcase(), s.downcase(), s.gsub(\" \", \"_\"), \"ab\".gsub(\"\", \"-\")], s)"),
        "[\"aB\", \" AB \", \" ab \", \"_aB_\", \"-a-b-\"]  aB \n");
    EXPECT_EQ(run("\"a\".split(1)"), "error: split() takes a string");
}

TEST(methods, list) {
    EXPECT_EQ(run("a = [3, 1.5, 2]\nprint(a.sort(), a.reverse(), a, a.index(2), a.index(9))"),
        "[1.5, 2, 3] [2, 1.5, 3] [3, 1.5, 2] 2 null\n");
    EXPECT_EQ(run("a = [1, 2, 3]\nprint(a.slice(-1), a.slice(1, 9), a.slice(3), a.slice(3, 1))"), "3 [2, 3] null []\n");
    EXPECT_EQ(run("print([1, [\"a\", null], true].join(\"-\"), [\"b\", \"a\"].sort().join())"), "1-a--true ab\n");
    EXPECT_EQ(run("a = [1]\nb = a\na += [2]\nprint(a + [3], a, b)"), "[1, 2, 3] [1, 2] [1]\n");
    EXPECT_EQ(run("[1, \"a\"].sort()"), "error: sort() cannot order strings and numbers together");
    EXPECT_EQ(run("a = []\na.append(a)\na.join()"), "error: maximum nesting depth exceeded while joining a list");
}
