* Keep the coding style consistent with the code around you, and format with clang-format 21 (`pip install clang-format==21.1.8`, then `clang-format -i <file>`).
* One feature per pull request.
* Build and run the tests before you open the pull request. Warnings are errors, so a build that warns fails in CI:

  ```sh
  meson setup builddir
  meson test -C builddir --print-errorlogs
  ```

* `python3 scripts/lint/all.py` runs the linters that CI runs.
