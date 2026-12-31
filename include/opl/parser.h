/**
 * @file parser.h
 * @brief Parser interface for the opl language.
 */

#ifndef _OPL_PARSER_H_
#define _OPL_PARSER_H_

#include "lexer.h"

namespace opl {
    /**
     * @brief Parser: turns the tokens of a scanned lexer into an abstract
     *        syntax tree.
     *
     * Grammar:
     * @code
     *   program   = block EOF
     *   block     = { statement }                 // one statement per line
     *   statement = if | while | function | class
     *             | "require" STRING                    // only in the outermost block; the
     *                                             // string is on the same line
     *             | "break" | "continue"          // only inside a loop
     *             | "return" [ expr ]             // only inside a function, and only as
     *                                             // the last statement of a block;
     *                                             // the value starts on the same line
     *             | target assign_op expr         // target: NAME, subscript or member
     *             | call                          // no other expression can stand alone
     *
     *   if        = "if" expr block
     *               { "else" "if" expr block }    // "else if" on the same line
     *               [ "else" block ] "end"
     *   while     = "while" expr block "end"
     *   function  = "function" NAME "(" [ NAME { "," NAME } ] ")" block "end"
     *   class     = "class" NAME [ "extends" expr ] { member } "end"
     *   member    = ( "public" | "protected" | "private" ) ":"    // for the members that follow it
     *             | [ "static" ] function                         // a method; one per line
     *             | NAME                                          // an instance field
     *             | "static" NAME [ "=" expr ]                    // a static field
     *
     *   expr      = unary { binary_op unary }
     *   unary     = ( "-" | "!" | "~" ) unary | postfix
     *   postfix   = primary { "(" [ expr { "," expr } ] ")" | "[" expr "]" | "." NAME }
     *   primary   = NUMBER | STRING | "true" | "false" | "null" | NAME | "this" | "(" expr ")" | dict | list
     *             | "new" primary { "." NAME | "[" expr "]" } "(" [ expr { "," expr } ] ")"
     *             | "super" "." NAME "(" [ expr { "," expr } ] ")"
     *   dict      = "{" [ expr ":" expr { "," expr ":" expr } ] "}"
     *   list      = "[" [ expr { "," expr } ] "]"
     * @endcode
     *
     * Operator precedence, lowest first:
     * @code
     *   ||                 left
     *   &&                 left
     *   ==  !=             cannot be chained
     *   <  <=  >  >=       cannot be chained
     *   |                  left
     *   ^                  left
     *   &                  left
     *   <<  >>             left
     *   +  -               left
     *   *  /  //  %        left
     *   -x  !x  ~x         prefix
     *   **                 right, so -2 ** 2 is -(2 ** 2)
     *   f()  a[i]  a.b     postfix
     * @endcode
     *
     * A line break ends an expression, except inside (), [] and {}, and right
     * after an operator that still needs its right-hand side.
     *
     * "this" is only allowed in a method that is not static, and in a function
     * defined inside such a method. "super" is allowed in the same places when
     * the class has a base class, and only as "super.name(...)". A new, a
     * super call or an ordinary call can stand alone as a statement.
     *
     * The tree is owned by the parser and its nodes are addressed by id. As
     * with the lexer, the implementation is hidden behind a pimpl and the
     * object is non-copyable.
     *
     * Typical usage:
     * @code
     *   opl::lexer lex("a = 1 + 2");
     *   lex.scan();
     *   opl::parser par(lex);
     *   if (!par.parse()) {
     *       // see par.error_message() / par.error_position()
     *   }
     *   opl::parser::node root;
     *   par.get_node(root, par.root());
     * @endcode
     */
    class OPL_EXPORT parser final {
    public:
        /**
         * @brief Node types. The comment on each one gives its main token,
         *        then its children in order.
         */
        enum class node_type {
            // ---- Statements ----
            _block,     // first token of the block | statement...
            _if,        // if          | condition, block, [condition, block]..., [else block]
                        //               (an odd child count means there is an else block)
            _while,     // while       | condition, block
            _for,       // for         | name, expression, block
            _function,  // the name    | params, block (also a method of a class)
            _params,    // token after ( | name...
            _break,     // break       | (none)
            _continue,  // continue    | (none)
            _return,    // return      | [value]
            _assign,    // = += -= ... | target, value
            _expr_stmt, // first token | call, new or super call
            _class,     // the name    | [extends], member...
                        //               (members are _access, _function, _field and _static
                        //               nodes, in source order)
            _extends,   // extends     | base class expression
            _access,    // public, protected or private | (none)
                        //               (applies to the members after it, up to the next one)
            _static,    // static      | function or field
            _field,     // the name    | [initial value]
                        //               (only a static field can have an initial value)

