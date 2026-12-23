/**
 * @file test_lexer.cpp
 * @brief Unit tests for the lexer.
 *
 * Loads the .opl sample files from codes/, runs the lexer on them, and checks
 * the source size in bytes and the total number of tokens produced. Also
 * checks newline_before on small inline sources.
 */

#include <gtest/gtest.h>
#include <opl/lexer.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

// Test fixture holding the shared "create a lexer from a sample file" logic.
class oplLexerTest : public testing::Test {
protected:
    std::shared_ptr<opl::lexer> L = nullptr;    // lexer under test, created by load()
protected:
    /**
     * Reads the given file from codes/ and constructs L from its contents
     * (without calling scan). The CODES macro is the absolute path of the
     * samples directory, injected by tests/CMakeLists.txt.
     *
     * Note: a failing ASSERT_* only returns from load(), leaving L as nullptr.
     * Call it through ASSERT_NO_FATAL_FAILURE so that the test stops as well.
     */
    void load(const std::string& filename) {
        namespace fs = std::filesystem;
        fs::path P(CODES);
        P = P / filename;
        ASSERT_TRUE(fs::exists(P));
        // Binary mode, so the bytes match the file on disk (no newline translation).
        std::ifstream file(P, std::ios::binary);
        // Seek to the end to get the file size, then back to the start to read.
        file.seekg(0, std::ios::end);
        const auto size = file.tellg();
        file.seekg(0, std::ios::beg);
        ASSERT_GT(size, 0);
        // One extra zero-initialized byte acts as the C string terminator.
        std::vector<char> buffer((size_t)size + 1, 0);
        file.read(buffer.data(), buffer.size());
        // Git checks the samples out with LF or CRLF depending on the platform
        // and settings. Drop the CRs, so source_size() is the same everywhere.
        std::string source(buffer.data());
        source.erase(std::remove(source.begin(), source.end(), '\r'), source.end());
        L = std::make_shared<opl::lexer>(source.c_str());
        ASSERT_TRUE(L);
    }
};

// Basic assignments: integer, decimal, decimal starting with a dot, boolean, string.
TEST_F(oplLexerTest, assign) {
    ASSERT_NO_FATAL_FAILURE(load("assign.opl"));
    // Size with LF line endings; load() normalizes CRLF to LF.
    EXPECT_EQ(L->source_size(), 50);
    L->scan();
    // 5 assignments x 3 tokens each, plus the trailing _eof.
    EXPECT_EQ(L->token_count(), 16);
}

// A fuller sample: conditionals, loops, functions, the various operators and
// compound assignments, member access, subscripting, dictionary literals and
// # comments (including a # inside a string, which does not start a comment).
TEST_F(oplLexerTest, assign_full) {
    ASSERT_NO_FATAL_FAILURE(load("assign_full.opl"));
    // Size with LF line endings; load() normalizes CRLF to LF.
    EXPECT_EQ(L->source_size(), 1244);
    L->scan();
    EXPECT_FALSE(L->has_error()) << L->error_message();
    // Total token count, including the trailing _eof. Comments produce no tokens.
    EXPECT_EQ(L->token_count(), 318);
}

// { and } are single-character tokens: they never merge with each other or
// with a neighboring operator, and they are plain text inside a string or comment.
TEST(oplLexerBraceTest, tokens) {
    using tt = opl::lexer::token_type;
    opl::lexer lex("{{}}={ '{' # }\n}");
    lex.scan();
    EXPECT_FALSE(lex.has_error()) << lex.error_message();
    const struct {
        tt type;
        size_t pos;
        size_t len;
    } expected[] = {
        { tt::_l_brace, 0, 1 },
        { tt::_l_brace, 1, 1 },
        { tt::_r_brace, 2, 1 },
        { tt::_r_brace, 3, 1 },
        { tt::_assign,  4, 1 },
        { tt::_l_brace, 5, 1 },
        { tt::_string,  7, 3 },
        { tt::_r_brace, 15, 1 },
        { tt::_eof,     16, 0 },
    };
    ASSERT_EQ(lex.token_count(), sizeof(expected) / sizeof(expected[0]));
    opl::lexer::token t;
    for (size_t i = 0; lex.get_token(t, i); ++i) {
        EXPECT_EQ(t.type, expected[i].type) << i;
        EXPECT_EQ(t.pos, expected[i].pos) << i;
        EXPECT_EQ(t.len, expected[i].len) << i;
    }
}

// : is a token of its own, also right before a number that starts with a dot.
TEST(oplLexerBraceTest, colon) {
    using tt = opl::lexer::token_type;
    opl::lexer lex("{a:.5,'b:c':d.e}");
    lex.scan();
    EXPECT_FALSE(lex.has_error()) << lex.error_message();
    const tt expected[] = {
        tt::_l_brace,
        tt::_identifier, tt::_colon, tt::_number, tt::_comma,
        tt::_string, tt::_colon, tt::_identifier, tt::_dot, tt::_identifier,
        tt::_r_brace,
        tt::_eof,
    };
    ASSERT_EQ(lex.token_count(), sizeof(expected) / sizeof(expected[0]));
    opl::lexer::token t;
    for (size_t i = 0; lex.get_token(t, i); ++i) {
        EXPECT_EQ(t.type, expected[i]) << i;
    }
}

