/**
 * @file code.h
 * @brief The code type: the compiled form of the program or of one function.
 *        Internal, not reachable from opl source.
 */

#ifndef _OPL_CODE_
#define _OPL_CODE_

#include "object.h"

#include <cstdint>

namespace opl {
    /**
     * @brief The output of the compiler for one body, and the input of the vm.
     *
     * One code object is made for the whole program and one for every function
     * definition. A function object (see function.h) points to the code of its
     * body.
     *
     * It holds a stream of bytes and the tables the instructions refer to by
     * index. How the bytes are encoded is not decided here: the compiler and
     * the vm agree on that between themselves.
     *
     * The constants are objects: integers, fixeds and strings. A string
     * constant is a template. The vm must copy it each time the literal is
     * evaluated, because strings are mutable.
     *
     * The compiler fills it with the add_xxx and emit functions, the vm only
     * reads it.
     */
    class OPL_EXPORT code final : public object {
    public:
        static constexpr object_type TYPE = object_type::_code;

        /**
         * @param _name Name of the function, "<main>" for the program. Copied.
         */
        explicit code(const char* _name);
        ~code() override;

        const char* name() const;

        // ---- Source file ----
        /** @brief Names the required file that the code was compiled from. Copied. */
        void set_file(const char* file);
        /** @brief The name of the file, or an empty string for the code of the program itself. */
        const char* file() const;

        // ---- Instruction bytes ----
        /** @brief Appends a byte and returns its offset. */
        size_t emit(uint8_t byte);
        /** @brief Overwrites a byte that was emitted earlier, e.g. a jump target. */
        bool patch(size_t offset, uint8_t byte);
        const uint8_t* bytes() const {
            return byte_view;
        }
        size_t byte_count() const;

        // ---- Constants ----
        /** @brief Appends a constant and returns its index. */
        size_t add_constant(object* value);
        /**
         * @brief Reads a constant.
         * @param out   Receives the constant on success; left unchanged on failure.
         * @param index 0-based.
         * @return true if the index is valid.
         */
        bool get_constant(object*& out, size_t index) const;
        size_t constant_count() const;

        // ---- Names ----
        /**
         * @brief Appends a name and returns its index. An identical name that is
         *        already there is not added again; its index is returned.
         *
         * Names are the global variables and the methods the body refers to.
         */
        size_t add_name(const char* name);
        /** @brief Reads a name, or returns nullptr if the index is invalid. */
        const char* get_name(size_t index) const;
        size_t name_count() const;

        // ---- Parameters and locals ----
        /**
         * @brief Appends a parameter. The parameters are also the first locals,
         *        in the same order.
         */
        void add_parameter(const char* name);
        /** @brief Reads a parameter name, or returns nullptr if the index is invalid. */
        const char* get_parameter(size_t index) const;
        size_t parameter_count() const {
            return parameter_total;
        }
        /** @brief Number of local variables, parameters included. */
        void set_local_count(size_t count);
        size_t local_count() const {
            return locals;
        }

        // ---- Operand stack ----
        /**
         * @brief The deepest the operand stack gets while the body runs,
         *        worked out by the compiler. The vm checks it once when it
         *        enters the body, so no instruction has to check for overflow.
         */
        void set_stack_size(size_t size);
        size_t stack_size() const {
            return stack;
        }

        // ---- Source lines ----
        /**
         * @brief Records that the instruction at offset, and the ones after it
         *        up to the next record, come from the given source line.
         *
         * Offsets must not decrease from one call to the next. A call that
         * repeats the line of the previous record adds nothing.
         */
        void add_line(size_t offset, size_t line);
        /**
         * @brief The source line (1-based) of the instruction at offset, or 0
         *        if no line was recorded for it.
         */
        size_t line_at(size_t offset) const;
        /** @brief Number of records made by add_line(). */
        size_t line_count() const;
        /**
         * @brief Reads a record of add_line(), for writing the code to a file.
         * @param index 0-based, in the order of the offsets.
         * @return true if the index is valid; otherwise the outputs are unchanged.
         */
        bool get_line(size_t index, size_t& offset, size_t& line) const;

        const char* type_name() const override;
        void trace(gc& g) override;                 // every constant
    private:
        friend class _vm;
        friend class _code;
        // Where the vm with this number keeps the global variable that a name
        // means, or nullptr if it has not looked it up yet. The vm caches it
        // here, so that only the first access to a global searches by name.
        // These two are inline, since the vm uses them in its main loop.
        object** cached_global(uint64_t vm_id, size_t name) const {
            return slot_owner == vm_id && name < slot_count ? slots[name] : nullptr;
        }
        // get_constant() for the vm: nullptr if the index is invalid.
        object* constant_at(size_t index) const {
            return index < constant_total ? constants[index] : nullptr;
        }
        // The builtin method that a name means, worked out when it was added.
        builtin_method builtin_at(size_t name) const {
            return name < builtin_total ? builtins[name] : builtin_method::_none;
        }
        // The member of a class (a class_object::member) that was last found
        // for a name, if it was of the class with this serial number.
        const void* cached_member(size_t name, uint64_t serial) const {
            return name < member_count && members[name].serial == serial ? members[name].member : nullptr;
        }
        void cache_member(size_t name, uint64_t serial, const void* member);
        struct member_slot {
            uint64_t serial;        // of the class; no class has 0
            const void* member;
        };
        void cache_global(uint64_t vm_id, size_t name, object** slot);

        class _code* impl;      // pimpl: the actual state is defined in code.cpp
        // Views of vectors in impl, set whenever one of them changes.
        object* const* constants = nullptr;
        size_t constant_total = 0;
        object** const* slots = nullptr;    // of global variables, by name index
        size_t slot_count = 0;
        uint64_t slot_owner = 0;            // the number of the vm that slots are of
        const uint8_t* byte_view = nullptr;
        const builtin_method* builtins = nullptr;   // by name index
        size_t builtin_total = 0;
        const member_slot* members = nullptr;       // by name index
        size_t member_count = 0;
        size_t parameter_total = 0;
        size_t locals = 0;
        size_t stack = 0;
    };
}

#endif
