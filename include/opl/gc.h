/**
 * @file gc.h
 * @brief The garbage collector: allocates objects and frees the ones that can
 *        no longer be reached (mark and sweep).
 */

#ifndef _OPL_GC_
#define _OPL_GC_

#include "object/object.h"

#include <utility>

namespace opl {
    /**
     * @brief Owner of every object of an opl program.
     *
     * Objects are made with make() and freed only by collect() or when the
     * collector is destroyed. Nothing is ever freed by make(), so a pointer
     * held on the C++ stack stays valid for as long as no collect() runs. The
     * vm calls collect() only at a safe point, where every live object is
     * reachable from the roots it passes in.
     *
     * Marking uses a work list instead of recursion, so a very deep chain of
     * objects cannot overflow the C++ stack.
     *
     * Not copyable. Objects that are not made by this collector (boolean::get
     * and null::get) are never freed by it.
     */
    class OPL_EXPORT gc final {
    public:
        gc();
        /** @brief Frees every object that is still alive. */
        ~gc();
        gc(const gc&) = delete;
        gc& operator=(const gc&) = delete;

        /** @brief Makes an object of type T, which is freed by this collector. */
        template<class T, class... Args>
        T* make(Args&&... args) {
            T* o = new T(std::forward<Args>(args)...);
            link(o);
            account(o->memory_size());
            return o;
        }
        /**
         * @brief An integer with this value: what + and the other operators
         *        give. Use it rather than make<integer>().
         *
         * Integers are immutable, so a small one is made once and then shared,
         * and the memory of one that was freed is used again.
         */
        integer* make_integer(int64_t value);
        /**
         * @brief A fixed with this value. Use it rather than make<fixed>(): the
         *        memory of one that was freed is used again.
         */
        fixed* make_fixed(double value);
        /**
         * @brief Marks an object as reachable and queues it to be traced.
         *
         * Called by object::trace() for every object it refers to. nullptr and
         * an object that is already marked are ignored.
         */
        void mark(object* o);
        /** @brief Number of objects that are alive. */
        size_t count() const;
        /**
         * @brief Tells the collector that the contents of an object grew by
         *        about this many bytes, so that a program that makes few but
         *        large objects is collected too.
         */
        void account(size_t added);
        /**
         * @brief Whether enough objects or bytes were made since the last collection to
         *        make another one worthwhile. Only a hint.
         */
        bool should_collect() const {
            return due;             // inline: the vm asks at every call and loop
        }
        /**
         * @brief Frees every object that cannot be reached from the roots.
         * @param roots      The objects that are known to be in use: the stack,
         *                   the global variables and so on. May be nullptr if
         *                   root_count is 0. nullptr entries are skipped.
         * @param root_count Number of roots.
         */
        void collect(object* const* roots, size_t root_count);
    private:
        void link(object* o);
        class _gc* impl;        // pimpl: the actual state is defined in gc.cpp
        bool due = false;       // see should_collect()
    };
}

#endif
