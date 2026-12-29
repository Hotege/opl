/**
 * @file test_object.cpp
 * @brief Unit tests for the object classes and the collector.
 *
 * Most checks print an object as "<type> <text>", for example "fixed 3.5", and
 * compare that, so a test fails on a wrong type as well as on a wrong value.
 * Operations that must fail are checked with fails(), which returns the
 * message of the runtime_error.
 */

#include <gtest/gtest.h>
#include <opl/gc.h>
#include <opl/opcode.h>
#include <opl/vm.h>
#include <opl/object/boolean.h>
#include <opl/object/cell.h>
#include <opl/object/class_object.h>
#include <opl/object/code.h>
#include <opl/object/dict.h>
#include <opl/object/fixed.h>
#include <opl/object/function.h>
#include <opl/object/instance.h>
#include <opl/object/integer.h>
#include <opl/object/native_function.h>
#include <opl/object/null.h>
#include <opl/object/string.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace {
    using bop = opl::binary_op;
    using cop = opl::compare_op;
    using uop = opl::unary_op;

    constexpr int64_t INT_MAX64 = std::numeric_limits<int64_t>::max();
    constexpr int64_t INT_MIN64 = std::numeric_limits<int64_t>::min();

    // Runs f, and returns the message of the runtime_error it throws.
    template<class F>
    std::string fails(F f) {
        try {
            f();
        } catch (const opl::runtime_error& e) {
            return e.what();
        }
        return "(no error)";
    }

    // An object with the same hash as every other one, which is == to everything
    // but eql only to itself (the default). With it a dict has to tell keys apart
    // by eql(): the hashes cannot do it, and == would merge them all.
    class colliding final : public opl::object {
    public:
        const char* type_name() const override { return "colliding"; }
        size_t hash() const override { return 42; }
        bool equals(const opl::object*) const override { return true; }
    };

    // The value of an integer, held in the pointer or in an object.
    int64_t int_of(const opl::object* o) {
        int64_t v = 0;
        EXPECT_TRUE(opl::ops::to_integer(o, v));
        return v;
    }

    class oplObjectTest : public testing::Test {
    protected:
        opl::vm vm;
    protected:
        opl::object* I(int64_t v) { return vm.heap().make_integer(v); }
        opl::fixed* F(double v) { return vm.heap().make<opl::fixed>(v); }
        opl::string* S(const char* s) { return vm.heap().make<opl::string>(s); }
        opl::dict* D() { return vm.heap().make<opl::dict>(); }
        opl::cell* C(opl::object* v = nullptr) { return vm.heap().make<opl::cell>(v); }

        std::string text(opl::object* o) {
            opl::string* s = opl::ops::to_string(vm, o);
            return std::string(s->data(), s->size());
        }
        // "<type> <text>"
        std::string show(opl::object* o) {
            return std::string(opl::ops::type_name(o)) + " " + text(o);
        }
        std::string bin(opl::object* a, bop op, opl::object* b) {
            return show(opl::ops::binary(vm, a, op, b));
        }
        std::string un(opl::object* a, uop op) {
            return show(opl::ops::unary(vm, op, a));
        }
        std::string bin_error(opl::object* a, bop op, opl::object* b) {
            return fails([&] { opl::ops::binary(vm, a, op, b); });
        }
        // d[key], with a string key
        opl::object* at(opl::object* d, const char* key) {
            return opl::ops::get_index(vm, d, S(key));
        }
    };
}

// ---- integer ----

TEST_F(oplObjectTest, integer_basics) {
    EXPECT_EQ(show(I(200)), "integer 200");
    EXPECT_EQ(show(I(-5)), "integer -5");
    EXPECT_EQ(show(I(INT_MIN64)), "integer -9223372036854775808");
    EXPECT_TRUE(opl::ops::truthy(I(1)));
    EXPECT_FALSE(opl::ops::truthy(I(0)));
    EXPECT_EQ(opl::ops::hash(I(7)), opl::ops::hash(I(7)));
}

TEST_F(oplObjectTest, integer_arithmetic) {
    EXPECT_EQ(bin(I(2), bop::_add, I(3)), "integer 5");
    EXPECT_EQ(bin(I(2), bop::_sub, I(3)), "integer -1");
    EXPECT_EQ(bin(I(6), bop::_mul, I(7)), "integer 42");
    EXPECT_EQ(un(I(5), uop::_neg), "integer -5");
}

TEST_F(oplObjectTest, integer_overflow_wraps_around) {
    EXPECT_EQ(bin(I(INT_MAX64), bop::_add, I(1)), "integer -9223372036854775808");
    EXPECT_EQ(bin(I(INT_MIN64), bop::_sub, I(1)), "integer 9223372036854775807");
    EXPECT_EQ(bin(I(INT_MAX64), bop::_mul, I(2)), "integer -2");
    EXPECT_EQ(un(I(INT_MIN64), uop::_neg), "integer -9223372036854775808");
}

TEST_F(oplObjectTest, integer_true_division_gives_a_fixed) {
    EXPECT_EQ(bin(I(7), bop::_div, I(2)), "fixed 3.5");
    EXPECT_EQ(bin(I(6), bop::_div, I(3)), "fixed 2.0");
    EXPECT_EQ(bin(I(1), bop::_div, I(0)), "fixed inf");
    EXPECT_EQ(bin(I(-1), bop::_div, I(0)), "fixed -inf");
    EXPECT_EQ(bin(I(0), bop::_div, I(0)), "fixed nan");
}

TEST_F(oplObjectTest, integer_floor_division) {
    EXPECT_EQ(bin(I(7), bop::_i_div, I(2)), "integer 3");
    EXPECT_EQ(bin(I(-7), bop::_i_div, I(2)), "integer -4");
    EXPECT_EQ(bin(I(7), bop::_i_div, I(-2)), "integer -4");
    EXPECT_EQ(bin(I(-7), bop::_i_div, I(-2)), "integer 3");
    EXPECT_EQ(bin(I(-8), bop::_i_div, I(2)), "integer -4");
    EXPECT_EQ(bin_error(I(1), bop::_i_div, I(0)), "integer division by zero");
    // These two trap in C++ on x86: the result must wrap instead.
    EXPECT_EQ(bin(I(INT_MIN64), bop::_i_div, I(-1)), "integer -9223372036854775808");
}

TEST_F(oplObjectTest, integer_modulo_has_the_sign_of_the_divisor) {
    EXPECT_EQ(bin(I(7), bop::_mod, I(2)), "integer 1");
    EXPECT_EQ(bin(I(-7), bop::_mod, I(2)), "integer 1");
    EXPECT_EQ(bin(I(7), bop::_mod, I(-2)), "integer -1");
    EXPECT_EQ(bin(I(-7), bop::_mod, I(-2)), "integer -1");
    EXPECT_EQ(bin(I(-8), bop::_mod, I(2)), "integer 0");
    EXPECT_EQ(bin_error(I(1), bop::_mod, I(0)), "integer modulo by zero");
    EXPECT_EQ(bin(I(INT_MIN64), bop::_mod, I(-1)), "integer 0");
}

TEST_F(oplObjectTest, integer_power) {
    EXPECT_EQ(bin(I(2), bop::_pow, I(10)), "integer 1024");
    EXPECT_EQ(bin(I(3), bop::_pow, I(0)), "integer 1");
    EXPECT_EQ(bin(I(0), bop::_pow, I(0)), "integer 1");
    EXPECT_EQ(bin(I(-2), bop::_pow, I(3)), "integer -8");
    EXPECT_EQ(bin(I(2), bop::_pow, I(63)), "integer -9223372036854775808");
    EXPECT_EQ(bin(I(2), bop::_pow, I(64)), "integer 0");
    EXPECT_EQ(bin(I(2), bop::_pow, I(-1)), "fixed 0.5");
}

TEST_F(oplObjectTest, integer_bit_operations) {
    EXPECT_EQ(bin(I(6), bop::_b_and, I(3)), "integer 2");
    EXPECT_EQ(bin(I(6), bop::_b_or, I(3)), "integer 7");
    EXPECT_EQ(bin(I(6), bop::_b_xor, I(3)), "integer 5");
    EXPECT_EQ(un(I(5), uop::_b_not), "integer -6");
    EXPECT_EQ(bin(I(1), bop::_l_shift, I(4)), "integer 16");
    EXPECT_EQ(bin(I(1), bop::_l_shift, I(63)), "integer -9223372036854775808");
    EXPECT_EQ(bin(I(16), bop::_r_shift, I(2)), "integer 4");
    // A right shift keeps the sign.
    EXPECT_EQ(bin(I(-16), bop::_r_shift, I(2)), "integer -4");
    EXPECT_EQ(bin(I(-1), bop::_r_shift, I(63)), "integer -1");
    EXPECT_EQ(bin(I(INT_MAX64), bop::_r_shift, I(63)), "integer 0");
    EXPECT_EQ(bin_error(I(1), bop::_l_shift, I(64)), "shift count 64 is out of range 0..63");
    EXPECT_EQ(bin_error(I(1), bop::_r_shift, I(-1)), "shift count -1 is out of range 0..63");
}

