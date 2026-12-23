/**
 * @file test_require.cpp
 * @brief require, from the source text of several files to what they print.
 */

#include <gtest/gtest.h>
#include <opl/disasm.h>
#include <opl/loader.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {
    namespace fs = std::filesystem;

    class oplRequireTest : public ::testing::Test {
    protected:
        opl::vm vm;
        opl::loader load{ vm };
        std::string out;
        fs::path dir;

        void SetUp() override {
            const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
            dir = fs::temp_directory_path() / (std::string("opl_require_") + info->name());
            fs::remove_all(dir);
            fs::create_directories(dir);
            vm.set_output([](const char* text, size_t size, void* user) {
                static_cast<std::string*>(user)->append(text, size);
            }, &out);
        }
        void TearDown() override {
            fs::remove_all(dir);
        }
        void file(const std::string& name, const std::string& text) {
            fs::create_directories((dir / name).parent_path());
            std::ofstream(dir / name, std::ios::binary) << text;
        }
        // What the program printed; after a failure, also "load: " or "run: " and the message.
        std::string run(const std::string& name = "main.opl") {
            out.clear();
            opl::code* program = load.load_file((dir / name).string().c_str());
            if (!program) {
                return std::string("load: ") + load.error_message();
            }
            if (!vm.run(program)) {
                return out + "run: " + vm.error_message();
            }
            return out;
        }
    };
}

TEST_F(oplRequireTest, the_globals_of_a_required_file_can_be_used) {
    file("lib.opl", "n = 1\nfunction f()\n    return n\nend\nclass C\nend\n");
    file("main.opl", "require \"lib.opl\"\nprint(n, f(), new C())\n");
    EXPECT_EQ(run(), "1 1 <C object>\n");
}

TEST_F(oplRequireTest, an_assignment_after_require_changes_the_global) {
    file("lib.opl", "n = 1\n");
    file("main.opl", "require \"lib.opl\"\nn += 1\nif true\n    n = n + 1\nend\nprint(n)\n");
    EXPECT_EQ(run(), "3\n");
}

TEST_F(oplRequireTest, the_globals_of_a_file_required_by_a_required_file_are_seen_too) {
    file("c.opl", "n = 1\n");
    file("b.opl", "require \"c.opl\"\n");
    file("main.opl", "require \"b.opl\"\nn += 1\nprint(n)\n");
    EXPECT_EQ(run(), "2\n");
}

TEST_F(oplRequireTest, a_file_runs_where_the_require_is) {
    file("lib.opl", "print(\"lib\", x)\n");
    file("main.opl", "x = 1\nprint(\"before\")\nrequire \"lib.opl\"\nprint(\"after\")\n");
    EXPECT_EQ(run(), "before\nlib 1\nafter\n");
}

TEST_F(oplRequireTest, a_file_runs_once_however_it_is_written_and_reached) {
    file("sub/d.opl", "print(\"d\")\n");
    file("sub/b.opl", "require \"d.opl\"\nprint(\"b\")\n");
    file("c.opl", "require \"sub/../sub/d.opl\"\nprint(\"c\")\n");
    file("main.opl", "require \"sub/b.opl\"\nrequire \"c.opl\"\nrequire \"./sub/d.opl\"\n");
    EXPECT_EQ(run(), "d\nb\nc\n");
    EXPECT_EQ(run(), "d\nb\nc\n");      // and once again in the next run
}

TEST_F(oplRequireTest, a_file_cannot_require_itself) {
    file("main.opl", "print(1)\nrequire \"main.opl\"\n");
    EXPECT_EQ(run(), "load: main.opl:2:9: Circular require: main.opl -> main.opl");
}

TEST_F(oplRequireTest, two_files_cannot_require_each_other) {
    file("b.opl", "require \"main.opl\"\n");
    file("main.opl", "require \"b.opl\"\n");
    EXPECT_EQ(run(), "load: b.opl:1:9: Circular require: main.opl -> b.opl -> main.opl");
}