            // ---- Expressions ----
            _literal,   // number, string, true, false or null | (none)
            _name,      // identifier  | (none)
            _unary,     // - ! ~       | operand
            _binary,    // operator    | left, right
            _call,      // (           | callee, argument...
            _index,     // [           | object, subscript
            _member,    // member name | object
            _dict,      // {           | [key, value]...
                        //               (two children per entry, in source order)
            _this,      // this        | (none)
            _new,       // new         | class expression, argument...
            _super_call, // method name | argument...   (super.name(arguments))

            // ---- Statements, continued ----
            _require,   // require     | string literal (the path)

            // ---- Expressions, continued ----
            _list,      // [           | item...
        };
        /** @brief A node of the syntax tree. Children are read with get_child(). */
        struct node {
            node_type type;         // node type
            size_t token;           // index of the main token in the lexer
            size_t child_count;     // number of children
        };
    public:
        /**
         * @brief Constructs a parser. No parsing happens until parse() is called.
         * @param _lex The lexer that provides the tokens. scan() must be called
         *             on it before parse(), and it must stay alive for as long
         *             as parse() may be called.
         */
        explicit parser(const lexer& _lex);
        /** @brief The lexer is kept by reference, so a temporary is rejected. */
        explicit parser(const lexer&& _lex) = delete;
        virtual ~parser();
        parser(const parser&) = delete;
        parser& operator=(const parser&) = delete;
        /**
         * @brief Parses all tokens of the lexer into a syntax tree.
         *
         * May be called repeatedly; each call first clears the tree and the
         * error from the previous one. Parsing stops at the first error and
         * no tree is kept. If the lexer has an error, that error is reported.
         * @return true on success, false on error.
         */
        bool parse();
        /** @brief Whether the most recent parse() failed. */
        bool has_error() const;
        /**
         * @brief Description of the error, or an empty string if none.
         * @return Pointer to an internal string. Do not use it after another
         *         parse() or after the object is destroyed.
         */
        const char* error_message() const;
        /**
         * @brief Byte offset of the error in the source.
         *
         * Returns 0 when there is no error, so check has_error() first.
         */
        size_t error_position() const;
        /**
         * @brief Id of the root node, which is the block holding the whole
         *        program. Only refers to a node after a successful parse().
         */
        size_t root() const;
        /** @brief Number of nodes in the tree; 0 before parse() or after an error. */
        size_t node_count() const;
        /**
         * @brief Reads the node with the given id.
         * @param out Receives the node on success; left unchanged on failure.
         * @param id  Node id.
         * @return true if the id is valid, false if it is out of range.
         */
        bool get_node(node& out, size_t id) const;
        /**
         * @brief Reads the id of a child of the given node.
         * @param out   Receives the child's id on success; left unchanged on failure.
         * @param id    Id of the parent node.
         * @param index Position of the child, 0-based.
         * @return true if both the id and the index are valid.
         */
        bool get_child(size_t& out, size_t id, size_t index) const;
    private:
        class _parser* impl;    // pimpl: the actual state is defined in parser.cpp
    };
}

#endif
