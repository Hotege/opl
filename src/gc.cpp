/**
 * @file gc.cpp
 * @brief Implementation of the mark and sweep collector.
 *
 * All objects are kept in one intrusive singly linked list (object::gc_next).
 * collect() has two phases:
 *   mark   the roots are marked, then the work list is drained: each object
 *          taken from it is traced, which marks the objects it refers to
 *   sweep  the list is walked once: marked objects are unmarked, the others
 *          are unlinked and deleted
 */

#include <opl/gc.h>

#include <algorithm>
#include <vector>

namespace opl {
    // Internal state of the collector (the pimpl implementation class).
    class _gc {
    public:
        // Collect once this many objects are alive; adjusted after every collection.
        static constexpr size_t MIN_THRESHOLD = 1024;

        object* head = nullptr;             // newest object first
        size_t count = 0;                   // objects in the list
        size_t threshold = MIN_THRESHOLD;   // see gc::should_collect()
        std::vector<object*> gray;          // marked, but not traced yet
    };

    gc::gc() : impl(new _gc()) {
    }
    gc::~gc() {
        object* o = impl->head;
        while (o) {
            object* next = o->gc_next;
            delete o;
            o = next;
        }
        delete impl;
    }
    void gc::link(object* o) {
        o->gc_next = impl->head;
        impl->head = o;
        impl->count++;
    }
    void gc::mark(object* o) {
        if (!o || o->gc_marked) {
            return;
        }
        o->gc_marked = true;
        impl->gray.push_back(o);
    }
    size_t gc::count() const {
        return impl->count;
    }
    bool gc::should_collect() const {
        return impl->count >= impl->threshold;
    }
    void gc::collect(object* const* roots, size_t root_count) {
        for (size_t i = 0; i < root_count; ++i) {
            mark(roots[i]);
        }
        while (!impl->gray.empty()) {
            object* o = impl->gray.back();
            impl->gray.pop_back();
            o->trace(*this);
        }
        // Sweep. link points at the pointer that refers to o, so o can be
        // unlinked without a separate previous pointer.
        object** link = &impl->head;
        while (*link) {
            object* o = *link;
            if (o->gc_marked) {
                o->gc_marked = false;
                link = &o->gc_next;
            } else {
                *link = o->gc_next;
                delete o;
                impl->count--;
            }
        }
        impl->threshold = std::max(_gc::MIN_THRESHOLD, impl->count * 2);
    }
}
