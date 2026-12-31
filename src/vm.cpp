/**
 * @file vm.cpp
 * @brief Implementation of the virtual machine.
 *
 * One value stack holds, for every active call, in this order: the callee, the
 * local variable slots (the arguments are the first ones, in place), and the
 * operand stack of the call. Frames only remember where their part starts, so
 * a call needs no copying. The stack is allocated once, at its full size, and
 * the operating system only commits the pages that are used.
 *
 * A method call, a new and a super call push a frame in the same way as a
 * call of a function. The object that the method runs on (this) stays in the
 * callee slot of the frame, where the function would be, and the method reads
 * it from there. A frame made by new remembers that, because the value that new
 * gives is that object, whatever init returns.
 *
 * Errors are thrown as runtime_error by the object classes and by the vm. They
 * are caught in execute(), which adds the frames that it unwinds to the trace
 * and throws again, so that an error that passes through a native function
 * collects the frames of every level. run() catches it at the end.
 */

#include <opl/vm.h>
#include <opl/opcode.h>
#include <opl/object/integer.h>
#include <opl/object/function.h>      // first: it forward-declares code and cell
#include <opl/object/boolean.h>
#include <opl/object/cell.h>
#include <opl/object/class_object.h>
#include <opl/object/code.h>
#include <opl/object/dict.h>
#include <opl/object/list.h>
#include <opl/object/instance.h>
#include <opl/object/native_function.h>
#include <opl/object/null.h>
#include <opl/object/string.h>

#include "builtins.h"
#include "object/util.h"

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _MSC_VER
#define OPL_FORCE_INLINE __forceinline
#else
#define OPL_FORCE_INLINE inline __attribute__((always_inline))
#endif

namespace opl {
    namespace {
        // print(a, b, ...): the text of each argument, separated by a space, and a new line.
        object* native_print(vm& m, object** args, size_t argc) {
            for (size_t i = 0; i < argc; ++i) {
                if (i > 0) {
                    m.write(" ", 1);
                }
                const string* text = ops::to_string(m, args[i]);
                m.write(text->data(), text->size());
            }
            m.write("\n", 1);
            return null::get();
        }
    }

    namespace {
        // Numbers the vms from 1. Unlike an address, a number is never used
        // again, so a code object cannot take the cache of a dead vm for its own.
        std::atomic<uint64_t> next_vm_id{ 1 };
    }

    // Internal state of the vm (the pimpl implementation class).
    class _vm {
    public:
        static constexpr size_t STACK_SLOTS = size_t(1) << 20;
        static constexpr size_t MAX_FRAMES = 10000;

        // An active call. ip is the next instruction, except for the innermost
        // frame while it runs, where execute() keeps it in a local variable.
        struct frame {
            code* body;
            function* fn;       // nullptr for the program
            const uint8_t* ip;
            size_t base;        // index of local slot 0 in the stack
            bool ctor;          // made by new: the callee slot is the new object, which is the result
        };
        // Keeps count of the native functions that are running, for as long as it lives.
        class native_guard {
        public:
            explicit native_guard(_vm& _v) : v(_v) {
                v.native_depth++;
            }
            ~native_guard() {
                v.native_depth--;
            }
        private:
            _vm& v;
        };

