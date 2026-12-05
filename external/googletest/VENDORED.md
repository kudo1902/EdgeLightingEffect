# GoogleTest, vendored

- Version: 1.15.2 (requires C++14; this project builds C++17)
- Source: https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
- SHA-256 of that tarball: `7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926`
- Licence: BSD-3-Clause, `LICENSE` in this directory
- Vendored 2026-12-05 for the CPU test target (step A1 of
  `docs/design/architecture-redesign-plan.md`): committed rather than fetched at
  configure time, so a build never needs the network.

Kept: the top-level `CMakeLists.txt`, `LICENSE`, `README.md`, and the
`googletest/` and `googlemock/` trees. Removed: `docs/`, `ci/`, the Bazel files,
`googletest/test/`, `googletest/samples/` and `googlemock/test/` (GoogleTest's own
tests and samples, built only with `gtest_build_tests` / `gtest_build_samples` /
`gmock_build_tests`, which default OFF). No file was modified.

To update: download the new tag, check its SHA-256, replace these trees the same
way, and update this file.
