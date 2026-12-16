
#ifndef _OPL_LEXER_H_
#define _OPL_LEXER_H_

#include "opl.h"

namespace opl {
    class OPL_EXPORT lexer final {
    public:
        enum class token_type {
            unknown,
            _eof,           // *EOF*

            _number,        // 0-9
            _string,        // "something"
            _t_flag,        // true
            _f_flag,        // false
            _identifier,    // name that is not key word

            _if,            // if
            _else,          // else
            _while,         // while
            _continue,      // continue
            _break,         // break
            _function,      // function
            _return,        // return
            _end,           // end

            _add,           // +
            _sub,           // -
            _mul,           // *
            _div,           // /
            _mod,           // %
            _pow,           // **
            _i_div,         // //
            _assign,        // =
            _eq,            // ==
            _ne,            // !=
            _lt,            // <
            _le,            // <=
            _gt,            // >
            _ge,            // >=
            _s_add,         // +=
            _s_sub,         // -=
            _s_mul,         // *=
            _s_div,         // /=
            _s_mod,         // %=
            _s_pow,         // **=
            _s_i_div,       // //=

            _and,           // &&
            _or,            // ||
            _not,           // !
            _s_and,         // &&=
            _s_or,          // ||=

            _b_and,         // &
            _b_or,          // |
            _b_xor,         // ^
            _b_not,         // ~
            _s_b_and,       // &=
            _s_b_or,        // |=
            _s_b_xor,       // ^=

            _l_shift,       // <<
            _r_shift,       // >>
            _s_l_shift,     // <<=
            _s_r_shift,     // >>=

            _l_paren,       // (
            _r_paren,       // )
            _l_backet,      // [
            _r_backet,      // ]
            _comma,         // ,
            _dot,           // .
        };
        struct token {
            token_type type;
            size_t pos;
            size_t len;
        };
    public:
        explicit lexer(const char* _src);
        virtual ~lexer();
        lexer(const lexer&) = delete;
        lexer& operator=(const lexer&) = delete;
        size_t source_size() const;
        const char* source_data() const;
        void scan();
        size_t token_count() const;
        bool get_token(token& out, size_t index) const;
        bool has_error() const;
        const char* error_message() const;
        size_t error_position() const;
    private:
        class _lexer* impl;
    };
}

#endif
