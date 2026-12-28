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
#include <opl/object/integer.h>

#include <algorithm>
#include <vector>

namespace opl {
    // Internal state of the collector (the pimpl implementation class).
    class _gc {
    public:
        // Collect once this many objects are alive; adjusted after every collection.
        static constexpr size_t MIN_THRESHOLD = 1024;
        // Or once the contents of the objects take this many bytes.
        static constexpr size_t MIN_BYTES = 8 * 1024 * 1024;

        // The integers in this range are made once, when first asked for. They
        // are not in the list and stay marked, so the collector leaves them alone.
        static constexpr int64_t SMALL_MIN = -128;
        static constexpr int64_t SMALL_MAX = 1023;
        // At most this many dead integers are kept to be used again.
        static constexpr size_t MAX_SPARE = 65536;

        integer* small[SMALL_MAX - SMALL_MIN + 1] = {};
        object* spare = nullptr;            // dead integers, linked through gc_next
        size_t spare_count = 0;
        object* head = nullptr;             // newest object first
        size_t count = 0;                   // objects in the list
        size_t threshold = MIN_THRESHOLD;   // see gc::should_collect()
        std::vector<object*> gray;          // marked, but not traced yet
        size_t bytes = 0;                   // contents: alive at the last collection, plus added since
        size_t byte_threshold = MIN_BYTES;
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
        for (integer* i : impl->small) {
            delete i;
        }
        for (o = impl->spare; o;) {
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
    integer* gc::make_integer(int64_t value) {
        if (value >= _gc::SMALL_MIN && value <= _gc::SMALL_MAX) {
            integer*& shared = impl->small[value - _gc::SMALL_MIN];
            if (!shared) {
                shared = new integer(value);
                shared->gc_marked = true;
            }
            return shared;
        }
        if (!impl->spare) {
            return make<integer>(value);
        }
        integer* i = static_cast<integer*>(impl->spare);
        impl->spare = i->gc_next;
        impl->spare_count--;
        i->val = value;
        link(i);
        return i;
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
        return impl->count >= impl->threshold || impl->bytes >= impl->byte_threshold;
    }
    void gc::account(size_t added) {
        impl->bytes += added;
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
        size_t alive = 0;
        while (*link) {
            object* o = *link;
            if (o->gc_marked) {
                o->gc_marked = false;
                alive += o->memory_size();
                link = &o->gc_next;
            } else {
                *link = o->gc_next;
                if (o->type() == object_type::_integer && impl->spare_count < _gc::MAX_SPARE) {
                    o->gc_next = impl->spare;
                    impl->spare = o;
                    impl->spare_count++;
                } else {
                    delete o;
                }
                impl->count--;
            }
        }
        impl->threshold = std::max(_gc::MIN_THRESHOLD, impl->count * 2);
        impl->bytes = alive;
        impl->byte_threshold = std::max(_gc::MIN_BYTES, alive * 2);
    }
}
