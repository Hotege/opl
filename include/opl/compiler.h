/**
 * @file compiler.h
 * @brief Compiler interface for the opl language: turns a syntax tree into
 *        bytecode (see opcode.h).
 */

#ifndef _OPL_COMPILER_
#define _OPL_COMPILER_

#include "parser.h"

namespace opl {
    class vm;        // owns the collector, see vm.h
    class code;      // the compiled program, see object/code.h

    /**
     * @brief Compiler: turns the syntax tree of a parsed program into a code
     *        object for the vm to run.
     *
     * The result is one code object for the program, named "<main>", and one
     * for every function definition, which is a constant of the code that
     * defines it. All of them are made by the collector of the vm that is
     * passed in. The compiler never runs a collection, so the objects stay
     * valid, but the caller must keep the result reachable (the vm does, once
     * it runs it) before the next collection.
     *
     * Like the lexer and the parser, the object is non-copyable and hides its
     * implementation behind a pimpl.
     *
     * Typical usage:
     * @code
     *   opl::vm m;
     *   opl::lexer lex("a = 1 + 2");
     *   lex.scan();
     *   opl::parser par(lex);
     *   par.parse();
     *   opl::compiler comp(m, lex, par);
     *   if (!comp.compile()) {
     *       // see comp.error_message() / comp.error_position()
     *   }
     *   opl::code* program = comp.result();
     * @endcode
     *
     * Scope rules. They are like those of C and C++, except that a variable is
     * not declared but comes into being at its first assignment:
     *   - The program, a function body, each branch of an if and the body of a
     *     while are blocks. A block is a scope, and so is the program as a
     *     whole (its outermost block).
     *   - A variable is visible from the statement after its first assignment
     *     to the end of the block it was created in, including the blocks
     *     inside it. Before that point the name means whatever it meant
     *     outside, so a function cannot call one that is defined after it
     *     unless that one is a global.
     *   - x = value changes x if x is visible in the current function, and
     *     otherwise creates a new variable x in the innermost block. The new
     *     variable is not visible in value. A function statement works like
     *     an assignment of the function, except that the function itself can
     *     see its name, so that it can call itself.
     *   - A variable of the outermost block of the program is a global:
     *     it is found by its name when the program runs, and any function can
     *     read it. A variable of a block inside the program is a local of the
     *     program, the same as in a function.
     *   - Assignment inside a function never changes a variable of the
     *     program or of an outer function: it creates a local variable, which
     *     hides the outer one. A function can read the variables of an outer
     *     function that are visible where the function is defined, and keeps
     *     them alive after the outer function returns.
     *   - A variable made inside a loop is a new variable every time the loop
     *     body runs, which a function defined in the body keeps for itself.
     *   - A compound assignment (a += b, a &&= b and so on) needs an existing
     *     variable of the current function (or a global that was assigned
     *     earlier in the outermost block of the program). It is an error on a
     *     name that is not one, because it would create a variable out of
     *     nothing.
     *
     * Classes. A class statement assigns the class to its name, like a function
     * statement does (a global at the top of the program, otherwise a variable
     * of the block). In it:
     *   - The base class and the first value of a static field are worked out
     *     where the class statement is, before its name is assigned, so they
     *     cannot use the class itself. The methods can, since they run later,
     *     and a function in a function can make instances of its own class.
     *   - A method that is not static has a variable this, after its
     *     parameters. It is set from the receiver when the method starts and
     *     is captured like any other variable by the functions inside the
     *     method, which is how they keep the object and the access rights.
     *   - super.name(...) is a call of the method name of the base class of
     *     the class in which the code was written (not of the object).
     *   - Member names are not variables. A name used twice in one class is an
     *     error, and so is an init that is a field or static.
     *   - A member without an access specifier before it is private, as in C++.
     *
     * Other things the compiler decides:
     *   - Integer literals that do not fit in 64 bits wrap around, as integer
     *     arithmetic does. A literal with a decimal point or an exponent is a
     *     fixed, and one that is out of range becomes infinity or zero.
     *   - Escapes in a string literal: \n \t \r \0 \\ \" \' and \xHH (two hex
     *     digits). Anything else is an error.
     *   - && and || give a boolean, and so do &&= and ||=.
     *   - x.name without parentheses is compiled as a member access, which the
     *     vm reports as a runtime error for every type except instances (a
     *     field) and classes (a static field).
     *   - null is a literal of its own (LOAD_NULL).
     *   - Other errors: a parameter name used twice, and more constants, names,
     *     variables, arguments or captured variables than an instruction can
     *     address.
     */
    class OPL_EXPORT compiler final {
    public:
        /**
         * @brief Constructs a compiler. Nothing is compiled until compile() is
         *        called.
         * @param _vm  The vm whose collector makes the code and its constants.
         * @param _lex The lexer that was scanned, for the text of the tokens.
         * @param _par The parser, after a successful parse().
         *
         * All three are kept by reference and must outlive the compiler.
         */
        compiler(vm& _vm, const lexer& _lex, const parser& _par);
        /** @brief The lexer and the parser are kept by reference, so temporaries are rejected. */
        compiler(vm&, const lexer&&, const parser&) = delete;
        compiler(vm&, const lexer&, const parser&&) = delete;
        virtual ~compiler();
        compiler(const compiler&) = delete;
        compiler& operator=(const compiler&) = delete;

        /**
         * @brief Compiles the whole program.
         *
         * May be called repeatedly; each call starts again and forgets the
         * previous result and error. Compiling stops at the first error.
         * @return true on success, false on error.
         */
        bool compile();
        /** @brief Whether the most recent compile() failed. */
        bool has_error() const;
        /**
         * @brief Description of the error, or an empty string if none.
         * @return Pointer to an internal string. Do not use it after another
         *         compile() or after the object is destroyed.
         */
        const char* error_message() const;
        /**
         * @brief Byte offset of the error in the source.
         *
         * Returns 0 when there is no error, so check has_error() first.
         */
        size_t error_position() const;
        /**
         * @brief The code of the program ("<main>"), or nullptr before compile()
         *        or after an error.
         */
        code* result() const;
    private:
        class _compiler* impl;  // pimpl: the actual state is defined in compiler.cpp
    };
}

#endif