TEST_F(oplObjectTest, integer_mixed_with_fixed) {
    EXPECT_EQ(bin(I(1), bop::_add, F(2.5)), "fixed 3.5");
    EXPECT_EQ(bin(I(3), bop::_mul, F(0.5)), "fixed 1.5");
    EXPECT_EQ(bin(I(7), bop::_i_div, F(2.0)), "fixed 3.0");
    EXPECT_EQ(bin(I(7), bop::_mod, F(2.5)), "fixed 2.0");
    EXPECT_EQ(bin(I(2), bop::_pow, F(0.5)), "fixed 1.4142135623730951");
    EXPECT_EQ(bin_error(I(3), bop::_b_and, F(1.0)),
              "unsupported operand types for &: 'integer' and 'fixed'");
    EXPECT_EQ(bin_error(I(3), bop::_l_shift, F(1.0)),
              "unsupported operand types for <<: 'integer' and 'fixed'");
}

TEST_F(oplObjectTest, integer_type_errors) {
    EXPECT_EQ(bin_error(I(1), bop::_add, S("a")),
              "unsupported operand types for +: 'integer' and 'string'");
    EXPECT_EQ(bin_error(I(1), bop::_add, opl::boolean::get(true)),
              "unsupported operand types for +: 'integer' and 'boolean'");
    EXPECT_EQ(bin_error(I(1), bop::_pow, opl::null::get()),
              "unsupported operand types for **: 'integer' and 'null'");
}

TEST_F(oplObjectTest, integer_equality) {
    EXPECT_TRUE(opl::ops::equals(I(1), I(1)));
    EXPECT_FALSE(opl::ops::equals(I(1), I(2)));
    EXPECT_TRUE(opl::ops::equals(I(1), F(1.0)));
    EXPECT_FALSE(opl::ops::equals(I(1), F(1.5)));
    EXPECT_FALSE(opl::ops::equals(I(1), S("1")));
    EXPECT_FALSE(opl::ops::equals(I(1), opl::boolean::get(true)));
    // eql is stricter: the type must match, so 1 and 1.0 are different keys.
    EXPECT_TRUE(opl::ops::eql(I(1), I(1)));
    EXPECT_FALSE(opl::ops::eql(I(1), F(1.0)));
}

TEST_F(oplObjectTest, integer_comparison) {
    EXPECT_TRUE(opl::ops::compare(I(1), cop::_lt, I(2)));
    EXPECT_FALSE(opl::ops::compare(I(2), cop::_lt, I(2)));
    EXPECT_TRUE(opl::ops::compare(I(2), cop::_le, I(2)));
    EXPECT_TRUE(opl::ops::compare(I(3), cop::_gt, I(2)));
    EXPECT_TRUE(opl::ops::compare(I(2), cop::_ge, I(2)));
    EXPECT_TRUE(opl::ops::compare(I(1), cop::_lt, F(1.5)));
    EXPECT_FALSE(opl::ops::compare(I(2), cop::_lt, F(1.5)));
    EXPECT_EQ(fails([&] { opl::ops::compare(I(1), cop::_lt, S("a")); }),
              "'<' is not supported between 'integer' and 'string'");
}

TEST_F(oplObjectTest, integer_and_fixed_are_compared_exactly) {
    // 2^53 + 1 is not representable as a double. Rounding the integer first
    // would make these equal.
    EXPECT_FALSE(opl::ops::equals(I(9007199254740993LL), F(9007199254740992.0)));
    EXPECT_TRUE(opl::ops::compare(I(9007199254740993LL), cop::_gt, F(9007199254740992.0)));
    EXPECT_TRUE(F(9007199254740992.0)->compare(cop::_lt, I(9007199254740993LL)));
    // The ends of the int64 range.
    EXPECT_TRUE(opl::ops::equals(I(INT_MIN64), F(-9223372036854775808.0)));
    EXPECT_TRUE(opl::ops::compare(I(INT_MAX64), cop::_lt, F(9223372036854775808.0)));
    EXPECT_TRUE(opl::ops::compare(I(INT_MAX64), cop::_gt, F(-1e30)));
    EXPECT_TRUE(opl::ops::compare(I(INT_MAX64), cop::_lt, F(INFINITY)));
    EXPECT_TRUE(opl::ops::compare(I(INT_MIN64), cop::_gt, F(-INFINITY)));
    // NaN is unordered with everything.
    for (cop op : { cop::_lt, cop::_le, cop::_gt, cop::_ge }) {
        EXPECT_FALSE(opl::ops::compare(I(1), op, F(NAN)));
        EXPECT_FALSE(F(NAN)->compare(op, I(1)));
    }
    EXPECT_FALSE(opl::ops::equals(I(1), F(NAN)));
}

// ---- fixed ----

TEST_F(oplObjectTest, fixed_to_string) {
    const struct {
        double value;
        const char* text;
    } cases[] = {
        { 3.14, "3.14" },
        { 0.8964, "0.8964" },
        { 0.1, "0.1" },
        { 2.5, "2.5" },
        { 3.0, "3.0" },
        { 0.0, "0.0" },
        { -0.0, "-0.0" },
        { -1.5, "-1.5" },
        { 100000.0, "100000.0" },
        { 123456.789, "123456.789" },
        { 1e15, "1000000000000000.0" },
        { 1e16, "1e+16" },
        { 1e22, "1e+22" },
        { 1.5e-7, "1.5e-07" },
        { 0.0001, "0.0001" },
        { 0.00001, "1e-05" },
        { 0.1 + 0.2, "0.30000000000000004" },
        { 1.2345678901234568e17, "1.2345678901234568e+17" },
        { 1e300, "1e+300" },
        { 5e-324, "5e-324" },
        { INFINITY, "inf" },
        { -INFINITY, "-inf" },
        { NAN, "nan" },
    };
    for (const auto& c : cases) {
        EXPECT_EQ(show(F(c.value)), std::string("fixed ") + c.text) << c.text;
    }
}

TEST_F(oplObjectTest, fixed_text_reads_back_as_the_same_value) {
    std::mt19937_64 rng(12345);
    for (int i = 0; i < 20000; ++i) {
        uint64_t bits = rng();
        double v;
        std::memcpy(&v, &bits, sizeof(v));
        if (!std::isfinite(v)) {
            continue;
        }
        const std::string t = text(F(v));
        EXPECT_EQ(std::strtod(t.c_str(), nullptr), v) << t;
        // It must look like a float, and never like an integer.
        EXPECT_NE(t.find_first_of(".e"), std::string::npos) << t;
    }
}

TEST_F(oplObjectTest, fixed_arithmetic) {
    EXPECT_EQ(bin(F(1.5), bop::_add, F(2.25)), "fixed 3.75");
    EXPECT_EQ(bin(F(1.5), bop::_sub, F(2.0)), "fixed -0.5");
    EXPECT_EQ(bin(F(1.5), bop::_mul, F(2.0)), "fixed 3.0");
    EXPECT_EQ(bin(F(1.0), bop::_div, F(4.0)), "fixed 0.25");
    EXPECT_EQ(bin(F(2.5), bop::_pow, F(2.0)), "fixed 6.25");
    EXPECT_EQ(bin(F(2.5), bop::_add, I(1)), "fixed 3.5");
    EXPECT_EQ(un(F(2.5), uop::_neg), "fixed -2.5");
    EXPECT_EQ(un(F(0.0), uop::_neg), "fixed -0.0");
}

TEST_F(oplObjectTest, fixed_division_by_zero_follows_ieee) {
    EXPECT_EQ(bin(F(1.0), bop::_div, F(0.0)), "fixed inf");
    EXPECT_EQ(bin(F(-1.0), bop::_div, F(0.0)), "fixed -inf");
    EXPECT_EQ(bin(F(0.0), bop::_div, F(0.0)), "fixed nan");
    EXPECT_EQ(bin(F(1.0), bop::_i_div, F(0.0)), "fixed nan");
    EXPECT_EQ(bin(F(1.0), bop::_mod, F(0.0)), "fixed nan");
}

TEST_F(oplObjectTest, fixed_floor_division_and_modulo) {
    EXPECT_EQ(bin(F(7.5), bop::_i_div, F(2.0)), "fixed 3.0");
    EXPECT_EQ(bin(F(-7.5), bop::_i_div, F(2.0)), "fixed -4.0");
    EXPECT_EQ(bin(F(7.5), bop::_mod, F(2.0)), "fixed 1.5");
    EXPECT_EQ(bin(F(-7.5), bop::_mod, F(2.0)), "fixed 0.5");
    EXPECT_EQ(bin(F(7.5), bop::_mod, F(-2.0)), "fixed -0.5");
    // 0.1 is a little more than a tenth, so 1 // 0.1 is 9, not 10.
    EXPECT_EQ(bin(F(1.0), bop::_i_div, F(0.1)), "fixed 9.0");
}

TEST_F(oplObjectTest, fixed_has_no_bit_operations) {
    EXPECT_EQ(bin_error(F(1.0), bop::_b_and, I(1)), "unsupported operand types for &: 'fixed' and 'integer'");
    EXPECT_EQ(bin_error(F(1.0), bop::_r_shift, F(1.0)), "unsupported operand types for >>: 'fixed' and 'fixed'");
    EXPECT_EQ(fails([&] { F(1.0)->unary(vm, uop::_b_not); }), "bad operand type for unary ~: 'fixed'");
    EXPECT_EQ(bin_error(F(1.0), bop::_add, S("a")), "unsupported operand types for +: 'fixed' and 'string'");
}

