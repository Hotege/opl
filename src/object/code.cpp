/**
 * @file code.cpp
 * @brief Implementation of the code type.
 */

#include <opl/object/code.h>
#include <opl/gc.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace opl {
    // Internal state of a code object (the pimpl implementation class).
    class _code {
    public:
        std::string name;
        std::vector<uint8_t> bytes;
        std::vector<object*> constants;
        std::vector<std::string> names;
        std::unordered_map<std::string, size_t> name_index;     // name -> position in names
        std::vector<std::string> parameters;
        size_t locals = 0;
    };

    code::code(const char* _name) : impl(new _code()) {
        impl->name = _name ? _name : "";
    }
    code::~code() {
        delete impl;
    }
    const char* code::name() const {
        return impl->name.c_str();
    }
    size_t code::emit(uint8_t byte) {
        impl->bytes.push_back(byte);
        return impl->bytes.size() - 1;
    }
    bool code::patch(size_t offset, uint8_t byte) {
        if (offset >= impl->bytes.size()) {
            return false;
        }
        impl->bytes[offset] = byte;
        return true;
    }
    const uint8_t* code::bytes() const {
        return impl->bytes.data();
    }
    size_t code::byte_count() const {
        return impl->bytes.size();
    }
    size_t code::add_constant(object* value) {
        impl->constants.push_back(value);
        return impl->constants.size() - 1;
    }
    bool code::get_constant(object*& out, size_t index) const {
        if (index >= impl->constants.size()) {
            return false;
        }
        out = impl->constants[index];
        return true;
    }
    size_t code::constant_count() const {
        return impl->constants.size();
    }
    size_t code::add_name(const char* name) {
        const std::string key = name ? name : "";
        auto it = impl->name_index.find(key);
        if (it != impl->name_index.end()) {
            return it->second;
        }
        impl->names.push_back(key);
        impl->name_index[key] = impl->names.size() - 1;
        return impl->names.size() - 1;
    }
    const char* code::get_name(size_t index) const {
        return index < impl->names.size() ? impl->names[index].c_str() : nullptr;
    }
    size_t code::name_count() const {
        return impl->names.size();
    }
    void code::add_parameter(const char* name) {
        impl->parameters.push_back(name ? name : "");
    }
    const char* code::get_parameter(size_t index) const {
        return index < impl->parameters.size() ? impl->parameters[index].c_str() : nullptr;
    }
    size_t code::parameter_count() const {
        return impl->parameters.size();
    }
    void code::set_local_count(size_t count) {
        impl->locals = count;
    }
    size_t code::local_count() const {
        return impl->locals;
    }
    const char* code::type_name() const {
        return "code";
    }
    void code::trace(gc& g) {
        for (object* c : impl->constants) {
            g.mark(c);
        }
    }
}
