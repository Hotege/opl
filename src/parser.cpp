/**
 * @file parser.cpp
 * @brief Parser implementation.
 *
 * Statements are parsed by recursive descent: the first token selects the
 * parse_xxx() function. Expressions are parsed by precedence climbing (a Pratt
 * parser) in parse_expr(), driven by the table in tools::binding_power().
 *
 * Every parse_xxx() function returns the id of the node it built. On a syntax
 * error it throws tools::parse_error, which is caught in _parser::run(), so
 * the exception never leaves the library.
 */

#include <opl/parser.h>

#include <initializer_list>
#include <string>
#include <vector>

namespace opl {
    namespace tools {
        using ptt = lexer::token_type;

        // Maximum nesting of blocks and subexpressions. Recursive descent uses
        // the call stack, so deeper input is rejected instead of overflowing it.
        constexpr size_t MAX_NESTING = 256;

        struct parse_error {
            const char* message;    // static string
            size_t pos;             // byte offset in the source
        };

        // How strongly a binary operator holds its operands. right > left makes
        // the operator left associative, right < left makes it right associative.
        struct binding {
            int left;
            int right;
        };
        static binding binding_power(ptt type) {
            switch (type) {
            case ptt::_or:      return { 1, 2 };
            case ptt::_and:     return { 3, 4 };
            case ptt::_eq:
            case ptt::_ne:      return { 5, 6 };
            case ptt::_lt:
            case ptt::_le:
            case ptt::_gt:
            case ptt::_ge:      return { 7, 8 };
            case ptt::_b_or:    return { 9, 10 };
            case ptt::_b_xor:   return { 11, 12 };
            case ptt::_b_and:   return { 13, 14 };
            case ptt::_l_shift:
            case ptt::_r_shift: return { 15, 16 };
            case ptt::_add:
            case ptt::_sub:     return { 17, 18 };
            case ptt::_mul:
            case ptt::_div:
            case ptt::_i_div:
            case ptt::_mod:     return { 19, 20 };
            case ptt::_pow:     return { 24, 23 };
            default:            return { 0, 0 };    // not a binary operator
            }
        }
        // Binding power of the operand of - ! ~. It lies between * and **, so
        // -a * b is (-a) * b while -a ** b is -(a ** b).
        constexpr int UNARY_BINDING = 21;

        static bool is_comparison(ptt type) {
            switch (type) {
            case ptt::_eq:
            case ptt::_ne:
            case ptt::_lt:
            case ptt::_le:
            case ptt::_gt:
            case ptt::_ge:
                return true;
            default:
                return false;
            }
        }
        static bool is_assignment(ptt type) {
            switch (type) {
            case ptt::_assign:
            case ptt::_s_add:
            case ptt::_s_sub:
            case ptt::_s_mul:
            case ptt::_s_div:
            case ptt::_s_mod:
            case ptt::_s_pow:
            case ptt::_s_i_div:
            case ptt::_s_and:
            case ptt::_s_or:
            case ptt::_s_b_and:
            case ptt::_s_b_or:
            case ptt::_s_b_xor:
            case ptt::_s_l_shift:
            case ptt::_s_r_shift:
                return true;
            default:
                return false;
            }
        }
    }

    // A node as stored by the parser.
    struct _node {
        parser::node_type type;
        size_t token;
        std::vector<size_t> children;
    };

    // Internal state and logic of the parser (the pimpl implementation class).
    class _parser {
    private:
        using tt = lexer::token_type;
        using nt = parser::node_type;

