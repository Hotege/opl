
#include <opl/lexer.h>

#include <string>
#include <vector>
#include <unordered_map>
#include <cctype>
#include <cstring>

namespace opl {
    class _lexer {
    public:
        std::string source;
        std::vector<lexer::token> tokens;
        size_t pos = 0;
        std::string error;
        size_t error_pos = 0;
    public:
        explicit _lexer(const char* src) : source(src ? src : "") {
        }
    };
    namespace tools {
        using ltt = lexer::token_type;
        static bool check_space(char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        }
        static bool check_alpha(char ch) {
            return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_';
        }
        static bool check_digit(char ch) {
            return std::isdigit(static_cast<unsigned char>(ch)) != 0;
        }
        static bool check_alnum(char ch) {
            return check_alpha(ch) || check_digit(ch);
        }
        static void set_error(_lexer* lex, const char* message, size_t pos) {
            if (!lex->error.empty()) {
                return;
            }
            lex->error = message;
            lex->error_pos = pos;
        }
        static void push(_lexer* lex, ltt type, size_t start) {
            lex->tokens.push_back({ type, start, lex->pos - start });
        }
        static const std::unordered_map<std::string, ltt>
        KEYWORDS = {
            { "true",     ltt::_t_flag },
            { "false",    ltt::_f_flag },

            { "if",       ltt::_if },
            { "else",     ltt::_else },
            { "while",    ltt::_while },
            { "continue", ltt::_continue },
            { "break",    ltt::_break },
            { "function", ltt::_function },
            { "return",   ltt::_return },
            { "end",      ltt::_end },
        };
        static void scan_identifier(_lexer* lex) {
            size_t start = lex->pos;
            while (lex->pos < lex->source.size() &&
                check_alnum(lex->source[lex->pos])) {
                lex->pos++;
            }
            std::string word = lex->source.substr(start, lex->pos - start);
            auto it = KEYWORDS.find(word);
            push(lex, it != KEYWORDS.end() ? it->second : ltt::_identifier, start);
        }
        static void scan_number(_lexer* lex) {
            size_t start = lex->pos;
            const size_t N = lex->source.size();
            while (lex->pos < N &&
                check_digit(lex->source[lex->pos])) {
                lex->pos++;
            }
            if (lex->pos < N &&
                lex->source[lex->pos] == '.') {
                lex->pos++;
                while (lex->pos < N &&
                    check_digit(lex->source[lex->pos])) {
                    lex->pos++;
                }
            }
            if (lex->pos < N &&
                (lex->source[lex->pos] == 'e' ||
                 lex->source[lex->pos] == 'E')) {
                size_t exponent_pos = lex->pos++;
                if (lex->pos < N &&
                    (lex->source[lex->pos] == '+' ||
                     lex->source[lex->pos] == '-')) {
                    lex->pos++;
                }
                size_t digit_start = lex->pos;
                while (lex->pos < N &&
                    check_digit(lex->source[lex->pos])) {
                    lex->pos++;
                }
                if (digit_start == lex->pos) {
                    set_error(lex, "Invalid number exponent", exponent_pos);
                }
            }
            push(lex, ltt::_number, start);
        }
        static void scan_string(_lexer* lex) {
            size_t start = lex->pos;
            const size_t N = lex->source.size();
            char quote = lex->source[lex->pos];
            lex->pos++;
            bool closed = false;
            while (lex->pos < N) {
                char ch = lex->source[lex->pos];
                if (ch == '\n' || ch == '\r') {
                    break;
                }
                lex->pos++;
                if (ch == '\\') {
                    if (lex->pos >= N) {
                        break;
                    }
                    if (lex->source[lex->pos] == '\n' ||
                        lex->source[lex->pos] == '\r') {
                        break;
                    }
                    lex->pos++;
                    continue;
                }
                if (ch == quote) {
                    closed = true;
                    break;
                }
            }
            if (!closed) {
                set_error(lex, "Unterminated string", start);
            }
            push(lex, ltt::_string, start);
        }
        static void scan_operator(_lexer* lex) {
            const size_t N = lex->source.size();
            size_t start = lex->pos;
            char ch = lex->source[lex->pos];
            char next = lex->pos + 1 < N ? lex->source[lex->pos + 1] : '\0';
            lex->pos++;
            switch (ch) {
            case '+':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_add, start);
                } else {
                    push(lex, ltt::_add, start);
                }
                break;
            case '-':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_sub, start);
                } else {
                    push(lex, ltt::_sub, start);
                }
                break;
            case '*':
                if (next == '*') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_pow, start);
                    } else {
                        push(lex, ltt::_pow, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_mul, start);
                } else {
                    push(lex, ltt::_mul, start);
                }
                break;
            case '/':
                if (next == '/') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_i_div, start);
                    } else {
                        push(lex, ltt::_i_div, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_div, start);
                } else {
                    push(lex, ltt::_div, start);
                }
                break;
            case '%':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_mod, start);
                } else {
                    push(lex, ltt::_mod, start);
                }
                break;
            case '=':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_eq, start);
                } else {
                    push(lex, ltt::_assign, start);
                }
                break;
            case '!':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_ne, start);
                } else {
                    push(lex, ltt::_not, start);
                }
                break;
            case '<':
                if (next == '<') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_l_shift, start);
                    } else {
                        push(lex, ltt::_l_shift, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_le, start);
                } else {
                    push(lex, ltt::_lt, start);
                }
                break;

            case '>':
                if (next == '>') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_r_shift, start);
                    } else {
                        push(lex, ltt::_r_shift, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_ge, start);
                } else {
                    push(lex, ltt::_gt, start);
                }
                break;
            case '&':
                if (next == '&') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_and, start);
                    } else {
                        push(lex, ltt::_and, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_b_and, start);
                } else {
                    push(lex, ltt::_b_and, start);
                }
                break;

            case '|':
                if (next == '|') {
                    lex->pos++;
                    if (lex->pos < N && lex->source[lex->pos] == '=') {
                        lex->pos++;
                        push(lex, ltt::_s_or, start);
                    } else {
                        push(lex, ltt::_or, start);
                    }
                } else if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_b_or, start);
                } else {
                    push(lex, ltt::_b_or, start);
                }
                break;

            case '^':
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_b_xor, start);
                } else {
                    push(lex, ltt::_b_xor, start);
                }
                break;
            case '~':
                push(lex, ltt::_b_not, start);
                break;
            case '(':
                push(lex, ltt::_l_paren, start);
                break;
            case ')':
                push(lex, ltt::_r_paren, start);
                break;
            case '[':
                push(lex, ltt::_l_backet, start);
                break;
            case ']':
                push(lex, ltt::_r_backet, start);
                break;
            case ',':
                push(lex, ltt::_comma, start);
                break;
            case '.':
                push(lex, ltt::_dot, start);
                break;
            default:
                push(lex, ltt::unknown, start);
                set_error(lex, "Unexpected character", start);
                break;
            }
        }
    }
    lexer::lexer(const char* src) : impl(new _lexer(src)) {
    }
    lexer::~lexer() {
        delete impl;
    }
    size_t lexer::source_size() const {
        return impl->source.size();
    }
    const char* lexer::source_data() const {
        return impl->source.c_str();
    }
    void lexer::scan() {
        using namespace tools;
        impl->tokens.clear();
        impl->pos = 0;
        impl->error.clear();
        impl->error_pos = 0;
        const size_t N = impl->source.size();
        while (impl->pos < N) {
            char ch = impl->source[impl->pos];
            if (check_space(ch)) {
                impl->pos++;
                continue;
            }
            if (check_alpha(ch)) {
                scan_identifier(impl);
                continue;
            }
            if (check_digit(ch) ||
                (ch == '.' &&
                 impl->pos + 1 < N &&
                 check_digit(impl->source[impl->pos + 1]))) {
                scan_number(impl);
                continue;
            }
            if (ch == '"' || ch == '\'') {
                scan_string(impl);
                continue;
            }
            scan_operator(impl);
        }
        impl->tokens.push_back({ token_type::_eof, N, 0 });
    }
    size_t lexer::token_count() const {
        return impl->tokens.size();
    }
    bool lexer::get_token(token& out, size_t index) const {
        if (index >= impl->tokens.size()) {
            return false;
        }
        out = impl->tokens[index];
        return true;
    }
    bool lexer::has_error() const {
        return !impl->error.empty();
    }
    const char* lexer::error_message() const {
        return impl->error.c_str();
    }
    size_t lexer::error_position() const {
        return impl->error_pos;
    }
}
