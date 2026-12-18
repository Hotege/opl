/**
 * @file dict.cpp
 * @brief Implementation of the dict type.
 *
 * An insertion ordered hash table in two parts:
 *   entries  the key, value and hash of each entry, in insertion order
 *   slots    an open addressing table (linear probing) of indices into entries
 *
 * Removing an entry leaves a hole in entries (its key becomes nullptr) and a
 * marker in slots, so that probe chains stay intact. The holes are squeezed
 * out by rebuild(), which runs when more than half of entries are holes, when
 * the table is too full, and before an entry is read by position.
 */

#include <opl/object/dict.h>
#include <opl/object/boolean.h>
#include <opl/object/integer.h>
#include <opl/object/null.h>
#include <opl/object/string.h>
#include <opl/vm.h>

#include "util.h"

#include <cstring>
#include <vector>

namespace opl {
    // Internal state of a dict (the pimpl implementation class).
    class _dict {
    public:
        struct entry {
            object* key;        // nullptr for a removed entry
            object* value;
            size_t hash;        // already mixed, see mix()
        };
        static constexpr size_t EMPTY = static_cast<size_t>(-1);        // never used
        static constexpr size_t REMOVED = static_cast<size_t>(-2);      // was used

        std::vector<entry> entries;
        std::vector<size_t> slots;      // size is 0 or a power of two
        size_t live = 0;                // entries that are not holes
        size_t used = 0;                // slots that are not EMPTY