        const lexer& lex;
        std::vector<lexer::token> tokens;   // copy of the lexer's tokens
        size_t cur = 0;                     // index of the current token
        size_t group_depth = 0;             // number of (, [ and { we are inside of
        size_t loop_depth = 0;              // number of loops we are inside of, in this function
        bool in_function = false;           // whether we are inside a function body
        bool this_ok = false;               // whether 'this' is allowed: in a method, or a function inside one
        bool super_ok = false;              // whether 'super' is allowed: the same, in a class with a base
        size_t nesting = 0;                 // current recursion depth, see MAX_NESTING
        size_t block_depth = 0;             // number of blocks we are inside of; 1 is the outermost
    public:
        std::vector<_node> nodes;           // the tree; the root has id 0
        std::string error;                  // error message; empty means no error
        size_t error_pos = 0;               // byte offset of the error
    public:
        explicit _parser(const lexer& _lex) : lex(_lex) {
        }
        bool run() {
            tokens.clear();
            nodes.clear();
            error.clear();
            error_pos = 0;
            cur = 0;
            group_depth = 0;
            loop_depth = 0;
            in_function = false;
            this_ok = false;
            super_ok = false;
            nesting = 0;
            block_depth = 0;
            if (lex.token_count() == 0) {
                error = "The lexer has not been scanned";
                return false;
            }
            if (lex.has_error()) {
                error = lex.error_message();
                error_pos = lex.error_position();
                return false;
            }
            tokens.reserve(lex.token_count());
            lexer::token t;
            for (size_t i = 0; lex.get_token(t, i); ++i) {
                tokens.push_back(t);
            }
            try {
                parse_block();
                // A block also stops at end and else, which nobody owns here.
                if (at(tt::_end)) {
                    fail("'end' without a matching 'if', 'while', 'function' or 'class'");
                }
                if (at(tt::_else)) {
                    fail("'else' without a matching 'if'");
                }
            } catch (const tools::parse_error& e) {
                nodes.clear();
                error = e.message;
                error_pos = e.pos;
                return false;
            }
            return true;
        }
    private:
        // Counts one level of recursion for as long as it is alive.
        class nesting_guard {
            _parser& p;
        public:
            explicit nesting_guard(_parser& _p) : p(_p) {
                if (p.nesting >= tools::MAX_NESTING) {
                    p.fail("Nesting is too deep");
                }
                p.nesting++;
            }
            ~nesting_guard() {
                p.nesting--;
            }
            nesting_guard(const nesting_guard&) = delete;
            nesting_guard& operator=(const nesting_guard&) = delete;
        };

        // ---- Token helpers ----
        const lexer::token& peek() const {
            return tokens[cur];
        }
        bool at(tt type) const {
            return peek().type == type;
        }
        // Consumes the current token and returns its index. Never moves past _eof.
        size_t advance() {
            size_t index = cur;
            if (!at(tt::_eof)) {
                cur++;
            }
            return index;
        }
        bool match(tt type) {
            if (!at(type)) {
                return false;
            }
            advance();
            return true;
        }
        size_t expect(tt type, const char* message) {
            if (!at(type)) {
                fail(message);
            }
            return advance();
        }
        // Whether the current token may continue the expression before it.
        bool same_line() const {
            return group_depth > 0 || !peek().newline_before;
        }
        // Whether a statement can end right before the current token: at a
        // line break, or at a token that closes the block.
        bool at_statement_end() const {
            return peek().newline_before ||
                at(tt::_end) || at(tt::_else) || at(tt::_eof);
        }
        [[noreturn]] void fail_at(const char* message, size_t token) const {
            throw tools::parse_error{ message, tokens[token].pos };
        }
        [[noreturn]] void fail(const char* message) const {
            fail_at(message, cur);
        }

        // ---- Tree helpers ----
        // Nodes are referred to by id, never by reference or pointer: building
        // a child may reallocate the vector.
        size_t make(nt type, size_t token, std::initializer_list<size_t> children = {}) {
            nodes.push_back({ type, token, children });
            return nodes.size() - 1;
        }
        void add(size_t parent, size_t child) {
            nodes[parent].children.push_back(child);
        }

