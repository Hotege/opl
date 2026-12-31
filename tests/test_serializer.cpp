/**
 * @file test_serializer.cpp
 * @brief Unit tests for the bytecode file.
 */

#include <gtest/gtest.h>
#include <opl/compiler.h>
#include <opl/disasm.h>
#include <opl/loader.h>
#include <opl/opcode.h>
#include <opl/serializer.h>
#include <opl/vm.h>
#include <opl/object/code.h>
#include <opl/object/string.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {
    namespace fs = std::filesystem;
    using opl::opcode;

    constexpr size_t HEADER = 16;

    std::string read_file(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    void write_file(const fs::path& file, const std::string& data) {
        std::ofstream(file, std::ios::binary) << data;
    }
    void collect_output(const char* text, size_t size, void* user) {
        static_cast<std::string*>(user)->append(text, size);
    }
    // What running the program prints, followed by the error if it fails.
    std::string run(opl::vm& machine, opl::code* program) {
        std::string out;
        machine.set_output(collect_output, &out);
        if (!machine.run(program)) {
            out += std::string("error: ") + machine.error_message();
        }
        machine.set_output(nullptr, nullptr);
        return out;
    }

    // A program that goes through every opcode.
    const char* const EVERYTHING = R"(
function counter(start)
    n = start
    function step()
        function deeper()
            return n
        end
        return deeper() + 1
    end
    n += 1
    return step
end
class Base
public:
    static count = 0
    name
    function init(name)
        this.name = name
    end
    function hello()
        return "hello " + this.name
    end
    static function make()
        return new Base("made")
    end
end
class Derived extends Base
public:
    function hello()
        return super.hello() + "!"
    end
end
function adder(a)
    function add(b)
        return a + b
    end
    return add
end
add = adder(1)
print(add(2))
step = counter(40)
print(step(), new Derived("d").hello(), Base.make().hello(), Base.count)
d = {"k": [1, 2.5, -0.0, 1e400, 9223372036854775807, "a\0b"]}
d["k"][0] += 10
i = 0
while i < 3
    i += 1
    if i == 2
        continue
    end
    x = i
    f = 0
    function g()
        return x
    end
    print(g())
end
print(d, -i, ~i, !i, i != 3, i > 1 && i, i < 1 || null, true, false)
s = "ab"
s[0] = "c"
b = new Base("z")
b.name += "y"
print(s, b.name)
function total(n)
    t = ""
    t += "x"
    t += n
    return t
end
i += i
print(total("y"), i)
for v in [1, 2]
    print(v)
end
)";

    class oplSerializerTest : public ::testing::Test {
    protected:
        fs::path dir;
        opl::vm vm;

        void SetUp() override {
            const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
            dir = fs::temp_directory_path() / (std::string("opl_serializer_") + test->name());
            fs::remove_all(dir);
            fs::create_directories(dir);
        }
        void TearDown() override {
            fs::remove_all(dir);
        }
        std::string path(const std::string& name) const {
            return (dir / name).string();
        }
        opl::code* compile_file(opl::vm& machine, const std::string& file) {
            opl::loader load(machine);
            opl::code* program = load.load_file(file.c_str());
            EXPECT_NE(program, nullptr) << load.error_message();
            return program;
        }
        opl::code* compile(const std::string& source) {
            write_file(dir / "p.opl", source);
            return compile_file(vm, path("p.opl"));
        }
        void save(const opl::code* program, const std::string& name, bool strip = false) {
            opl::serializer out(vm);
            ASSERT_TRUE(out.save_file(program, path(name).c_str(), strip)) << out.error_message();
        }
        // The message of loading the file, which must fail.
        std::string load_error(const std::string& name) {
            opl::vm other;
            opl::serializer in(other);
            EXPECT_EQ(in.load_file(path(name).c_str()), nullptr);
            return in.error_message();
        }
    };

    // Makes the size and the checksum of the header match the payload again, so
    // that the checks behind them can be reached.
    void reseal(std::string& file) {
        uint32_t crc = 0xffffffffu;
        for (size_t i = HEADER; i < file.size(); ++i) {
            crc ^= static_cast<uint8_t>(file[i]);
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
        }
        crc ^= 0xffffffffu;
        const uint32_t size = static_cast<uint32_t>(file.size() - HEADER);
        for (size_t i = 0; i < 4; ++i) {
            file[8 + i] = static_cast<char>(size >> (8 * i));
            file[12 + i] = static_cast<char>(crc >> (8 * i));
        }
    }

    TEST_F(oplSerializerTest, LoadedCodeIsTheSameAndRunsTheSame) {
        opl::code* program = compile(EVERYTHING);
        ASSERT_NE(program, nullptr);
        const std::string listing = opl::disassemble(vm, program)->data();
        for (int i = 0; i < static_cast<int>(opcode::_count); ++i) {
            const std::string op = opl::opcode_name(static_cast<opcode>(i));
            if (op != "REQUIRE") {      // see the test of required files
                EXPECT_NE(listing.find("  " + op), std::string::npos) << op << " is not covered";
            }
        }
        save(program, "a.oplc");
        const std::string expected = run(vm, program);
        EXPECT_EQ(expected.find("error"), std::string::npos) << expected;

        opl::vm other;
        opl::serializer in(other);
        opl::code* loaded = in.load_file(path("a.oplc").c_str());
        ASSERT_NE(loaded, nullptr) << in.error_message();
        EXPECT_STREQ(opl::disassemble(other, loaded)->data(), listing.c_str());
        EXPECT_EQ(run(other, loaded), expected);
        // Writing what was read gives the same bytes.
        opl::serializer out(other);
        ASSERT_TRUE(out.save_file(loaded, path("b.oplc").c_str())) << out.error_message();
        EXPECT_EQ(read_file(dir / "a.oplc"), read_file(dir / "b.oplc"));
    }

    TEST_F(oplSerializerTest, RequiredFilesAreInTheFileAndRunOnce) {
        write_file(dir / "base.opl", "print(\"base\")\nn = 1\n");
        write_file(dir / "left.opl", "require \"base.opl\"\n");
        write_file(dir / "right.opl", "require \"base.opl\"\nfunction boom()\n    return nothing\nend\n");
        opl::code* program = compile("require \"left.opl\"\nrequire \"right.opl\"\nprint(n)\nboom()\n");
        ASSERT_NE(program, nullptr);
        save(program, "a.oplc");
        const std::string expected = run(vm, program);
        for (const char* name : { "p.opl", "base.opl", "left.opl", "right.opl" }) {
            fs::remove(dir / name);
        }
        opl::vm other;
        opl::serializer in(other);
        opl::code* loaded = in.load_file(path("a.oplc").c_str());
        ASSERT_NE(loaded, nullptr) << in.error_message();
        const std::string got = run(other, loaded);
        EXPECT_EQ(got, expected);
        EXPECT_EQ(got.find("base\n1\n"), 0u) << got;
        EXPECT_NE(got.find("at boom, line 3 in right.opl"), std::string::npos) << got;
    }

    TEST_F(oplSerializerTest, StripLeavesOutTheLines) {
        opl::code* program = compile("x = 1\nprint(missing)\n");
        ASSERT_NE(program, nullptr);
        save(program, "full.oplc");
        save(program, "small.oplc", true);
        EXPECT_LT(fs::file_size(dir / "small.oplc"), fs::file_size(dir / "full.oplc"));
        opl::vm other;
        opl::serializer in(other);
        opl::code* loaded = in.load_file(path("small.oplc").c_str());
        ASSERT_NE(loaded, nullptr) << in.error_message();
        EXPECT_EQ(run(other, loaded), "error: undefined variable 'missing'\n  at <main>");
    }

    TEST_F(oplSerializerTest, RecognisesByContent) {
        save(compile("x = 1\n"), "no_extension");
        EXPECT_TRUE(opl::serializer::is_bytecode_file(path("no_extension").c_str()));
        EXPECT_FALSE(opl::serializer::is_bytecode_file(path("p.opl").c_str()));
        EXPECT_FALSE(opl::serializer::is_bytecode_file(path("missing").c_str()));
        EXPECT_FALSE(opl::serializer::is_bytecode_file(dir.string().c_str()));
    }

    TEST_F(oplSerializerTest, FailedSaveLeavesNoFile) {
        opl::code* program = compile("x = 1\n");
        opl::serializer out(vm);
        EXPECT_FALSE(out.save_file(program, path("no/such/dir.oplc").c_str()));
        EXPECT_NE(std::string(out.error_message()).find("cannot write"), std::string::npos);
        fs::create_directory(dir / "taken");
        write_file(dir / "taken" / "inside", "x");
        EXPECT_FALSE(out.save_file(program, path("taken").c_str()));
        EXPECT_FALSE(fs::exists(dir / "taken.tmp0"));
    }

    TEST_F(oplSerializerTest, RejectsDamagedFiles) {
        save(compile(EVERYTHING), "good.oplc");
        const std::string good = read_file(dir / "good.oplc");
        const auto error_of = [&](const std::string& data) {
            write_file(dir / "bad.oplc", data);
            return load_error("bad.oplc");
        };
        const auto has = [](const std::string& message, const char* part) {
            return message.find(part) != std::string::npos;
        };
        EXPECT_TRUE(has(load_error("missing.oplc"), "cannot open"));
        EXPECT_TRUE(has(error_of("print(1)\n"), "not a bytecode file"));
        EXPECT_TRUE(has(error_of(good.substr(0, 10)), "cut off"));
        EXPECT_TRUE(has(error_of(good.substr(0, good.size() - 1)), "size"));
        std::string bad = good;
        bad.back() ^= 1;
        EXPECT_TRUE(has(error_of(bad), "checksum"));
        bad = good;
        bad[4] = 9;
        EXPECT_TRUE(has(error_of(bad), "unsupported bytecode version 9 (expected 4)"));
    }

    // Damage that the checksum does not catch must end in an error or in a
    // program that passed the checks, never in a crash of the loader.
    TEST_F(oplSerializerTest, SurvivesChangedAndCutPayloads) {
        save(compile(EVERYTHING), "good.oplc");
        const std::string good = read_file(dir / "good.oplc");
        const auto load = [&](std::string data) {
            reseal(data);
            write_file(dir / "bad.oplc", data);
            opl::vm other;
            opl::serializer in(other);
            opl::code* loaded = in.load_file(path("bad.oplc").c_str());
            EXPECT_TRUE(loaded || in.error_message()[0] != '\0');
            return loaded != nullptr;
        };
        for (size_t size = HEADER; size < good.size(); size += 7) {
            EXPECT_FALSE(load(good.substr(0, size))) << size;
        }
        for (size_t at = HEADER; at < good.size(); at += 3) {
            for (const int change : { 0x01, 0x80, 0xff }) {
                std::string bad = good;
                bad[at] = static_cast<char>(bad[at] ^ change);
                load(bad);
            }
        }
    }

    // Code that the compiler cannot make.
    TEST_F(oplSerializerTest, RejectsBadCode) {
        const auto error_of = [&](std::initializer_list<int> bytes, size_t stack) {
            opl::code* c = vm.heap().make<opl::code>("<main>");
            for (const int b : bytes) {
                c->emit(static_cast<uint8_t>(b));
            }
            c->set_stack_size(stack);
            save(c, "bad.oplc");
            return load_error("bad.oplc");
        };
        const int ret = static_cast<int>(opcode::_return);
        const int null = static_cast<int>(opcode::_load_null);
        const int pop = static_cast<int>(opcode::_pop);
        const auto op = [](opcode o) { return static_cast<int>(o); };
        const auto has = [](const std::string& message, const char* part) {
            return message.find(part) != std::string::npos;
        };
        EXPECT_TRUE(has(error_of({}, 1), "does not end with RETURN"));
        EXPECT_TRUE(has(error_of({ 255 }, 1), "bad instruction"));
        EXPECT_TRUE(has(error_of({ op(opcode::_make_function), 0 }, 1), "bad instruction"));
        EXPECT_TRUE(has(error_of({ op(opcode::_load_const), 0, 0, ret }, 1), "bad operand"));
        EXPECT_TRUE(has(error_of({ op(opcode::_load_local), 0, 0, ret }, 1), "bad operand"));
        EXPECT_TRUE(has(error_of({ op(opcode::_load_free), 0, 0, ret }, 1), "bad operand"));
        EXPECT_TRUE(has(error_of({ op(opcode::_load_this), ret }, 1), "bad operand"));
        EXPECT_TRUE(has(error_of({ null, null, op(opcode::_binary), 200, ret }, 2), "bad operand"));
        EXPECT_TRUE(has(error_of({ pop, ret }, 1), "underflows"));
        EXPECT_TRUE(has(error_of({ null, op(opcode::_dup2), pop, pop, ret }, 3), "underflows"));
        EXPECT_TRUE(has(error_of({ null, ret }, 0), "deeper than stack_size"));
        EXPECT_TRUE(has(error_of({ op(opcode::_jump), 2, 0, 0, 0, null, ret }, 1), "outside the code"));
        EXPECT_TRUE(has(error_of({ null, null, ret }, 2), "wrong stack depth"));
    }
}