        vm& owner;
        gc heap;
        // Code objects keep pointers to the values: an element of this map never
        // moves, and no global is ever removed.
        std::unordered_map<std::string, object*> globals;
        const uint64_t id = next_vm_id++;
        std::unique_ptr<object*[]> stack;       // not initialized: see ensure_stack()
        size_t sp = 0;                          // the next free slot
        std::vector<frame> frames;
        std::unordered_set<const code*> required;   // the files that this run has started
        vm::output_callback out = nullptr;
        void* out_user = nullptr;
        vm::input_callback in = nullptr;
        void* in_user = nullptr;
        std::string error;
        size_t error_line = 0;
        std::vector<std::string> trace;         // the frames of the error being thrown
        size_t native_depth = 0;
    public:
        explicit _vm(vm& _owner) : owner(_owner) {
        }
        void ensure_stack() {
            if (!stack) {
                // new without () leaves the memory alone, so the unused part costs nothing.
                stack.reset(new object*[STACK_SLOTS]);
                frames.reserve(MAX_FRAMES);     // so that a pointer to a frame stays valid
            }
        }
        // Collects garbage, if enough has built up. Only called where every
        // object in use can be found from the roots.
        void maybe_collect() {
            if (heap.should_collect()) {
                collect_garbage();
            }
        }
        void collect_garbage() {
            if (native_depth != 0) {
                return;
            }
            std::vector<object*> roots;
            roots.reserve(sp + globals.size() + 2 * frames.size());
            for (size_t i = 0; i < sp; ++i) {
                roots.push_back(stack[i]);      // nullptr (a slot not assigned yet) is skipped by the collector
            }
            for (const auto& entry : globals) {
                roots.push_back(entry.second);
            }
            for (const frame& f : frames) {
                roots.push_back(f.fn);
                roots.push_back(f.body);
            }
            heap.collect(roots.data(), roots.size());
        }
        // Starts a call. The callee (or the placeholder for it, or for a method
        // the object that it runs on) and the argc arguments are on the stack
        // already.
        void enter(code* body, function* fn, size_t argc, bool ctor = false) {
            if (argc != body->parameter_count()) {
                tools::fail("%s() takes %zu argument(s) but %zu were given",
                    body->name(), body->parameter_count(), argc);
            }
            if (frames.size() >= MAX_FRAMES) {
                tools::fail("maximum call depth exceeded");
            }
            const size_t base = sp - argc;
            if (base + body->local_count() + body->stack_size() > STACK_SLOTS) {
                tools::fail("stack overflow");
            }
            for (size_t i = argc; i < body->local_count(); ++i) {
                stack[base + i] = nullptr;      // not assigned yet
            }
            sp = base + body->local_count();
            frames.push_back({ body, fn, body->bytes(), base, ctor });
        }
        void add_to_trace(const frame& f) {
            const size_t offset = static_cast<size_t>(f.ip - 1 - f.body->bytes());
            const size_t line = f.body->line_at(offset);
            if (trace.empty()) {
                error_line = line;
            }
            std::string text = std::string("  at ") + f.body->name();
            if (line != 0) {
                text += ", line " + std::to_string(line);
            }
            if (f.body->file()[0] != '\0') {
                text += std::string(" in ") + f.body->file();
            }
            trace.push_back(text);
        }

        // The place of the global that a name of body means, or nullptr if there
        // is no such global. With create, a missing one is made, and the caller
        // must assign it.
        object** global_slot(code* body, size_t name, bool create) {
            object** slot = body->cached_global(id, name);
            if (slot) {
                return slot;
            }
            const char* text = body->get_name(name);
            if (create) {
                slot = &globals[text];
            } else {
                const auto it = globals.find(text);
                if (it == globals.end()) {
                    return nullptr;
                }
                slot = &it->second;
            }
            body->cache_global(id, name, slot);
            return slot;
        }

        // Fails unless the code of frame f may use this member. Nearly all
        // members that are used are public, and then there is nothing to do.
        static void check_member(const class_object::member& mem, const frame* f, size_t name) {
            if (mem.access != member_access::_public) {
                class_object::check_access(mem, f->body->get_name(name), f->fn ? f->fn->owner() : nullptr);
            }
        }

        // The member of cls that a name of body means, or nullptr.
        static const class_object::member* member_of(code* body, size_t name, const class_object* cls) {
            const void* hit = body->cached_member(name, cls->serial);
            if (hit) {
                return static_cast<const class_object::member*>(hit);
            }
            const class_object::member* found = cls->find(body->get_name(name));
            if (found) {
                body->cache_member(name, cls->serial, found);
            }
            return found;
        }