        // ---- Statements ----
        size_t parse_block() {
            nesting_guard guard(*this);
            size_t block = make(nt::_block, cur);
            block_depth++;
            bool returned = false;  // whether the previous statement was a return
            while (!at(tt::_end) && !at(tt::_else) && !at(tt::_eof)) {
                if (!peek().newline_before) {
                    // The previous statement (or block header) is complete, but
                    // something else follows it on the same line.
                    if (at(tt::_r_paren)) {
                        fail("Unmatched ')'");
                    }
                    if (at(tt::_r_backet)) {
                        fail("Unmatched ']'");
                    }
                    if (at(tt::_r_brace)) {
                        fail("Unmatched '}'");
                    }
                    if (at(tt::_colon)) {
                        fail("':' can only be used in a dictionary");
                    }
                    if (tools::is_assignment(peek().type)) {
                        fail("Assignment cannot be used as an expression");
                    }
                    fail("Expected a new line before the statement");
                }
                // What follows a return is unreachable, and is often a value
                // that was meant to be returned but sits on the next line.
                if (returned) {
                    fail("'return' must be the last statement in a block");
                }
                size_t statement = parse_statement();
                returned = nodes[statement].type == nt::_return;
                add(block, statement);
            }
            block_depth--;
            return block;
        }
        size_t parse_statement() {
            switch (peek().type) {
            case tt::_if:
                return parse_if();
            case tt::_while:
                return parse_while();
            case tt::_for:
                return parse_for();
            case tt::_function:
                return parse_function();
            case tt::_class:
                return parse_class();
            case tt::_return:
                return parse_return();
            case tt::_require:
                return parse_require();
            case tt::_r_brace:
                fail("Unmatched '}'");
            case tt::_public:
            case tt::_protected:
            case tt::_private:
            case tt::_static:
                fail("Access specifiers and 'static' can only be used in a class body");
            case tt::_extends:
                fail("'extends' can only be used in a class header");
            case tt::_break:
                if (loop_depth == 0) {
                    fail("'break' outside of a loop");
                }
                return make(nt::_break, advance());
            case tt::_continue:
                if (loop_depth == 0) {
                    fail("'continue' outside of a loop");
                }
                return make(nt::_continue, advance());
            default:
                return parse_simple();
            }
        }
        // The condition of if, else if and while.
        size_t parse_condition() {
            if (peek().newline_before) {
                fail("Expected a condition on the same line");
            }
            return parse_expr();
        }
        // The end that closes the construct opened by the token keyword. A
        // missing end is reported at that keyword, to show which one is unclosed.
        void expect_end(size_t keyword, const char* message) {
            if (at(tt::_else)) {
                fail("'else' without a matching 'if'");
            }
            if (!match(tt::_end)) {
                fail_at(message, keyword);
            }
        }
        size_t parse_if() {
            size_t keyword = advance();
            size_t n = make(nt::_if, keyword);
            add(n, parse_condition());
            add(n, parse_block());
            while (match(tt::_else)) {
                if (at(tt::_if) && !peek().newline_before) {
                    // "else if" on one line: another branch of this if, sharing its end.
                    advance();
                    add(n, parse_condition());
                    add(n, parse_block());
                } else {
                    // A plain else must be the last branch.
                    add(n, parse_block());
                    if (at(tt::_else)) {
                        fail("'else' after the final 'else' branch");
                    }
                    break;
                }
            }
            expect_end(keyword, "Expected 'end' to close 'if'");
            return n;
        }
        size_t parse_while() {
            size_t keyword = advance();
            size_t n = make(nt::_while, keyword);
            add(n, parse_condition());
            loop_depth++;
            add(n, parse_block());
            loop_depth--;
            expect_end(keyword, "Expected 'end' to close 'while'");
            return n;
        }
        // for NAME in expr block end
        size_t parse_for() {
            size_t keyword = advance();
            size_t n = make(nt::_for, keyword);
            if (peek().newline_before) {
                fail("Expected a variable name on the same line as 'for'");
            }
            add(n, make(nt::_name, expect(tt::_identifier, "Expected a variable name after 'for'")));
            if (peek().newline_before || !match(tt::_in)) {
                fail("Expected 'in' after the variable of 'for'");
            }
            add(n, parse_condition());
            loop_depth++;
            add(n, parse_block());
            loop_depth--;
            expect_end(keyword, "Expected 'end' to close 'for'");
            return n;
        }
        size_t parse_function() {
            size_t keyword = advance();
            size_t n = make(nt::_function, expect(tt::_identifier, "Expected a function name"));
            expect(tt::_l_paren, "Expected '(' after the function name");
            size_t params = make(nt::_params, cur);
            if (!at(tt::_r_paren)) {
                do {
                    add(params, make(nt::_name, expect(tt::_identifier, "Expected a parameter name")));
                } while (match(tt::_comma));
            }
            expect(tt::_r_paren, "Expected ')' after the parameters");
            add(n, params);
            // The body is a new context: a loop around the definition does not
            // make break or continue valid inside the function.
            const size_t outer_loop_depth = loop_depth;
            const bool outer_in_function = in_function;
            loop_depth = 0;
            in_function = true;
            add(n, parse_block());
            loop_depth = outer_loop_depth;
            in_function = outer_in_function;
            expect_end(keyword, "Expected 'end' to close 'function'");
            return n;
        }
        // class NAME [extends expr] member... end
        size_t parse_class() {
            size_t keyword = advance();
            size_t n = make(nt::_class, expect(tt::_identifier, "Expected a class name"));
            bool has_base = false;
            if (at(tt::_extends) && !peek().newline_before) {
                size_t extends = advance();
                if (peek().newline_before) {
                    fail("Expected a base class on the same line as 'extends'");
                }
                add(n, make(nt::_extends, extends, { parse_expr() }));
                has_base = true;
            }
            while (!at(tt::_end) && !at(tt::_else) && !at(tt::_eof)) {
                if (!peek().newline_before) {
                    fail("Expected a new line before the member");
                }
                add(n, parse_member(has_base));
            }
            expect_end(keyword, "Expected 'end' to close 'class'");
            return n;
        }
        // One line of a class body.
        size_t parse_member(bool has_base) {
            switch (peek().type) {
            case tt::_public:
            case tt::_protected:
            case tt::_private: {
                size_t specifier = advance();
                expect(tt::_colon, "Expected ':' after the access specifier");
                return make(nt::_access, specifier);
            }
            case tt::_static: {
                size_t keyword = advance();
                size_t member = 0;
                if (at(tt::_function) && !peek().newline_before) {
                    member = parse_method(true, has_base);
                } else if (at(tt::_identifier) && !peek().newline_before) {
                    member = parse_field(true);
                } else {
                    fail("Expected 'function' or a field name after 'static'");
                }
                return make(nt::_static, keyword, { member });
            }
            case tt::_function:
                return parse_method(false, has_base);
            case tt::_identifier:
                return parse_field(false);
            default:
                fail("Expected a member of the class: 'function', a field name or an access specifier");
            }
        }
        // A method is a function whose body may use this, unless it is static.
        // A function defined inside it may use them too, so nothing is changed
        // by parse_function() itself.
        size_t parse_method(bool is_static, bool has_base) {
            const bool outer_this = this_ok;
            const bool outer_super = super_ok;
            this_ok = !is_static;
            super_ok = !is_static && has_base;
            size_t n = parse_function();
            this_ok = outer_this;
            super_ok = outer_super;
            return n;
        }
        // A field: NAME, or for a static field NAME [= expr].
        size_t parse_field(bool is_static) {
            size_t n = make(nt::_field, advance());
            if (at(tt::_assign) && !peek().newline_before) {
                if (!is_static) {
                    fail("An instance field cannot have an initial value; assign it in a method");
                }
                advance();
                if (peek().newline_before) {
                    fail("Expected a value after '='");
                }
                // The value is worked out when the class is made, outside of any method.
                const bool outer_this = this_ok;
                const bool outer_super = super_ok;
                this_ok = false;
                super_ok = false;
                add(n, parse_expr());
                this_ok = outer_this;
                super_ok = outer_super;
            }
            return n;
        }
        // require "path". The path is a literal and the statement is not allowed
        // in a block, so the files that a program needs are known before it runs.
        size_t parse_require() {
            if (block_depth != 1) {
                fail("'require' can only be used at the top level of a file");
            }
            size_t keyword = advance();
            if (!at(tt::_string) || peek().newline_before) {
                fail("Expected a string with a file path after 'require'");
            }
            size_t path = make(nt::_literal, advance());
            return make(nt::_require, keyword, { path });
        }
        size_t parse_return() {
            if (!in_function) {
                fail("'return' outside of a function");
            }
            size_t n = make(nt::_return, advance());
            if (!at_statement_end()) {
                add(n, parse_expr());
            }
            return n;
        }
        // An assignment, or a function call used as a statement.
        size_t parse_simple() {
            size_t first = cur;
            size_t lhs = parse_expr();
            if (!tools::is_assignment(peek().type) || !same_line()) {
                // Any other expression would do nothing, and is likely a mistake,
                // such as "- b" meant to continue the previous line. If more
                // follows on this line, parse_block() has a more specific error.
                const nt kind = nodes[lhs].type;
                if (kind != nt::_call && kind != nt::_new && kind != nt::_super_call && at_statement_end()) {
                    fail_at("Only a function call can be used as a statement", first);
                }
                return make(nt::_expr_stmt, first, { lhs });
            }
            const nt target = nodes[lhs].type;
            if (target != nt::_name && target != nt::_index && target != nt::_member) {
                fail_at("Invalid assignment target", first);
            }
            size_t op = advance();
            size_t rhs = parse_expr();
            return make(nt::_assign, op, { lhs, rhs });
        }

