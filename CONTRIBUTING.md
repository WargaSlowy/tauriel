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

## Safety rules

These apply to every change that touches processes, packages, storage,
services, commands, or user data. They are non-negotiable and override
convenience shortcuts.

- **Least privilege.** Default to the normal user. Never request root or
  polkit for read-only monitoring. Request elevation only when a specific
  operation requires it, explain why, and never escalate silently.
- **Authorization.** Never run a destructive or privileged operation
  without explicit user authorization. Confirm the exact target and action
  first, and keep privileged operations behind clear boundaries.
- **No shell injection.** Never execute arbitrary shell commands supplied
  by UI input, configuration, or external files. Prefer direct execution
  with separate arguments over shell interpolation; apply timeouts, capture
  exit codes and stderr, reap subprocesses, and avoid logging sensitive
  arguments.
- **Processes.** Validate the PID and verify process identity (for example
  `/proc/<pid>/stat` start time) before sending a signal. Refuse
  non-positive PIDs, PID 1, and the monitor's own PID. Accept only SIGTERM
  and SIGKILL, distinguish them clearly, require explicit confirmation for
  forced termination, and report permission errors, missing processes, and
  identity mismatches without retrying as root. Handle processes that
  disappear during enumeration, detail reads, and child scans without
  crashes or fabricated values.
- **Packages.** Show the exact package-manager command before execution
  where practical, confirm installs and removals, and never auto-remove
  dependencies without explaining the consequences. Validate package
  names, reject untrusted commands or hooks, handle interrupted or failed
  operations, and resync package state after any attempt.
- **Storage cleanup.** Show the files and total size before deletion, never
  auto-delete user data, protect important system directories and mount
  boundaries, reject path traversal and symlink escapes, require clear
  confirmation, and record operations without sensitive file contents.
- **Services.** Show the impact before disabling a service, distinguish
  system from user services, warn about critical services, require explicit
  confirmation, and provide recovery instructions.
- **Privacy.** Keep metrics local by default. Transmit nothing without
  explicit consent, avoid unnecessary personal data, and make diagnostic
  exports transparent while excluding sensitive data by default.
- **Acceptance criteria.** No silent destructive operations, no unnecessary
  root privileges, no shell injection, no unsafe filesystem deletion, and
  clear authorization boundaries around every privileged operation.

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