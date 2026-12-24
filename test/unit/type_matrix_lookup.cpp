#include <app/doctest.h>
#include <app/type_matrix.h>
#include <app/type_zoo.h>

// What a key is looked up with: another type that converts to it, and odd hashes and equalities.
TEST_CASE_TEMPLATE(
    "type_matrix_lookup", zoo_t, zoo::plain, zoo::other_number, zoo::other_pointer, zoo::two_keys, zoo::odd_functions) {
    test::type_matrix::check_map_and_set<zoo_t>();
}
