# TOOL:BUILD

> Source: `plans/build.md`

## Purpose

A pre-approved build tool that detects the project's build system and runs
compile / test / clean commands without shell interpretation. Safer than
`TOOL:RUN ./maintain.sh` because commands are constructed in C++ with
sandbox-anchored paths — no shell metacharacters are possible.

## Detection

| File in sandbox | Build system | Commands |
|-----------------|-------------|----------|
| `CMakeLists.txt` | CMake / Make | `make -C build -j<N>`, `ctest` |
| `pom.xml` | Maven | `mvn compile`, `mvn test`, `mvn clean` |

Detection is done by checking for these files in the sandbox root. If neither
is found, return an error listing what was looked for.

If both are present, CMake takes priority (it's the primary build system for
this project). Future: add a config field to override.

## Modes

| Invocation | Mode | Action |
|-----------|------|--------|
| `TOOL:BUILD` | `all` | build + test |
| `TOOL:BUILD build` | `build` | compile only |
| `TOOL:BUILD test` | `test` | build tests + run tests |
| `TOOL:BUILD clean` | `clean` | remove build artifacts |

## Architecture

### Files

- `src/tools/build.h` — public API: `BuildResult` struct, `build_run()` entry point
- `src/tools/build.cpp` — implementation: detection, command construction, execution
- `src/core/agent.cpp` — dispatch: `if (op == "TOOL:BUILD")` calls `build_run()`
- `src/core/config.cpp` — system prompt: document `TOOL:BUILD` in tool list

### `src/tools/build.h`

```cpp
#pragma once
#include <string>

struct BuildResult {
  bool success_;
  std::string output_;
};

// mode: "build" | "test" | "clean" | "all"
// sandbox: root directory of the project
BuildResult build_run(const std::string &sandbox, const std::string &mode,
                      const std::string &status_callback);
```

### `src/tools/build.cpp` internals

```
detect_build_system(sandbox) → enum {CMAKE, MAVEN, NONE}
run_command(cmd, status_callback) → string   // popen wrapper, 4096 truncation
build_cmake(sandbox, mode, nproc) → BuildResult
build_maven(sandbox, mode) → BuildResult
```

### CMake commands

| Mode | Commands |
|------|----------|
| build | `make -C <sandbox>/build -j<N>` |
| test | `make -C <sandbox>/tests/build -j<N>` then `ctest --test-dir <sandbox>/tests/build --output-on-failure` |
| clean | `make -C <sandbox>/build clean` + `make -C <sandbox>/tests/build clean` |
| all | build + test |

`N` = `std::thread::hardware_concurrency()`

### Maven commands

| Mode | Commands |
|------|----------|
| build | `mvn -f <sandbox>/pom.xml compile -q` |
| test | `mvn -f <sandbox>/pom.xml test` |
| clean | `mvn -f <sandbox>/pom.xml clean -q` |
| all | compile + test |

Maven uses `-f` to anchor to the sandbox pom.xml. No `-D` flags exposed
(keeps the attack surface small).

## Safety

- **Pre-approved**: no permission prompt. Commands are constructed in C++ from
  known-safe templates with sandbox-anchored paths.
- **No shell interpretation**: `popen()` is used but the command string is
  built from fixed templates + sandbox path only. No user-supplied shell
  metacharacters can be injected.
- **Output truncation**: 4096 chars max, same as `TOOL:RUN`.
- **Sandbox check**: all paths are resolved and validated against the sandbox
  before use (same `path_in_sandbox()` check as other tools).

## Status callback

The `status_callback` parameter is a `std::function<void(const std::string &)>`
that the caller (agent.cpp) wires to `tui.show_tool()`. This keeps `build.cpp`
decoupled from the TUI.

## Future extensions

- Gradle (`gradlew`), Cargo (`Cargo.toml`), Go (`go.mod`), npm (`package.json`)
- Config field to override auto-detection
- Parallel test execution flags
- Incremental build detection (check if build dir exists and is up-to-date)

## Testing

- Unit tests in `tests/src/tools/build_test.cpp`:
  - `detect_build_system` returns correct enum for CMakeLists.txt / pom.xml / neither
  - `build_run` with mode "clean" on a CMake project produces expected output
  - `build_run` with unknown mode returns error
  - Output truncation at 4096 chars