TEST_F(oplObjectTest, fixed_equality_and_keys) {
    EXPECT_TRUE(F(1.5)->equals(F(1.5)));
    EXPECT_TRUE(F(1.0)->equals(I(1)));
    EXPECT_FALSE(F(1.0)->equals(S("1.0")));
    EXPECT_FALSE(F(1.0)->eql(I(1)));
    EXPECT_FALSE(F(NAN)->equals(F(NAN)));        // == follows IEEE
    EXPECT_TRUE(F(NAN)->eql(F(NAN)));            // but a NaN key can be found again
    EXPECT_EQ(F(NAN)->hash(), F(NAN)->hash());
    EXPECT_TRUE(F(0.0)->equals(F(-0.0)));
    EXPECT_TRUE(F(0.0)->eql(F(-0.0)));
    EXPECT_EQ(F(0.0)->hash(), F(-0.0)->hash());
    EXPECT_TRUE(F(1.5)->truthy());
    EXPECT_FALSE(F(0.0)->truthy());
    EXPECT_FALSE(F(-0.0)->truthy());
}

TEST_F(oplObjectTest, fixed_comparison) {
    EXPECT_TRUE(F(1.5)->compare(cop::_lt, F(2.5)));
    EXPECT_TRUE(F(1.5)->compare(cop::_ge, F(1.5)));
    EXPECT_TRUE(F(1.5)->compare(cop::_gt, I(1)));
    EXPECT_TRUE(F(1.5)->compare(cop::_lt, I(2)));
    EXPECT_FALSE(F(1.5)->compare(cop::_lt, I(1)));
    EXPECT_EQ(fails([&] { F(1.0)->compare(cop::_lt, S("a")); }),
              "'<' is not supported between 'fixed' and 'string'");
}

// ---- boolean and null ----

TEST_F(oplObjectTest, boolean_is_a_pair_of_shared_instances) {
    EXPECT_EQ(opl::boolean::get(true), opl::boolean::get(true));
    EXPECT_NE(opl::boolean::get(true), opl::boolean::get(false));
    EXPECT_TRUE(opl::boolean::get(true)->value());
    EXPECT_FALSE(opl::boolean::get(false)->value());
    EXPECT_TRUE(opl::boolean::get(true)->truthy());
    EXPECT_FALSE(opl::boolean::get(false)->truthy());
    EXPECT_EQ(show(opl::boolean::get(true)), "boolean true");
    EXPECT_EQ(show(opl::boolean::get(false)), "boolean false");
}

TEST_F(oplObjectTest, boolean_is_not_a_number) {
    opl::object* t = opl::boolean::get(true);
    EXPECT_TRUE(opl::ops::equals(t, opl::boolean::get(true)));
    EXPECT_FALSE(opl::ops::equals(t, opl::boolean::get(false)));
    EXPECT_FALSE(opl::ops::equals(t, I(1)));
    EXPECT_FALSE(opl::ops::equals(I(1), t));
    EXPECT_TRUE(opl::ops::eql(t, opl::boolean::get(true)));
    EXPECT_NE(opl::ops::hash(t), opl::ops::hash(opl::boolean::get(false)));
    EXPECT_EQ(bin_error(t, bop::_add, I(1)), "unsupported operand types for +: 'boolean' and 'integer'");
    EXPECT_EQ(fails([&] { opl::ops::unary(vm, uop::_neg, t); }), "bad operand type for unary -: 'boolean'");
    EXPECT_EQ(fails([&] { opl::ops::compare(t, cop::_lt, opl::boolean::get(false)); }),
              "'<' is not supported between 'boolean' and 'boolean'");
}

TEST_F(oplObjectTest, null_is_a_shared_instance) {
    EXPECT_EQ(opl::null::get(), opl::null::get());
    EXPECT_FALSE(opl::null::get()->truthy());
    EXPECT_EQ(show(opl::null::get()), "null null");
    EXPECT_TRUE(opl::null::get()->equals(opl::null::get()));
    EXPECT_FALSE(opl::null::get()->equals(I(0)));
    EXPECT_FALSE(opl::null::get()->equals(opl::boolean::get(false)));
    EXPECT_TRUE(opl::null::get()->eql(opl::null::get()));
}

// ---- string ----

TEST_F(oplObjectTest, string_basics) {
    opl::string* s = S("hello");
    EXPECT_EQ(s->size(), 5u);
    EXPECT_STREQ(s->data(), "hello");
    EXPECT_EQ(show(s), "string hello");
    EXPECT_TRUE(s->truthy());
    EXPECT_FALSE(S("")->truthy());
    EXPECT_EQ(opl::string(nullptr).size(), 0u);
    // Text with a '\0' in it keeps its full length.
    opl::string* z = vm.heap().make<opl::string>("a\0b", 3);
    EXPECT_EQ(z->size(), 3u);
    EXPECT_EQ(z->data()[2], 'b');
    EXPECT_EQ(z->data()[3], '\0');
    EXPECT_EQ(show(z->call_method(vm, "size", nullptr, 0)), "integer 3");
}

TEST_F(oplObjectTest, string_plus_makes_a_new_string) {
    opl::string* a = S("foo");
    opl::string* b = S("bar");
    opl::object* r = a->binary(vm, bop::_add, b);
    EXPECT_EQ(show(r), "string foobar");
    EXPECT_NE(r, a);
    EXPECT_EQ(text(a), "foo");
    EXPECT_EQ(text(b), "bar");
    EXPECT_EQ(bin_error(a, bop::_add, I(1)), "unsupported operand types for +: 'string' and 'integer'");
    EXPECT_EQ(bin_error(a, bop::_mul, S("x")), "unsupported operand types for *: 'string' and 'string'");
}

TEST_F(oplObjectTest, string_plus_assign_appends_in_place) {
    opl::string* a = S("foo");
    opl::object* alias = a;     // b = a
    opl::object* r = a->assign_op(vm, bop::_add, S("bar"));
    EXPECT_EQ(r, a);
    EXPECT_EQ(text(alias), "foobar");
    // a = a + x gives a new object and leaves the alias alone.
    opl::object* n = a->binary(vm, bop::_add, S("!"));
    EXPECT_NE(n, a);
    EXPECT_EQ(text(alias), "foobar");
    EXPECT_EQ(text(n), "foobar!");
    // Appending a string to itself must not read freed memory.
    opl::string* s = S("ab");
    for (int i = 0; i < 10; ++i) {
        s->assign_op(vm, bop::_add, s);
    }
    EXPECT_EQ(s->size(), 2048u);
    EXPECT_EQ(fails([&] { s->assign_op(vm, bop::_add, I(1)); }),
              "unsupported operand types for +: 'string' and 'integer'");
}

TEST_F(oplObjectTest, other_compound_assignments_use_the_plain_operator) {
    opl::object* r = opl::ops::assign_op(vm, I(5), bop::_add, I(2));
    EXPECT_EQ(show(r), "integer 7");
    EXPECT_EQ(show(opl::ops::assign_op(vm, F(1.5), bop::_mul, I(2))), "fixed 3.0");
}

TEST_F(oplObjectTest, string_index) {
    opl::string* s = S("hello");
    EXPECT_EQ(show(s->get_index(vm, I(0))), "string h");
    EXPECT_EQ(show(s->get_index(vm, I(4))), "string o");
    EXPECT_EQ(fails([&] { s->get_index(vm, I(5)); }), "string index 5 is out of range (size 5)");
    EXPECT_EQ(fails([&] { s->get_index(vm, I(-1)); }), "string index -1 is out of range (size 5)");
    EXPECT_EQ(fails([&] { s->get_index(vm, S("0")); }), "string indices must be integers, not 'string'");
    EXPECT_EQ(fails([&] { s->get_index(vm, F(0.0)); }), "string indices must be integers, not 'fixed'");
}

TEST_F(oplObjectTest, string_index_assignment_changes_it_in_place) {
    opl::string* s = S("hello");
    opl::object* alias = s;
    s->set_index(vm, I(0), S("J"));
    EXPECT_EQ(text(s), "Jello");
    EXPECT_EQ(text(alias), "Jello");
    s->set_index(vm, I(4), S("y"));
    EXPECT_EQ(text(s), "Jelly");
    EXPECT_EQ(fails([&] { s->set_index(vm, I(5), S("x")); }), "string index 5 is out of range (size 5)");
    EXPECT_EQ(fails([&] { s->set_index(vm, I(0), S("xy")); }),
              "a string item must be assigned a string of one byte, not 2 bytes");
    EXPECT_EQ(fails([&] { s->set_index(vm, I(0), S("")); }),
              "a string item must be assigned a string of one byte, not 0 bytes");
    EXPECT_EQ(fails([&] { s->set_index(vm, I(0), I(1)); }),
              "a string item must be assigned a string, not 'integer'");
    EXPECT_EQ(text(s), "Jelly");
}

TEST_F(oplObjectTest, string_comparison) {
    EXPECT_TRUE(S("a")->compare(cop::_lt, S("b")));
    EXPECT_TRUE(S("ab")->compare(cop::_lt, S("abc")));
    EXPECT_TRUE(S("")->compare(cop::_lt, S("a")));
    EXPECT_TRUE(S("b")->compare(cop::_gt, S("abc")));
    EXPECT_TRUE(S("abc")->compare(cop::_le, S("abc")));
    EXPECT_TRUE(S("abc")->compare(cop::_ge, S("abc")));
    EXPECT_FALSE(S("abc")->compare(cop::_lt, S("abc")));
    // Bytes are compared as unsigned values, so a UTF-8 lead byte is above ASCII.
    EXPECT_TRUE(S("\xc3")->compare(cop::_gt, S("a")));
    EXPECT_EQ(fails([&] { S("a")->compare(cop::_lt, I(1)); }),
              "'<' is not supported between 'string' and 'integer'");
}