TEST_F(oplRequireTest, a_long_circle_names_only_the_files_in_it_and_nothing_runs) {
    file("a.opl", "require \"sub/b.opl\"\n");
    file("sub/b.opl", "require \"c.opl\"\n");
    file("sub/c.opl", "require \"../a.opl\"\n");
    file("main.opl", "print(\"never\")\nrequire \"a.opl\"\n");
    EXPECT_EQ(run(), "load: sub/c.opl:1:9: Circular require: a.opl -> sub/b.opl -> sub/c.opl -> a.opl");
    EXPECT_EQ(out, "");
    file("sub/c.opl", "");              // the loader is usable after an error
    EXPECT_EQ(run(), "never\n");
}

TEST_F(oplRequireTest, a_very_long_chain_is_an_error) {
    for (int i = 0; i < 150; ++i) {
        file("f" + std::to_string(i) + ".opl", "require \"f" + std::to_string(i + 1) + ".opl\"\n");
    }
    file("f150.opl", "");
    EXPECT_NE(run("f0.opl").find("Too many files require one another"), std::string::npos);
    EXPECT_EQ(run("f100.opl"), "");
}

TEST_F(oplRequireTest, errors_name_the_file_and_the_place) {
    file("main.opl", "require \"no.opl\"\n");
    EXPECT_EQ(run(), "load: main.opl:1:9: Cannot require 'no.opl': there is no such file");
    EXPECT_EQ(run("none.opl").find("load: "), 0u);
    file("lib.opl", "a = 1\nb = (\n");
    file("main.opl", "require \"lib.opl\"\n");
    EXPECT_EQ(run().find("load: lib.opl:"), 0u);
    file("lib.opl", "a = 1\n  missing += 1\n");
    EXPECT_EQ(run().find("load: lib.opl:2:3: Cannot apply '+='"), 0u);
}

TEST_F(oplRequireTest, the_trace_of_a_runtime_error_names_the_required_file) {
    file("lib.opl", "function f()\n    return 1 // 0\nend\nif run\n    f()\nend\n");
    file("main.opl", "run = false\nrequire \"lib.opl\"\nf()\n");
    const std::string in_function = run();
    EXPECT_NE(in_function.find("\n  at f, line 2 in lib.opl\n  at <main>, line 3"), std::string::npos) << in_function;
    file("main.opl", "run = true\nrequire \"lib.opl\"\n");
    const std::string in_file = run();
    EXPECT_NE(in_file.find("\n  at <module>, line 5 in lib.opl\n  at <main>, line 2"), std::string::npos) << in_file;
}

TEST_F(oplRequireTest, the_code_of_the_files_survives_the_collections) {
    file("late.opl", "greeting = \"hello\"\nfunction g()\n    return 2.5\nend\n");
    file("busy.opl", "i = 0\nwhile i < 5000\n    s = \"garbage\"\n    i += 1\nend\n");
    file("main.opl", "require \"busy.opl\"\nrequire \"late.opl\"\nprint(greeting, g())\n");
    EXPECT_EQ(run(), "hello 2.5\n");
}

TEST_F(oplRequireTest, the_require_sample_runs) {
    const fs::path sample = fs::path(CODES) / "require" / "main.opl";
    opl::code* program = load.load_file(sample.string().c_str());
    ASSERT_NE(program, nullptr) << load.error_message();
    ASSERT_TRUE(vm.run(program)) << vm.error_message();
    EXPECT_EQ(out, "loading math\n12 25\n1\n");
}

TEST_F(oplRequireTest, the_disassembly_names_a_required_file_and_leaves_its_code_out) {
    file("lib.opl", "n = 1\n");
    file("main.opl", "require \"lib.opl\"\n");
    opl::code* program = load.load_file((dir / "main.opl").string().c_str());
    ASSERT_NE(program, nullptr) << load.error_message();
    const opl::string* text = opl::disassemble(vm, program);
    const std::string listing(text->data(), text->size());
    EXPECT_NE(listing.find("REQUIRE lib.opl"), std::string::npos) << listing;
    EXPECT_EQ(listing.find("<module>"), std::string::npos) << listing;
}
