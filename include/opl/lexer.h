/**
 * @file lexer.h
 * @brief Lexer interface for the opl language.
 */

#ifndef _OPL_LEXER_H_
#define _OPL_LEXER_H_

#include "opl.h"

namespace opl {
    /**
     * @brief Lexer: splits opl source code into a sequence of tokens.
     *
     * The object owns a copy of the source. A token does not store its text,
     * only its type and its position and length in the source; slice
     * source_data() to get the text.
     *
     * Implementation details are hidden behind a pimpl (the impl pointer), so
     * STL members such as string / vector are not part of the class layout
     * exposed by the shared library. The object is non-copyable.
     *
     * Typical usage:
     * @code
     *   opl::lexer lex("a = 1 + 2");
     *   lex.scan();
     *   if (lex.has_error()) {
     *       // see lex.error_message() / lex.error_position()
     *   }
     *   opl::lexer::token t;
     *   for (size_t i = 0; lex.get_token(t, i); ++i) {
     *       std::string text(lex.source_data() + t.pos, t.len);
     *   }
     * @endcode
     */
    class OPL_EXPORT lexer final {
    public:
        /**
         * @brief Token types.
         *
         * Naming: the _s_ prefix marks a compound assignment operator
         * (e.g. _s_add is +=), _b_ marks a bitwise operator, and
         * _l_ / _r_ stand for left / right.
         */
        enum class token_type {
            unknown,        // unrecognized character; an error is recorded as well
            _eof,           // *EOF*  end of source; scan() always appends one

            // ---- Literals and identifiers ----
            _number,        // 0-9    integer, decimal (3.14, .5, 1.) or scientific (1e-3)
            _string,        // "..."  double or single quoted; the token includes the quotes
            _t_flag,        // true   boolean true
            _f_flag,        // false  boolean false
            _null,          // null   the null value
            _identifier,    // starts with a letter or underscore and is not a keyword

            // ---- Keywords ----
            _if,            // if        conditional
            _else,          // else      alternative branch of a conditional
            _while,         // while     loop
            _continue,      // continue  skip to the next iteration
            _break,         // break     leave the loop
            _for,           // for       loop over the items of a list, dict or string
            _in,            // in        names what a for loop goes over
            _function,      // function  function definition
            _return,        // return    return from a function
            _end,           // end       end of a block
            _class,         // class     class definition
            _extends,       // extends   names the base class in a class header
            _new,           // new       creates an instance of a class
            _this,          // this      the instance a method was called on
            _super,         // super     calls a method of the base class, inside a method
            _static,        // static    a method or field that belongs to the class itself
            _public,        // public    access specifier in a class body
            _protected,     // protected access specifier in a class body
            _private,       // private   access specifier in a class body
            _require,       // require   runs another source file, at the top level of a file

            // ---- Arithmetic, comparison and assignment operators ----
            _add,           // +    addition
            _sub,           // -    subtraction / negation (not distinguished here)
            _mul,           // *    multiplication
            _div,           // /    division
            _mod,           // %    modulo
            _pow,           // **   power
            _i_div,         // //   integer division
            _assign,        // =    assignment
            _eq,            // ==   equal
            _ne,            // !=   not equal
            _lt,            // <    less than
            _le,            // <=   less than or equal
            _gt,            // >    greater than
            _ge,            // >=   greater than or equal
            _s_add,         // +=   add and assign
            _s_sub,         // -=   subtract and assign
            _s_mul,         // *=   multiply and assign
            _s_div,         // /=   divide and assign
            _s_mod,         // %=   modulo and assign
            _s_pow,         // **=  power and assign
            _s_i_div,       // //=  integer divide and assign

            // ---- Logical operators ----
            _and,           // &&   logical and
            _or,            // ||   logical or
            _not,           // !    logical not
            _s_and,         // &&=  logical and, then assign
            _s_or,          // ||=  logical or, then assign

            // ---- Bitwise operators ----
            _b_and,         // &    bitwise and
            _b_or,          // |    bitwise or
            _b_xor,         // ^    bitwise xor
            _b_not,         // ~    bitwise not
            _s_b_and,       // &=   bitwise and, then assign
            _s_b_or,        // |=   bitwise or, then assign
            _s_b_xor,       // ^=   bitwise xor, then assign

            // ---- Shift operators ----
            _l_shift,       // <<   left shift
            _r_shift,       // >>   right shift
            _s_l_shift,     // <<=  left shift and assign
            _s_r_shift,     // >>=  right shift and assign

            // ---- Brackets and punctuation ----
            _l_paren,       // (    left parenthesis
            _r_paren,       // )    right parenthesis
            _l_backet,      // [    left square bracket
            _r_backet,      // ]    right square bracket
            _l_brace,       // {    left curly brace
            _r_brace,       // }    right curly brace
            _comma,         // ,    comma
            _colon,         // :    colon, between a dictionary key and its value
            _dot,           // .    dot (member access)
        };
        /**
         * @brief A token: its type, the byte range [pos, pos + len) it
         *        occupies in the source, and whether it starts a new line.
         *
         * Line breaks do not produce tokens of their own. The parser uses
         * newline_before to find where a statement ends.
         */
        struct token {
            token_type type;    // token type
            size_t pos;         // starting byte offset, 0-based
            size_t len;         // length in bytes; 0 for _eof
            bool newline_before; // a line break precedes it; always true for the first token
        };
    public:
        /**
         * @brief Constructs a lexer. No scanning happens until scan() is called.
         * @param _src Null-terminated source code, copied into the object.
         *             nullptr is treated as an empty string.
         */
        explicit lexer(const char* _src);
        virtual ~lexer();
        lexer(const lexer&) = delete;
        lexer& operator=(const lexer&) = delete;
        /** @brief Size of the source in bytes, excluding the terminating '\0'. */
        size_t source_size() const;
        /**
         * @brief The stored source code, null-terminated.
         * @return Pointer to the internal buffer, valid until this object is destroyed.
         */
        const char* source_data() const;
        /**
         * @brief Tokenizes the whole source.
         *
         * May be called repeatedly; each call first clears the tokens and the
         * error from the previous one. An error does not stop the scan, which
         * continues to the end of the source, but only the first error is kept.
         * The last token is always _eof.
         */
        void scan();
        /** @brief Number of tokens including the final _eof; 0 before scan() is called. */
        size_t token_count() const;
        /**
         * @brief Reads the token at the given index.
         * @param out   Receives the token on success; left unchanged on failure.
         * @param index Token index, 0-based.
         * @return true if the index is valid, false if it is out of range.
         */
        bool get_token(token& out, size_t index) const;
        /** @brief Whether the most recent scan() hit a lexical error. */
        bool has_error() const;
        /**
         * @brief Description of the first lexical error, or an empty string if none.
         * @return Pointer to an internal string. Do not use it after another
         *         scan() or after the object is destroyed.
         */
        const char* error_message() const;
        /**
         * @brief Byte offset of the first lexical error in the source.
         *
         * Returns 0 when there is no error, which is indistinguishable from an
         * error at the very start, so check has_error() first.
         */
        size_t error_position() const;
    private:
        class _lexer* impl;     // pimpl: the actual state is defined in lexer.cpp
    };
}

#endif