TEST_F(oplObjectTest, string_equality_and_hash) {
    EXPECT_TRUE(S("abc")->equals(S("abc")));
    EXPECT_FALSE(S("abc")->equals(S("abd")));
    EXPECT_FALSE(S("abc")->equals(S("ab")));
    EXPECT_FALSE(S("1")->equals(I(1)));
    EXPECT_TRUE(S("abc")->eql(S("abc")));
    EXPECT_EQ(S("abc")->hash(), S("abc")->hash());
}

TEST_F(oplObjectTest, string_methods) {
    opl::string* s = S("hello");
    EXPECT_EQ(show(s->call_method(vm, "size", nullptr, 0)), "integer 5");
    EXPECT_EQ(show(s->call_method(vm, "clear", nullptr, 0)), "null null");
    EXPECT_EQ(s->size(), 0u);
    EXPECT_EQ(show(s->call_method(vm, "size", nullptr, 0)), "integer 0");
    opl::object* arg = I(1);
    EXPECT_EQ(fails([&] { s->call_method(vm, "size", &arg, 1); }), "size() takes no arguments but 1 were given");
    EXPECT_EQ(fails([&] { s->call_method(vm, "upper", nullptr, 0); }), "'string' object has no method 'upper'");
}

// ---- dict ----

TEST_F(oplObjectTest, dict_set_and_get) {
    opl::dict* d = D();
    EXPECT_EQ(d->size(), 0u);
    EXPECT_FALSE(d->truthy());
    d->set_index(vm, S("x"), I(1));
    d->set_index(vm, S("y"), F(2.5));
    EXPECT_EQ(d->size(), 2u);
    EXPECT_TRUE(d->truthy());
    EXPECT_EQ(show(at(d, "x")), "integer 1");
    EXPECT_EQ(show(at(d, "y")), "fixed 2.5");
    d->set_index(vm, S("x"), I(10));
    EXPECT_EQ(d->size(), 2u);
    EXPECT_EQ(show(at(d, "x")), "integer 10");
    EXPECT_EQ(d->get(S("nope")), nullptr);
}

TEST_F(oplObjectTest, dict_keeps_the_order_of_insertion) {
    opl::dict* d = D();
    for (const char* k : { "c", "a", "b" }) {
        d->set_index(vm, S(k), I(0));
    }
    d->set_index(vm, S("a"), I(1));     // a new value keeps the place
    std::string order;
    opl::object* key = nullptr;
    opl::object* value = nullptr;
    for (size_t i = 0; d->get_entry(key, value, i); ++i) {
        order += text(key);
    }
    EXPECT_EQ(order, "cab");
    EXPECT_FALSE(d->get_entry(key, value, 3));
    // Removing and adding a key again puts it at the end.
    ASSERT_TRUE(d->remove(S("c")));
    d->set_index(vm, S("c"), I(0));
    order.clear();
    for (size_t i = 0; d->get_entry(key, value, i); ++i) {
        order += text(key);
    }
    EXPECT_EQ(order, "abc");
}

TEST_F(oplObjectTest, dict_keys_of_different_types_are_different_keys) {
    opl::dict* d = D();
    d->set_index(vm, I(1), S("int"));
    d->set_index(vm, F(1.0), S("fixed"));
    d->set_index(vm, opl::boolean::get(true), S("bool"));
    d->set_index(vm, S("1"), S("string"));
    EXPECT_EQ(d->size(), 4u);
    EXPECT_EQ(text(d->get_index(vm, I(1))), "int");
    EXPECT_EQ(text(d->get_index(vm, F(1.0))), "fixed");
    EXPECT_EQ(text(d->get_index(vm, opl::boolean::get(true))), "bool");
    EXPECT_EQ(text(d->get_index(vm, S("1"))), "string");
    // The same key written twice is one key.
    d->set_index(vm, I(1), S("again"));
    EXPECT_EQ(d->size(), 4u);
    EXPECT_EQ(text(d->get_index(vm, I(1))), "again");
}

TEST_F(oplObjectTest, dict_tells_keys_apart_by_eql_when_the_hashes_collide) {
    opl::dict* d = D();
    std::vector<colliding*> keys;
    for (int i = 0; i < 40; ++i) {
        keys.push_back(vm.heap().make<colliding>());
        d->set_index(vm, keys.back(), I(i));
    }
    // Same hash, and == says they are all the same, but they are 40 keys.
    ASSERT_EQ(d->size(), 40u);
    for (int i = 0; i < 40; ++i) {
        EXPECT_EQ(show(d->get_index(vm, keys[i])), "integer " + std::to_string(i));
    }
    // They all sit in one probe chain. Removing from its middle must not make
    // the keys behind it unreachable.
    for (int i = 10; i < 20; ++i) {
        EXPECT_TRUE(d->remove(keys[i]));
    }
    EXPECT_EQ(d->size(), 30u);
    for (int i = 0; i < 40; ++i) {
        const bool removed = i >= 10 && i < 20;
        opl::object* v = d->get(keys[i]);
        if (removed) {
            EXPECT_EQ(v, nullptr) << i;
        } else {
            ASSERT_NE(v, nullptr) << i;
            EXPECT_EQ(show(v), "integer " + std::to_string(i));
        }
    }
    // A removed key can be put back.
    d->set_index(vm, keys[15], I(150));
    EXPECT_EQ(show(d->get_index(vm, keys[15])), "integer 150");
    EXPECT_EQ(d->size(), 31u);
}

TEST_F(oplObjectTest, dict_special_keys) {
    opl::dict* d = D();
    d->set_index(vm, F(NAN), I(1));
    d->set_index(vm, F(0.0), I(2));
    d->set_index(vm, opl::null::get(), I(3));
    EXPECT_EQ(show(d->get_index(vm, F(NAN))), "integer 1");
    EXPECT_EQ(show(d->get_index(vm, F(-0.0))), "integer 2");      // 0.0 and -0.0 are one key
    EXPECT_EQ(show(d->get_index(vm, opl::null::get())), "integer 3");
    // A function can be a key, by identity.
    opl::code* body = vm.heap().make<opl::code>("f");
    opl::function* f = vm.heap().make<opl::function>(body, nullptr, 0);
    d->set_index(vm, f, I(4));
    EXPECT_EQ(show(d->get_index(vm, f)), "integer 4");
    EXPECT_EQ(d->size(), 4u);
}

TEST_F(oplObjectTest, dict_copies_a_string_key) {
    opl::dict* d = D();
    opl::string* k = S("x");
    d->set_index(vm, k, I(1));
    k->set_index(vm, I(0), S("y"));
    EXPECT_EQ(show(at(d, "x")), "integer 1");
    EXPECT_EQ(d->get(S("y")), nullptr);
    opl::object* key = nullptr;
    opl::object* value = nullptr;
    ASSERT_TRUE(d->get_entry(key, value, 0));
    EXPECT_EQ(text(key), "x");
    EXPECT_NE(key, k);
}

TEST_F(oplObjectTest, dict_missing_key_is_an_error) {
    opl::dict* d = D();
    d->set_index(vm, S("a"), I(1));
    EXPECT_EQ(fails([&] { at(d, "b"); }), "key not found: \"b\"");
    EXPECT_EQ(fails([&] { d->get_index(vm, I(5)); }), "key not found: 5");
    EXPECT_EQ(fails([&] { D()->get_index(vm, I(5)); }), "key not found: 5");
}

TEST_F(oplObjectTest, dict_cannot_be_a_key) {
    opl::dict* d = D();
    opl::dict* key = D();
    EXPECT_EQ(fails([&] { d->set_index(vm, key, I(1)); }), "unhashable type: 'dict'");
    EXPECT_EQ(fails([&] { d->get_index(vm, key); }), "unhashable type: 'dict'");
    EXPECT_EQ(fails([&] { key->hash(); }), "unhashable type: 'dict'");
    EXPECT_EQ(d->size(), 0u);
    // The same for a non-empty dict.
    d->set_index(vm, I(1), I(1));
    EXPECT_EQ(fails([&] { d->get_index(vm, key); }), "unhashable type: 'dict'");
}

TEST_F(oplObjectTest, dict_methods) {
    opl::dict* d = D();
    d->set_index(vm, S("a"), I(1));
    d->set_index(vm, S("b"), I(2));
    opl::object* a = S("a");
    opl::object* z = S("z");
    EXPECT_EQ(show(d->call_method(vm, "size", nullptr, 0)), "integer 2");
    EXPECT_EQ(show(d->call_method(vm, "has", &a, 1)), "boolean true");
    EXPECT_EQ(show(d->call_method(vm, "has", &z, 1)), "boolean false");
    EXPECT_EQ(show(d->call_method(vm, "remove", &a, 1)), "null null");
    EXPECT_EQ(d->size(), 1u);
    EXPECT_EQ(fails([&] { d->call_method(vm, "remove", &a, 1); }), "key not found: \"a\"");
    EXPECT_EQ(show(d->call_method(vm, "clear", nullptr, 0)), "null null");
    EXPECT_EQ(d->size(), 0u);
    EXPECT_EQ(fails([&] { d->call_method(vm, "has", nullptr, 0); }), "has() takes 1 argument(s) but 0 were given");
    EXPECT_EQ(fails([&] { d->call_method(vm, "x", nullptr, 0); }), "'dict' object has no method 'x'");
    // A key that is called x is not a method: only d["x"] reads it.
    d->set_index(vm, S("size"), I(99));
    EXPECT_EQ(show(d->call_method(vm, "size", nullptr, 0)), "integer 1");
}

