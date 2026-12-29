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
#include <opl/object/fixed.h>
#include <opl/object/integer.h>

#include <algorithm>
#include <iterator>
#include <vector>

// With AddressSanitizer a block in the pool is poisoned, so that using an
// object after it was freed is still reported.
#if defined(__SANITIZE_ADDRESS__)
#define OPL_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define OPL_ASAN 1
#endif
#endif
#ifdef OPL_ASAN
#include <sanitizer/asan_interface.h>
#define OPL_POISON(p, n) ASAN_POISON_MEMORY_REGION(p, n)
#define OPL_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION(p, n)
#else
#define OPL_POISON(p, n) ((void)(p), (void)(n))
#define OPL_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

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
        // At most this many dead integers, and as many fixeds, are kept to be
        // used again.
        static constexpr size_t MAX_SPARE = 65536;
        // Free blocks are kept up to this many bytes, or up to as many as the
        // live objects take when that is more.
        static constexpr size_t MIN_POOL = 8 * 1024 * 1024;

        // A free block of the pool, linked to the next one of its size.
        struct free_block {
            free_block* next;
        };

        // Dead objects of one type, linked through gc_next.
        struct spares {
            object* head = nullptr;
            size_t count = 0;
        };

        free_block* blocks[gc::MAX_BLOCK / gc::BLOCK_STEP] = {};
        size_t pooled = 0;                  // bytes in blocks
        size_t pool_limit = MIN_POOL;
        integer* small[SMALL_MAX - SMALL_MIN + 1] = {};
        spares integers;
        spares fixeds;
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
            destroy(o);
            o = next;
        }
        for (integer* i : impl->small) {
            delete i;
        }
        for (object* first : { impl->integers.head, impl->fixeds.head }) {
            for (o = first; o;) {
                object* next = o->gc_next;
                destroy(o);
                o = next;
            }
        }
        for (size_t i = 0; i < std::size(impl->blocks); ++i) {
            for (_gc::free_block* b = impl->blocks[i]; b;) {
                OPL_UNPOISON(b, (i + 1) * BLOCK_STEP);
                _gc::free_block* next = b->next;
                ::operator delete(b);
                b = next;
            }
        }
        delete impl;
    }
    void* gc::take_block(size_t size) {
        _gc::free_block*& first = impl->blocks[size / BLOCK_STEP - 1];
        if (!first) {
            return ::operator new(size);
        }
        _gc::free_block* b = first;
        OPL_UNPOISON(b, size);
        first = b->next;
        impl->pooled -= size;
        return b;
    }
    void gc::give_block(void* memory, size_t size) noexcept {
        if (impl->pooled + size > impl->pool_limit) {
            ::operator delete(memory);
            return;
        }
        _gc::free_block*& first = impl->blocks[size / BLOCK_STEP - 1];
        first = ::new (memory) _gc::free_block{ first };
        impl->pooled += size;
        OPL_POISON(memory, size);
    }
    // Frees blocks until the pool is within its limit again.
    void gc::trim_pool() noexcept {
        for (size_t i = std::size(impl->blocks); i-- > 0 && impl->pooled > impl->pool_limit;) {
            const size_t size = (i + 1) * BLOCK_STEP;
            while (impl->blocks[i] && impl->pooled > impl->pool_limit) {
                _gc::free_block* b = impl->blocks[i];
                OPL_UNPOISON(b, size);
                impl->blocks[i] = b->next;
                impl->pooled -= size;
                ::operator delete(b);
            }
        }
    }
    void gc::destroy(object* o) noexcept {
        const size_t size = o->gc_block;
        if (size == 0) {
            delete o;
            return;
        }
        void* memory = dynamic_cast<void*>(o);     // where the block starts
        o->~object();
        give_block(memory, size);
    }
    void gc::link(object* o) {
        o->gc_next = impl->head;
        impl->head = o;
        impl->count++;
        due = due || impl->count >= impl->threshold;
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
        if (!impl->integers.head) {
            return make<integer>(value);
        }
        integer* i = static_cast<integer*>(impl->integers.head);
        impl->integers.head = i->gc_next;
        impl->integers.count--;
        i->val = value;
        link(i);
        return i;
    }
    fixed* gc::make_fixed(double value) {
        if (!impl->fixeds.head) {
            return make<fixed>(value);
        }
        fixed* f = static_cast<fixed*>(impl->fixeds.head);
        impl->fixeds.head = f->gc_next;
        impl->fixeds.count--;
        f->val = value;
        link(f);
        return f;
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
    void gc::account(size_t added) {
        impl->bytes += added;
        due = due || impl->bytes >= impl->byte_threshold;
    }
    void gc::collect(object* const* roots, size_t root_count) {
        for (size_t i = 0; i < root_count; ++i) {
            mark(roots[i]);
        }
        size_t live_blocks = 0;
        while (!impl->gray.empty()) {
            object* o = impl->gray.back();
            impl->gray.pop_back();
            live_blocks += o->gc_block;
            o->trace(*this);
        }
        impl->pool_limit = std::max(_gc::MIN_POOL, live_blocks);
        trim_pool();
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
                _gc::spares* keep = o->type() == object_type::_integer ? &impl->integers
                    : o->type() == object_type::_fixed ? &impl->fixeds : nullptr;
                if (keep && keep->count < _gc::MAX_SPARE) {
                    o->gc_next = keep->head;
                    keep->head = o;
                    keep->count++;
                } else {
                    destroy(o);
                }
                impl->count--;
            }
        }
        impl->threshold = std::max(_gc::MIN_THRESHOLD, impl->count * 2);
        impl->bytes = alive;
        impl->byte_threshold = std::max(_gc::MIN_BYTES, alive * 2);
        due = false;
    }
}
