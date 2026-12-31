/**
 * @file lexer.cpp
 * @brief Lexer implementation.
 *
 * A hand-written single-pass scanner. lexer::scan() dispatches on the current
 * character:
 *
 *   whitespace                -> skipped, no token produced; a line break sets
 *                                newline_before on the next token
 *   #                         -> skip_comment()     single-line comment, no token produced
 *   letter or _              -> scan_identifier()  identifier or keyword
 *   digit, or . then a digit  -> scan_number()      numeric literal
 *   " or '                    -> scan_string()      string literal
 *   anything else             -> scan_operator()    operators, brackets, punctuation
 *
 * The four scan_xxx() functions share one contract:
 *   - on entry, pos points at the first character of the token
 *   - on return, pos points at the first character after the token
 *   - exactly one token is produced, even if an error was found
 */

#include <opl/lexer.h>

#include <string>
#include <vector>
#include <unordered_map>
#include <cctype>
#include <cstring>

namespace opl {
    // Internal state of the lexer (the pimpl implementation class).
    class _lexer {
    public:
        std::string source;                 // copy of the source code
        std::vector<lexer::token> tokens;   // tokens produced by the scan
        size_t pos = 0;                     // current scan position (byte offset)
        bool newline = true;                // a line break was seen since the last token
        std::string error;                  // first error message; empty means no error
        size_t error_pos = 0;               // byte offset of the first error
    public:
        // A null src becomes empty source; std::string cannot be built from nullptr.
        explicit _lexer(const char* src) : source(src ? src : "") {
        }
    };
    namespace tools {
        using ltt = lexer::token_type;
        // Character classification. The <cctype> functions require a value
        // representable as unsigned char, and char may be signed (non-ASCII
        // bytes would be negative), hence the casts.
        static bool check_space(char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        }
        // Valid as the first character of an identifier: letter or underscore.
        static bool check_alpha(char ch) {
            return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_';
        }
        static bool check_digit(char ch) {
            return std::isdigit(static_cast<unsigned char>(ch)) != 0;
        }
        // Valid inside an identifier: letter, underscore or digit.
        static bool check_alnum(char ch) {
            return check_alpha(ch) || check_digit(ch);
        }
        // Records an error. Only the first one is kept, since later errors
        // are often just a consequence of it.
        static void set_error(_lexer* lex, const char* message, size_t pos) {
            if (!lex->error.empty()) {
                return;
            }
            lex->error = message;
            lex->error_pos = pos;
        }
        // Appends a token covering [start, lex->pos). The length is computed
        // from pos, so call this only after pos has moved past the whole token.
        static void push(_lexer* lex, ltt type, size_t start) {
            lex->tokens.push_back({ type, start, lex->pos - start, lex->newline });
            lex->newline = false;
        }
        // Keyword table (case sensitive). Any word not listed here is a plain identifier.
        static const std::unordered_map<std::string, ltt>
        KEYWORDS = {
            { "true",     ltt::_t_flag },
            { "false",    ltt::_f_flag },
            { "null",     ltt::_null },

            { "if",       ltt::_if },
            { "else",     ltt::_else },
            { "while",    ltt::_while },
            { "continue", ltt::_continue },
            { "break",    ltt::_break },
            { "for",      ltt::_for },
            { "in",       ltt::_in },
            { "function", ltt::_function },
            { "return",   ltt::_return },
            { "end",      ltt::_end },
            { "class",    ltt::_class },
            { "extends",  ltt::_extends },
            { "new",      ltt::_new },
            { "this",     ltt::_this },
            { "super",    ltt::_super },
            { "static",   ltt::_static },
            { "public",   ltt::_public },
            { "protected", ltt::_protected },
            { "private",  ltt::_private },
            { "require",  ltt::_require },
        };
        // Skips a single-line comment: from # up to, but not including, the
        // line break. Produces no token.
        static void skip_comment(_lexer* lex) {
            const size_t N = lex->source.size();
            while (lex->pos < N &&
                lex->source[lex->pos] != '\n' &&
                lex->source[lex->pos] != '\r') {
                lex->pos++;
            }
        }
        // Scans an identifier or keyword: [A-Za-z_][A-Za-z0-9_]*
        static void scan_identifier(_lexer* lex) {
            size_t start = lex->pos;
            // Read the longest whole word before the table lookup, so that
            // iffy and end_1 are not mistaken for if and end.
            while (lex->pos < lex->source.size() &&
                check_alnum(lex->source[lex->pos])) {
                lex->pos++;
            }
            std::string word = lex->source.substr(start, lex->pos - start);
            auto it = KEYWORDS.find(word);
            push(lex, it != KEYWORDS.end() ? it->second : ltt::_identifier, start);
        }
        // Scans a numeric literal, which has three parts:
        //   integer part   digits              may be empty, as in .5
        //   fraction       . digits            optional; may have no digits, as in 1.
        //   exponent       (e|E) [+|-] digits  optional; needs a digit once e/E appears
        //
        // Whether a name starts at pos, as in 1.to_s(). An exponent does not count:
        // 1.e5 is one number.
        static bool starts_name(const _lexer* lex, size_t pos) {
            const size_t N = lex->source.size();
            if (pos >= N) {
                return false;
            }
            const char ch = lex->source[pos];
            if ((ch == 'e' || ch == 'E') && pos + 1 < N) {
                const char next = lex->source[pos + 1];
                if (next == '+' || next == '-' || check_digit(next)) {
                    return false;
                }
            }
            return ch == '_' || std::isalpha(static_cast<unsigned char>(ch)) != 0;
        }
        // A leading sign is not part of the number: -1 is _sub followed by _number.
        // The character after the number is not checked: 123abc splits into
        // 123 and abc, with no error.
        static void scan_number(_lexer* lex) {
            size_t start = lex->pos;
            const size_t N = lex->source.size();
            // Integer part.
            while (lex->pos < N &&
                check_digit(lex->source[lex->pos])) {
                lex->pos++;
            }
            // Fractional part.
            if (lex->pos < N &&
                lex->source[lex->pos] == '.' &&
                !starts_name(lex, lex->pos + 1)) {
                lex->pos++;
                while (lex->pos < N &&
                    check_digit(lex->source[lex->pos])) {
                    lex->pos++;
                }
            }
            // Exponent part.
            if (lex->pos < N &&
                (lex->source[lex->pos] == 'e' ||
                 lex->source[lex->pos] == 'E')) {
                // Remember where e/E is for error reporting, and step over it.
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
                // pos did not move: no digit follows e/E (and the sign), e.g. 1e, 1e+
                if (digit_start == lex->pos) {
                    set_error(lex, "Invalid number exponent", exponent_pos);
                }
            }
            // A token is produced even for a bad exponent, so scanning can go on.
            push(lex, ltt::_number, start);
        }
        // Scans a string literal. Double and single quotes are supported, the
        // string must be closed by the same kind of quote, and it cannot span
        // lines. Only finds the boundaries; escape sequences are not decoded.
        static void scan_string(_lexer* lex) {
            size_t start = lex->pos;
            const size_t N = lex->source.size();
            // Remember the opening quote, so the ' in "it's" does not end the string.
            char quote = lex->source[lex->pos];
            lex->pos++;
            bool closed = false;
            while (lex->pos < N) {
                char ch = lex->source[lex->pos];
                // Newline before the closing quote: stop, leaving it out of the token.
                if (ch == '\n' || ch == '\r') {
                    break;
                }
                lex->pos++;
                if (ch == '\\') {
                    // Backslash at the end of the source: nothing to escape.
                    if (lex->pos >= N) {
                        break;
                    }
                    // Line continuation with a backslash is not supported.
                    if (lex->source[lex->pos] == '\n' ||
                        lex->source[lex->pos] == '\r') {
                        break;
                    }
                    // Skip the escaped character too, so \" and \' do not close the string.
                    lex->pos++;
                    continue;
                }
                if (ch == quote) {
                    closed = true;
                    break;
                }
            }
            if (!closed) {
                // Point the error at the opening quote, to show which string is unclosed.
                set_error(lex, "Unterminated string", start);
            }
            push(lex, ltt::_string, start);
        }
        // Scans operators, brackets and punctuation, using longest match:
        // for *, try **= first, then ** or *=, and only then * alone.
        static void scan_operator(_lexer* lex) {
            const size_t N = lex->source.size();
            size_t start = lex->pos;
            char ch = lex->source[lex->pos];
            // One character of lookahead. At the end of the source it is '\0',
            // which matches none of the comparisons below.
            char next = lex->pos + 1 < N ? lex->source[lex->pos + 1] : '\0';
            // Consume the first character; 2- and 3-character operators
            // advance further in their own branches.
            lex->pos++;
            switch (ch) {
            case '+': // + or +=
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_add, start);
                } else {
                    push(lex, ltt::_add, start);
                }
                break;
            case '-': // - or -=
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_sub, start);
                } else {
                    push(lex, ltt::_sub, start);
                }
                break;
            case '*': // *, *=, **, **=
                if (next == '*') {
                    lex->pos++;
                    // Got **; check whether the third character is =.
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
            case '/': // /, /=, //, //= (// is integer division, not a comment)
                if (next == '/') {
                    lex->pos++;
                    // Got //; check whether the third character is =.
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
            case '%': // % or %=
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_mod, start);
                } else {
                    push(lex, ltt::_mod, start);
                }
                break;
            case '=': // = or ==
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_eq, start);
                } else {
                    push(lex, ltt::_assign, start);
                }
                break;
            case '!': // ! or !=
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_ne, start);
                } else {
                    push(lex, ltt::_not, start);
                }
                break;
            case '<': // <, <=, <<, <<=
                if (next == '<') {
                    lex->pos++;
                    // Got <<; check whether the third character is =.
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

            case '>': // >, >=, >>, >>=
                if (next == '>') {
                    lex->pos++;
                    // Got >>; check whether the third character is =.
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
            case '&': // &, &=, &&, &&=
                if (next == '&') {
                    lex->pos++;
                    // Got &&; check whether the third character is =.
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

            case '|': // |, |=, ||, ||=
                if (next == '|') {
                    lex->pos++;
                    // Got ||; check whether the third character is =.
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

            case '^': // ^ or ^=
                if (next == '=') {
                    lex->pos++;
                    push(lex, ltt::_s_b_xor, start);
                } else {
                    push(lex, ltt::_b_xor, start);
                }
                break;
            // The rest are single-character tokens and need no lookahead.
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
            case '{':
                push(lex, ltt::_l_brace, start);
                break;
            case '}':
                push(lex, ltt::_r_brace, start);
                break;
            case ',':
                push(lex, ltt::_comma, start);
                break;
            case ':':
                push(lex, ltt::_colon, start);
                break;
            case '.': // never followed by a digit here: scan() sends .5 to scan_number
                push(lex, ltt::_dot, start);
                break;
            default:
                // Unrecognized: emit a one-byte unknown token, record an error, keep going.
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
        // Reset all scan state, so scan() can be called more than once.
        impl->tokens.clear();
        impl->pos = 0;
        impl->newline = true;
        impl->error.clear();
        impl->error_pos = 0;
        const size_t N = impl->source.size();
        // Main loop: dispatch on the current character; the sub-scanners advance pos.
        while (impl->pos < N) {
            char ch = impl->source[impl->pos];
            if (check_space(ch)) {
                if (ch == '\n' || ch == '\r') {
                    impl->newline = true;
                }
                impl->pos++;
                continue;
            }
            if (ch == '#') {
                skip_comment(impl);
                continue;
            }
            if (check_alpha(ch)) {
                scan_identifier(impl);
                continue;
            }
            // A number may start with . (e.g. .8964), so look one character
            // ahead to tell it apart from member access. This check must come
            // before scan_operator, which would otherwise take the . as _dot.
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
        // Append a zero-length _eof so the parser can detect the end of input.
        impl->tokens.push_back({ token_type::_eof, N, 0, impl->newline });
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
