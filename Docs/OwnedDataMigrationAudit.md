# P0 owned-data migration audit (C5)

This audit is the allowlist input for C7. Outside `Engine/Source/ThirdParty`,
engine-owned dynamic data uses `LE::Array`, `LE::HashMap`, `LE::HashSet`,
`LE::String`, `LE::UniquePtr`, `LE::SharedPtr`, `LE::WeakPtr`, and
`LE::Function`. An entry below is an exact interoperability boundary, not
permission to use an STL owner for ordinary engine state.

## Exact owning Standard Library interoperability boundaries

Core owns all six exceptions in `Engine/Source/Runtime/Core/Private/Logger/Log.cpp`.
Remove each exception when the corresponding spdlog API no longer requires it.

| Symbol | Permitted spellings | Lifetime and purpose |
|---|---|---|
| `GetListenerSink` | `std::make_shared` | A function-local static shares one dispatch sink with spdlog categories created before and after `Log::Init`. The static releases its reference at process teardown. Listener records and snapshots use `LE::Array`. |
| `LevelTagFormatter::clone`, `LevelAnsiBeginFormatter::clone`, `LevelAnsiEndFormatter::clone` | `std::unique_ptr`, `std::make_unique` | Each override returns the formatter owner required by spdlog, which destroys the copy. |
| `Log::Init` | `std::string`, `std::make_unique`, `std::make_shared` | Formatter patterns, formatter factories and shared console, file and logger instances use spdlog interfaces. The registered core logger holds the sink list. |
| `Log::GetLoggerOrCreate` | `std::string`, `std::make_shared` | A local name is passed to the registry. The registry owns the category logger until shutdown. Callers only borrow its pointer. |

## Coverage

The governance scan covers Runtime, Editor, Programs and Tests under
`Engine/Source`, excluding ThirdParty. Platform and Launch have no file stream
exceptions. `BuilderTests` uses a per-test directory with explicit cleanup for
filesystem fixtures. See [C++ governance](CppGovernance.md) for the scan command.

## C5 verification record

- Builder unit tests: 10/10 passed.
- Builder integration test: 1/1 passed, including test executable exit-status behavior.
- Win64 Debug `LimitlessTests`: passed; all OOM, contract, stale-iterator,
  bounds, and explicit-failure process probes returned their documented codes.
- Win64 Release `LimitlessTests`: passed; all applicable OOM process probes
  returned 91. The shared `Core.lib` output was then rebuilt from the Debug
  intermediates before the final Game verification.
- Win64 Debug Game target: built successfully after Debug library restoration.
- Mac Game Xcode project generation: succeeded.
- `git diff --check`: no whitespace errors; Git reported only existing
  LF-to-CRLF conversion warnings for this Windows checkout.

## C7 automated enforcement

The executable policy and its exact file-plus-symbol allowlist are documented in
`Docs/CppGovernance.md`. Builder's standard unit-test script runs both synthetic
positive/negative fixtures and a zero-violation scan of the real source tree.
