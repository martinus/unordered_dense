#include <app/doctest.h>
#include <app/type_matrix.h>
#include <app/type_zoo.h>

// Keys and values that break generic code: by an operator, an alignment, a size, a constructor or a name.
TEST_CASE_TEMPLATE("type_matrix_generic",
                   zoo_t,
                   zoo::cage<zoo::no_address>,
                   zoo::cage<zoo::over_aligned>,
                   zoo::cage<zoo::huge, 60>,
                   zoo::cage<zoo::greedy>,
                   zoo::cage<zoo::adl_trap::prey>) {
    test::type_matrix::check_all_containers<zoo_t>();
}
