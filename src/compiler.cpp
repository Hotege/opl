/**
 * @file compiler.cpp
 * @brief Compiler implementation.
 *
 * Compiling takes two passes over the syntax tree.
 *
 * The scoper resolves every variable. It follows the scope rules in
 * compiler.h: it keeps a stack of blocks per function, declares a variable at
 * its first assignment, and for every name it finds out whether the name is a
 * local, a variable captured from an outer function, or a global. A variable
 * that an inner function reads is marked as captured, which is why this has to
 * be known for the whole program before the first instruction is written: the
 * instructions that touch a captured variable differ from the others, and the
 * declaration comes long before the inner function.
 *
 * The generator then walks the tree again and writes the instructions, with
 * the answers of the scoper looked up by node id. An operator whose operands
 * are constants is applied there, with the functions that the vm would use,
 * and only its result is written. It also remembers the variables that hold a
 * known number, boolean or null, and takes them for constants where nothing can
 * have changed them.
 *
 * Both passes recurse on the syntax tree. The parser limits how deep it nests
 * blocks and subexpressions, but not the chains that it builds in a loop, such
 * as a + b + c, f()(), a[0][0] or a.x.x. Those are deep through the first child
 * only, and the passes walk down that child with a loop, not by recursion. An
 * error is thrown as compile_error and caught in _compiler::run(), so the
 * exception never leaves the library.
 */