// Returns newline_before of every token in src (including _eof), as a string
// with one '1' or '0' per token.
static std::string newline_flags(const char* src) {
    opl::lexer lex(src);
    lex.scan();
    std::string flags;
    opl::lexer::token t;
    for (size_t i = 0; lex.get_token(t, i); ++i) {
        flags += t.newline_before ? '1' : '0';
    }
    return flags;
}

TEST(oplLexerNewlineTest, first_token) {
    EXPECT_EQ(newline_flags(""), "1");
    EXPECT_EQ(newline_flags("a"), "10");
    EXPECT_EQ(newline_flags("   a"), "10");
}

TEST(oplLexerNewlineTest, line_breaks) {
    EXPECT_EQ(newline_flags("a = 1"), "1000");
    EXPECT_EQ(newline_flags("a\nb c"), "1100");
    EXPECT_EQ(newline_flags("a\r\nb"), "110");
    EXPECT_EQ(newline_flags("a\rb"), "110");
    EXPECT_EQ(newline_flags("a\n\n  \nb"), "110");
    EXPECT_EQ(newline_flags("a\n"), "11");
}

TEST(oplLexerNewlineTest, comments) {
    // The line break that ends a comment still counts.
    EXPECT_EQ(newline_flags("a # comment\nb"), "110");
    EXPECT_EQ(newline_flags("a # comment"), "10");
    // A # inside a string is not a comment.
    EXPECT_EQ(newline_flags("a '#' b"), "1000");
}

TEST(oplLexerNewlineTest, rescan) {
    opl::lexer lex("a b\n");
    lex.scan();
    lex.scan();
    opl::lexer::token t;
    ASSERT_TRUE(lex.get_token(t, 0));
    EXPECT_TRUE(t.newline_before);
    ASSERT_TRUE(lex.get_token(t, 1));
    EXPECT_FALSE(t.newline_before);
}

// ---- Keywords of classes ----

// The token types of the words of src, without the _eof.
static std::vector<opl::lexer::token_type> types_of(const char* src) {
    opl::lexer lex(src);
    lex.scan();
    std::vector<opl::lexer::token_type> types;
    opl::lexer::token t;
    for (size_t i = 0; lex.get_token(t, i); ++i) {
        if (t.type != opl::lexer::token_type::_eof) {
            types.push_back(t.type);
        }
    }
    return types;
}

TEST(oplLexerKeywordTest, the_words_of_classes_are_keywords) {
    using tt = opl::lexer::token_type;
    const std::vector<tt> expected = {
        tt::_null, tt::_class, tt::_extends, tt::_new, tt::_this, tt::_super,
        tt::_static, tt::_public, tt::_protected, tt::_private,
    };
    EXPECT_EQ(types_of("null class extends new this super static public protected private"), expected);
    // They end where the next token starts.
    const std::vector<tt> access = { tt::_public, tt::_colon, tt::_private, tt::_colon, tt::_protected, tt::_colon };
    EXPECT_EQ(types_of("public:private:protected:"), access);
    const std::vector<tt> call = { tt::_new, tt::_identifier, tt::_l_paren, tt::_number, tt::_r_paren, tt::_dot, tt::_identifier };
    EXPECT_EQ(types_of("new Point(1).x"), call);
    const std::vector<tt> super_call = { tt::_super, tt::_dot, tt::_identifier, tt::_l_paren, tt::_r_paren };
    EXPECT_EQ(types_of("super.init()"), super_call);
}

TEST(oplLexerKeywordTest, a_name_that_only_starts_or_ends_with_a_keyword_is_a_name) {
    using tt = opl::lexer::token_type;
    const std::vector<tt> names(8, tt::_identifier);
    EXPECT_EQ(types_of("classes newest this_ _this superb statics publicity nullable"), names);
    EXPECT_EQ(types_of("class_ extends2 _new Super Class NULL This"),
        std::vector<tt>(7, tt::_identifier));
    // The case matters: these are names.
    EXPECT_EQ(types_of("Null"), std::vector<tt>(1, tt::_identifier));
}

TEST_F(oplLexerTest, the_class_sample) {
    ASSERT_NO_FATAL_FAILURE(load("class.opl"));
    L->scan();
    EXPECT_FALSE(L->has_error()) << L->error_message();
    // The sample uses every one of the new keywords at least once.
    std::vector<bool> seen(10, false);
    const opl::lexer::token_type words[] = {
        opl::lexer::token_type::_null, opl::lexer::token_type::_class, opl::lexer::token_type::_extends,
        opl::lexer::token_type::_new, opl::lexer::token_type::_this, opl::lexer::token_type::_super,
        opl::lexer::token_type::_static, opl::lexer::token_type::_public, opl::lexer::token_type::_protected,
        opl::lexer::token_type::_private,
    };
    opl::lexer::token t;
    for (size_t i = 0; L->get_token(t, i); ++i) {
        for (size_t k = 0; k < seen.size(); ++k) {
            if (t.type == words[k]) {
                seen[k] = true;
            }
        }
        EXPECT_NE(t.type, opl::lexer::token_type::unknown) << i;
    }
    for (size_t k = 0; k < seen.size(); ++k) {
        EXPECT_TRUE(seen[k]) << "keyword " << k << " is not used by codes/class.opl";
    }
}

TEST(oplLexerKeywordTest, require_is_a_keyword) {
    using tt = opl::lexer::token_type;
    const std::vector<tt> statement = { tt::_require, tt::_string };
    EXPECT_EQ(types_of("require \"a.opl\""), statement);
    EXPECT_EQ(types_of("required _require Require requires"), std::vector<tt>(4, tt::_identifier));
}
