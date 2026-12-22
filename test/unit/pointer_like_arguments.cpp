#include <ankerl/unordered_dense.h>

#include <app/doctest.h>

#include <cstddef>
#include <functional>
#include <vector>

// An array or a function as the argument for a pointer key. The key is the pointer it converts to, so
// it must not be taken for a key that is already there: a reference to it would dangle.
namespace {

void function_a() {}
void function_b() {}

constexpr char text_a[] = "a"; // NOLINT(modernize-avoid-c-arrays,cppcoreguidelines-avoid-c-arrays)
constexpr char text_b[] = "b"; // NOLINT(modernize-avoid-c-arrays,cppcoreguidelines-avoid-c-arrays)

// Like a COM pointer: taking its address releases what it holds.
struct releases_on_address_of {
    int value;

    explicit releases_on_address_of(int v)
        : value(v) {}
    auto operator&() -> int* { // NOLINT(google-runtime-operator)
        value = 0;
        return &value;
    }
    auto operator==(releases_on_address_of const& other) const -> bool {
        return value == other.value;
    }
};

struct releases_hash {
    auto operator()(releases_on_address_of const& x) const noexcept -> std::size_t {
        return static_cast<std::size_t>(x.value);
    }
};

} // namespace

TEST_CASE("emplace_array_or_function_for_a_pointer_key") {
    auto texts = ankerl::unordered_dense::map<char const*, int>();
    auto functions = ankerl::unordered_dense::map<void (*)(), int>();
    auto set = ankerl::unordered_dense::set<char const*>();
    for (int round = 0; round < 3; ++round) {
        REQUIRE(texts.emplace(text_a, 1).second == (round == 0));
        REQUIRE(texts.emplace(text_b, 2).second == (round == 0));
        REQUIRE(functions.emplace(function_a, 1).second == (round == 0));
        REQUIRE(functions.emplace(function_b, 2).second == (round == 0));
        REQUIRE(set.emplace(text_a).second == (round == 0));
        REQUIRE(set.insert(text_b).second == (round == 0));
    }
    REQUIRE(texts.size() == 2);
    REQUIRE(texts.at(text_a) == 1);
    REQUIRE(texts.at(text_b) == 2);
    REQUIRE(functions.size() == 2);
    REQUIRE(functions.at(&function_b) == 2);
    REQUIRE(set.size() == 2);
    REQUIRE(set.contains(text_a));
}

TEST_CASE_TEMPLATE("nothing_calls_operator_address_of",
                   set_t,
                   ankerl::unordered_dense::set<releases_on_address_of, releases_hash>,
                   ankerl::unordered_dense::segmented_set<releases_on_address_of, releases_hash>) {
    auto set = set_t();
    for (int i = 1; i <= 10; ++i) {
        set.emplace(i);
    }
    REQUIRE(set.erase(releases_on_address_of(3)) == 1);
    REQUIRE(set.size() == 9);
    auto keys = std::vector<releases_on_address_of>();
    for (int i = 1; i <= 10; ++i) {
        REQUIRE(set.contains(releases_on_address_of(i)) == (i != 3));
        keys.emplace_back(i);
    }
    auto found = std::size_t();
    set.visit(keys.begin(), keys.end(), [&](releases_on_address_of const& x) {
        found += x.value != 0 ? 1U : 0U;
    });
    REQUIRE(found == 9);
}
