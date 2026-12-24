#include <app/doctest.h>
#include <app/type_matrix.h>
#include <app/type_zoo.h>

// Keys and values that care how they get from one place to another.
TEST_CASE_TEMPLATE("type_matrix_ownership",
                   zoo_t,
                   zoo::cage<zoo::move_only<true>>,
                   zoo::cage<zoo::move_only<false>>,
                   zoo::cage<zoo::copy_only>,
                   zoo::cage<zoo::self_pointer>) {
    test::type_matrix::check_all_containers<zoo_t>();
}