#include <opl/compiler.h>
#include <opl/opcode.h>
#include <opl/vm.h>
#include <opl/object/boolean.h>
#include <opl/object/class_object.h>
#include <opl/object/code.h>
#include <opl/object/fixed.h>
#include <opl/object/integer.h>
#include <opl/object/null.h>
#include <opl/object/string.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace opl {
    namespace {
        using tt = lexer::token_type;
        using nt = parser::node_type;

        constexpr size_t NONE = static_cast<size_t>(-1);
        constexpr size_t MAX_ENTRIES = 65536;   // what a u16 operand can number: slots, constants, names
        constexpr size_t MAX_BYTE = 255;        // what a u8 operand can count: arguments, captures
        // The access of the members that come before the first access specifier of a
        // class body. It is C++'s: what a class does not say is private.
        constexpr member_access DEFAULT_ACCESS = member_access::_private;

        struct compile_error {
            std::string message;
            size_t pos;             // byte offset in the source
        };
        [[noreturn]] void fail(const std::string& message, size_t pos) {
            throw compile_error{ message, pos };
        }

        // ---- Access to the tokens and the tree ----
        class source {
        public:
            const lexer& lex;
            const parser& par;
        public:
            source(const lexer& _lex, const parser& _par) : lex(_lex), par(_par) {
                // A line starts after \n, after \r\n, and after a lone \r.
                const char* text = lex.source_data();
                const size_t size = lex.source_size();
                line_starts.push_back(0);
                for (size_t i = 0; i < size; ++i) {
                    if (text[i] == '\n' || (text[i] == '\r' && (i + 1 >= size || text[i + 1] != '\n'))) {
                        line_starts.push_back(i + 1);
                    }
                }
            }
            parser::node node_of(size_t id) const {
                parser::node n{};
                par.get_node(n, id);
                return n;
            }
            size_t child_of(size_t id, size_t index) const {
                size_t c = 0;
                par.get_child(c, id, index);
                return c;
            }
            lexer::token token_at(size_t index) const {
                lexer::token t{};
                lex.get_token(t, index);
                return t;
            }
            std::string text_of(size_t token_index) const {
                const lexer::token t = token_at(token_index);
                return std::string(lex.source_data() + t.pos, t.len);
            }
            // The byte offset of the main token of a node.
            size_t pos_of(size_t id) const {
                return token_at(node_of(id).token).pos;
            }
            // The 1-based line that a byte offset is on.
            size_t line_of(size_t pos) const {
                return static_cast<size_t>(
                    std::upper_bound(line_starts.begin(), line_starts.end(), pos) - line_starts.begin());
            }
        private:
            std::vector<size_t> line_starts;
        };

        // ---- Results of the scoper ----

        // One variable of the program.
        struct variable {
            std::string name;
            size_t function = 0;    // index of the function it belongs to; 0 is the program
            size_t slot = 0;        // number of its local slot, unused for a global
            bool global = false;    // a variable of the outermost block of the program
            bool captured = false;  // an inner function reads it, so it lives in a cell
        };
        // A cell that a function keeps for one variable of an outer function.
        struct free_ref {
            capture_kind kind;      // where the function that defines this one gets it from:
            size_t index;           //   a boxed slot of it, or one of its own free variables
        };
        struct function_info {
            size_t parent = NONE;                                   // the function it is defined in
            size_t this_var = NONE;                                 // the variable this, in a method that is not static
            std::vector<std::map<std::string, size_t>> scopes;      // visible names -> variable ids, innermost last
            size_t slot_count = 0;
            std::vector<size_t> params;                             // variable ids, in order
            std::vector<free_ref> frees;
            std::map<size_t, size_t> free_index;                    // variable id -> number among frees
        };
        enum class bind_kind {
            _none,
            _local,         // a slot of the current frame
            _free,          // a cell of the current function
            _global,        // found by name
        };
        // What a name refers to. The scoper stores one for every _name node that
        // is read, and one for every _assign node whose target is a name and for
        // every _function node (the store of the function into its name).
        struct binding {
            bind_kind kind = bind_kind::_none;
            size_t var = NONE;          // the variable, for _local and _global
            size_t index = 0;           // the number of the free variable, for _free
            bool declares = false;      // a store that makes the variable
        };

        std::string decode_string(const lexer& lex, const lexer::token& t);

        // ---- Pass 1: scopes ----
        class scoper {
        public:
            std::vector<variable> vars;
            std::vector<function_info> funcs;       // [0] is the program
            std::vector<binding> bindings;          // by node id
            std::vector<size_t> func_of_node;       // by id of a _function node
            std::map<size_t, code*> modules;        // by id of a _require node
            // By id of a _for node: the first of its two hidden slots, which
            // hold what it goes over and the position in it.
            std::map<size_t, size_t> for_slots;
        public:
            scoper(const source& _s, compiler::require_handler _require, void* _user)
                : s(_s), require(_require), require_user(_user) {
            }
            void run() {
                bindings.assign(s.par.node_count(), binding());
                func_of_node.assign(s.par.node_count(), NONE);
                function_info program;
                program.scopes.emplace_back();
                funcs.push_back(program);
                cur = 0;
                analyze_block(s.par.root(), false);
            }
        private:
            const source& s;
            compiler::require_handler require;
            void* require_user;
            size_t cur = 0;                         // the function being analyzed

            // The globals of a required file become visible here. The parser
            // only allows require in the outermost block of the program.
            void analyze_require(size_t id) {
                const size_t literal = s.child_of(id, 0);
                const std::string path = decode_string(s.lex, s.token_at(s.node_of(literal).token));
                const size_t pos = s.pos_of(literal);
                if (path.empty() || path.find('\0') != std::string::npos) {
                    fail("Invalid file path in 'require'", pos);
                }
                if (!require) {
                    fail("'require' is not available: no handler was set", pos);
                }
                compiler::required_file file{};
                if (!require(path.c_str(), require_user, file) || !file.body) {
                    fail("Cannot require '" + path + "'", pos);
                }
                modules[id] = file.body;
                for (size_t i = 0; i < file.global_count; ++i) {
                    const std::string name = file.globals[i];
                    if (find_visible(0, name) != NONE) {
                        continue;
                    }
                    variable var;
                    var.name = name;
                    var.global = true;
                    vars.push_back(var);
                    funcs[0].scopes[0][name] = vars.size() - 1;
                }
            }

            // The variable that a name means in function f, looking only at f.
            size_t find_visible(size_t f, const std::string& name) const {
                const auto& scopes = funcs[f].scopes;
                for (size_t i = scopes.size(); i-- > 0;) {
                    const auto it = scopes[i].find(name);
                    if (it != scopes[i].end()) {
                        return it->second;
                    }
                }
                return NONE;
            }
            binding existing(size_t v) const {
                binding b;
                b.kind = vars[v].global ? bind_kind::_global : bind_kind::_local;
                b.var = v;
                return b;
            }
            // The number of variable v among the free variables of function f.
            // Makes it, and the ones of the functions between f and the owner of
            // v, when f has not used it yet.
            size_t free_of(size_t f, size_t v, size_t pos) {
                const auto found = funcs[f].free_index.find(v);
                if (found != funcs[f].free_index.end()) {
                    return found->second;
                }
                free_ref ref;
                if (funcs[f].parent == vars[v].function) {
                    ref = { capture_kind::_boxed, vars[v].slot };
                } else {
                    ref = { capture_kind::_free, free_of(funcs[f].parent, v, pos) };
                }
                if (funcs[f].frees.size() >= MAX_BYTE) {
                    fail("Too many variables of outer functions are used in one function", pos);
                }
                funcs[f].frees.push_back(ref);
                funcs[f].free_index[v] = funcs[f].frees.size() - 1;
                return funcs[f].frees.size() - 1;
            }
            // A name that is read.
            binding resolve_read(const std::string& name, size_t pos) {
                const size_t own = find_visible(cur, name);
                if (own != NONE) {
                    return existing(own);
                }
                for (size_t f = funcs[cur].parent; f != NONE; f = funcs[f].parent) {
                    const size_t v = find_visible(f, name);
                    if (v == NONE) {
                        continue;
                    }
                    binding b;
                    if (vars[v].global) {
                        b.kind = bind_kind::_global;
                        b.var = v;
                    } else {
                        vars[v].captured = true;
                        b.kind = bind_kind::_free;
                        b.var = v;
                        b.index = free_of(cur, v, pos);
                    }
                    return b;
                }
                binding b;                          // not made anywhere yet: a global, if one exists
                b.kind = bind_kind::_global;
                return b;
            }
            // A name that is assigned with =, and the name of a function statement.
            binding resolve_store(const std::string& name, size_t pos) {
                const size_t own = find_visible(cur, name);
                if (own != NONE) {
                    return existing(own);
                }
                variable var;
                var.name = name;
                var.function = cur;
                if (cur == 0 && funcs[0].scopes.size() == 1) {
                    var.global = true;
                } else {
                    if (funcs[cur].slot_count >= MAX_ENTRIES) {
                        fail("Too many variables in one function", pos);
                    }
                    var.slot = funcs[cur].slot_count++;
                }
                vars.push_back(var);
                const size_t id = vars.size() - 1;
                funcs[cur].scopes.back()[name] = id;
                binding b = existing(id);
                b.declares = true;
                return b;
            }

            void analyze_block(size_t id, bool opens_scope) {
                if (opens_scope) {
                    funcs[cur].scopes.emplace_back();
                }
                const parser::node n = s.node_of(id);
                for (size_t i = 0; i < n.child_count; ++i) {
                    analyze_statement(s.child_of(id, i));
                }
                if (opens_scope) {
                    funcs[cur].scopes.pop_back();
                }
            }
            void analyze_statement(size_t id) {
                const parser::node n = s.node_of(id);
                switch (n.type) {
                case nt::_if:
                    for (size_t i = 0; i < n.child_count; ++i) {
                        const size_t c = s.child_of(id, i);
                        if (s.node_of(c).type == nt::_block) {
                            analyze_block(c, true);
                        } else {
                            analyze_expr(c);
                        }
                    }
                    break;
                case nt::_while:
                    analyze_expr(s.child_of(id, 0));
                    analyze_block(s.child_of(id, 1), true);
                    break;
                case nt::_for:
                    analyze_for(id);
                    break;
                case nt::_function:
                    analyze_function(id);
                    break;
                case nt::_class:
                    analyze_class(id);
                    break;
                case nt::_require:
                    analyze_require(id);
                    break;
                case nt::_return:
                    if (n.child_count > 0) {
                        analyze_expr(s.child_of(id, 0));
                    }
                    break;
                case nt::_assign:
                    analyze_assign(id);
                    break;
                case nt::_expr_stmt:
                    analyze_expr(s.child_of(id, 0));
                    break;
                default:    // _break and _continue
                    break;
                }
            }
            // The expression is worked out before the variable exists. The
            // variable is assigned like with =, in the block of the loop, so
            // the binding of the _for node is the store into it.
            void analyze_for(size_t id) {
                analyze_expr(s.child_of(id, 1));
                if (funcs[cur].slot_count + 2 > MAX_ENTRIES) {
                    fail("Too many variables in one function", s.pos_of(id));
                }
                for_slots[id] = funcs[cur].slot_count;
                funcs[cur].slot_count += 2;
                funcs[cur].scopes.emplace_back();
                const size_t name = s.child_of(id, 0);
                bindings[id] = resolve_store(s.text_of(s.node_of(name).token), s.pos_of(name));
                analyze_block(s.child_of(id, 2), false);
                funcs[cur].scopes.pop_back();
            }
            void analyze_function(size_t id) {
                const parser::node n = s.node_of(id);
                // The name is made before the body is looked at, so that the body can see it.
                bindings[id] = resolve_store(s.text_of(n.token), s.pos_of(id));
                analyze_body(id, false);
            }
            // A class statement. The members are looked at in two rounds: the base
            // class and the first values of the static fields are worked out before
            // the class exists, so they cannot see its name. Then the name is made,
            // like the name of a function, and the methods are looked at: they can
            // see it.
            void analyze_class(size_t id) {
                const parser::node n = s.node_of(id);
                const std::string class_name = s.text_of(n.token);
                size_t first = 0;
                if (n.child_count > 0 && s.node_of(s.child_of(id, 0)).type == nt::_extends) {
                    analyze_expr(s.child_of(s.child_of(id, 0), 0));
                    first = 1;
                }
                struct method_ref {
                    size_t node;
                    bool is_static;
                };
                std::vector<method_ref> methods;
                std::map<std::string, bool> names;
                for (size_t i = first; i < n.child_count; ++i) {
                    size_t member = s.child_of(id, i);
                    bool is_static = false;
                    if (s.node_of(member).type == nt::_access) {
                        continue;
                    }
                    if (s.node_of(member).type == nt::_static) {
                        is_static = true;
                        member = s.child_of(member, 0);
                    }
                    const parser::node mn = s.node_of(member);
                    const std::string name = s.text_of(mn.token);
                    const size_t pos = s.pos_of(member);
                    if (!names.emplace(name, true).second) {
                        fail("Duplicate member '" + name + "' in class '" + class_name + "'", pos);
                    }
                    if (name == "init" && (mn.type != nt::_function || is_static)) {
                        fail("'init' is the constructor: it must be a method that is not static", pos);
                    }
                    if (mn.type == nt::_function) {
                        methods.push_back({ member, is_static });
                    } else if (mn.child_count > 0) {
                        analyze_expr(s.child_of(member, 0));    // the first value of a static field
                    }
                }
                bindings[id] = resolve_store(class_name, s.pos_of(id));
                for (const method_ref& m : methods) {
                    analyze_body(m.node, !m.is_static);
                }
            }
            // The parameters and the body of a function node. A method that is not
            // static also has the variable this, which is made after the
            // parameters because they are the first slots.
            void analyze_body(size_t id, bool has_this) {
                function_info info;
                info.parent = cur;
                info.scopes.emplace_back();
                funcs.push_back(info);
                const size_t f = funcs.size() - 1;
                func_of_node[id] = f;
                const size_t outer = cur;
                cur = f;

                const size_t params = s.child_of(id, 0);
                const size_t count = s.node_of(params).child_count;
                if (count > MAX_BYTE) {
                    fail("Too many parameters", s.pos_of(params));
                }
                for (size_t i = 0; i < count; ++i) {
                    const size_t p = s.child_of(params, i);
                    const std::string name = s.text_of(s.node_of(p).token);
                    if (funcs[f].scopes[0].count(name)) {
                        fail("Duplicate parameter '" + name + "'", s.pos_of(p));
                    }
                    variable var;
                    var.name = name;
                    var.function = f;
                    var.slot = funcs[f].slot_count++;
                    vars.push_back(var);
                    funcs[f].scopes[0][name] = vars.size() - 1;
                    funcs[f].params.push_back(vars.size() - 1);
                }
                if (has_this) {
                    if (funcs[f].slot_count >= MAX_ENTRIES) {
                        fail("Too many variables in one function", s.pos_of(id));
                    }
                    variable var;
                    var.name = "this";
                    var.function = f;
                    var.slot = funcs[f].slot_count++;
                    vars.push_back(var);
                    funcs[f].scopes[0]["this"] = vars.size() - 1;
                    funcs[f].this_var = vars.size() - 1;
                }
                // The body shares the scope of the parameters.
                analyze_block(s.child_of(id, 1), false);
                cur = outer;
            }
            void analyze_assign(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t target = s.child_of(id, 0);
                const size_t value = s.child_of(id, 1);
                const parser::node t = s.node_of(target);
                if (t.type != nt::_name) {
                    analyze_expr(target);       // the object, and the subscript of an index
                    analyze_expr(value);
                    return;
                }
                const std::string name = s.text_of(t.token);
                analyze_expr(value);            // the new variable is not visible in it
                if (s.token_at(n.token).type == tt::_assign) {
                    bindings[id] = resolve_store(name, s.pos_of(target));
                    return;
                }
                const size_t v = find_visible(cur, name);
                if (v == NONE) {
                    const std::string op = s.text_of(n.token);
                    if (cur == 0) {
                        fail("Cannot apply '" + op + "' to '" + name + "': it has not been assigned yet", s.pos_of(target));
                    }
                    fail("Cannot apply '" + op + "' to '" + name + "': it is not a variable of this function "
                        "(an assignment in a function creates a local variable)", s.pos_of(target));
                }
                bindings[id] = existing(v);
            }
            // The first child of these is followed with a loop, since a chain of
            // them can be of any depth.
            void analyze_expr(size_t id) {
                std::vector<size_t> chain;
                parser::node n = s.node_of(id);
                while (n.type == nt::_binary || n.type == nt::_call || n.type == nt::_index || n.type == nt::_member) {
                    chain.push_back(id);
                    id = s.child_of(id, 0);
                    n = s.node_of(id);
                }
                switch (n.type) {
                case nt::_name:
                    bindings[id] = resolve_read(s.text_of(n.token), s.pos_of(id));
                    break;
                case nt::_literal:
                    break;
                case nt::_this:
                    bindings[id] = resolve_read("this", s.pos_of(id));
                    break;
                case nt::_super_call:
                    // super.name(args) calls the method on this: this is read like a variable.
                    bindings[id] = resolve_read("this", s.pos_of(id));
                    for (size_t i = 0; i < n.child_count; ++i) {
                        analyze_expr(s.child_of(id, i));
                    }
                    break;
                default:
                    // _unary, _new, _dict and _list: every child is an expression.
                    for (size_t i = 0; i < n.child_count; ++i) {
                        analyze_expr(s.child_of(id, i));
                    }
                    break;
                }
                // The other children, from the bottom of the chain up, which is
                // the order of the source. The name of a _member is not a child.
                for (size_t i = chain.size(); i-- > 0;) {
                    const size_t count = s.node_of(chain[i]).child_count;
                    for (size_t c = 1; c < count; ++c) {
                        analyze_expr(s.child_of(chain[i], c));
                    }
                }
            }
        };

        // ---- Literals ----
        struct number {
            bool is_fixed = false;
            int64_t integer = 0;
            double fixed = 0;
        };
        number parse_number(const std::string& text) {
            number v;
            if (text.find_first_of(".eE") != std::string::npos) {
                v.is_fixed = true;
                v.fixed = std::strtod(text.c_str(), nullptr);   // not stod: that throws on 1e400
            } else {
                uint64_t u = 0;                                 // unsigned, so it wraps without UB
                for (const char ch : text) {
                    u = u * 10 + static_cast<uint64_t>(ch - '0');
                }
                v.integer = static_cast<int64_t>(u);
            }
            return v;
        }
        int hex_value(char ch) {
            if (ch >= '0' && ch <= '9') {
                return ch - '0';
            }
            if (ch >= 'a' && ch <= 'f') {
                return ch - 'a' + 10;
            }
            if (ch >= 'A' && ch <= 'F') {
                return ch - 'A' + 10;
            }
            return -1;
        }
        // The bytes of a string literal. The token includes the quotes.
        std::string decode_string(const lexer& lex, const lexer::token& t) {
            const char* p = lex.source_data() + t.pos;
            std::string out;
            for (size_t i = 1; i + 1 < t.len; ++i) {
                if (p[i] != '\\') {
                    out.push_back(p[i]);
                    continue;
                }
                const size_t at = t.pos + i;                    // where the backslash is
                ++i;
                if (i + 1 >= t.len) {
                    fail("Invalid escape sequence", at);
                }
                switch (p[i]) {
                case 'n':   out.push_back('\n'); break;
                case 't':   out.push_back('\t'); break;
                case 'r':   out.push_back('\r'); break;
                case '0':   out.push_back('\0'); break;
                case '\\':  out.push_back('\\'); break;
                case '"':   out.push_back('"'); break;
                case '\'':  out.push_back('\''); break;
                case 'x': {
                    const int hi = i + 2 < t.len ? hex_value(p[i + 1]) : -1;
                    const int lo = i + 2 < t.len ? hex_value(p[i + 2]) : -1;
                    if (hi < 0 || lo < 0) {
                        fail("Invalid escape sequence '\\x': two hexadecimal digits must follow", at);
                    }
                    out.push_back(static_cast<char>(hi * 16 + lo));
                    i += 2;
                    break;
                }
                default:
                    fail(std::string("Invalid escape sequence '\\") + p[i] + "'", at);
                }
            }
            return out;
        }

        // ---- Operators ----
        // The binary_op of an arithmetic or bitwise operator token, plain or compound.
        bool to_binary_op(tt type, binary_op& op) {
            switch (type) {
            case tt::_add:      case tt::_s_add:        op = binary_op::_add; return true;
            case tt::_sub:      case tt::_s_sub:        op = binary_op::_sub; return true;
            case tt::_mul:      case tt::_s_mul:        op = binary_op::_mul; return true;
            case tt::_div:      case tt::_s_div:        op = binary_op::_div; return true;
            case tt::_i_div:    case tt::_s_i_div:      op = binary_op::_i_div; return true;
            case tt::_mod:      case tt::_s_mod:        op = binary_op::_mod; return true;
            case tt::_pow:      case tt::_s_pow:        op = binary_op::_pow; return true;
            case tt::_b_and:    case tt::_s_b_and:      op = binary_op::_b_and; return true;
            case tt::_b_or:     case tt::_s_b_or:       op = binary_op::_b_or; return true;
            case tt::_b_xor:    case tt::_s_b_xor:      op = binary_op::_b_xor; return true;
            case tt::_l_shift:  case tt::_s_l_shift:    op = binary_op::_l_shift; return true;
            case tt::_r_shift:  case tt::_s_r_shift:    op = binary_op::_r_shift; return true;
            default:                                    return false;
            }
        }
        bool to_compare_op(tt type, compare_op& op) {
            switch (type) {
            case tt::_lt:   op = compare_op::_lt; return true;
            case tt::_le:   op = compare_op::_le; return true;
            case tt::_gt:   op = compare_op::_gt; return true;
            case tt::_ge:   op = compare_op::_ge; return true;
            default:        return false;
            }
        }

        // ---- Pass 2: instructions ----
        class generator {
        public:
            generator(vm& _m, const source& _s, const scoper& _sc, const std::string& _file)
                : m(_m), s(_s), sc(_sc), file(_file) {
            }
            // Compiles the program and returns its code.
            code* run() {
                return generate(file.empty() ? "<main>" : "<module>", 0, NONE, s.par.root());
            }
        private:
            vm& m;
            const source& s;
            const scoper& sc;
            const std::string& file;                // of a required file, else empty

            struct loop {
                size_t top;                     // where continue goes
                std::vector<size_t> breaks;     // the operands of the jumps of break, to patch
            };
            // The code that is being written, and what is known about it.
            struct frame {
                code* out = nullptr;
                size_t func = 0;
                int depth = 0;                  // operand stack depth at the end of the code so far
                int max_depth = 0;
                // False after a jump or return, until a jump arrives. Nothing is
                // written then, though it is compiled like any other code, so it
                // has the same errors.
                bool reachable = true;
                opcode last = opcode::_count;   // the last instruction written
                std::vector<loop> loops;
                std::map<std::string, size_t> constants;    // value -> index, to share constants
            };
            frame* fr = nullptr;
            // The value of a constant expression, and the number of variables that
            // it was passed through: 0 for one made of literals only.
            struct constant {
                object* value = nullptr;
                int depth = 0;
            };
            // A value is followed through at most this many variables.
            static constexpr int MAX_PROPAGATION = 8;
            // At most this many variables are known at a time. The table is
            // copied at every branch, so its size must not grow with the program.
            static constexpr size_t MAX_KNOWN = 256;
            // The variables of the current function whose value is known where the
            // code is being written, by variable id.
            using facts = std::map<size_t, constant>;
            facts known;
            // By id of an operator node: its value, or nullptr if it is not a constant.
            std::map<size_t, constant> folded;
            // The constant nodes that have a part which is not constant, for
            // check_skipped().
            std::set<size_t> partial;

            // ---- Known variables ----
            // Records what an assignment to the variable of b gives. A string is
            // mutable and can have other names, so it is never taken for known.
            void remember(const binding& b, constant c) {
                if (b.var == NONE) {
                    return;
                }
                if (c.value && c.depth < MAX_PROPAGATION && !object_cast<string>(c.value)) {
                    known[b.var] = { c.value, c.depth + 1 };
                    if (known.size() > MAX_KNOWN) {
                        known.erase(known.begin());     // the one that was declared first
                    }
                } else {
                    known.erase(b.var);
                }
            }
            // A call can run native code, and require runs another file. Both can
            // assign globals. Locals are assigned by their own function only.
            void forget_globals() {
                for (auto it = known.begin(); it != known.end();) {
                    it = sc.vars[it->first].global ? known.erase(it) : std::next(it);
                }
            }
            // Forgets what a loop can change, since its code is also reached from
            // its end. The walk keeps its own stack, not to recurse any deeper.
            void forget_assigned(size_t loop_node) {
                std::vector<size_t> todo = { loop_node };
                bool calls = false;
                while (!todo.empty()) {
                    const size_t id = todo.back();
                    todo.pop_back();
                    const parser::node n = s.node_of(id);
                    size_t var = NONE;
                    if (n.type == nt::_assign) {
                        if (s.node_of(s.child_of(id, 0)).type == nt::_name) {
                            var = sc.bindings[id].var;
                        }
                    } else if (n.type == nt::_function || n.type == nt::_class || n.type == nt::_for) {
                        var = sc.bindings[id].var;      // NONE for a method
                    } else if (n.type == nt::_call || n.type == nt::_new || n.type == nt::_super_call) {
                        calls = true;
                    }
                    if (var != NONE) {
                        known.erase(var);
                    }
                    for (size_t i = 0; i < n.child_count; ++i) {
                        todo.push_back(s.child_of(id, i));
                    }
                }
                if (calls) {
                    forget_globals();
                }
            }
            static bool same_value(const object* a, const object* b) {
                int64_t i = 0;
                if (ops::to_integer(a, i)) {
                    int64_t j = 0;
                    return ops::to_integer(b, j) && i == j;
                }
                if (const fixed* f = object_cast<fixed>(a)) {
                    const fixed* g = object_cast<fixed>(b);
                    if (!g) {
                        return false;
                    }
                    const double x = f->value(), y = g->value();
                    return std::memcmp(&x, &y, sizeof(x)) == 0;     // 0.0 is not -0.0
                }
                return a == b;      // true, false and null are single objects
            }
            // Keeps only what both ways to the same place agree on.
            static void merge(facts& into, const facts& other) {
                for (auto it = into.begin(); it != into.end();) {
                    const auto o = other.find(it->first);
                    if (o == other.end() || !same_value(it->second.value, o->second.value)) {
                        it = into.erase(it);
                    } else {
                        it->second.depth = std::max(it->second.depth, o->second.depth);
                        ++it;
                    }
                }
            }

            // ---- Writing instructions ----
            size_t emit_bytes(const std::vector<uint8_t>& ins, size_t pos) {
                fr->depth += stack_effect(ins.data());
                if (fr->depth < 0) {
                    fail("Internal error: the operand stack would underflow", pos);
                }
                if (!fr->reachable) {
                    return NONE;
                }
                const size_t at = fr->out->byte_count();
                for (const uint8_t b : ins) {
                    fr->out->emit(b);
                }
                fr->max_depth = std::max(fr->max_depth, fr->depth);
                fr->last = static_cast<opcode>(ins[0]);
                fr->reachable = (fr->last != opcode::_jump && fr->last != opcode::_return);
                return at;
            }
            size_t emit(opcode op, size_t pos) {
                return emit_bytes({ static_cast<uint8_t>(op) }, pos);
            }
            size_t emit_u8(opcode op, size_t v, size_t pos) {
                return emit_bytes({ static_cast<uint8_t>(op), static_cast<uint8_t>(v) }, pos);
            }
            size_t emit_u16(opcode op, size_t v, size_t pos) {
                return emit_bytes({ static_cast<uint8_t>(op),
                    static_cast<uint8_t>(v & 0xff), static_cast<uint8_t>(v >> 8) }, pos);
            }
            // Writes a jump whose target is not known yet. Returns the offset of
            // its operand, for patch_jump(), or NONE if the jump is not reachable.
            size_t emit_jump(opcode op, size_t pos) {
                const size_t at = emit_bytes({ static_cast<uint8_t>(op), 0, 0, 0, 0 }, pos);
                return at == NONE ? NONE : at + 1;
            }
            void write_target(size_t operand, size_t target) {
                for (size_t i = 0; i < 4; ++i) {
                    fr->out->patch(operand + i, static_cast<uint8_t>((target >> (8 * i)) & 0xff));
                }
            }
            // Makes the jump go to the next instruction that is written.
            void patch_jump(size_t operand) {
                if (operand != NONE) {
                    write_target(operand, fr->out->byte_count());
                    fr->reachable = true;
                }
            }
            void emit_jump_to(opcode op, size_t target, size_t pos) {
                const size_t operand = emit_jump(op, pos);
                if (operand != NONE) {
                    write_target(operand, target);
                }
            }
            // Records the source line of the next instruction.
            void mark(size_t id) {
                if (fr->reachable) {
                    fr->out->add_line(fr->out->byte_count(), s.line_of(s.pos_of(id)));
                }
            }

            // ---- Tables of the current code ----
            // Adds a constant. A key makes it shareable: the next constant with the
            // same key is this one.
            size_t add_constant(object* value, size_t pos, const std::string* key = nullptr) {
                if (!fr->reachable) {
                    return 0;       // nothing that would use it is written
                }
                if (fr->out->constant_count() >= MAX_ENTRIES) {
                    fail("Too many constants in one function", pos);
                }
                const size_t index = fr->out->add_constant(value);
                if (key) {
                    fr->constants[*key] = index;
                }
                return index;
            }
            size_t integer_constant(int64_t v, size_t pos) {
                const std::string key = "i" + std::to_string(v);
                const auto it = fr->constants.find(key);
                return it != fr->constants.end() ? it->second
                    : add_constant(m.heap().make_integer(v), pos, &key);
            }
            size_t fixed_constant(double v, size_t pos) {
                uint64_t bits = 0;
                std::memcpy(&bits, &v, sizeof(bits));           // so that 0.0 and -0.0 stay apart
                const std::string key = "f" + std::to_string(bits);
                const auto it = fr->constants.find(key);
                return it != fr->constants.end() ? it->second
                    : add_constant(m.heap().make_fixed(v), pos, &key);
            }
            size_t string_constant(const std::string& bytes, size_t pos) {
                const std::string key = "s" + bytes;
                const auto it = fr->constants.find(key);
                return it != fr->constants.end() ? it->second
                    : add_constant(m.heap().make<string>(bytes.data(), bytes.size()), pos, &key);
            }
            size_t name_index(const std::string& name, size_t pos) {
                const size_t index = fr->out->add_name(name.c_str());
                if (index >= MAX_ENTRIES) {
                    fail("Too many names in one function", pos);
                }
                return index;
            }

            // ---- Variables ----
            bool boxed(const binding& b) const {
                return b.kind == bind_kind::_local && sc.vars[b.var].captured;
            }
            void load_var(const binding& b, const std::string& name, size_t pos) {
                switch (b.kind) {
                case bind_kind::_local:
                    emit_u16(boxed(b) ? opcode::_load_boxed : opcode::_load_local, sc.vars[b.var].slot, pos);
                    break;
                case bind_kind::_free:
                    emit_u16(opcode::_load_free, b.index, pos);
                    break;
                case bind_kind::_global:
                    emit_u16(opcode::_load_global, name_index(name, pos), pos);
                    break;
                default:
                    fail("Internal error: a name was not resolved", pos);
                }
            }
            void store_var(const binding& b, const std::string& name, size_t pos) {
                switch (b.kind) {
                case bind_kind::_local:
                    emit_u16(boxed(b) ? opcode::_store_boxed : opcode::_store_local, sc.vars[b.var].slot, pos);
                    break;
                case bind_kind::_global:
                    emit_u16(opcode::_store_global, name_index(name, pos), pos);
                    break;
                default:
                    fail("Internal error: a store to a variable that cannot be assigned", pos);
                }
            }
            // When a statement makes a variable that an inner function captures,
            // the variable gets a new cell. That happens every time the statement
            // runs, so a variable made in a loop is a new one in every round.
            void begin_declaration(const binding& b, size_t pos) {
                if (b.declares && boxed(b)) {
                    emit_u16(opcode::_new_cell, sc.vars[b.var].slot, pos);
                }
            }

            // ---- Jumps to jumps ----
            // Points every jump that goes to a JUMP straight at where that one
            // goes. The vm collects garbage at a JUMP that goes back, so a way
            // that had such a jump must keep one, and no conditional jump may
            // be made to go back.
            static void thread_jumps(code* c) {
                const uint8_t* bytes = c->bytes();
                for (size_t at = 0; at < c->byte_count(); at += instruction_size(bytes + at)) {
                    const opcode op = static_cast<opcode>(bytes[at]);
                    if (op != opcode::_jump && op != opcode::_jump_if_false && op != opcode::_jump_if_true &&
                        op != opcode::_jump_if_false_or_pop && op != opcode::_jump_if_true_or_pop) {
                        continue;
                    }
                    size_t target = read_u32(bytes + at + 1);
                    bool back = target <= at;
                    // A limit, since jumps can go in a circle.
                    for (int i = 0; i < 8 && bytes[target] == static_cast<uint8_t>(opcode::_jump); ++i) {
                        const size_t next = read_u32(bytes + target + 1);
                        back = back || next <= target;
                        target = next;
                    }
                    const bool usable = (op == opcode::_jump) ? (!back || target <= at) : (!back && target > at);
                    if (usable) {
                        for (size_t i = 0; i < 4; ++i) {
                            c->patch(at + 1 + i, static_cast<uint8_t>((target >> (8 * i)) & 0xff));
                        }
                    }
                }
            }

            // ---- Functions ----
            // Makes the code of the program (params == NONE) or of a function.
            code* generate(const std::string& name, size_t func, size_t params, size_t body) {
                code* c = m.heap().make<code>(name.c_str());
                c->set_file(file.c_str());
                frame f;
                f.out = c;
                f.func = func;
                frame* saved = fr;
                fr = &f;
                // A function starts knowing nothing: whatever is outside it can
                // change between its definition and a call.
                facts outer;
                outer.swap(known);
                const size_t pos = s.pos_of(body);

                if (params != NONE) {
                    const size_t count = s.node_of(params).child_count;
                    for (size_t i = 0; i < count; ++i) {
                        c->add_parameter(s.text_of(s.node_of(s.child_of(params, i)).token).c_str());
                    }
                }
                // An argument that an inner function reads moves into a cell.
                for (const size_t v : sc.funcs[func].params) {
                    if (sc.vars[v].captured) {
                        emit_u16(opcode::_box_local, sc.vars[v].slot, pos);
                    }
                }
                // this is in the callee slot. Copying it into a variable of its own
                // lets an inner function capture it like any other variable.
                const size_t this_var = sc.funcs[func].this_var;
                if (this_var != NONE) {
                    emit(opcode::_load_this, pos);
                    emit_u16(opcode::_store_local, sc.vars[this_var].slot, pos);
                    if (sc.vars[this_var].captured) {
                        emit_u16(opcode::_box_local, sc.vars[this_var].slot, pos);
                    }
                }
                gen_block(body);
                // Code always ends with RETURN, even after an endless loop.
                if (f.reachable || f.last != opcode::_return) {
                    f.reachable = true;
                    emit(opcode::_load_null, pos);
                    emit(opcode::_return, pos);
                }
                thread_jumps(c);

                c->set_local_count(sc.funcs[func].slot_count);
                c->set_stack_size(static_cast<size_t>(f.max_depth));
                fr = saved;
                known.swap(outer);
                return c;
            }
            // Compiles a function node under the name code_name, and adds its code as
            // a constant of the current code. Returns the index of the constant.
            size_t function_constant(size_t id, const std::string& code_name) {
                code* body = generate(code_name, sc.func_of_node[id], s.child_of(id, 0), s.child_of(id, 1));
                return add_constant(body, s.pos_of(id));
            }
            // Pushes a new function made of the code constant index, with the cells that it captures.
            void emit_make_function(size_t id, size_t index) {
                const size_t pos = s.pos_of(id);
                const std::vector<free_ref>& frees = sc.funcs[sc.func_of_node[id]].frees;
                std::vector<uint8_t> ins = { static_cast<uint8_t>(opcode::_make_function),
                    static_cast<uint8_t>(index & 0xff), static_cast<uint8_t>(index >> 8),
                    static_cast<uint8_t>(frees.size()) };
                for (const free_ref& ref : frees) {
                    ins.push_back(static_cast<uint8_t>(ref.kind));
                    ins.push_back(static_cast<uint8_t>(ref.index & 0xff));
                    ins.push_back(static_cast<uint8_t>(ref.index >> 8));
                }
                emit_bytes(ins, pos);
            }
            void gen_function(size_t id) {
                const parser::node n = s.node_of(id);
                const std::string name = s.text_of(n.token);
                const size_t pos = s.pos_of(id);
                const binding& b = sc.bindings[id];

                const size_t index = function_constant(id, name);

                mark(id);
                // The cell must be there before the function captures it, which is
                // how a function that calls itself finds itself.
                begin_declaration(b, pos);
                emit_make_function(id, index);
                store_var(b, name, pos);
                remember(b, {});
            }
            // A class statement:
            //   [new cell for the name]; [base class]; the value of each member that has one;
            //   BUILD_CLASS; store into the name
            // The values are the function of a method, and the first value of a static
            // field (null if it has none). A field has no value.
            void gen_class(size_t id) {
                const parser::node n = s.node_of(id);
                const std::string class_name = s.text_of(n.token);
                const size_t pos = s.pos_of(id);
                const binding& b = sc.bindings[id];

                begin_declaration(b, pos);      // before the methods capture the name
                size_t first = 0;
                bool has_base = false;
                if (n.child_count > 0 && s.node_of(s.child_of(id, 0)).type == nt::_extends) {
                    gen_expr(s.child_of(s.child_of(id, 0), 0));
                    has_base = true;
                    first = 1;
                }
                const size_t class_index = name_index(class_name, pos);
                std::vector<uint8_t> ins = { static_cast<uint8_t>(opcode::_build_class),
                    static_cast<uint8_t>(class_index & 0xff), static_cast<uint8_t>(class_index >> 8),
                    static_cast<uint8_t>(has_base ? 1 : 0), 0, 0 };     // the count is filled in below
                size_t count = 0;
                member_access access = DEFAULT_ACCESS;
                for (size_t i = first; i < n.child_count; ++i) {
                    size_t member = s.child_of(id, i);
                    parser::node mn = s.node_of(member);
                    if (mn.type == nt::_access) {
                        switch (s.token_at(mn.token).type) {
                        case tt::_public:       access = member_access::_public; break;
                        case tt::_protected:    access = member_access::_protected; break;
                        default:                access = member_access::_private; break;
                        }
                        continue;
                    }
                    bool is_static = false;
                    if (mn.type == nt::_static) {
                        is_static = true;
                        member = s.child_of(member, 0);
                        mn = s.node_of(member);
                    }
                    const std::string name = s.text_of(mn.token);
                    const size_t member_pos = s.pos_of(member);
                    member_kind kind = member_kind::_field;
                    if (mn.type == nt::_function) {
                        const size_t index = function_constant(member, class_name + "." + name);
                        mark(member);
                        emit_make_function(member, index);
                        kind = is_static ? member_kind::_static_method : member_kind::_method;
                    } else if (is_static) {
                        if (mn.child_count > 0) {
                            gen_expr(s.child_of(member, 0));
                        } else {
                            mark(member);
                            emit(opcode::_load_null, member_pos);
                        }
                        kind = member_kind::_static_field;
                    }
                    const size_t name_at = name_index(name, member_pos);
                    ins.push_back(static_cast<uint8_t>(static_cast<unsigned>(kind) |
                        (static_cast<unsigned>(access) << 2)));
                    ins.push_back(static_cast<uint8_t>(name_at & 0xff));
                    ins.push_back(static_cast<uint8_t>(name_at >> 8));
                    ++count;
                }
                if (count >= MAX_ENTRIES) {
                    fail("Too many members in a class", pos);
                }
                ins[4] = static_cast<uint8_t>(count & 0xff);
                ins[5] = static_cast<uint8_t>(count >> 8);
                mark(id);
                emit_bytes(ins, pos);
                store_var(b, class_name, pos);
                remember(b, {});
            }

            // ---- Statements ----
            void gen_block(size_t id) {
                const parser::node n = s.node_of(id);
                for (size_t i = 0; i < n.child_count; ++i) {
                    gen_statement(s.child_of(id, i));
                    if (fr->depth != 0) {
                        fail("Internal error: a statement left values on the operand stack", s.pos_of(id));
                    }
                }
            }
            void gen_statement(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                mark(id);
                switch (n.type) {
                case nt::_if:
                    gen_if(id);
                    break;
                case nt::_while:
                    gen_while(id);
                    break;
                case nt::_for:
                    gen_for(id);
                    break;
                case nt::_function:
                    gen_function(id);
                    break;
                case nt::_class:
                    gen_class(id);
                    break;
                case nt::_require:
                    mark(id);
                    emit_u16(opcode::_require, add_constant(sc.modules.at(id), pos), pos);
                    emit(opcode::_pop, pos);
                    forget_globals();
                    break;
                case nt::_break:
                    fr->loops.back().breaks.push_back(emit_jump(opcode::_jump, pos));
                    break;
                case nt::_continue:
                    emit_jump_to(opcode::_jump, fr->loops.back().top, pos);
                    break;
                case nt::_return:
                    if (n.child_count > 0) {
                        gen_expr(s.child_of(id, 0));
                    } else {
                        emit(opcode::_load_null, pos);
                    }
                    mark(id);
                    emit(opcode::_return, pos);
                    break;
                case nt::_assign:
                    gen_assign(id);
                    break;
                case nt::_expr_stmt:
                    gen_expr(s.child_of(id, 0));
                    emit(opcode::_pop, pos);
                    break;
                default:
                    fail("Internal error: unexpected node in a block", pos);
                }
            }
            // Writes code that jumps when the truth of the expression is `when`,
            // and goes on otherwise. The jumps are added to `jumps`, to patch.
            // &&, || and ! become jumps, so no boolean is made for them.
            void gen_condition(size_t id, bool when, std::vector<size_t>& jumps) {
                for (;;) {
                    if (const object* value = evaluate(id).value) {
                        check_skipped(id);
                        if (ops::truthy(value) == when) {
                            jumps.push_back(emit_jump(opcode::_jump, s.pos_of(id)));
                        }
                        return;
                    }
                    const parser::node n = s.node_of(id);
                    if (n.type != nt::_unary || s.token_at(n.token).type != tt::_not) {
                        break;
                    }
                    when = !when;
                    id = s.child_of(id, 0);
                }
                const size_t pos = s.pos_of(id);
                mark(id);
                if (s.node_of(id).type == nt::_binary) {
                    const tt op = s.token_at(s.node_of(id).token).type;
                    if (op == tt::_and || op == tt::_or) {
                        // The operands of a chain of the same operator, the last
                        // one first. A loop, since a chain can be of any length.
                        std::vector<size_t> operands;
                        while (s.node_of(id).type == nt::_binary && s.token_at(s.node_of(id).token).type == op &&
                            !evaluate(id).value) {
                            operands.push_back(s.child_of(id, 1));
                            id = s.child_of(id, 0);
                        }
                        operands.push_back(id);
                        // The truth of an operand that decides the whole.
                        const bool decides = (op == tt::_or);
                        std::vector<size_t> past;
                        for (size_t i = operands.size(); i-- > 0;) {
                            if (when == decides) {
                                gen_condition(operands[i], when, jumps);
                            } else if (i > 0) {
                                gen_condition(operands[i], decides, past);
                            } else {
                                gen_condition(operands[i], when, jumps);
                            }
                        }
                        for (const size_t j : past) {
                            patch_jump(j);
                        }
                        return;
                    }
                }
                gen_expr(id);
                jumps.push_back(emit_jump(when ? opcode::_jump_if_true : opcode::_jump_if_false, pos));
            }
            // Compiles a block that never runs, only for the errors in it.
            void gen_dead_block(size_t id) {
                const bool reachable = fr->reachable;
                const facts before = known;
                fr->reachable = false;
                gen_block(id);
                fr->reachable = reachable;
                known = before;
            }
            // if c1 b1 else if c2 b2 else b3 end:
            //     c1; JUMP_IF_FALSE n1; b1; JUMP end
            //   n1: c2; JUMP_IF_FALSE n2; b2; JUMP end
            //   n2: b3
            //  end:
            // A branch with a constant condition has no test: it is left out, or
            // it is the last one.
            void gen_if(size_t id) {
                const size_t pos = s.pos_of(id);
                const size_t count = s.node_of(id).child_count;
                std::vector<size_t> ends;
                facts after;                            // what all finished branches agree on
                bool first = true;
                bool falls = false;                     // from a branch that is always taken
                const auto join = [&]() {
                    if (!fr->reachable) {
                        return;                         // the branch does not get here
                    }
                    if (first) {
                        after = known;
                        first = false;
                    } else {
                        merge(after, known);
                    }
                };
                size_t i = 0;
                for (; i + 1 < count; i += 2) {
                    const size_t condition = s.child_of(id, i);
                    const object* value = evaluate(condition).value;
                    if (value && !ops::truthy(value)) {
                        check_skipped(condition);
                        gen_dead_block(s.child_of(id, i + 1));
                        continue;
                    }
                    std::vector<size_t> next;
                    if (value) {
                        check_skipped(condition);
                    } else {
                        gen_condition(condition, false, next);
                    }
                    const facts otherwise = known;
                    gen_block(s.child_of(id, i + 1));
                    join();
                    known = otherwise;
                    if (value) {
                        falls = falls || fr->reachable;
                        fr->reachable = false;          // nothing after this branch runs
                    } else if (i + 2 < count) {
                        ends.push_back(emit_jump(opcode::_jump, pos));
                    }
                    for (const size_t j : next) {
                        patch_jump(j);
                    }
                }
                if (i < count) {
                    gen_block(s.child_of(id, i));       // the else branch
                }
                join();                                 // the else branch, or none taken
                known.swap(after);
                for (const size_t e : ends) {
                    patch_jump(e);
                }
                fr->reachable = fr->reachable || falls;
            }
            //  top: c; JUMP_IF_FALSE exit; body; JUMP top
            // exit:
            void gen_while(size_t id) {
                const size_t pos = s.pos_of(id);
                const size_t condition = s.child_of(id, 0);
                forget_assigned(id);
                const size_t top = fr->out->byte_count();
                const object* value = evaluate(condition).value;
                std::vector<size_t> exits;
                if (value) {
                    check_skipped(condition);
                } else {
                    gen_condition(condition, false, exits);
                }
                fr->loops.push_back({ top, {} });
                const facts at_exit = known;
                if (value && !ops::truthy(value)) {
                    gen_dead_block(s.child_of(id, 1));
                } else {
                    gen_block(s.child_of(id, 1));
                    known = at_exit;
                    emit_jump_to(opcode::_jump, top, pos);
                    for (const size_t j : exits) {
                        patch_jump(j);
                    }
                    for (const size_t b : fr->loops.back().breaks) {
                        patch_jump(b);
                    }
                }
                fr->loops.pop_back();
            }
            //       expr; FOR_PREP; STORE_LOCAL seq; LOAD_CONST 0; STORE_LOCAL seq+1
            //  top: FOR_NEXT seq exit; store the variable; body; JUMP top
            // exit:
            void gen_for(size_t id) {
                const size_t pos = s.pos_of(id);
                const size_t seq = sc.for_slots.at(id);
                const binding& b = sc.bindings[id];
                const std::string name = s.text_of(s.node_of(s.child_of(id, 0)).token);
                gen_expr(s.child_of(id, 1));
                mark(id);
                emit(opcode::_for_prep, pos);
                emit_u16(opcode::_store_local, seq, pos);
                emit_u16(opcode::_load_const, integer_constant(0, pos), pos);
                emit_u16(opcode::_store_local, seq + 1, pos);
                forget_assigned(id);
                const size_t top = fr->out->byte_count();
                mark(id);
                // u16 slot, u32 target
                const size_t at = emit_bytes({ static_cast<uint8_t>(opcode::_for_next),
                    static_cast<uint8_t>(seq & 0xff), static_cast<uint8_t>(seq >> 8), 0, 0, 0, 0 }, pos);
                const facts at_exit = known;
                begin_declaration(b, pos);
                store_var(b, name, pos);
                fr->loops.push_back({ top, {} });
                gen_block(s.child_of(id, 2));
                known = at_exit;
                emit_jump_to(opcode::_jump, top, pos);
                if (at != NONE) {
                    write_target(at + 3, fr->out->byte_count());
                    fr->reachable = true;
                }
                for (const size_t j : fr->loops.back().breaks) {
                    patch_jump(j);
                }
                fr->loops.pop_back();
            }
            // The value of a compound assignment, with the current value of the
            // target on the stack: current -> new. For && and || the right side
            // is only evaluated when the left side does not decide, and the
            // result is a boolean.
            void gen_compound(size_t id, tt op, size_t value) {
                const size_t pos = s.pos_of(id);
                if (op == tt::_s_and || op == tt::_s_or) {
                    const size_t skip = emit_jump(
                        op == tt::_s_and ? opcode::_jump_if_false_or_pop : opcode::_jump_if_true_or_pop, pos);
                    gen_expr(value);
                    patch_jump(skip);
                    emit(opcode::_to_bool, pos);
                    return;
                }
                binary_op bop = binary_op::_add;
                to_binary_op(op, bop);
                size_t index = 0;
                if (constant_operand(value, index)) {
                    mark(id);
                    emit_with_constant(opcode::_assign_const, static_cast<size_t>(bop), index, pos);
                } else {
                    gen_expr(value);
                    mark(id);
                    emit_u8(opcode::_assign_op, static_cast<size_t>(bop), pos);
                }
            }
            // x op= constant, where x is a plain local: one instruction.
            bool update_local(size_t id, const binding& b, tt op, size_t value) {
                binary_op bop = binary_op::_add;
                if (b.kind != bind_kind::_local || boxed(b) || known.count(b.var) != 0 ||
                    op == tt::_s_and || op == tt::_s_or || !to_binary_op(op, bop)) {
                    return false;
                }
                size_t index = 0;
                if (!constant_operand(value, index)) {
                    return false;
                }
                const size_t slot = sc.vars[b.var].slot;
                mark(id);
                emit_bytes({ static_cast<uint8_t>(opcode::_update_local),
                    static_cast<uint8_t>(slot & 0xff), static_cast<uint8_t>(slot >> 8),
                    static_cast<uint8_t>(bop),
                    static_cast<uint8_t>(index & 0xff), static_cast<uint8_t>(index >> 8) }, s.pos_of(id));
                return true;
            }
            void gen_assign(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                const tt op = s.token_at(n.token).type;
                const bool plain = (op == tt::_assign);
                const size_t target = s.child_of(id, 0);
                const size_t value = s.child_of(id, 1);
                const parser::node t = s.node_of(target);

                switch (t.type) {
                case nt::_name: {
                    const std::string name = s.text_of(t.token);
                    const binding& b = sc.bindings[id];
                    constant result;
                    if (plain) {
                        result = evaluate(value);
                        begin_declaration(b, pos);
                        gen_expr(value);
                    } else {
                        result = evaluate_compound(b, op, value);
                        if (result.value) {
                            gen_value(result.value, pos);
                        } else if (update_local(id, b, op, value)) {
                            remember(b, result);
                            break;
                        } else {
                            gen_load(b, name, pos);
                            gen_compound(id, op, value);
                        }
                    }
                    mark(id);
                    store_var(b, name, pos);
                    remember(b, result);
                    break;
                }
                case nt::_index: {
                    gen_expr(s.child_of(target, 0));
                    gen_read_only(s.child_of(target, 1));
                    if (plain) {
                        gen_expr(value);
                    } else {
                        mark(id);
                        emit(opcode::_dup2, pos);
                        emit(opcode::_get_index, pos);
                        gen_compound(id, op, value);
                    }
                    mark(id);
                    emit(opcode::_set_index, pos);
                    break;
                }
                case nt::_member: {
                    const size_t name = name_index(s.text_of(t.token), pos);
                    gen_expr(s.child_of(target, 0));
                    if (plain) {
                        gen_expr(value);
                    } else {
                        mark(id);
                        emit(opcode::_dup, pos);
                        emit_u16(opcode::_get_attr, name, pos);
                        gen_compound(id, op, value);
                    }
                    mark(id);
                    emit_u16(opcode::_set_attr, name, pos);
                    break;
                }
                default:
                    fail("Internal error: unexpected assignment target", pos);
                }
            }

            // ---- Constant expressions ----
            // The value of an expression that is made of literals, known variables
            // and operators, or no value if it is not one. An operation that fails,
            // like 1 // 0, is not a constant: it is compiled as it is written, so
            // the error happens when, and if, the program gets there.
            constant evaluate(size_t id) {
                // Down the left operands, to the first node that is not a binary
                // operator or whose value is already there.
                std::vector<size_t> chain;
                while (s.node_of(id).type == nt::_binary && folded.count(id) == 0) {
                    chain.push_back(id);
                    id = s.child_of(id, 0);
                }
                constant result = evaluate_operand(id);
                for (size_t i = chain.size(); i-- > 0;) {
                    const size_t node = chain[i];
                    const constant left = result;
                    result = {};
                    if (left.value) {
                        const tt op = s.token_at(s.node_of(node).token).type;
                        const constant right = evaluate(s.child_of(node, 1));
                        // false && x and true || x never look at x.
                        const bool decided = (op == tt::_and && !ops::truthy(left.value)) ||
                            (op == tt::_or && ops::truthy(left.value));
                        if (right.value) {
                            result = { apply_binary(op, left.value, right.value),
                                std::max(left.depth, right.depth) };
                        } else if (decided) {
                            result = { boolean::get(op == tt::_or), left.depth };
                        }
                        if (result.value && (!right.value || partial.count(s.child_of(node, 0)) != 0 ||
                            partial.count(s.child_of(node, 1)) != 0)) {
                            partial.insert(node);
                        }
                    }
                    folded[node] = result;
                }
                return result;
            }
            // The same for a node that evaluate() does not walk down from.
            constant evaluate_operand(size_t id) {
                const parser::node n = s.node_of(id);
                if (n.type == nt::_literal) {
                    return { literal_value(n), 0 };
                }
                if (n.type == nt::_name) {
                    const binding& b = sc.bindings[id];
                    // A variable of an outer function is never known: it is not
                    // in the facts of this function.
                    const auto it = known.find(b.var);
                    return it == known.end() ? constant{} : it->second;
                }
                if (n.type != nt::_unary && n.type != nt::_binary && n.type != nt::_index && n.type != nt::_call) {
                    return {};
                }
                const auto it = folded.find(id);
                if (it != folded.end()) {
                    return it->second;
                }
                constant result;                // never of a _binary: that one is in folded
                if (n.type == nt::_unary) {
                    const size_t child = s.child_of(id, 0);
                    const constant operand = evaluate(child);
                    if (operand.value) {
                        result = { apply_unary(s.token_at(n.token).type, operand.value), operand.depth };
                        if (result.value && partial.count(child) != 0) {
                            partial.insert(id);
                        }
                    }
                } else if (n.type == nt::_index) {
                    result = evaluate_index(id);
                } else {
                    result = evaluate_size(id);
                }
                folded[id] = result;
                return result;
            }
            // The value of an expression that is subscripted or has a method
            // called on it, if it is a constant string. A chain of subscripts,
            // calls and members can be of any length, so only an operand that
            // does not lead down such a chain is looked at.
            const string* constant_receiver(size_t id, int& depth) {
                const nt type = s.node_of(id).type;
                if (type != nt::_literal && type != nt::_unary && type != nt::_binary) {
                    return nullptr;
                }
                const constant value = evaluate(id);
                depth = value.depth;
                return object_cast<string>(value.value);
            }
            // "abc"[0]
            constant evaluate_index(size_t id) {
                const size_t target = s.child_of(id, 0);
                const size_t key = s.child_of(id, 1);
                int depth = 0;
                const string* text = constant_receiver(target, depth);
                if (!text) {
                    return {};
                }
                const constant index = evaluate(key);
                if (!index.value) {
                    return {};
                }
                try {
                    object* result = const_cast<string*>(text)->get_index(m, index.value);
                    if (partial.count(target) != 0 || partial.count(key) != 0) {
                        partial.insert(id);
                    }
                    return { result, std::max(depth, index.depth) };
                } catch (const runtime_error&) {
                    return {};          // left for the run
                }
            }
            // "abc".size()
            constant evaluate_size(size_t id) {
                if (s.node_of(id).child_count != 1) {
                    return {};
                }
                const size_t callee = s.child_of(id, 0);
                const parser::node c = s.node_of(callee);
                if (c.type != nt::_member || s.text_of(c.token) != "size") {
                    return {};
                }
                const size_t target = s.child_of(callee, 0);
                int depth = 0;
                const string* text = constant_receiver(target, depth);
                if (!text) {
                    return {};
                }
                if (partial.count(target) != 0) {
                    partial.insert(id);
                }
                return { m.heap().make_integer(static_cast<int64_t>(text->size())), depth };
            }
            // An expression that is constant although not all of it is, such as
            // false && f(), still has its other parts compiled: nothing is
            // written for them, but their errors are reported.
            void check_skipped(size_t id) {
                if (partial.count(id) == 0) {
                    return;
                }
                const bool reachable = fr->reachable;
                const int depth = fr->depth;
                const facts before = known;
                fr->reachable = false;
                const auto check = [this](size_t child) {
                    gen_expr(child);
                    emit(opcode::_pop, s.pos_of(child));
                };
                // Down the left operands with a loop, as evaluate() does.
                while (s.node_of(id).type == nt::_binary) {
                    check(s.child_of(id, 1));
                    id = s.child_of(id, 0);
                }
                const parser::node n = s.node_of(id);
                if (n.type == nt::_call) {
                    check(s.child_of(s.child_of(id, 0), 0));
                } else if (n.type == nt::_index) {
                    check(s.child_of(id, 0));
                    check(s.child_of(id, 1));
                } else if (n.type == nt::_unary) {
                    check(s.child_of(id, 0));
                } else {
                    check(id);
                }
                fr->reachable = reachable;
                fr->depth = depth;
                known = before;
            }
            // The value that a compound assignment to a known variable gives.
            constant evaluate_compound(const binding& b, tt op, size_t value) {
                const auto it = known.find(b.var);
                if (it == known.end()) {
                    return {};
                }
                const constant left = it->second;
                const constant right = evaluate(value);
                if (!right.value) {
                    return {};
                }
                object* result = nullptr;
                if (op == tt::_s_and) {
                    result = boolean::get(ops::truthy(left.value) && ops::truthy(right.value));
                } else if (op == tt::_s_or) {
                    result = boolean::get(ops::truthy(left.value) || ops::truthy(right.value));
                } else {
                    binary_op bop = binary_op::_add;
                    to_binary_op(op, bop);
                    try {
                        // left is not a string, so this makes a new object.
                        result = ops::assign_op(m, left.value, bop, right.value);
                    } catch (const runtime_error&) {
                        // Left for the run.
                    }
                }
                return { result, std::max(left.depth, right.depth) };
            }
            object* literal_value(const parser::node& n) {
                const lexer::token t = s.token_at(n.token);
                switch (t.type) {
                case tt::_number: {
                    const number v = parse_number(s.text_of(n.token));
                    if (v.is_fixed) {
                        return m.heap().make_fixed(v.fixed);
                    }
                    return m.heap().make_integer(v.integer);
                }
                case tt::_string: {
                    const std::string bytes = decode_string(s.lex, t);
                    return m.heap().make<string>(bytes.data(), bytes.size());
                }
                case tt::_t_flag:   return boolean::get(true);
                case tt::_null:     return null::get();
                default:            return boolean::get(false);
                }
            }
            object* apply_unary(tt op, object* operand) {
                if (op == tt::_not) {
                    return boolean::get(!ops::truthy(operand));
                }
                try {
                    return ops::unary(m, op == tt::_sub ? unary_op::_neg : unary_op::_b_not, operand);
                } catch (const runtime_error&) {
                    return nullptr;     // left for the run
                }
            }
            object* apply_binary(tt op, object* left, object* right) {
                binary_op bop = binary_op::_add;
                compare_op cop = compare_op::_lt;
                try {
                    if (op == tt::_and) {
                        return boolean::get(ops::truthy(left) && ops::truthy(right));
                    } else if (op == tt::_or) {
                        return boolean::get(ops::truthy(left) || ops::truthy(right));
                    } else if (op == tt::_eq) {
                        return boolean::get(ops::equals(left, right));
                    } else if (op == tt::_ne) {
                        return boolean::get(!ops::equals(left, right));
                    } else if (to_compare_op(op, cop)) {
                        return boolean::get(ops::compare(left, cop, right));
                    } else if (to_binary_op(op, bop)) {
                        // assign_op, so that a string grows in place and a long
                        // chain of + does not copy it for every part. A string
                        // operand is never a known variable, so nothing else
                        // uses left once this has given a value.
                        return ops::assign_op(m, left, bop, right);
                    }
                } catch (const runtime_error&) {
                    // Left for the run.
                }
                return nullptr;
            }
            // Pushes the value of a variable.
            void gen_load(const binding& b, const std::string& name, size_t pos) {
                const auto it = known.find(b.var);
                if (it != known.end()) {
                    gen_value(it->second.value, pos);
                } else {
                    load_var(b, name, pos);
                }
            }
            // Writes the instruction that pushes a value that evaluate() gave.
            void gen_value(const object* value, size_t pos) {
                int64_t i = 0;
                if (ops::to_integer(value, i)) {
                    emit_u16(opcode::_load_const, integer_constant(i, pos), pos);
                } else if (const fixed* f = object_cast<fixed>(value)) {
                    emit_u16(opcode::_load_const, fixed_constant(f->value(), pos), pos);
                } else if (const string* text = object_cast<string>(value)) {
                    const std::string bytes(text->data(), text->size());
                    emit_u16(opcode::_load_string, string_constant(bytes, pos), pos);
                } else if (const boolean* b = object_cast<boolean>(value)) {
                    emit(b->value() ? opcode::_load_true : opcode::_load_false, pos);
                } else {
                    emit(opcode::_load_null, pos);
                }
            }

            // ---- Expressions: each leaves exactly one value on the stack ----
            // A binary operator, call, subscript or member access is written after
            // its first operand. That operand is reached with a loop, since a
            // chain of them can be of any depth.
            void gen_expr(size_t id) {
                std::vector<size_t> chain;
                for (size_t first = gen_start(id); first != NONE; first = gen_start(id)) {
                    chain.push_back(id);
                    // An operator only reads its left operand, so a string
                    // there needs no copy.
                    if (reads_operands(id) && is_string(first)) {
                        gen_read_only(first);
                        break;
                    }
                    id = first;
                }
                for (size_t i = chain.size(); i-- > 0;) {
                    gen_finish(chain[i]);
                }
            }
            // ---- Constant operands ----
            // Whether a node is an operator that takes both values and keeps
            // neither: every binary one but && and ||.
            bool reads_operands(size_t id) const {
                if (s.node_of(id).type != nt::_binary) {
                    return false;
                }
                const tt op = s.token_at(s.node_of(id).token).type;
                return op != tt::_and && op != tt::_or;
            }
            bool is_string(size_t id) {
                return object_cast<string>(evaluate(id).value) != nullptr;
            }
            // Writes an expression whose value is only read by what comes next.
            // A constant string is then not copied.
            void gen_read_only(size_t id) {
                if (const string* text = object_cast<string>(evaluate(id).value)) {
                    check_skipped(id);
                    mark(id);
                    const size_t pos = s.pos_of(id);
                    const std::string bytes(text->data(), text->size());
                    emit_u16(opcode::_load_literal, string_constant(bytes, pos), pos);
                } else {
                    gen_expr(id);
                }
            }
            // If the expression is a constant that an instruction can take as
            // its operand, gives its index among the constants. Nothing is
            // pushed for it then.
            bool constant_operand(size_t id, size_t& index) {
                const object* value = evaluate(id).value;
                if (!value) {
                    return false;
                }
                const size_t pos = s.pos_of(id);
                int64_t i = 0;
                const bool whole = ops::to_integer(value, i);
                const fixed* f = object_cast<fixed>(value);
                const string* text = object_cast<string>(value);
                if (!whole && !f && !text) {
                    return false;
                }
                check_skipped(id);
                if (whole) {
                    index = integer_constant(i, pos);
                } else if (f) {
                    index = fixed_constant(f->value(), pos);
                } else {
                    index = string_constant(std::string(text->data(), text->size()), pos);
                }
                return true;
            }
            // op, u8 kind, u16 constant
            void emit_with_constant(opcode op, size_t kind, size_t index, size_t pos) {
                emit_bytes({ static_cast<uint8_t>(op), static_cast<uint8_t>(kind),
                    static_cast<uint8_t>(index & 0xff), static_cast<uint8_t>(index >> 8) }, pos);
            }

            // Writes the expression, or returns the operand that must be written
            // before gen_finish() can write the rest of it.
            size_t gen_start(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                mark(id);
                switch (n.type) {
                case nt::_literal:
                    gen_value(evaluate(id).value, pos);
                    break;
                case nt::_name:
                    gen_load(sc.bindings[id], s.text_of(n.token), pos);
                    break;
                case nt::_unary:
                case nt::_binary:
                    if (const object* value = evaluate(id).value) {
                        check_skipped(id);
                        gen_value(value, pos);
                    } else if (n.type == nt::_unary) {
                        gen_unary(id);
                    } else {
                        return s.child_of(id, 0);
                    }
                    break;
                case nt::_call:
                    if (const object* value = evaluate(id).value) {
                        check_skipped(id);
                        gen_value(value, pos);
                        break;
                    }
                    return call_operand(id);
                case nt::_this:
                    load_var(sc.bindings[id], "this", pos);
                    break;
                case nt::_new:
                    gen_new(id);
                    break;
                case nt::_super_call:
                    gen_super_call(id);
                    break;
                case nt::_index:
                    if (const object* value = evaluate(id).value) {
                        check_skipped(id);
                        gen_value(value, pos);
                        break;
                    }
                    return s.child_of(id, 0);
                case nt::_member:
                    return s.child_of(id, 0);
                case nt::_dict: {
                    const size_t pairs = n.child_count / 2;
                    if (pairs >= MAX_ENTRIES) {
                        fail("Too many entries in a dictionary literal", pos);
                    }
                    for (size_t i = 0; i < n.child_count; ++i) {
                        gen_expr(s.child_of(id, i));
                    }
                    mark(id);
                    emit_u16(opcode::_build_dict, pairs, pos);
                    break;
                }
                case nt::_list:
                    if (n.child_count >= MAX_ENTRIES) {
                        fail("Too many items in a list literal", pos);
                    }
                    for (size_t i = 0; i < n.child_count; ++i) {
                        gen_expr(s.child_of(id, i));
                    }
                    mark(id);
                    emit_u16(opcode::_build_list, n.child_count, pos);
                    break;
                default:
                    fail("Internal error: unexpected node in an expression", pos);
                }
                return NONE;
            }
            void gen_finish(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                switch (n.type) {
                case nt::_binary:
                    gen_binary(id);
                    break;
                case nt::_call:
                    gen_call(id);
                    break;
                case nt::_index:
                    gen_read_only(s.child_of(id, 1));
                    mark(id);
                    emit(opcode::_get_index, pos);
                    break;
                default:    // _member
                    mark(id);
                    emit_u16(opcode::_get_attr, name_index(s.text_of(n.token), pos), pos);
                    break;
                }
            }
            void gen_unary(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                const tt op = s.token_at(n.token).type;
                const size_t operand = s.child_of(id, 0);
                gen_expr(operand);
                mark(id);
                if (op == tt::_not) {
                    emit(opcode::_not, pos);
                } else {
                    emit_u8(opcode::_unary,
                        static_cast<size_t>(op == tt::_sub ? unary_op::_neg : unary_op::_b_not), pos);
                }
            }
            void gen_binary(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                const tt op = s.token_at(n.token).type;
                const size_t right = s.child_of(id, 1);

                if (op == tt::_and || op == tt::_or) {
                    //   left; JUMP_IF_x_OR_POP end; right
                    // end: TO_BOOL
                    mark(id);
                    const size_t end = emit_jump(
                        op == tt::_and ? opcode::_jump_if_false_or_pop : opcode::_jump_if_true_or_pop, pos);
                    gen_expr(right);
                    patch_jump(end);
                    emit(opcode::_to_bool, pos);
                    return;
                }
                if (op == tt::_eq || op == tt::_ne) {
                    gen_read_only(right);
                    mark(id);
                    emit(op == tt::_eq ? opcode::_eq : opcode::_ne, pos);
                    return;
                }
                binary_op bop = binary_op::_add;
                compare_op cop = compare_op::_lt;
                const bool compares = to_compare_op(op, cop);
                if (!compares && !to_binary_op(op, bop)) {
                    fail("Internal error: unexpected binary operator", pos);
                }
                const size_t kind = compares ? static_cast<size_t>(cop) : static_cast<size_t>(bop);
                size_t index = 0;
                if (constant_operand(right, index)) {
                    mark(id);
                    emit_with_constant(compares ? opcode::_compare_const : opcode::_binary_const, kind, index, pos);
                } else {
                    gen_expr(right);
                    mark(id);
                    emit_u8(compares ? opcode::_compare : opcode::_binary, kind, pos);
                }
            }
            // new X(args): the class and the arguments, then NEW.
            void gen_new(size_t id) {
                const size_t pos = s.pos_of(id);
                const size_t argc = s.node_of(id).child_count - 1;
                if (argc > MAX_BYTE) {
                    fail("Too many arguments in a call", pos);
                }
                for (size_t i = 0; i <= argc; ++i) {
                    gen_expr(s.child_of(id, i));
                }
                mark(id);
                emit_u8(opcode::_new, argc, pos);
                forget_globals();
            }
            // super.name(args): this and the arguments, then CALL_SUPER.
            void gen_super_call(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                const size_t argc = n.child_count;
                if (argc > MAX_BYTE) {
                    fail("Too many arguments in a call", pos);
                }
                load_var(sc.bindings[id], "this", pos);
                for (size_t i = 0; i < argc; ++i) {
                    gen_expr(s.child_of(id, i));
                }
                mark(id);
                const size_t name = name_index(s.text_of(n.token), pos);
                emit_bytes({ static_cast<uint8_t>(opcode::_call_super),
                    static_cast<uint8_t>(name & 0xff), static_cast<uint8_t>(name >> 8),
                    static_cast<uint8_t>(argc) }, pos);
                forget_globals();
            }
            // What a call needs first: the object of x.name(args), else the callee.
            size_t call_operand(size_t id) {
                if (s.node_of(id).child_count - 1 > MAX_BYTE) {
                    fail("Too many arguments in a call", s.pos_of(id));
                }
                const size_t callee = s.child_of(id, 0);
                return s.node_of(callee).type == nt::_member ? s.child_of(callee, 0) : callee;
            }
            // The arguments and the instruction, after call_operand().
            void gen_call(size_t id) {
                const parser::node n = s.node_of(id);
                const size_t pos = s.pos_of(id);
                const size_t argc = n.child_count - 1;
                const parser::node c = s.node_of(s.child_of(id, 0));
                for (size_t i = 1; i <= argc; ++i) {
                    gen_expr(s.child_of(id, i));
                }
                mark(id);
                if (c.type == nt::_member) {
                    // x.name(args): a method call. The name is not looked up as a variable.
                    const size_t name = name_index(s.text_of(c.token), pos);
                    emit_bytes({ static_cast<uint8_t>(opcode::_call_method),
                        static_cast<uint8_t>(name & 0xff), static_cast<uint8_t>(name >> 8),
                        static_cast<uint8_t>(argc) }, pos);
                } else {
                    emit_u8(opcode::_call, argc, pos);
                }
                forget_globals();
            }
        };
    }

    // Internal state of the compiler (the pimpl implementation class).
    class _compiler {
    public:
        vm& machine;
        const lexer& lex;
        const parser& par;
        std::string error;              // error message; empty means no error
        size_t error_pos = 0;           // byte offset of the error
        code* program = nullptr;
        compiler::require_handler require = nullptr;
        void* require_user = nullptr;
        std::string file;               // the name of a required file, else empty
        std::vector<std::string> globals;
    public:
        _compiler(vm& _vm, const lexer& _lex, const parser& _par)
            : machine(_vm), lex(_lex), par(_par) {
        }
        bool run() {
            error.clear();
            error_pos = 0;
            program = nullptr;
            globals.clear();
            if (par.node_count() == 0) {
                error = "The parser has not parsed a program";
                return false;
            }
            try {
                const source src(lex, par);
                scoper scopes(src, require, require_user);
                scopes.run();
                generator gen(machine, src, scopes, file);
                program = gen.run();
                for (const variable& var : scopes.vars) {
                    if (var.global) {
                        globals.push_back(var.name);
                    }
                }
            } catch (const compile_error& e) {
                error = e.message;
                error_pos = e.pos;
                program = nullptr;
                return false;
            }
            return true;
        }
    };

    compiler::compiler(vm& _vm, const lexer& _lex, const parser& _par)
        : impl(new _compiler(_vm, _lex, _par)) {
    }
    compiler::~compiler() {
        delete impl;
    }
    void compiler::set_require_handler(require_handler handler, void* user) {
        impl->require = handler;
        impl->require_user = user;
    }
    void compiler::set_module_file(const char* name) {
        impl->file = name ? name : "";
    }
    size_t compiler::global_count() const {
        return impl->globals.size();
    }
    const char* compiler::global_name(size_t index) const {
        return index < impl->globals.size() ? impl->globals[index].c_str() : nullptr;
    }
    bool compiler::compile() {
        return impl->run();
    }
    bool compiler::has_error() const {
        return !impl->error.empty();
    }
    const char* compiler::error_message() const {
        return impl->error.c_str();
    }
    size_t compiler::error_position() const {
        return impl->error_pos;
    }
    code* compiler::result() const {
        return impl->program;
    }
}