TEST_F(oplObjectTest, dict_equality) {
    opl::dict* a = D();
    opl::dict* b = D();
    EXPECT_TRUE(a->equals(b));
    a->set_index(vm, S("x"), I(1));
    a->set_index(vm, S("y"), S("s"));
    EXPECT_FALSE(a->equals(b));
    // The order does not matter, and values are compared with ==.
    b->set_index(vm, S("y"), S("s"));
    b->set_index(vm, S("x"), F(1.0));
    EXPECT_TRUE(a->equals(b));
    EXPECT_TRUE(b->equals(a));
    b->set_index(vm, S("x"), I(2));
    EXPECT_FALSE(a->equals(b));
    b->set_index(vm, S("x"), I(1));
    b->set_index(vm, S("z"), I(1));
    EXPECT_FALSE(a->equals(b));
    EXPECT_FALSE(a->equals(I(1)));
    // Nested.
    opl::dict* n1 = D();
    opl::dict* n2 = D();
    n1->set_index(vm, S("in"), a);
    n2->set_index(vm, S("in"), a);
    EXPECT_TRUE(n1->equals(n2));
}

TEST_F(oplObjectTest, dict_that_contains_itself) {
    opl::dict* d = D();
    d->set_index(vm, S("self"), d);
    EXPECT_TRUE(d->equals(d));
    EXPECT_EQ(text(d), "{\"self\": {...}}");
    // Two different dicts like that can never be told apart: give up with an error.
    opl::dict* e = D();
    e->set_index(vm, S("self"), e);
    EXPECT_EQ(fails([&] { d->equals(e); }), "maximum nesting depth exceeded while comparing a dict");
    // The failure leaves nothing behind: the same dict can still be printed and compared.
    EXPECT_EQ(text(d), "{\"self\": {...}}");
    EXPECT_TRUE(D()->equals(D()));
}

TEST_F(oplObjectTest, dict_to_string) {
    opl::dict* d = D();
    EXPECT_EQ(text(d), "{}");
    d->set_index(vm, S("x"), I(1));
    d->set_index(vm, S("y"), F(2.5));
    EXPECT_EQ(text(d), "{\"x\": 1, \"y\": 2.5}");
    opl::dict* e = D();
    e->set_index(vm, I(1), S("one"));
    e->set_index(vm, opl::boolean::get(true), opl::null::get());
    e->set_index(vm, S("in"), d);
    EXPECT_EQ(text(e), "{1: \"one\", true: null, \"in\": {\"x\": 1, \"y\": 2.5}}");
    // Strings are quoted and escaped.
    opl::dict* q = D();
    q->set_index(vm, S("a\"b"), S("x\ny\\z"));
    EXPECT_EQ(text(q), R"({"a\"b": "x\ny\\z"})");
    q->clear();
    q->set_index(vm, S("c"), S("\x01"));
    EXPECT_EQ(text(q), R"({"c": "\x01"})");
}

TEST_F(oplObjectTest, dict_nested_too_deep_is_an_error_not_a_crash) {
    opl::dict* inner = D();
    opl::dict* d = inner;
    for (int i = 0; i < 1000; ++i) {
        opl::dict* outer = D();
        outer->set_index(vm, I(0), d);
        d = outer;
    }
    EXPECT_EQ(fails([&] { text(d); }), "maximum nesting depth exceeded while printing a dict");
    // The depth counter was restored, so ordinary printing still works.
    EXPECT_EQ(text(inner), "{}");
}

TEST_F(oplObjectTest, dict_many_entries) {
    opl::dict* d = D();
    std::map<int64_t, int64_t> model;
    std::mt19937_64 rng(2026);
    for (int i = 0; i < 20000; ++i) {
        const int64_t key = static_cast<int64_t>(rng() % 3000) * 1024;      // all share their low bits
        if (rng() % 3 == 0) {
            const bool had = model.erase(key) != 0;
            EXPECT_EQ(d->remove(I(key)), had);
        } else {
            const int64_t value = static_cast<int64_t>(rng() % 1000);
            model[key] = value;
            d->set(vm, I(key), I(value));
        }
    }
    ASSERT_EQ(d->size(), model.size());
    for (const auto& kv : model) {
        opl::object* v = d->get(I(kv.first));
        ASSERT_NE(v, nullptr) << kv.first;
        EXPECT_EQ(int_of(v), kv.second);
    }
    // Reading by position sees every entry exactly once.
    std::map<int64_t, int64_t> seen;
    opl::object* key = nullptr;
    opl::object* value = nullptr;
    for (size_t i = 0; d->get_entry(key, value, i); ++i) {
        seen[int_of(key)] = int_of(value);
    }
    EXPECT_EQ(seen, model);
    // Remove everything, then use it again.
    for (const auto& kv : model) {
        EXPECT_TRUE(d->remove(I(kv.first)));
    }
    EXPECT_EQ(d->size(), 0u);
    d->set(vm, I(7), I(8));
    EXPECT_EQ(show(d->get_index(vm, I(7))), "integer 8");
}

// ---- code, cell, function, native_function ----

TEST_F(oplObjectTest, code_holds_bytes_constants_names_and_parameters) {
    opl::code* c = vm.heap().make<opl::code>("f");
    EXPECT_STREQ(c->name(), "f");
    EXPECT_EQ(c->emit(10), 0u);
    EXPECT_EQ(c->emit(0), 1u);
    EXPECT_EQ(c->emit(20), 2u);
    ASSERT_EQ(c->byte_count(), 3u);
    EXPECT_TRUE(c->patch(1, 99));
    EXPECT_FALSE(c->patch(3, 1));
    EXPECT_EQ(c->bytes()[0], 10);
    EXPECT_EQ(c->bytes()[1], 99);
    EXPECT_EQ(c->bytes()[2], 20);

    opl::object* k = I(5);
    EXPECT_EQ(c->add_constant(k), 0u);
    EXPECT_EQ(c->add_constant(S("s")), 1u);
    EXPECT_EQ(c->constant_count(), 2u);
    opl::object* out = nullptr;
    ASSERT_TRUE(c->get_constant(out, 0));
    EXPECT_EQ(out, k);
    out = nullptr;
    EXPECT_FALSE(c->get_constant(out, 2));
    EXPECT_EQ(out, nullptr);

    EXPECT_EQ(c->add_name("x"), 0u);
    EXPECT_EQ(c->add_name("y"), 1u);
    EXPECT_EQ(c->add_name("x"), 0u);        // not added twice
    EXPECT_EQ(c->name_count(), 2u);
    EXPECT_STREQ(c->get_name(1), "y");
    EXPECT_EQ(c->get_name(2), nullptr);

    c->add_parameter("a");
    c->add_parameter("b");
    EXPECT_EQ(c->parameter_count(), 2u);
    EXPECT_STREQ(c->get_parameter(1), "b");
    EXPECT_EQ(c->get_parameter(2), nullptr);
    EXPECT_EQ(c->local_count(), 0u);
    c->set_local_count(5);
    EXPECT_EQ(c->local_count(), 5u);
    EXPECT_STREQ(vm.heap().make<opl::code>(nullptr)->name(), "");
}

TEST_F(oplObjectTest, cell_holds_one_value) {
    opl::cell* c = C();
    EXPECT_EQ(c->get(), nullptr);       // not assigned yet
    opl::object* v = I(1);
    c->set(v);
    EXPECT_EQ(c->get(), v);
    EXPECT_EQ(C(v)->get(), v);
}

TEST_F(oplObjectTest, function_keeps_a_copy_of_its_cells) {
    opl::code* body = vm.heap().make<opl::code>("f");
    opl::cell* c1 = C();
    opl::cell* c2 = C();
    opl::cell* cells[] = { c1, c2 };
    opl::function* f = vm.heap().make<opl::function>(body, cells, 2);
    cells[0] = nullptr;     // the function must not see this
    EXPECT_EQ(f->body(), body);
    EXPECT_EQ(f->cell_count(), 2u);
    EXPECT_EQ(f->get_cell(0), c1);
    EXPECT_EQ(f->get_cell(1), c2);
    EXPECT_EQ(f->get_cell(2), nullptr);
    EXPECT_EQ(show(f), "function <function f>");
    EXPECT_TRUE(opl::ops::truthy(f));
    opl::function* g = vm.heap().make<opl::function>(body, nullptr, 0);
    EXPECT_EQ(g->cell_count(), 0u);
    EXPECT_EQ(g->get_cell(0), nullptr);
}

TEST_F(oplObjectTest, function_call_checks_the_arguments) {
    // function f(x, y) return x end, as the compiler would write it.
    opl::code* body = vm.heap().make<opl::code>("f");
    body->add_parameter("x");
    body->add_parameter("y");
    body->set_local_count(2);
    body->set_stack_size(1);
    body->emit(static_cast<uint8_t>(opl::opcode::_load_local));
    body->emit(0);
    body->emit(0);
    body->emit(static_cast<uint8_t>(opl::opcode::_return));
    opl::function* f = vm.heap().make<opl::function>(body, nullptr, 0);
    opl::object* args[] = { I(1), I(2), I(3) };
    EXPECT_EQ(fails([&] { f->call(vm, args, 1); }), "f() takes 2 argument(s) but 1 were given");
    EXPECT_EQ(fails([&] { f->call(vm, args, 3); }), "f() takes 2 argument(s) but 3 were given");
    EXPECT_EQ(show(f->call(vm, args, 2)), "integer 1");
    // A failed call leaves nothing behind: the next one works.
    EXPECT_EQ(show(f->call(vm, args + 1, 2)), "integer 2");
}

namespace {
    opl::object* native_sum(opl::vm& m, opl::object** args, size_t argc) {
        int64_t total = 0;
        for (size_t i = 0; i < argc; ++i) {
            total += int_of(args[i]);
        }
        return m.heap().make_integer(total);
    }
    opl::object* native_nothing(opl::vm&, opl::object**, size_t) {
        return nullptr;
    }
}

