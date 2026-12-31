/**
 * @file vm.h
 * @brief The virtual machine: runs compiled code.
 */

#ifndef _OPL_VM_
#define _OPL_VM_

#include "gc.h"

namespace opl {
    class code;
    class function;

    /**
     * @brief Runs opl programs.
     *
     * The vm owns the collector, the global variables and the operand stack.
     * Every operation of an object that can allocate takes the vm, and
     * allocates through heap().
     *
     * A program is a code object made by the compiler. run() executes it with
     * an explicit stack of frames, so a deep recursion in the program does not
     * use the C++ stack. It ends with a runtime error when the call depth
     * reaches 10000 or the operand stack is full.
     *
     * Garbage collection happens only at a call or at a jump back to the start
     * of a loop. At those points every object in use is on the operand stack,
     * in a global variable or in a frame, which are the roots. It does not
     * happen while a native function that was called by the program calls back
     * into the program, because the native function may hold objects that the
     * collector cannot see.
     *
     * Methods and constructors run in the same loop as the other functions:
     * a method call or a new pushes a frame, so they use neither the C++ stack
     * nor stop the collector. See object::find_method().
     *
     * A native function print is defined in every vm. It writes its arguments
     * separated by a space, and a new line, to the output of the vm.
     *
     * These are defined too:
     *   input() input(prompt)  writes the prompt, if any, to the output and
     *             returns the next line of the input as a string, without the
     *             "\n" or "\r\n" at its end, or null at the end of the input
     *
     * Values are converted with methods, as in Ruby:
     *   v.to_s()  the text of v, as print writes it; "" for null. A string
     *             gives itself. A class may define its own to_s.
     *   v.to_i()  an integer, for an integer, a fixed (rounded toward zero), a
     *             string and null (0)
     *   v.to_f()  a fixed, for the same types
     * A string is read as far as it looks like a number, after white space:
     * "12abc".to_i() is 12 and "abc".to_i() is 0. "_" may separate digits.
     * to_i fails on nan, inf and a number that does not fit.
     */
    class OPL_EXPORT vm final {
    public:
        /** @brief Receives the text that the program prints. */
        using output_callback = void (*)(const char* text, size_t size, void* user);

        /**
         * @brief Gives input() its bytes: returns the next one (0 to 255), or a
         *        negative number at the end of the input.
         */
        using input_callback = int (*)(void* user);

        vm();
        ~vm();
        vm(const vm&) = delete;
        vm& operator=(const vm&) = delete;

        /** @brief The collector that owns every object of this vm. */
        gc& heap();

        // ---- Global variables ----
        /** @brief Defines or replaces a global variable. The vm keeps the value alive. */
        void set_global(const char* name, object* value);
        /** @brief The value of a global variable, or nullptr if there is none. */
        object* get_global(const char* name) const;

        // ---- Output ----
        /**
         * @brief Sets where print writes to.
         * @param fn   The function that receives the text, or nullptr for the
         *             standard output (the default).
         * @param user Passed to fn as it is.
         */
        void set_output(output_callback fn, void* user);
        /** @brief Writes text to the output of the vm. */
        void write(const char* text, size_t size);

        // ---- Input ----
        /**
         * @brief Sets where input reads from.
         * @param fn   The function that gives the bytes, or nullptr for the
         *             standard input (the default).
         * @param user Passed to fn as it is.
         */
        void set_input(input_callback fn, void* user);
        /** @brief The next byte of the input, or a negative number at its end. */
        int read();

        // ---- Running ----
        /**
         * @brief Runs a program to its end.
         *
         * The program stays alive while it runs. After run() returns, the vm
         * does not keep it: the functions that the program defined keep their own
         * code, but the code of the program itself may be collected by a later
         * run.
         * @param program The code made by the compiler.
         * @return true if it ended normally, false on a runtime error. The
         *         global variables that the program made stay in either case.
         */
        bool run(code* program);
        /**
         * @brief The runtime error of the last run(), or an empty string.
         *
         * The first line is the message. It is followed by one line per frame
         * that was active, the innermost first, like "  at my_f, line 4".
         * @return Pointer to an internal string, valid until the next run().
         */
        const char* error_message() const;
        /** @brief The source line that the last run() failed on, or 0. */
        size_t error_line() const;
        /**
         * @brief Calls an opl function with arguments, for a native function
         *        that calls back into the program.
         *
         * Throws runtime_error, which is the same as function::call() does, if
         * the call fails. Collection is off until the call is over.
         * @return The result of the function, never nullptr.
         */
        object* call_function(function* fn, object** args, size_t argc);
        /**
         * @brief The class in which the code that is running now was written,
         *        or nullptr when it was not written in a class.
         *
         * It is the owner of the function of the innermost frame. The members
         * of a class use it to tell who may use a private or protected member.
         */
        class_object* running_class() const;
    private:
        class _vm* impl;        // pimpl: the actual state is defined in vm.cpp
    };
}

#endif
