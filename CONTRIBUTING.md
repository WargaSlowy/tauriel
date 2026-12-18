# Contributing to Tauriel

Thanks for helping out. Tauriel is a small Qt6 system dashboard for Linux, monochrome by choice (black and white, works on any desktop).

## Build and test

Deps are in the [README](README.md). The short version:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/tauriel
```

Run the test suite before you wrap up:

```bash
ctest --test-dir build --output-on-failure
```

Two tests run: `system_info_test` (assert-based unit tests) and `dashboard_probe` (offscreen UI probe that builds the dashboard, checks both pages, and switches between them). Both must pass.

## The 3 non-negotiable rules

### Rule 1: Guard Architectural Boundaries, State, and Resource Lifetimes

- Respect module and layer boundaries. never cross process, thread, or domain boundaries directly when a typed interface or core primitive exists.
- Every resource allocation, external I/O operation, or state transition must validate inputs/bounds and clean up deterministically on both success and error paths.
- Keep nuance-heavy or error-prone primitives isolated inside dedicated core modules rather than scattering them across feature code.

### Rule 2: Fix Root Causes Instead of Writing "Escape-Hatch" Comments

- Do not write comments that justify hacks, workarounds, suppressed linter warnings, unsafe type casts, or swallowed errors (such as `// hack`, `// temporary workaround`, `// ignore error`, or `// TODO`).
- If an architectural invariant, type constraint, or error path is awkward to satisfy, fix the underlying data flow, interface, or error propagation instead of explaining around it.
- Keep comments minimal and factual: state *why* a non-obvious invariant exists, never narrate obvious steps or excuse shortcuts.

### Rule 3: Verify Deterministically Before Declaring Done

- Never treat code that merely compiles or looks right as complete. Run the project's strict linter, compiler/type checks (with warnings treated as errors), and automated test suite after every edit.
- Add or update tests covering edge cases, failure/error paths, and invariants affected by your change.
- In your final response, report the exact verification commands you ran, whether each passed or failed, and any edge cases or remaining risks uncovered.

## Code style

- **Strict builds, both compilers.** GCC and clang with `-Werror`. Building with only one of them is half a check.
- **clang-tidy must be clean.** Use the clang compile database, the GCC one has flags clang cannot parse:

  ```bash
  cmake -B build-clang -DCMAKE_CXX_COMPILER=clang++
  cmake --build build-clang -j$(nproc)
  clang-tidy -p build-clang src/dashboard/dashboard.cpp src/dashboard/chart.cpp src/dashboard/system_info.cpp src/main.cpp
  ```

- **Comments say why, not what.** Rule 2 applies, no TODO or hack comments.
- **Docs style (README, specs, plans, this file): casual tone, zero em-dashes, ever.** Use ` - `, a comma, or just rewrite the sentence.

## Pull requests

- Keep PRs small and focused, one change per PR.
- In the PR description, follow Rule 3: list the commands you ran, pass or fail for each, and any risks you know about.
- CI runs the test suite on gcc and clang, clang-tidy on the clang build, and the compile-time translation table checks for every push and PR. Green before you ask for review.
- No drive-by refactors in a PR that is fixing or adding one thing.