TEST_F(oplObjectTest, native_function_calls_the_c_function) {
    opl::native_function* f = vm.heap().make<opl::native_function>("sum", native_sum);
    opl::object* args[] = { I(1), I(2), I(3) };
    EXPECT_EQ(show(f->call(vm, args, 3)), "integer 6");
    EXPECT_EQ(show(f->call(vm, nullptr, 0)), "integer 0");
    EXPECT_STREQ(f->name(), "sum");
    EXPECT_EQ(show(f), "native_function <native_function sum>");
    opl::native_function* bad = vm.heap().make<opl::native_function>("bad", native_nothing);
    EXPECT_EQ(fails([&] { bad->call(vm, nullptr, 0); }), "native function 'bad' returned no value");
}

TEST_F(oplObjectTest, unsupported_operations_name_the_type) {
    opl::object* i = I(1);
    EXPECT_EQ(fails([&] { opl::ops::call(vm, i, nullptr, 0); }), "'integer' object is not callable");
    EXPECT_EQ(fails([&] { opl::ops::call_method(vm, i, "x", nullptr, 0); }), "'integer' object has no method 'x'");
    EXPECT_EQ(fails([&] { opl::ops::get_index(vm, i, I(0)); }), "'integer' object is not subscriptable");
    EXPECT_EQ(fails([&] { opl::ops::set_index(vm, i, I(0), I(0)); }), "'integer' object does not support item assignment");
    EXPECT_EQ(fails([&] { opl::ops::get_index(vm, opl::null::get(), I(0)); }), "'null' object is not subscriptable");
    // An object with no text of its own prints its type.
    EXPECT_EQ(text(C()), "<cell>");
}

TEST_F(oplObjectTest, runtime_error_cuts_a_long_message) {
    const std::string longer(1000, 'x');
    opl::runtime_error e(longer.c_str());
    EXPECT_EQ(std::strlen(e.what()), 255u);
    EXPECT_STREQ(opl::runtime_error(nullptr).what(), "");
}

// ---- collector ----