        // a op b for the common operators on two integers, or nullptr for
        // everything else, which the objects themselves handle.
        // Only integers that are held in their pointers are handled here, which
        // is nearly all of them.
        // Inlined into the loop by force: it is run for nearly every operator,
        // and compilers leave a function of this size out of line.
        OPL_FORCE_INLINE object* integer_result(binary_op op, const object* lhs, const object* rhs) {
            if (!ops::both_small(lhs, rhs)) {
                return nullptr;
            }
            const int64_t a = ops::small_value(lhs);
            const int64_t b = ops::small_value(rhs);
            // In uint64_t, which wraps, as integer::binary does.
            const uint64_t x = static_cast<uint64_t>(a);
            const uint64_t y = static_cast<uint64_t>(b);
            uint64_t result = 0;
            switch (op) {
            case binary_op::_add:   result = x + y; break;
            case binary_op::_sub:   result = x - y; break;
            case binary_op::_mul:   result = x * y; break;
            case binary_op::_b_and: result = x & y; break;
            case binary_op::_b_or:  result = x | y; break;
            case binary_op::_b_xor: result = x ^ y; break;
            // A zero or -1 divisor and a bad shift count are left to
            // integer::binary, which has the rules and the errors for them.
            case binary_op::_i_div:
            case binary_op::_mod: {
                const int64_t p = a;
                const int64_t q = b;
                if (q == 0 || q == -1) {
                    return nullptr;
                }
                // Rounds down, so the remainder has the sign of the divisor.
                const int64_t rest = p % q;
                const bool down = rest != 0 && ((rest < 0) != (q < 0));
                const int64_t value = (op == binary_op::_mod) ? (down ? rest + q : rest) : p / q - (down ? 1 : 0);
                return heap.make_integer(value);
            }
            case binary_op::_l_shift:
                if (y > 63) {
                    return nullptr;
                }
                result = x << y;
                break;
            case binary_op::_r_shift: {
                if (y > 63) {
                    return nullptr;
                }
                const int64_t p = a;
                return heap.make_integer(p < 0 ? ~(~p >> y) : p >> y);
            }
            default:                return nullptr;
            }
            return heap.make_integer(static_cast<int64_t>(result));
        }
        static bool compare_integers(compare_op op, int64_t a, int64_t b) {
            switch (op) {
            case compare_op::_lt: return a < b;
            case compare_op::_le: return a <= b;
            case compare_op::_gt: return a > b;
            default:              return a >= b;
            }
        }

        // Pushes the result of a comparison, or jumps at once when the next
        // instruction is JUMP_IF_FALSE, so that no boolean goes through the
        // stack. Code ends with RETURN, so there is always a next instruction.
        // The result goes into the slot on the top of the stack.
        void test(bool result, const uint8_t*& ip, const frame* f) {
            if (static_cast<opcode>(*ip) == opcode::_jump_if_false) {
                sp--;
                ip = result ? ip + 5 : f->body->bytes() + read_u32(ip + 1);
            } else {
                stack[sp - 1] = boolean::get(result);
            }
        }
        static bool compare_values(compare_op op, const object* lhs, const object* rhs) {
            return ops::both_small(lhs, rhs)
                ? compare_integers(op, ops::small_value(lhs), ops::small_value(rhs))
                : ops::compare(lhs, op, rhs);
        }