        // std::hash of an integer is the integer itself, and a power of two
        // table would only look at its low bits. Spread the bits first.
        static size_t mix(size_t h) {
            uint64_t x = h;
            x ^= x >> 33;
            x *= 0xff51afd7ed558ccdULL;
            x ^= x >> 33;
            x *= 0xc4ceb9fe1a85ec53ULL;
            x ^= x >> 33;
            return static_cast<size_t>(x);
        }
        // Finds the entry of a key. Returns its index in entries, or EMPTY if
        // it is not there. Either way, free_slot receives the slot where the
        // key would be inserted. Needs a non-empty slots table.
        size_t find(const object* key, size_t hash, size_t& free_slot) const {
            const size_t mask = slots.size() - 1;
            size_t first_removed = EMPTY;
            for (size_t i = hash & mask;; i = (i + 1) & mask) {
                const size_t s = slots[i];
                if (s == EMPTY) {
                    free_slot = first_removed != EMPTY ? first_removed : i;
                    return EMPTY;
                }
                if (s == REMOVED) {
                    if (first_removed == EMPTY) {
                        first_removed = i;
                    }
                } else if (entries[s].hash == hash && entries[s].key->eql(key)) {
                    free_slot = i;
                    return s;
                }
            }
        }
        // Squeezes out the holes and rebuilds slots with room for at least
        // `want` entries, keeping the table at most a quarter full.
        void rebuild(size_t want) {
            size_t kept = 0;
            for (size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].key) {
                    entries[kept++] = entries[i];
                }
            }
            entries.resize(kept);
            size_t capacity = 8;
            while (capacity < want * 4) {
                capacity *= 2;
            }
            slots.assign(capacity, EMPTY);
            for (size_t i = 0; i < entries.size(); ++i) {
                size_t j = entries[i].hash & (capacity - 1);
                while (slots[j] != EMPTY) {
                    j = (j + 1) & (capacity - 1);
                }
                slots[j] = i;
            }
            live = kept;
            used = kept;
        }
        bool has_holes() const {
            return entries.size() != live;
        }
    };

    namespace {
        // dict.equals() and to_string() call themselves through the values, and
        // a dict can contain itself. Both are cut off at this depth, which also
        // keeps a very deep but finite nesting from overflowing the stack.
        constexpr size_t MAX_DEPTH = 100;
        thread_local size_t depth = 0;

        class depth_guard {
        public:
            explicit depth_guard(const char* what) {
                if (depth >= MAX_DEPTH) {
                    tools::fail("maximum nesting depth exceeded while %s a dict", what);
                }
                depth++;
            }
            ~depth_guard() {
                depth--;
            }
            depth_guard(const depth_guard&) = delete;
            depth_guard& operator=(const depth_guard&) = delete;
        };

        // The dicts that to_string() is busy with, to print {...} for a cycle.
        thread_local std::vector<const dict*> printing;

        // The text of a key or a value inside a dict: strings are quoted.
        std::string element_text(vm& m, const object* o) {
            if (auto s = dynamic_cast<const string*>(o)) {
                return tools::quote(s->data(), s->size());
            }
            const string* text = o->to_string(m);
            return std::string(text->data(), text->size());
        }
        void check_arguments(const char* name, size_t argc, size_t expected) {
            if (argc != expected) {
                tools::fail("%s() takes %zu argument(s) but %zu were given", name, expected, argc);
            }
        }
    }

    dict::dict() : impl(new _dict()) {
    }
    dict::~dict() {
        delete impl;
    }
    size_t dict::size() const {
        return impl->live;
    }
    object* dict::get(const object* key) const {
        if (impl->live == 0) {
            // Still reject a key that cannot be hashed, so d[{}] is an error
            // whether the dict is empty or not.
            key->hash();
            return nullptr;
        }
        size_t slot;
        const size_t found = impl->find(key, _dict::mix(key->hash()), slot);
        return found == _dict::EMPTY ? nullptr : impl->entries[found].value;
    }
    void dict::set(vm& m, object* key, object* value) {
        const size_t hash = _dict::mix(key->hash());    // may throw: done before any change
        // Keep the table at most half full, counting removed markers: a probe
        // needs an EMPTY slot to stop at.
        if (impl->slots.empty() || (impl->used + 1) * 2 > impl->slots.size()) {
            impl->rebuild(impl->live + 1);
        }
        size_t slot;
        const size_t found = impl->find(key, hash, slot);
        if (found != _dict::EMPTY) {
            impl->entries[found].value = value;     // keeps the old key and its place
            return;
        }
        // A string key is stored as a copy, so that changing the original
        // later cannot make the stored key disagree with its hash.
        if (auto s = dynamic_cast<string*>(key)) {
            key = m.heap().make<string>(s->data(), s->size());
        }
        if (impl->slots[slot] == _dict::EMPTY) {
            impl->used++;
        }
        impl->slots[slot] = impl->entries.size();
        impl->entries.push_back({ key, value, hash });
        impl->live++;
    }
    bool dict::remove(const object* key) {
        if (impl->live == 0) {
            key->hash();    // same check as get()
            return false;
        }
        size_t slot;
        const size_t found = impl->find(key, _dict::mix(key->hash()), slot);
        if (found == _dict::EMPTY) {
            return false;
        }
        impl->slots[slot] = _dict::REMOVED;
        impl->entries[found].key = nullptr;
        impl->entries[found].value = nullptr;
        impl->live--;
        if (impl->entries.size() > 16 && impl->live * 2 < impl->entries.size()) {
            impl->rebuild(impl->live);
        }
        return true;
    }
    void dict::clear() {
        impl->entries.clear();
        impl->slots.clear();
        impl->live = 0;
        impl->used = 0;
    }
    bool dict::get_entry(object*& key, object*& value, size_t index) const {
        if (index >= impl->live) {
            return false;
        }
        if (impl->has_holes()) {
            // Positions are only simple without holes. This does not change what
            // the dict contains, only how it is stored.
            impl->rebuild(impl->live);
        }
        key = impl->entries[index].key;
        value = impl->entries[index].value;
        return true;
    }
    const char* dict::type_name() const {
        return "dict";
    }
    bool dict::truthy() const {
        return impl->live != 0;
    }
    size_t dict::hash() const {
        tools::fail("unhashable type: 'dict'");
    }
    bool dict::equals(const object* rhs) const {
        auto other = dynamic_cast<const dict*>(rhs);
        if (!other) {
            return false;
        }
        if (other == this) {
            return true;
        }
        if (impl->live != other->impl->live) {
            return false;
        }
        depth_guard guard("comparing");
        for (const auto& e : impl->entries) {
            if (!e.key) {
                continue;
            }
            const object* theirs = other->get(e.key);
            if (!theirs || !e.value->equals(theirs)) {
                return false;
            }
        }
        return true;
    }
    string* dict::to_string(vm& m) const {
        for (const dict* d : printing) {
            if (d == this) {
                return m.heap().make<string>("{...}", 5);
            }
        }
        depth_guard guard("printing");
        printing.push_back(this);
        std::string text = "{";
        try {
            bool first = true;
            for (const auto& e : impl->entries) {
                if (!e.key) {
                    continue;
                }
                if (!first) {
                    text += ", ";
                }
                first = false;
                text += element_text(m, e.key) + ": " + element_text(m, e.value);
            }
        } catch (...) {
            printing.pop_back();
            throw;
        }
        printing.pop_back();
        text += "}";
        return m.heap().make<string>(text.data(), text.size());
    }
    object* dict::get_index(vm& m, object* key) {
        object* value = get(key);
        if (!value) {
            tools::fail("key not found: %s", element_text(m, key).c_str());
        }
        return value;
    }
    void dict::set_index(vm& m, object* key, object* value) {
        set(m, key, value);
    }
    object* dict::call_method(vm& m, const char* name, object** args, size_t argc) {
        if (std::strcmp(name, "size") == 0) {
            check_arguments(name, argc, 0);
            return m.heap().make<integer>(static_cast<int64_t>(size()));
        }
        if (std::strcmp(name, "has") == 0) {
            check_arguments(name, argc, 1);
            return boolean::get(get(args[0]) != nullptr);
        }
        if (std::strcmp(name, "remove") == 0) {
            check_arguments(name, argc, 1);
            if (!remove(args[0])) {
                tools::fail("key not found: %s", element_text(m, args[0]).c_str());
            }
            return null::get();
        }
        if (std::strcmp(name, "clear") == 0) {
            check_arguments(name, argc, 0);
            clear();
            return null::get();
        }
        return object::call_method(m, name, args, argc);
    }
    void dict::trace(gc& g) {
        for (const auto& e : impl->entries) {
            if (e.key) {
                g.mark(e.key);
                g.mark(e.value);
            }
        }
    }
}