        // ---- Expressions ----
        // Parses operators whose left binding power is at least min_binding.
        size_t parse_expr(int min_binding = 1) {
            nesting_guard guard(*this);
            size_t lhs = parse_prefix();
            int previous = 0;   // left binding power of the previous operator in this loop
            for (;;) {
                const tools::binding power = tools::binding_power(peek().type);
                if (power.left < min_binding || !same_line()) {
                    return lhs;
                }
                // a < b < c comes back here for the second <. A parenthesized
                // (a < b) < c does not, since its first < was parsed elsewhere.
                if (power.left == previous && tools::is_comparison(peek().type)) {
                    fail("Comparison operators cannot be chained");
                }
                previous = power.left;
                size_t op = advance();
                size_t rhs = parse_expr(power.right);
                lhs = make(nt::_binary, op, { lhs, rhs });
            }
        }
        size_t parse_prefix() {
            if (at(tt::_sub) || at(tt::_not) || at(tt::_b_not)) {
                size_t op = advance();
                size_t operand = parse_expr(tools::UNARY_BINDING);
                return make(nt::_unary, op, { operand });
            }
            return parse_postfix();
        }
        // Calls, subscripts and member accesses, applied left to right.
        size_t parse_postfix() {
            size_t expr = parse_primary();
            for (;;) {
                if (!same_line()) {
                    return expr;
                }
                if (at(tt::_l_paren)) {
                    expr = make(nt::_call, advance(), { expr });
                    parse_arguments(expr);
                } else if (at(tt::_l_backet)) {
                    expr = parse_subscript(expr);
                } else if (match(tt::_dot)) {
                    size_t member = expect(tt::_identifier, "Expected a member name after '.'");
                    expr = make(nt::_member, member, { expr });
                } else {
                    return expr;
                }
            }
        }
        // The arguments of a call, after its ( : expr, expr... ) added to node.
        void parse_arguments(size_t node) {
            group_depth++;
            if (!at(tt::_r_paren)) {
                do {
                    add(node, parse_expr());
                } while (match(tt::_comma));
            }
            // Leave the group first: whatever follows ) is outside of it.
            group_depth--;
            expect(tt::_r_paren, "Expected ')' to close the argument list");
        }
        // [expr] applied to object, at the [ .
        size_t parse_subscript(size_t object) {
            size_t n = make(nt::_index, advance(), { object });
            group_depth++;
            add(n, parse_expr());
            group_depth--;
            expect(tt::_r_backet, "Expected ']' to close the subscript");
            return n;
        }
        // new CLASS(arguments). The class is a primary expression followed by
        // member accesses and subscripts, but no call: the first ( belongs to new.
        size_t parse_new() {
            nesting_guard guard(*this);
            size_t keyword = advance();
            if (!same_line() || at(tt::_eof)) {
                fail("Expected a class after 'new'");
            }
            size_t cls = parse_primary();
            while (same_line()) {
                if (match(tt::_dot)) {
                    size_t member = expect(tt::_identifier, "Expected a member name after '.'");
                    cls = make(nt::_member, member, { cls });
                } else if (at(tt::_l_backet)) {
                    cls = parse_subscript(cls);
                } else {
                    break;
                }
            }
            if (!at(tt::_l_paren) || !same_line()) {
                fail("Expected '(' after the class in 'new'");
            }
            size_t n = make(nt::_new, keyword, { cls });
            advance();
            parse_arguments(n);
            return n;
        }
        // super.NAME(arguments): a call of a method of the base class on this.
        size_t parse_super() {
            if (!super_ok) {
                fail("'super' can only be used inside a method of a class that has a base class");
            }
            advance();
            expect(tt::_dot, "Expected '.' after 'super'");
            size_t name = expect(tt::_identifier, "Expected a method name after 'super.'");
            if (!at(tt::_l_paren) || !same_line()) {
                fail("A method reached through 'super' must be called");
            }
            size_t n = make(nt::_super_call, name);
            advance();
            parse_arguments(n);
            return n;
        }
        size_t parse_primary() {
            switch (peek().type) {
            case tt::_number:
            case tt::_string:
            case tt::_t_flag:
            case tt::_f_flag:
            case tt::_null:
                return make(nt::_literal, advance());
            case tt::_this:
                if (!this_ok) {
                    fail("'this' can only be used inside a method");
                }
                return make(nt::_this, advance());
            case tt::_super:
                return parse_super();
            case tt::_new:
                return parse_new();
            case tt::_identifier:
                return make(nt::_name, advance());
            case tt::_l_paren: {
                advance();
                group_depth++;
                size_t inner = parse_expr();
                group_depth--;
                expect(tt::_r_paren, "Expected ')'");
                return inner;
            }
            case tt::_l_brace:
                return parse_dict();
            case tt::_l_backet:
                return parse_list();
            default:
                fail("Expected an expression");
            }
        }
        // A list literal. The items are full expressions.
        size_t parse_list() {
            size_t list = make(nt::_list, advance());
            group_depth++;
            if (!at(tt::_r_backet)) {
                do {
                    add(list, parse_expr());
                } while (match(tt::_comma));
            }
            // As with a call, leave the group before consuming the closing token.
            group_depth--;
            expect(tt::_r_backet, "Expected ']' to close the list");
            return list;
        }
        // A dictionary literal. Keys and values are both full expressions.
        size_t parse_dict() {
            size_t dict = make(nt::_dict, advance());
            group_depth++;
            if (!at(tt::_r_brace)) {
                do {
                    add(dict, parse_expr());
                    expect(tt::_colon, "Expected ':' after the dictionary key");
                    add(dict, parse_expr());
                } while (match(tt::_comma));
            }
            // As with a call, leave the group before consuming the closing token.
            group_depth--;
            expect(tt::_r_brace, "Expected '}' to close the dictionary");
            return dict;
        }
    };

    parser::parser(const lexer& _lex) : impl(new _parser(_lex)) {
    }
    parser::~parser() {
        delete impl;
    }
    bool parser::parse() {
        return impl->run();
    }
    bool parser::has_error() const {
        return !impl->error.empty();
    }
    const char* parser::error_message() const {
        return impl->error.c_str();
    }
    size_t parser::error_position() const {
        return impl->error_pos;
    }
    size_t parser::root() const {
        return 0;
    }
    size_t parser::node_count() const {
        return impl->nodes.size();
    }
    bool parser::get_node(node& out, size_t id) const {
        if (id >= impl->nodes.size()) {
            return false;
        }
        const _node& n = impl->nodes[id];
        out = { n.type, n.token, n.children.size() };
        return true;
    }
    bool parser::get_child(size_t& out, size_t id, size_t index) const {
        if (id >= impl->nodes.size() || index >= impl->nodes[id].children.size()) {
            return false;
        }
        out = impl->nodes[id].children[index];
        return true;
    }
}