        // Runs until the frame at depth stop_depth + 1 returns, and gives its result.
        // The frames of that call are all gone then, and so are its stack slots.
        object* execute(size_t stop_depth) {
            vm& m = owner;
            frame* f = &frames.back();
            const uint8_t* ip = f->ip;
            const uint8_t* start = ip;          // the instruction that is running
            try {
                for (;;) {
                    start = ip;
                    switch (static_cast<opcode>(*ip++)) {
                    // ---- Constants ----
                    case opcode::_load_const: {
                        object* c = f->body->constant_at(read_u16(ip));
                        ip += 2;
                        stack[sp++] = c;
                        break;
                    }
                    case opcode::_load_string: {
                        object* c = f->body->constant_at(read_u16(ip));
                        ip += 2;
                        const string* text = static_cast<const string*>(c);
                        stack[sp++] = heap.make<string>(text->data(), text->size());
                        break;
                    }
                    case opcode::_load_true:
                        stack[sp++] = boolean::get(true);
                        break;
                    case opcode::_load_false:
                        stack[sp++] = boolean::get(false);
                        break;
                    case opcode::_load_null:
                        stack[sp++] = null::get();
                        break;

                    // ---- Variables ----
                    case opcode::_load_local: {
                        object* v = stack[f->base + read_u16(ip)];
                        ip += 2;
                        if (!v) {
                            tools::fail("internal error: a local variable was read before it was assigned");
                        }
                        stack[sp++] = v;
                        break;
                    }
                    case opcode::_store_local:
                        stack[f->base + read_u16(ip)] = stack[--sp];
                        ip += 2;
                        break;
                    case opcode::_new_cell:
                        stack[f->base + read_u16(ip)] = heap.make<cell>();
                        ip += 2;
                        break;
                    case opcode::_box_local: {
                        object*& slot = stack[f->base + read_u16(ip)];
                        slot = heap.make<cell>(slot);
                        ip += 2;
                        break;
                    }
                    case opcode::_load_boxed: {
                        object* v = static_cast<cell*>(stack[f->base + read_u16(ip)])->get();
                        ip += 2;
                        if (!v) {
                            tools::fail("internal error: a variable was read before it was assigned");
                        }
                        stack[sp++] = v;
                        break;
                    }
                    case opcode::_store_boxed:
                        static_cast<cell*>(stack[f->base + read_u16(ip)])->set(stack[--sp]);
                        ip += 2;
                        break;
                    case opcode::_load_free: {
                        object* v = f->fn->get_cell(read_u16(ip))->get();
                        ip += 2;
                        if (!v) {
                            tools::fail("internal error: a variable was read before it was assigned");
                        }
                        stack[sp++] = v;
                        break;
                    }
                    case opcode::_load_global: {
                        const size_t name = read_u16(ip);
                        ip += 2;
                        object** slot = f->body->cached_global(id, name);
                        if (!slot) {
                            slot = global_slot(f->body, name, false);
                        }
                        if (!slot) {
                            tools::fail("undefined variable '%s'", f->body->get_name(name));
                        }
                        stack[sp++] = *slot;
                        break;
                    }
                    case opcode::_store_global: {
                        const size_t name = read_u16(ip);
                        ip += 2;
                        object** slot = f->body->cached_global(id, name);
                        if (!slot) {
                            slot = global_slot(f->body, name, true);
                        }
                        *slot = stack[--sp];
                        break;
                    }
                    case opcode::_load_this:
                        stack[sp++] = stack[f->base - 1];       // the callee slot of a method
                        break;

                    // ---- Operators ----
                    case opcode::_unary: {
                        const unary_op op = static_cast<unary_op>(*ip++);
                        stack[sp - 1] = ops::unary(m, op, stack[sp - 1]);
                        break;
                    }
                    case opcode::_not:
                        stack[sp - 1] = boolean::get(!ops::truthy(stack[sp - 1]));
                        break;
                    case opcode::_to_bool:
                        stack[sp - 1] = boolean::get(ops::truthy(stack[sp - 1]));
                        break;
                    case opcode::_binary: {
                        const binary_op op = static_cast<binary_op>(*ip++);
                        object* rhs = stack[--sp];
                        object* result = integer_result(op, stack[sp - 1], rhs);
                        stack[sp - 1] = result ? result : ops::binary(m, stack[sp - 1], op, rhs);
                        break;
                    }
                    case opcode::_assign_op: {
                        const binary_op op = static_cast<binary_op>(*ip++);
                        object* rhs = stack[--sp];
                        object* result = integer_result(op, stack[sp - 1], rhs);
                        stack[sp - 1] = result ? result : ops::assign_op(m, stack[sp - 1], op, rhs);
                        break;
                    }
                    case opcode::_eq: {
                        object* rhs = stack[--sp];
                        test(ops::equals(stack[sp - 1], rhs), ip, f);
                        break;
                    }
                    case opcode::_ne: {
                        object* rhs = stack[--sp];
                        test(!ops::equals(stack[sp - 1], rhs), ip, f);
                        break;
                    }
                    case opcode::_compare: {
                        const compare_op op = static_cast<compare_op>(*ip++);
                        object* rhs = stack[--sp];
                        test(compare_values(op, stack[sp - 1], rhs), ip, f);
                        break;
                    }

                    // ---- Constant operands ----
                    case opcode::_load_literal:
                        stack[sp++] = f->body->constant_at(read_u16(ip));
                        ip += 2;
                        break;
                    case opcode::_binary_const: {
                        const binary_op op = static_cast<binary_op>(*ip);
                        object* rhs = f->body->constant_at(read_u16(ip + 1));
                        ip += 3;
                        object* result = integer_result(op, stack[sp - 1], rhs);
                        stack[sp - 1] = result ? result : ops::binary(m, stack[sp - 1], op, rhs);
                        break;
                    }
                    case opcode::_assign_const: {
                        const binary_op op = static_cast<binary_op>(*ip);
                        object* rhs = f->body->constant_at(read_u16(ip + 1));
                        ip += 3;
                        object* result = integer_result(op, stack[sp - 1], rhs);
                        stack[sp - 1] = result ? result : ops::assign_op(m, stack[sp - 1], op, rhs);
                        break;
                    }
                    case opcode::_compare_const: {
                        const compare_op op = static_cast<compare_op>(*ip);
                        const object* rhs = f->body->constant_at(read_u16(ip + 1));
                        ip += 3;
                        test(compare_values(op, stack[sp - 1], rhs), ip, f);
                        break;
                    }
                    case opcode::_update_local: {
                        object*& slot = stack[f->base + read_u16(ip)];
                        const binary_op op = static_cast<binary_op>(ip[2]);
                        object* rhs = f->body->constant_at(read_u16(ip + 3));
                        ip += 5;
                        if (!slot) {
                            tools::fail("internal error: a local variable was read before it was assigned");
                        }
                        object* result = integer_result(op, slot, rhs);
                        slot = result ? result : ops::assign_op(m, slot, op, rhs);
                        break;
                    }

                    // ---- Containers, indexing and members ----
                    case opcode::_build_dict: {
                        const size_t pairs = read_u16(ip);
                        ip += 2;
                        dict* d = heap.make<dict>();
                        object** items = &stack[sp - 2 * pairs];
                        for (size_t i = 0; i < pairs; ++i) {
                            d->set(m, items[2 * i], items[2 * i + 1]);
                        }
                        sp -= 2 * pairs;
                        stack[sp++] = d;
                        break;
                    }
                    case opcode::_build_list: {
                        const size_t count = read_u16(ip);
                        ip += 2;
                        list* l = heap.make<list>();
                        l->assign(&stack[sp - count], count);
                        heap.account(l->memory_size());
                        sp -= count;
                        stack[sp++] = l;
                        break;
                    }
                    case opcode::_get_index: {
                        object* key = stack[--sp];
                        stack[sp - 1] = ops::get_index(m, stack[sp - 1], key);
                        break;
                    }
                    case opcode::_set_index: {
                        object* value = stack[--sp];
                        object* key = stack[--sp];
                        object* target = stack[--sp];
                        ops::set_index(m, target, key, value);
                        break;
                    }
                    // A field of an instance is read and written here. Everything
                    // else, errors included, is left to the object.
                    case opcode::_get_attr: {
                        const size_t index = read_u16(ip);
                        ip += 2;
                        if (instance* o = object_cast<instance>(stack[sp - 1])) {
                            const class_object::member* mem = member_of(f->body, index, o->klass);
                            if (mem && mem->kind == member_kind::_field) {
                                check_member(*mem, f, index);
                                stack[sp - 1] = o->slots[mem->index];
                                break;
                            }
                        }
                        stack[sp - 1] = ops::get_attr(m, stack[sp - 1], f->body->get_name(index));
                        break;
                    }
                    case opcode::_set_attr: {
                        const size_t index = read_u16(ip);
                        ip += 2;
                        object* value = stack[--sp];
                        object* target = stack[--sp];
                        if (instance* o = object_cast<instance>(target)) {
                            const class_object::member* mem = member_of(f->body, index, o->klass);
                            if (mem && mem->kind == member_kind::_field) {
                                check_member(*mem, f, index);
                                o->slots[mem->index] = value;
                                break;
                            }
                        }
                        ops::set_attr(m, target, f->body->get_name(index), value);
                        break;
                    }
                    case opcode::_dup:
                        stack[sp] = stack[sp - 1];
                        sp++;
                        break;
                    case opcode::_dup2:
                        stack[sp] = stack[sp - 2];
                        stack[sp + 1] = stack[sp - 1];
                        sp += 2;
                        break;
                    case opcode::_pop:
                        sp--;
                        break;

                    // ---- Calls ----
                    case opcode::_call: {
                        const size_t argc = *ip++;
                        object* callee = stack[sp - argc - 1];
                        if (function* fn = object_cast<function>(callee)) {
                            maybe_collect();
                            f->ip = ip;
                            enter(fn->body(), fn, argc);
                            f = &frames.back();
                            ip = f->ip;
                        } else {
                            object* result = ops::call(m, callee, &stack[sp - argc], argc);
                            sp -= argc + 1;
                            stack[sp++] = result;
                        }
                        break;
                    }
                    case opcode::_call_method: {
                        const size_t index = read_u16(ip);
                        const size_t argc = ip[2];
                        ip += 3;
                        object* receiver = stack[sp - argc - 1];
                        object** args = &stack[sp - argc];
                        object* result = nullptr;
                        function* fn = nullptr;
                        switch (ops::type(receiver)) {
                        case object_type::_list:
                            result = static_cast<list*>(receiver)->call_builtin(m, f->body->builtin_at(index), f->body->get_name(index), args, argc);
                            break;
                        case object_type::_string:
                            result = static_cast<string*>(receiver)->call_builtin(m, f->body->builtin_at(index), f->body->get_name(index), args, argc);
                            break;
                        case object_type::_dict:
                            result = static_cast<dict*>(receiver)->call_builtin(m, f->body->builtin_at(index), f->body->get_name(index), args, argc);
                            break;
                        case object_type::_instance: {
                            const class_object* cls = static_cast<instance*>(receiver)->klass;
                            const class_object::member* mem = member_of(f->body, index, cls);
                            if (mem && (mem->kind == member_kind::_method || mem->kind == member_kind::_static_method)) {
                                check_member(*mem, f, index);
                                fn = mem->fn;
                                break;
                            }
                        }
                        [[fallthrough]];        // for the error
                        default: {
                            const char* name = f->body->get_name(index);
                            fn = ops::find_method(m, receiver, name);
                            if (!fn) {
                                result = ops::call_method(m, receiver, name, args, argc);
                            }
                            break;
                        }
                        }
                        if (fn) {
                            // A method written in opl: a frame, with the receiver as its callee.
                            maybe_collect();
                            f->ip = ip;
                            enter(fn->body(), fn, argc);
                            f = &frames.back();
                            ip = f->ip;
                        } else {
                            sp -= argc + 1;
                            stack[sp++] = result;
                        }
                        break;
                    }
                    case opcode::_call_super: {
                        const char* name = f->body->get_name(read_u16(ip));
                        const size_t argc = ip[2];
                        ip += 3;
                        // The base class of the class in which this code was written, and
                        // not of the class of the object: a method that is inherited
                        // from a middle class must go on to the base of that class.
                        class_object* home = f->fn ? f->fn->owner() : nullptr;
                        if (!home || !home->base()) {
                            tools::fail("internal error: super was used outside a method of a derived class");
                        }
                        function* fn = home->base()->lookup_method(name, home, true);
                        maybe_collect();
                        f->ip = ip;
                        enter(fn->body(), fn, argc);
                        f = &frames.back();
                        ip = f->ip;
                        break;
                    }
                    case opcode::_new: {
                        const size_t argc = *ip++;
                        class_object* cls = object_cast<class_object>(stack[sp - argc - 1]);
                        if (!cls) {
                            tools::fail("'%s' object is not a class", ops::type_name(stack[sp - argc - 1]));
                        }
                        function* init = cls->constructor(m.running_class());
                        if (!init && argc != 0) {
                            tools::fail("%s() takes 0 argument(s) but %zu were given", cls->name(), argc);
                        }
                        maybe_collect();                // the class and the arguments are on the stack
                        instance* made = heap.make<instance>(cls);
                        stack[sp - argc - 1] = made;    // takes the place of the class: it is this
                        if (init) {
                            f->ip = ip;
                            enter(init->body(), init, argc, true);
                            f = &frames.back();
                            ip = f->ip;
                        }
                        break;
                    }
                    case opcode::_make_function: {
                        object* c = f->body->constant_at(read_u16(ip));
                        const size_t count = ip[2];
                        ip += 3;
                        cell* cells[255];
                        for (size_t i = 0; i < count; ++i, ip += 3) {
                            const size_t index = read_u16(ip + 1);
                            cells[i] = ip[0] == static_cast<uint8_t>(capture_kind::_boxed)
                                ? static_cast<cell*>(stack[f->base + index])
                                : f->fn->get_cell(index);
                        }
                        function* made = heap.make<function>(static_cast<code*>(c), cells, count);
                        if (f->fn) {
                            made->set_owner(f->fn->owner());    // a function in a method belongs to its class
                        }
                        stack[sp++] = made;
                        break;
                    }
                    case opcode::_build_class: {
                        const char* class_name = f->body->get_name(read_u16(ip));
                        const bool has_base = ip[2] != 0;
                        const size_t count = read_u16(ip + 3);
                        const uint8_t* entries = ip + 5;        // count x { u8 flags, u16 name }
                        ip += 5 + 3 * count;
                        // The base class, then the function or the value of each member that has one.
                        size_t values = has_base ? 1 : 0;
                        for (size_t i = 0; i < count; ++i) {
                            if (static_cast<member_kind>(entries[3 * i] & 3) != member_kind::_field) {
                                values++;
                            }
                        }
                        object** items = &stack[sp - values];
                        class_object* base = nullptr;
                        size_t next = 0;
                        if (has_base) {
                            base = object_cast<class_object>(items[next++]);
                            if (!base) {
                                tools::fail("'%s' object cannot be a base class", ops::type_name(items[0]));
                            }
                        }
                        class_object* cls = heap.make<class_object>(class_name, base);
                        for (size_t i = 0; i < count; ++i) {
                            const uint8_t flags = entries[3 * i];
                            const char* name = f->body->get_name(read_u16(entries + 3 * i + 1));
                            const member_kind kind = static_cast<member_kind>(flags & 3);
                            const member_access access = static_cast<member_access>(flags >> 2);
                            switch (kind) {
                            case member_kind::_field:
                                cls->add_field(name, access);
                                break;
                            case member_kind::_method:
                            case member_kind::_static_method: {
                                function* fn = static_cast<function*>(items[next++]);
                                fn->set_owner(cls);
                                cls->add_method(name, access, fn, kind == member_kind::_static_method);
                                break;
                            }
                            case member_kind::_static_field:
                                cls->add_static_field(name, access, items[next++]);
                                break;
                            }
                        }
                        sp -= values;
                        stack[sp++] = cls;
                        break;
                    }
                    case opcode::_return: {
                        object* result = stack[--sp];
                        if (f->ctor) {
                            result = stack[f->base - 1];    // new gives the object, not what init returned
                        }
                        sp = f->base - 1;               // the callee goes too
                        frames.pop_back();
                        if (frames.size() == stop_depth) {
                            return result;
                        }
                        stack[sp++] = result;
                        f = &frames.back();
                        ip = f->ip;
                        break;
                    }

                    // ---- Required files ----
                    case opcode::_require: {
                        object* c = f->body->constant_at(read_u16(ip));
                        ip += 2;
                        code* body = static_cast<code*>(c);
                        stack[sp++] = null::get();      // where the callee would be
                        if (required.insert(body).second) {
                            maybe_collect();
                            f->ip = ip;
                            enter(body, nullptr, 0);    // its return replaces the null
                            f = &frames.back();
                            ip = f->ip;
                        }
                        break;
                    }

                    // ---- for loops ----
                    case opcode::_for_prep: {
                        object* x = stack[sp - 1];
                        const object_type type = ops::type(x);
                        if (type == object_type::_dict) {
                            // A copy of the keys, so the body may change the dict.
                            stack[sp - 1] = ops::call_method(m, x, "keys", nullptr, 0);
                        } else if (type != object_type::_list && type != object_type::_string) {
                            tools::fail("'%s' object cannot be used in 'for'", ops::type_name(x));
                        }
                        break;
                    }
                    case opcode::_for_next: {
                        object** slots = &stack[f->base + read_u16(ip)];
                        const uint8_t* target = f->body->bytes() + read_u32(ip + 2);
                        ip += 6;
                        int64_t at = 0;
                        ops::to_integer(slots[1], at);
                        const size_t i = static_cast<size_t>(at);
                        // The size is asked every time: the body may change a list.
                        object* item = nullptr;
                        if (const list* l = object_cast<list>(slots[0])) {
                            item = l->get(i);
                        } else if (const string* text = object_cast<string>(slots[0])) {
                            if (i < text->size()) {
                                item = heap.make<string>(text->data() + i, size_t{ 1 });
                            }
                        } else {
                            tools::fail("internal error: nothing to loop over");
                        }
                        if (item) {
                            slots[1] = heap.make_integer(at + 1);
                            stack[sp++] = item;
                        } else {
                            ip = target;
                        }
                        break;
                    }

                    // ---- Jumps ----
                    case opcode::_jump: {
                        const uint8_t* target = f->body->bytes() + read_u32(ip);
                        if (target <= start) {
                            maybe_collect();            // a jump back is a loop
                        }
                        ip = target;
                        break;
                    }
                    case opcode::_jump_if_false: {
                        const uint8_t* target = f->body->bytes() + read_u32(ip);
                        ip = ops::truthy(stack[--sp]) ? ip + 4 : target;
                        break;
                    }
                    case opcode::_jump_if_true: {
                        const uint8_t* target = f->body->bytes() + read_u32(ip);
                        ip = ops::truthy(stack[--sp]) ? target : ip + 4;
                        break;
                    }
                    case opcode::_jump_if_false_or_pop: {
                        const uint8_t* target = f->body->bytes() + read_u32(ip);
                        if (ops::truthy(stack[sp - 1])) {
                            sp--;
                            ip += 4;
                        } else {
                            ip = target;
                        }
                        break;
                    }
                    case opcode::_jump_if_true_or_pop: {
                        const uint8_t* target = f->body->bytes() + read_u32(ip);
                        if (ops::truthy(stack[sp - 1])) {
                            ip = target;
                        } else {
                            sp--;
                            ip += 4;
                        }
                        break;
                    }
                    default:
                        tools::fail("internal error: bad instruction %d", static_cast<int>(start[0]));
                    }
                }
            } catch (const runtime_error&) {
                f->ip = start + 1;                      // so that the line of this instruction is found
                while (frames.size() > stop_depth) {
                    add_to_trace(frames.back());
                    frames.pop_back();
                }
                throw;
            }
        }
    };

