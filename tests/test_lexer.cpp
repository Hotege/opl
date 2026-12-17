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

// A fuller sample: conditionals, loops, a function, the various operators and
// compound assignments, member access, subscripting and # comments (including
// a # inside a string, which does not start a comment).
TEST_F(oplLexerTest, assign_full) {
    ASSERT_NO_FATAL_FAILURE(load("assign_full.opl"));
    // Size with LF line endings; load() normalizes CRLF to LF.
    EXPECT_EQ(L->source_size(), 857);
    L->scan();
    EXPECT_FALSE(L->has_error()) << L->error_message();
    // Total token count, including the trailing _eof. Comments produce no tokens.
    EXPECT_EQ(L->token_count(), 217);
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
