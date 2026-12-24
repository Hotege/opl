/**
 * @file serializer.cpp
 * @brief Implementation of the bytecode file (see serializer.h for the layout).
 */

#include <opl/serializer.h>
#include <opl/gc.h>
#include <opl/vm.h>
#include <opl/object/code.h>
#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/string.h>

#include "verifier.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace opl {
    namespace {
        namespace fs = std::filesystem;

        constexpr char MAGIC[4] = { '\x7f', 'O', 'P', 'L' };
        constexpr size_t HEADER_SIZE = 16;
        constexpr uint16_t FLAG_LINES = 1;

        // Limits of the compiler and the vm. A file beyond them is not valid.
        constexpr size_t MAX_PARAMETERS = 255;
        constexpr size_t MAX_INDEXED = 65536;           // locals, names and constants
        constexpr size_t MAX_STACK = size_t(1) << 20;

        enum tag : uint8_t {
            TAG_INTEGER = 1,
            TAG_FIXED = 2,
            TAG_STRING = 3,
            TAG_CODE = 4,
        };

        uint32_t crc32(const char* data, size_t size) {
            uint32_t crc = 0xffffffffu;
            for (size_t i = 0; i < size; ++i) {
                crc ^= static_cast<uint8_t>(data[i]);
                for (int bit = 0; bit < 8; ++bit) {
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
                }
            }
            return crc ^ 0xffffffffu;
        }

        // Appends the low size bytes of value, the least significant one first.
        void put(std::string& out, uint64_t value, size_t size) {
            for (size_t i = 0; i < size; ++i) {
                out.push_back(static_cast<char>(value >> (8 * i)));
            }
        }

        // Builds the string table and the code table of a program.
        class writer {
        private:
            const bool strip;
            std::vector<std::string> strings;
            std::unordered_map<std::string, uint32_t> string_index;
            std::unordered_map<const code*, uint32_t> code_index;
            std::string codes;
        public:
            explicit writer(bool _strip) : strip(_strip) {
            }
            // Writes c after the code that it refers to, and gives its index.
            uint32_t add(const code* c) {
                const auto found = code_index.find(c);
                if (found != code_index.end()) {
                    return found->second;
                }
                std::string out;
                put(out, intern(c->name()), 4);
                put(out, intern(c->file()), 4);
                put(out, c->local_count(), 4);
                put(out, c->stack_size(), 4);
                put(out, c->parameter_count(), 2);
                for (size_t i = 0; i < c->parameter_count(); ++i) {
                    put(out, intern(c->get_parameter(i)), 4);
                }
                put(out, c->name_count(), 4);
                for (size_t i = 0; i < c->name_count(); ++i) {
                    put(out, intern(c->get_name(i)), 4);
                }
                put(out, c->constant_count(), 4);
                for (size_t i = 0; i < c->constant_count(); ++i) {
                    object* value = nullptr;
                    c->get_constant(value, i);
                    constant(out, value);
                }
                put(out, c->byte_count(), 4);
                out.append(reinterpret_cast<const char*>(c->bytes()), c->byte_count());
                if (!strip) {
                    put(out, c->line_count(), 4);
                    for (size_t i = 0; i < c->line_count(); ++i) {
                        size_t offset = 0;
                        size_t line = 0;
                        c->get_line(i, offset, line);
                        put(out, offset, 4);
                        put(out, line, 4);
                    }
                }
                codes += out;
                const uint32_t index = static_cast<uint32_t>(code_index.size());
                code_index[c] = index;
                return index;
            }
            // The whole file.
            std::string finish() const {
                std::string payload;
                put(payload, strings.size(), 4);
                for (const std::string& s : strings) {
                    put(payload, s.size(), 4);
                    payload += s;
                }
                put(payload, code_index.size(), 4);
                payload += codes;

                std::string out(MAGIC, sizeof(MAGIC));
                put(out, BYTECODE_VERSION, 2);
                put(out, strip ? 0 : FLAG_LINES, 2);
                put(out, payload.size(), 4);
                put(out, crc32(payload.data(), payload.size()), 4);
                return out + payload;
            }
        private:
            uint32_t intern(const std::string& s) {
                const auto added = string_index.emplace(s, static_cast<uint32_t>(strings.size()));
                if (added.second) {
                    strings.push_back(s);
                }
                return added.first->second;
            }
            void constant(std::string& out, object* value) {
                if (const integer* i = dynamic_cast<const integer*>(value)) {
                    put(out, TAG_INTEGER, 1);
                    put(out, static_cast<uint64_t>(i->value()), 8);
                } else if (const fixed* f = dynamic_cast<const fixed*>(value)) {
                    const double number = f->value();
                    uint64_t bits = 0;
                    std::memcpy(&bits, &number, sizeof(bits));
                    put(out, TAG_FIXED, 1);
                    put(out, bits, 8);
                } else if (const string* s = dynamic_cast<const string*>(value)) {
                    put(out, TAG_STRING, 1);
                    put(out, intern(std::string(s->data(), s->size())), 4);
                } else {
                    // The compiler makes no other kind of constant than code.
                    const uint32_t index = add(static_cast<const code*>(value));
                    put(out, TAG_CODE, 1);
                    put(out, index, 4);
                }
            }
        };

        // Reads the payload. After the first read past the end, ok is false and
        // every read gives 0.
        class reader {
        private:
            const char* at;
            const char* end;
        public:
            bool ok = true;

            reader(const char* data, size_t size) : at(data), end(data + size) {
            }
            bool finished() const {
                return at == end;
            }
            const char* take(size_t size) {
                if (!ok || size > static_cast<size_t>(end - at)) {
                    ok = false;
                    return nullptr;
                }
                const char* from = at;
                at += size;
                return from;
            }
            uint64_t get(size_t size) {
                const char* from = take(size);
                uint64_t value = 0;
                for (size_t i = 0; from && i < size; ++i) {
                    value |= static_cast<uint64_t>(static_cast<uint8_t>(from[i])) << (8 * i);
                }
                return value;
            }
            // A count of at most limit entries. Every entry takes at least a
            // byte, so a count can never be larger than what is left.
            size_t count(size_t size, size_t limit) {
                const uint64_t n = get(size);
                if (n > limit || n > static_cast<uint64_t>(end - at)) {
                    ok = false;
                    return 0;
                }
                return static_cast<size_t>(n);
            }
        };

        class parser_of_file {
        private:
            gc& heap;
            reader in;
            const bool lines;
            std::vector<std::string> strings;
        public:
            std::vector<code*> table;

            parser_of_file(gc& _heap, const char* data, size_t size, bool _lines)
                : heap(_heap), in(data, size), lines(_lines) {
            }
            bool parse() {
                const size_t string_count = in.count(4, SIZE_MAX);
                for (size_t i = 0; in.ok && i < string_count; ++i) {
                    const size_t size = static_cast<size_t>(in.get(4));
                    const char* from = in.take(size);
                    if (from) {
                        strings.emplace_back(from, size);
                    }
                }
                const size_t code_count = in.count(4, SIZE_MAX);
                for (size_t i = 0; in.ok && i < code_count; ++i) {
                    one_code();
                }
                return in.ok && in.finished();
            }
        private:
            const std::string& string_at() {
                static const std::string none;
                const uint64_t i = in.get(4);
                if (i >= strings.size()) {
                    in.ok = false;
                    return none;
                }
                return strings[static_cast<size_t>(i)];
            }
            // A string that is used as a C string, so it cannot hold a NUL.
            const char* name_at() {
                const std::string& s = string_at();
                if (s.find('\0') != std::string::npos) {
                    in.ok = false;
                }
                return s.c_str();
            }
            void one_code() {
                code* c = heap.make<code>(name_at());
                c->set_file(name_at());
                const uint64_t locals = in.get(4);
                const uint64_t stack = in.get(4);
                if (locals > MAX_INDEXED || stack > MAX_STACK) {
                    in.ok = false;
                    return;
                }
                c->set_local_count(static_cast<size_t>(locals));
                c->set_stack_size(static_cast<size_t>(stack));

                const size_t parameters = in.count(2, MAX_PARAMETERS);
                for (size_t i = 0; in.ok && i < parameters; ++i) {
                    c->add_parameter(name_at());
                }
                const size_t names = in.count(4, MAX_INDEXED);
                for (size_t i = 0; in.ok && i < names; ++i) {
                    // A repeated name would shift the indices of the later ones.
                    if (c->add_name(name_at()) != i) {
                        in.ok = false;
                    }
                }
                const size_t constants = in.count(4, MAX_INDEXED);
                for (size_t i = 0; in.ok && i < constants; ++i) {
                    one_constant(c);
                }
                const size_t size = in.count(4, SIZE_MAX);
                const char* bytes = in.take(size);
                for (size_t i = 0; bytes && i < size; ++i) {
                    c->emit(static_cast<uint8_t>(bytes[i]));
                }
                if (lines) {
                    const size_t records = in.count(4, SIZE_MAX);
                    uint64_t last = 0;
                    for (size_t i = 0; in.ok && i < records; ++i) {
                        const uint64_t offset = in.get(4);
                        const uint64_t line = in.get(4);
                        if (offset < last) {
                            in.ok = false;
                            break;
                        }
                        last = offset;
                        c->add_line(static_cast<size_t>(offset), static_cast<size_t>(line));
                    }
                }
                table.push_back(c);
            }
            void one_constant(code* c) {
                switch (in.get(1)) {
                case TAG_INTEGER:
                    c->add_constant(heap.make<integer>(static_cast<int64_t>(in.get(8))));
                    break;
                case TAG_FIXED: {
                    const uint64_t bits = in.get(8);
                    double number = 0;
                    std::memcpy(&number, &bits, sizeof(number));
                    c->add_constant(heap.make<fixed>(number));
                    break;
                }
                case TAG_STRING: {
                    const std::string& s = string_at();
                    c->add_constant(heap.make<string>(s.data(), s.size()));
                    break;
                }
                case TAG_CODE: {
                    const uint64_t i = in.get(4);
                    if (i >= table.size()) {
                        in.ok = false;      // only an earlier entry
                        break;
                    }
                    c->add_constant(table[static_cast<size_t>(i)]);
                    break;
                }
                default:
                    in.ok = false;
                    break;
                }
            }
        };

        // Creates a new file beside path and writes data to it.
        bool write_beside(const std::string& path, const std::string& data, std::string& made) {
            for (int attempt = 0; attempt < 100; ++attempt) {
                made = path + ".tmp" + std::to_string(attempt);
                // "x": fails if the file is there, so no file of the user is overwritten.
                std::FILE* file = std::fopen(made.c_str(), "wbx");
                if (!file) {
                    std::error_code ec;
                    if (fs::exists(made, ec)) {
                        continue;
                    }
                    return false;
                }
                const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
                const bool closed = std::fclose(file) == 0;
                if (!written || !closed) {
                    std::remove(made.c_str());
                    return false;
                }
                return true;
            }
            return false;
        }
    }

    // Internal state of the serializer (the pimpl implementation class).
    class _serializer {
    public:
        vm& machine;
        std::string error;      // empty means no error

        explicit _serializer(vm& _vm) : machine(_vm) {
        }
        bool fail(const char* path, const std::string& message) {
            error = std::string(path) + ": " + message;
            return false;
        }
    };

    serializer::serializer(vm& _vm) : impl(new _serializer(_vm)) {
    }
    serializer::~serializer() {
        delete impl;
    }
    bool serializer::is_bytecode_file(const char* path) {
        std::ifstream in(path ? path : "", std::ios::binary);
        char head[sizeof(MAGIC)] = {};
        return in.read(head, sizeof(head)) && std::memcmp(head, MAGIC, sizeof(MAGIC)) == 0;
    }
    bool serializer::save_file(const code* program, const char* path, bool strip) {
        impl->error.clear();
        const char* target = path ? path : "";
        if (!program) {
            return impl->fail(target, "there is no code to write");
        }
        writer out(strip);
        out.add(program);
        const std::string data = out.finish();
        if (data.size() - HEADER_SIZE > UINT32_MAX) {
            return impl->fail(target, "the program is too large for a bytecode file");
        }
        std::string temporary;
        if (!write_beside(target, data, temporary)) {
            return impl->fail(target, "cannot write the file");
        }
        std::error_code ec;
        fs::rename(temporary, target, ec);
        if (ec) {
            std::remove(temporary.c_str());
            return impl->fail(target, "cannot write the file");
        }
        return true;
    }
    code* serializer::load_file(const char* path) {
        impl->error.clear();
        const char* source = path ? path : "";
        const auto fail = [&](const std::string& message) -> code* {
            impl->fail(source, message);
            return nullptr;
        };
        std::error_code ec;
        std::ifstream in(source, std::ios::binary);
        if (!in || !fs::is_regular_file(source, ec)) {
            return fail("cannot open the file");
        }
        const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (data.size() < sizeof(MAGIC) || std::memcmp(data.data(), MAGIC, sizeof(MAGIC)) != 0) {
            return fail("not a bytecode file");
        }
        if (data.size() < HEADER_SIZE) {
            return fail("the file is damaged: it is cut off");
        }
        reader header(data.data() + sizeof(MAGIC), HEADER_SIZE - sizeof(MAGIC));
        const uint64_t version = header.get(2);
        const uint64_t flags = header.get(2);
        const uint64_t size = header.get(4);
        const uint64_t checksum = header.get(4);
        if (version != BYTECODE_VERSION) {
            return fail("unsupported bytecode version " + std::to_string(version) +
                " (expected " + std::to_string(BYTECODE_VERSION) + ")");
        }
        const char* payload = data.data() + HEADER_SIZE;
        if (size != data.size() - HEADER_SIZE) {
            return fail("the file is damaged: the size is wrong");
        }
        if (checksum != crc32(payload, static_cast<size_t>(size))) {
            return fail("the file is damaged: the checksum is wrong");
        }
        if ((flags & ~static_cast<uint64_t>(FLAG_LINES)) != 0) {
            return fail("the file is damaged: unknown flags");
        }
        // The vm collects only while it runs, so the objects stay valid here.
        parser_of_file parsed(impl->machine.heap(), payload, static_cast<size_t>(size), (flags & FLAG_LINES) != 0);
        if (!parsed.parse()) {
            return fail("the file is damaged: bad layout");
        }
        const std::string problem = verify_code(parsed.table);
        if (!problem.empty()) {
            return fail("the file is damaged: " + problem);
        }
        return parsed.table.back();
    }
    const char* serializer::error_message() const {
        return impl->error.c_str();
    }
}