    vm::vm() : impl(new _vm(*this)) {
        // Shared by all vms and outside the collector, like true, false and null:
        // nothing refers to it that the collector would have to follow.
        static native_function print_function("print", native_print);
        impl->globals["print"] = &print_function;
        define_builtins(*this);
    }
    vm::~vm() {
        delete impl;
    }
    gc& vm::heap() {
        return impl->heap;
    }
    void vm::set_global(const char* name, object* value) {
        impl->globals[name] = value;
    }
    object* vm::get_global(const char* name) const {
        const auto it = impl->globals.find(name);
        return it == impl->globals.end() ? nullptr : it->second;
    }
    void vm::set_output(output_callback fn, void* user) {
        impl->out = fn;
        impl->out_user = user;
    }
    void vm::write(const char* text, size_t size) {
        if (impl->out) {
            impl->out(text, size, impl->out_user);
        } else {
            std::fwrite(text, 1, size, stdout);
        }
    }
    void vm::set_input(input_callback fn, void* user) {
        impl->in = fn;
        impl->in_user = user;
    }
    int vm::read() {
        if (impl->in) {
            return impl->in(impl->in_user);
        }
        std::fflush(stdout);                            // so that a prompt is seen
        const int c = std::getchar();
        return c == EOF ? -1 : c;
    }
    bool vm::run(code* program) {
        _vm& v = *impl;
        v.error.clear();
        v.error_line = 0;
        v.trace.clear();
        v.ensure_stack();
        v.sp = 0;
        v.frames.clear();
        v.required.clear();
        try {
            v.stack[v.sp++] = null::get();              // where the callee would be
            v.enter(program, nullptr, 0);
            v.execute(0);
        } catch (const runtime_error& e) {
            v.error = e.what();
            // A runaway recursion has thousands of frames: keep the innermost
            // and the outermost ones, which are the ones that tell something.
            constexpr size_t KEEP = 10;
            const size_t count = v.trace.size();
            for (size_t i = 0; i < count; ++i) {
                if (count > 2 * KEEP && i == KEEP) {
                    v.error += "\n  ... " + std::to_string(count - 2 * KEEP) + " more frames ...";
                    i = count - KEEP - 1;
                    continue;
                }
                v.error += "\n" + v.trace[i];
            }
            v.sp = 0;
            v.frames.clear();
            return false;
        }
        v.sp = 0;
        return true;
    }
    const char* vm::error_message() const {
        return impl->error.c_str();
    }
    size_t vm::error_line() const {
        return impl->error_line;
    }
    class_object* vm::running_class() const {
        const _vm& v = *impl;
        return (v.frames.empty() || !v.frames.back().fn) ? nullptr : v.frames.back().fn->owner();
    }
    object* vm::call_function(function* fn, object** args, size_t argc) {
        _vm& v = *impl;
        v.ensure_stack();
        if (v.frames.empty()) {
            v.trace.clear();                            // a call from outside any program
        }
        if (v.sp + argc + 1 > _vm::STACK_SLOTS) {
            tools::fail("stack overflow");
        }
        const size_t callee_index = v.sp;
        const size_t depth = v.frames.size();
        v.stack[v.sp++] = fn;
        for (size_t i = 0; i < argc; ++i) {
            v.stack[v.sp++] = args[i];
        }
        const _vm::native_guard guard(v);
        try {
            v.enter(fn->body(), fn, argc);
            return v.execute(depth);
        } catch (...) {
            v.sp = callee_index;
            throw;
        }
    }
}
