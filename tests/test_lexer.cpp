
#include <gtest/gtest.h>
#include <opl/lexer.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

class oplLexerTest : public testing::Test {
protected:
    std::shared_ptr<opl::lexer> L = nullptr;
protected:
    void load(const std::string& filename) {
        namespace fs = std::filesystem;
        fs::path P(CODES);
        P = P / filename;
        ASSERT_TRUE(fs::exists(P));
        std::ifstream file(P, std::ios::binary);
        file.seekg(0, std::ios::end);
        const auto size = file.tellg();
        file.seekg(0, std::ios::beg);
        ASSERT_GT(size, 0);
        std::vector<char> buffer((size_t)size + 1, 0);
        file.read(buffer.data(), buffer.size());
        L = std::make_shared<opl::lexer>(buffer.data());
        ASSERT_TRUE(L);
    }
};

TEST_F(oplLexerTest, assign) {
    load("assign.opl");
    EXPECT_EQ(L->source_size(), 56);
    L->scan();
    EXPECT_EQ(L->token_count(), 16);
}

TEST_F(oplLexerTest, assign_full) {
    load("assign_full.opl");
    EXPECT_EQ(L->source_size(), 676);
    L->scan();
    EXPECT_EQ(L->token_count(), 217);
}