TEST_F(oplObjectTest, gc_frees_what_cannot_be_reached) {
    opl::object* keep = F(1.5);
    F(2.5);
    S("garbage");
    D();
    EXPECT_EQ(vm.heap().count(), 4u);
    opl::object* roots[] = { keep };
    vm.heap().collect(roots, 1);
    EXPECT_EQ(vm.heap().count(), 1u);
    EXPECT_EQ(show(keep), "fixed 1.5");
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

TEST_F(oplObjectTest, gc_follows_references) {
    // root -> dict -> (key string, value dict -> value string)
    opl::dict* root = D();
    opl::dict* inner = D();
    inner->set_index(vm, S("deep"), S("value"));
    root->set_index(vm, S("inner"), inner);
    I(0);   // garbage, and so are the two string literals that the dict copied
    opl::object* roots[] = { root };
    vm.heap().collect(roots, 1);
    // root, inner, the two copied keys, and the value
    EXPECT_EQ(vm.heap().count(), 5u);
    EXPECT_EQ(text(at(at(root, "inner"), "deep")), "value");
}

TEST_F(oplObjectTest, gc_keeps_what_functions_and_code_refer_to) {
    opl::code* body = vm.heap().make<opl::code>("f");
    body->add_constant(S("const"));
    opl::cell* c = C(S("captured"));
    opl::cell* cells[] = { c };
    opl::function* f = vm.heap().make<opl::function>(body, cells, 1);
    I(0);   // garbage
    opl::object* roots[] = { f };
    vm.heap().collect(roots, 1);
    EXPECT_EQ(vm.heap().count(), 5u);   // f, body, its constant, c, its value
    opl::object* k = nullptr;
    ASSERT_TRUE(body->get_constant(k, 0));
    EXPECT_EQ(text(k), "const");
    EXPECT_EQ(text(c->get()), "captured");
}

TEST_F(oplObjectTest, gc_frees_cycles) {
    // A dict that contains itself.
    opl::dict* d = D();
    d->set_index(vm, S("self"), d);
    // A function that refers to a cell that refers back to it: a nested
    // function that calls itself.
    opl::code* body = vm.heap().make<opl::code>("g");
    opl::cell* c = C();
    opl::cell* cells[] = { c };
    opl::function* g = vm.heap().make<opl::function>(body, cells, 1);
    c->set(g);
    // d, the literal "self" and its copy as the key, body, c and g
    EXPECT_EQ(vm.heap().count(), 6u);
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

TEST_F(oplObjectTest, gc_keeps_a_cycle_that_is_reachable) {
    opl::dict* d = D();
    d->set_index(vm, S("self"), d);
    opl::object* roots[] = { d };
    vm.heap().collect(roots, 1);
    vm.heap().collect(roots, 1);
    EXPECT_EQ(vm.heap().count(), 2u);   // the dict and its key
    EXPECT_EQ(text(d), "{\"self\": {...}}");
}

TEST_F(oplObjectTest, gc_ignores_null_and_shared_objects) {
    opl::object* keep = F(1.5);
    opl::object* held = I(7);       // in the pointer: not an object to collect
    opl::object* roots[] = { nullptr, opl::boolean::get(true), opl::null::get(), keep, opl::boolean::get(true), held };
    vm.heap().collect(roots, 6);
    vm.heap().collect(roots, 6);
    EXPECT_EQ(vm.heap().count(), 1u);
    // They are still usable.
    EXPECT_EQ(show(opl::boolean::get(true)), "boolean true");
    EXPECT_EQ(show(opl::null::get()), "null null");
}

TEST_F(oplObjectTest, gc_can_be_asked_when_to_run) {
    EXPECT_FALSE(vm.heap().should_collect());
    for (int i = 0; i < 1024; ++i) {
        F(i);
    }
    EXPECT_TRUE(vm.heap().should_collect());
    vm.heap().collect(nullptr, 0);
    EXPECT_FALSE(vm.heap().should_collect());
}

TEST_F(oplObjectTest, gc_handles_a_very_long_chain) {
    // Marking by recursion would overflow the stack long before this.
    opl::cell* head = nullptr;
    for (int i = 0; i < 300000; ++i) {
        head = C(head);
    }
    opl::object* roots[] = { head };
    vm.heap().collect(roots, 1);
    EXPECT_EQ(vm.heap().count(), 300000u);
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

// ---- class and instance ----

namespace {
    using opl::member_access;

    class oplClassTest : public oplObjectTest {
    protected:
        // A function that is a method of cls: the vm does this when it builds a class.
        opl::function* method_of(opl::class_object* cls, const char* name) {
            opl::code* body = vm.heap().make<opl::code>(name);
            opl::function* f = vm.heap().make<opl::function>(body, nullptr, 0);
            f->set_owner(cls);
            return f;
        }
        opl::class_object* make_class(const char* name, opl::class_object* base = nullptr) {
            return vm.heap().make<opl::class_object>(name, base);
        }
        std::string lookup_error(const opl::class_object* cls, const char* name, const opl::class_object* caller,
            bool instance_methods = true) {
            return fails([&] { cls->lookup_method(name, caller, instance_methods); });
        }
    };
}

TEST_F(oplClassTest, a_class_is_a_value_with_a_name_that_cannot_be_called) {
    opl::class_object* a = make_class("A");
    EXPECT_EQ(show(a), "class <class A>");
    EXPECT_STREQ(a->name(), "A");
    EXPECT_EQ(a->base(), nullptr);
    EXPECT_TRUE(opl::ops::truthy(a));
    EXPECT_EQ(a->field_count(), 0u);
    EXPECT_EQ(fails([&] { a->call(vm, nullptr, 0); }), "class 'A' must be created with 'new'");
    // The default of an object that has no operators.
    EXPECT_EQ(bin_error(a, bop::_add, I(1)), "unsupported operand types for +: 'class' and 'integer'");
    EXPECT_TRUE(opl::ops::equals(a, a));
    EXPECT_FALSE(opl::ops::equals(a, make_class("A")));
}

TEST_F(oplClassTest, an_instance_has_a_slot_for_every_field_of_its_class_and_of_its_bases) {
    opl::class_object* a = make_class("A");
    a->add_field("x", member_access::_public);
    opl::class_object* b = make_class("B", a);
    b->add_field("y", member_access::_public);
    EXPECT_EQ(a->field_count(), 1u);
    EXPECT_EQ(b->field_count(), 2u);
    ASSERT_NE(b->find("x"), nullptr);
    EXPECT_EQ(b->find("x")->declarer, a);
    EXPECT_EQ(b->find("y")->declarer, b);
    EXPECT_EQ(b->find("x")->index, 0u);
    EXPECT_EQ(b->find("y")->index, 1u);
    EXPECT_EQ(a->find("y"), nullptr);
    EXPECT_EQ(b->find("nothing"), nullptr);

    opl::instance* o = vm.heap().make<opl::instance>(b);
    EXPECT_EQ(show(o), "B <B object>");
    EXPECT_EQ(o->cls(), b);
    EXPECT_TRUE(opl::ops::truthy(o));
    // A field is null until it is assigned, and each instance has its own.
    EXPECT_EQ(show(o->get_attr(vm, "x")), "null null");
    o->set_attr(vm, "x", I(5));
    o->set_attr(vm, "y", S("why"));
    EXPECT_EQ(show(o->get_attr(vm, "x")), "integer 5");
    EXPECT_EQ(show(o->get_attr(vm, "y")), "string why");
    opl::instance* other = vm.heap().make<opl::instance>(b);
    EXPECT_EQ(show(other->get_attr(vm, "x")), "null null");
    // An instance of the base class has no y.
    opl::instance* base_object = vm.heap().make<opl::instance>(a);
    EXPECT_EQ(fails([&] { base_object->get_attr(vm, "y"); }), "'A' object has no attribute 'y'");
    EXPECT_EQ(fails([&] { base_object->set_attr(vm, "y", I(1)); }), "'A' object has no attribute 'y'");
    // Compared by identity, so an instance can be a key.
    EXPECT_TRUE(opl::ops::equals(o, o));
    EXPECT_FALSE(opl::ops::equals(o, other));
    opl::dict* d = D();
    d->set_index(vm, o, I(1));
    d->set_index(vm, other, I(2));
    EXPECT_EQ(d->size(), 2u);
    EXPECT_EQ(show(d->get_index(vm, o)), "integer 1");
}

TEST_F(oplClassTest, a_name_that_is_a_member_of_the_class_or_of_a_base_cannot_be_declared_again) {
    opl::class_object* a = make_class("A");
    a->add_field("x", member_access::_public);
    a->add_method("m", member_access::_public, method_of(a, "m"), false);
    a->add_method("s", member_access::_public, method_of(a, "s"), true);
    a->add_static_field("n", member_access::_public, I(1));
    // Twice in one class.
    EXPECT_EQ(fails([&] { a->add_field("x", member_access::_public); }), "duplicate member 'x' in class 'A'");
    EXPECT_EQ(fails([&] { a->add_method("x", member_access::_public, method_of(a, "x"), false); }),
        "duplicate member 'x' in class 'A'");
    EXPECT_EQ(fails([&] { a->add_static_field("m", member_access::_public, I(1)); }), "duplicate member 'm' in class 'A'");
    // In a derived class: nothing can replace a field or a static field, and a method only a method of its kind.
    opl::class_object* b = make_class("B", a);
    EXPECT_EQ(fails([&] { b->add_field("x", member_access::_public); }),
        "class 'B' cannot declare 'x', which is already a member of class 'A'");
    EXPECT_EQ(fails([&] { b->add_static_field("n", member_access::_public, I(1)); }),
        "class 'B' cannot declare 'n', which is already a member of class 'A'");
    EXPECT_EQ(fails([&] { b->add_field("m", member_access::_public); }),
        "class 'B' cannot declare 'm', which is already a member of class 'A'");
    EXPECT_EQ(fails([&] { b->add_method("x", member_access::_public, method_of(b, "x"), false); }),
        "class 'B' cannot override 'x' of class 'A' with a method");
    EXPECT_EQ(fails([&] { b->add_method("m", member_access::_public, method_of(b, "m"), true); }),
        "class 'B' cannot override 'm' of class 'A' with a static method");
    EXPECT_EQ(fails([&] { b->add_method("s", member_access::_public, method_of(b, "s"), false); }),
        "class 'B' cannot override 's' of class 'A' with a method");
    // A method of the same kind replaces it, and A keeps its own.
    opl::function* mine = method_of(b, "m");
    b->add_method("m", member_access::_protected, mine, false);
    EXPECT_EQ(b->find("m")->fn, mine);
    EXPECT_EQ(b->find("m")->declarer, b);
    EXPECT_EQ(b->find("m")->access, member_access::_protected);
    EXPECT_NE(a->find("m")->fn, mine);
    // A name that no class uses is free, also in the base class once the derived class exists.
    b->add_field("fresh", member_access::_public);
    EXPECT_EQ(b->find("fresh")->index, 1u);
    a->add_field("late", member_access::_public);
    EXPECT_EQ(a->find("late")->index, 1u);
    EXPECT_EQ(b->find("late"), nullptr);        // B copied the table of A when it was made
}

TEST_F(oplClassTest, access_follows_the_class_that_declares_the_member) {
    opl::class_object* a = make_class("A");
    a->add_method("pub", member_access::_public, method_of(a, "pub"), false);
    a->add_method("prot", member_access::_protected, method_of(a, "prot"), false);
    a->add_method("priv", member_access::_private, method_of(a, "priv"), false);
    opl::class_object* b = make_class("B", a);          // a class is complete when it is made: B has the members of A now
    opl::class_object* c = make_class("C");
    // Public: everyone, also code that is not in a class.
    for (const opl::class_object* caller : { static_cast<opl::class_object*>(nullptr), a, b, c }) {
        EXPECT_EQ(lookup_error(b, "pub", caller), "(no error)");
    }
    // Protected: the class and the classes derived from it.
    EXPECT_EQ(lookup_error(b, "prot", a), "(no error)");
    EXPECT_EQ(lookup_error(b, "prot", b), "(no error)");
    EXPECT_EQ(lookup_error(b, "prot", c), "'prot' is a protected member of class 'A'");
    EXPECT_EQ(lookup_error(b, "prot", nullptr), "'prot' is a protected member of class 'A'");
    // Private: the class that declares it, and not even a derived class.
    EXPECT_EQ(lookup_error(b, "priv", a), "(no error)");
    EXPECT_EQ(lookup_error(b, "priv", b), "'priv' is a private member of class 'A'");
    EXPECT_EQ(lookup_error(b, "priv", c), "'priv' is a private member of class 'A'");
    EXPECT_EQ(lookup_error(b, "priv", nullptr), "'priv' is a private member of class 'A'");
    // The same checks, on their own.
    const opl::class_object::member* mem = a->find("priv");
    ASSERT_NE(mem, nullptr);
    EXPECT_EQ(fails([&] { opl::class_object::check_access(*mem, "priv", a); }), "(no error)");
    EXPECT_EQ(fails([&] { opl::class_object::check_access(*mem, "priv", b); }), "'priv' is a private member of class 'A'");
    // An instance outside of any class only reaches the public members.
    a->add_field("open", member_access::_public);
    a->add_field("closed", member_access::_private);
    opl::instance* o = vm.heap().make<opl::instance>(a);
    o->set_attr(vm, "open", I(1));
    EXPECT_EQ(show(o->get_attr(vm, "open")), "integer 1");
    EXPECT_EQ(fails([&] { o->get_attr(vm, "closed"); }), "'closed' is a private member of class 'A'");
    EXPECT_EQ(fails([&] { o->set_attr(vm, "closed", I(1)); }), "'closed' is a private member of class 'A'");
}

TEST_F(oplClassTest, looking_up_a_method_tells_what_the_name_is) {
    opl::class_object* a = make_class("A");
    opl::function* m = method_of(a, "m");
    opl::function* s = method_of(a, "s");
    a->add_method("m", member_access::_public, m, false);
    a->add_method("s", member_access::_public, s, true);
    a->add_field("f", member_access::_public);
    a->add_static_field("n", member_access::_public, I(7));
    EXPECT_EQ(a->lookup_method("m", nullptr, true), m);
    EXPECT_EQ(a->lookup_method("s", nullptr, true), s);
    EXPECT_EQ(a->lookup_method("s", nullptr, false), s);
    // Through the class itself, there is no instance for a method.
    EXPECT_EQ(lookup_error(a, "m", nullptr, false),
        "'m' is a method of the instances of class 'A': call it on an instance");
    EXPECT_EQ(lookup_error(a, "f", nullptr), "'f' is a field, not a method");
    EXPECT_EQ(lookup_error(a, "n", nullptr), "'n' is a field, not a method");
    EXPECT_EQ(lookup_error(a, "zzz", nullptr), "class 'A' has no method 'zzz'");
    // find_method is the same thing for the call of a method on an object, and is nullptr where there is no class.
    EXPECT_EQ(a->find_method(vm, "s"), s);
    EXPECT_EQ(fails([&] { a->find_method(vm, "m"); }), "'m' is a method of the instances of class 'A': call it on an instance");
    opl::instance* o = vm.heap().make<opl::instance>(a);
    EXPECT_EQ(o->find_method(vm, "m"), m);
    EXPECT_EQ(fails([&] { o->find_method(vm, "f"); }), "'f' is a field, not a method");
    EXPECT_EQ(fails([&] { o->find_method(vm, "zzz"); }), "class 'A' has no method 'zzz'");
    EXPECT_EQ(opl::ops::find_method(vm, I(1), "m"), nullptr);
    EXPECT_EQ(opl::ops::find_method(vm, S("x"), "size"), nullptr);
}

TEST_F(oplClassTest, the_constructor_is_the_method_init) {
    opl::class_object* a = make_class("A");
    EXPECT_EQ(a->constructor(nullptr), nullptr);
    opl::function* init = method_of(a, "init");
    a->add_method("init", member_access::_public, init, false);
    EXPECT_EQ(a->constructor(nullptr), init);
    opl::class_object* b = make_class("B", a);
    EXPECT_EQ(b->constructor(nullptr), init);           // inherited
    opl::function* own = method_of(b, "init");
    b->add_method("init", member_access::_public, own, false);
    EXPECT_EQ(b->constructor(nullptr), own);
    EXPECT_EQ(a->constructor(nullptr), init);
    // A private init is for the class: new is only allowed in its methods.
    opl::class_object* p = make_class("P");
    p->add_method("init", member_access::_private, method_of(p, "init"), false);
    EXPECT_EQ(fails([&] { p->constructor(nullptr); }), "'init' is a private member of class 'P'");
    EXPECT_EQ(fails([&] { p->constructor(p); }), "(no error)");
}

TEST_F(oplClassTest, static_fields_live_in_the_class_that_declares_them) {
    opl::class_object* a = make_class("A");
    a->add_static_field("n", member_access::_public, I(1));
    a->add_static_field("secret", member_access::_private, I(2));
    a->add_field("f", member_access::_public);
    a->add_method("m", member_access::_public, method_of(a, "m"), false);
    opl::class_object* b = make_class("B", a);
    EXPECT_EQ(show(a->get_attr(vm, "n")), "integer 1");
    EXPECT_EQ(show(b->get_attr(vm, "n")), "integer 1");
    // A write through B changes the one value that A declares.
    b->set_attr(vm, "n", I(5));
    EXPECT_EQ(show(a->get_attr(vm, "n")), "integer 5");
    EXPECT_EQ(show(b->get_attr(vm, "n")), "integer 5");
    // Through an instance too.
    opl::instance* o = vm.heap().make<opl::instance>(b);
    EXPECT_EQ(show(o->get_attr(vm, "n")), "integer 5");
    o->set_attr(vm, "n", I(6));
    EXPECT_EQ(show(a->get_attr(vm, "n")), "integer 6");
    // The member of a static field is the way in for the vm.
    const opl::class_object::member* mem = a->find("n");
    ASSERT_NE(mem, nullptr);
    EXPECT_EQ(show(opl::class_object::static_value(*mem)), "integer 6");
    opl::class_object::set_static_value(*mem, I(9));
    EXPECT_EQ(show(a->get_attr(vm, "n")), "integer 9");
    // Access is checked.
    EXPECT_EQ(fails([&] { a->get_attr(vm, "secret"); }), "'secret' is a private member of class 'A'");
    EXPECT_EQ(fails([&] { a->set_attr(vm, "secret", I(1)); }), "'secret' is a private member of class 'A'");
    // What cannot be read or assigned through the class.
    EXPECT_EQ(fails([&] { a->get_attr(vm, "f"); }), "'f' is a field of the instances of class 'A': read it on an instance");
    EXPECT_EQ(fails([&] { a->set_attr(vm, "f", I(1)); }), "'f' is a field of the instances of class 'A': assign it on an instance");
    EXPECT_EQ(fails([&] { a->get_attr(vm, "m"); }), "'m' is a method: call it with parentheses");
    EXPECT_EQ(fails([&] { a->set_attr(vm, "m", I(1)); }), "'m' is a method and cannot be assigned");
    EXPECT_EQ(fails([&] { a->get_attr(vm, "zzz"); }), "class 'A' has no attribute 'zzz'");
    EXPECT_EQ(fails([&] { a->set_attr(vm, "zzz", I(1)); }), "class 'A' has no attribute 'zzz'");
    EXPECT_EQ(fails([&] { o->get_attr(vm, "m"); }), "'m' is a method: call it with parentheses");
}

TEST_F(oplClassTest, a_function_remembers_the_class_it_was_written_in) {
    opl::class_object* a = make_class("A");
    opl::code* body = vm.heap().make<opl::code>("f");
    opl::function* f = vm.heap().make<opl::function>(body, nullptr, 0);
    EXPECT_EQ(f->owner(), nullptr);
    f->set_owner(a);
    EXPECT_EQ(f->owner(), a);
    EXPECT_EQ(vm.running_class(), nullptr);         // nothing runs
}

TEST_F(oplClassTest, the_collector_follows_a_class_its_methods_and_its_instances) {
    opl::object* roots[1];
    {
        opl::class_object* a = make_class("A");
        a->add_static_field("n", member_access::_public, S("static"));
        a->add_field("x", member_access::_public);
        a->add_method("m", member_access::_public, method_of(a, "m"), false);
        opl::class_object* b = make_class("B", a);
        b->add_method("m", member_access::_public, method_of(b, "m"), false);
        opl::instance* o = vm.heap().make<opl::instance>(b);
        o->set_attr(vm, "x", S("held by a field"));
        roots[0] = o;
    }
    const size_t before = vm.heap().count();
    vm.heap().collect(roots, 1);
    // The instance holds the class, the class its base, the methods and the static value, and a method its class.
    EXPECT_EQ(vm.heap().count(), before);
    opl::instance* o = opl::object_cast<opl::instance>(roots[0]);
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(show(o->get_attr(vm, "x")), "string held by a field");
    EXPECT_EQ(show(o->cls()->base()->get_attr(vm, "n")), "string static");
    // Without a root all of it goes, though the methods and their classes refer to each other.
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

TEST_F(oplClassTest, a_class_that_only_a_method_refers_to_stays_alive_with_the_method) {
    opl::function* kept = nullptr;
    {
        opl::class_object* a = make_class("A");
        a->add_static_field("n", member_access::_public, S("s"));
        kept = method_of(a, "m");
        // The class does not know the function, only the function knows its class.
    }
    opl::object* roots[] = { kept };
    vm.heap().collect(roots, 1);
    ASSERT_NE(kept->owner(), nullptr);
    EXPECT_EQ(show(kept->owner()->get_attr(vm, "n")), "string s");
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

TEST_F(oplClassTest, instances_that_refer_to_each_other_are_freed_together) {
    opl::class_object* a = make_class("A");
    a->add_field("other", member_access::_public);
    opl::instance* x = vm.heap().make<opl::instance>(a);
    opl::instance* y = vm.heap().make<opl::instance>(a);
    x->set_attr(vm, "other", y);
    y->set_attr(vm, "other", x);
    opl::object* roots[] = { x };
    vm.heap().collect(roots, 1);
    EXPECT_EQ(vm.heap().count(), 3u);               // the class and the two instances
    vm.heap().collect(nullptr, 0);
    EXPECT_EQ(vm.heap().count(), 0u);
}

TEST_F(oplClassTest, a_member_is_found_by_its_text_and_not_by_the_address_of_the_name) {
    opl::class_object* a = make_class("A");
    a->add_field("first", opl::member_access::_public);
    a->add_field("second", opl::member_access::_public);
    char name[16] = "first";
    const opl::class_object::member* first = a->find(name);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(a->find(name), first);
    std::strcpy(name, "second");
    ASSERT_NE(a->find(name), nullptr);
    EXPECT_EQ(a->find(name)->index, 1u);
    std::strcpy(name, "third");
    EXPECT_EQ(a->find(name), nullptr);
    std::strcpy(name, "first");
    EXPECT_EQ(a->find(name), first);
}

// ---- integers held in the pointer ----

TEST_F(oplObjectTest, a_small_integer_takes_no_object) {
    const size_t before = vm.heap().count();
    for (const int64_t v : { int64_t(0), int64_t(-1), int64_t(1024), int64_t(opl::ops::SMALL_MAX), int64_t(opl::ops::SMALL_MIN) }) {
        opl::object* o = I(v);
        EXPECT_TRUE(opl::ops::is_small(o)) << v;
        EXPECT_EQ(int_of(o), v);
        EXPECT_EQ(show(o), "integer " + std::to_string(v));
    }
    EXPECT_EQ(vm.heap().count(), before + 5);       // the five strings of show()
}

TEST_F(oplObjectTest, an_integer_that_does_not_fit_is_an_object) {
    if (sizeof(void*) < 8) {
        GTEST_SKIP();
    }
    const int64_t over = int64_t(opl::ops::SMALL_MAX) + 1;
    opl::object* big = I(over);
    EXPECT_FALSE(opl::ops::is_small(big));
    EXPECT_EQ(int_of(big), over);
    // Arithmetic goes from one kind to the other and back.
    opl::object* down = opl::ops::binary(vm, big, bop::_sub, I(1));
    EXPECT_TRUE(opl::ops::is_small(down));
    EXPECT_FALSE(opl::ops::is_small(opl::ops::binary(vm, down, bop::_add, I(1))));
    EXPECT_TRUE(opl::ops::equals(opl::ops::binary(vm, down, bop::_add, I(1)), big));
    EXPECT_TRUE(opl::ops::compare(down, opl::compare_op::_lt, big));
    EXPECT_TRUE(opl::ops::eql(big, I(over)));
    EXPECT_EQ(opl::ops::hash(big), opl::ops::hash(I(over)));
}

TEST_F(oplObjectTest, a_small_integer_in_an_object_equals_one_in_a_pointer) {
    opl::object* boxed = vm.heap().make<opl::integer>(5);
    opl::dict* d = D();
    d->set_index(vm, I(5), S("five"));
    EXPECT_EQ(text(d->get_index(vm, boxed)), "five");
    EXPECT_TRUE(opl::ops::equals(boxed, I(5)));
    EXPECT_TRUE(opl::ops::equals(I(5), boxed));
    EXPECT_EQ(int_of(opl::ops::binary(vm, I(1), bop::_add, boxed)), 6);
}

TEST_F(oplObjectTest, hash_and_equality_of_small_integers_agree_with_boxed_ones) {
    for (const int64_t v : { int64_t(0), int64_t(-1), int64_t(5), int64_t(1) << 40 }) {
        opl::object* boxed = vm.heap().make<opl::integer>(v);
        EXPECT_EQ(opl::ops::hash(I(v)), opl::ops::hash(boxed)) << v;
        EXPECT_TRUE(opl::ops::eql(I(v), I(v)));
        EXPECT_TRUE(opl::ops::equals(I(v), I(v)));
        EXPECT_FALSE(opl::ops::eql(I(v), I(v + 1)));
        EXPECT_FALSE(opl::ops::equals(I(v), I(v + 1)));
        EXPECT_FALSE(opl::ops::eql(I(v), F(static_cast<double>(v))));
        EXPECT_TRUE(opl::ops::equals(I(v), F(static_cast<double>(v))));
    }
}
