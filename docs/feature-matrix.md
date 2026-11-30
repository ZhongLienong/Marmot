# Marmot Feature Matrix

This document is the tracked source of truth for the current public Marmot surface.

The coverage column points at the primary automated coverage for each row. It is
not an exhaustive list of every relevant fixture.

See [Versioning and Compatibility](versioning-policy.md) for Marmot's current compatibility
posture. Feature statuses describe maturity and implementation coverage; they
do not promise backward compatibility.

## Status Levels

- **Stable**: implemented on its relevant end-to-end path, documented in tracked docs, and covered by automated tests. For language syntax, that normally means the lexer/parser/typechecker/lowering/runtime path exists and at least one `test/` or `tests/` fixture exercises it.
- **Experimental**: implemented, but still limited, early, or thinly covered compared with the rest of the language.
- **Unimplemented**: unavailable in the current language or tooling surface.

## Type System

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Primitive values: `Int`, `Float`, `Byte`, `Word`, `Bool`, `Text`, `Unit` | Stable | `test/literal/`, `test/ffi/`, `projects/marmotvm/tests/runtime/` | `Text` is UTF-8 and remains the only built-in string type. |
| Bottom type: `Never` | Stable | `test/prelude/`, `test/hashmap/` | Mostly exercised through `Panic` and bottom-type unification rather than a dedicated `Never` fixture. |
| Arrays and tuples | Stable | `test/literal/`, `test/expression/`, `projects/marmotc/tests/parser/`, `projects/marmotvm/tests/runtime/` | Tuple literals and tuple destructuring both have dedicated regression coverage, with parser/runtime unit tests still covering AST and VM details. |
| References: `Ref<T>` | Stable | `test/cell/`, `test/concurrency/`, `test/optimizer/` | Built into the language; no import is needed. Aliases and closures share a reference within a worker; crossing to another worker copies it. Bindings remain immutable. |
| Structs and unions | Stable | `test/struct/`, `test/union/`, `test/match/` | Product and sum types both compile through the normal end-to-end path. |
| Type aliases | Stable | `test/type_alias/`, `test/generics/` | `alias X = Y` is transparent. The older transparent `type X = Y` has been migrated; `type` is now nominal. Parameterised aliases are limited — see the type-declaration row. |
| `type` declarations | Stable | `test/type_declaration/`, `test/newtype/` | One keyword for three shapes: `type P = { x: Int }` record, `type O<T> = A \| B(T)` sum, `type Meters = Int` newtype. The right-hand side selects the kind. `struct` and `union` have been removed; a file still using either gets a parser diagnostic naming the replacement. |
| Newtypes | Stable | `test/newtype/` | `type Meters = Int` is nominal — an `Int` does not pass where `Meters` is expected. Erased at opcode selection, so zero runtime cost. Typeclass instances attach to the newtype independently of its representation. A generic newtype, `type Boxed<T> = Array<T>`, converts to and from its representation at any type arguments. |
| First-class functions and lambdas | Stable | `test/generics/`, `test/pipe/`, `test/closure/` | Includes anonymous functions and contextual lambda inference. |

## Expressions and Control Flow

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Pattern guards | Stable | `test/match/`, `projects/marmotc/tests/` | `case P if cond => e`. A failed guard falls through to the next arm, including one with the same constructor. A guarded arm does **not** count toward exhaustiveness, since the guard is a runtime test. |
| Named record construction | Stable | `test/struct/` | `Point { y = 2, x = 1 }` names each field exactly once, in any order, and builds the value `Point(1, 2)` does; the fields are evaluated in declaration order, as a record update's are. A field left out, unknown or given twice is an error. |
| Record update | Stable | `test/struct/` | `{ s with f = v, g = w }` copies a record with fields replaced. Simultaneous — right-hand sides see the original. A path sets a field inside a field, `{ s with from.x = 1 }`, rebuilding each record on the way. A field set twice, directly or through a path, is an error. A union's variants hold their fields by position, so a union has no field to set. Works inside generic functions, taking its type from the already-resolved source record. |
| `if`, block expressions, `match`, `for` | Stable | `test/expression/`, `test/for_loop/`, `projects/marmotvm/tests/runtime/` | Every control-flow form is an expression. `return`, `loop`, `break` and `continue` were removed; using one is a compile error naming the replacement. |
| `for ... in` over ranges, arrays, and `Iterable` implementations | Stable | `test/for_loop/`, `test/prelude/` | `Iterable`-backed loops use `Iterable::Next` at type-check and lowering time. |
| Binary and ternary ranges | Stable | `test/range/`, `test/for_loop/`, `projects/marmotvm/tests/runtime/` | Both `start..end` and `start..step..end` are implemented. |
| Array comprehensions | Stable | `test/array_comprehension/`, `projects/marmotc/tests/parser/` | Supports range, array, and `Iterable` inputs. |
| Pipe operator: `|>` | Stable | `test/pipe/` | Pipe rewriting is handled in the parser. |
| Closures and captured references | Stable | `test/closure/`, `test/cell/`, `projects/marmotvm/tests/runtime/`, `projects/marmotc/tests/static_analyzer/` | Closures capture values. Capturing a `Ref<T>` shares that reference, so closures see writes through `:=`. |

## Pattern Matching

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| `match` with binding, wildcard, literal, tuple, array, and constructor patterns | Stable | `test/match/`, `projects/marmotc/tests/parser/`, `projects/marmotc/tests/typechecker/` | Also supports named record fields, integer ranges, `as` bindings, and `\|` alternatives. |
| Exhaustiveness checking | Stable | `test/match/`, `projects/marmotc/tests/typechecker/` | Checked through nested patterns; an error names a value no case matches. |

## Generics and Typeclasses

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Generic functions, structs, unions, and aliases | Stable | `test/generics/`, `test/type_alias/` | Includes nested generics and multi-parameter definitions. |
| `where` constraints and type-definition constraints | Stable | `test/generics/`, `test/typeclass/` | Constraints work on functions and type definitions. |
| Constructor inference and context-sensitive lambda typing | Stable | `test/generics/`, `test/pipe/` | The type checker uses bidirectional context here. |
| Classes, instances, and associated types | Stable | `test/typeclass/`, `projects/marmotc/tests/typechecker/` | Includes associated type declarations and instance bindings. |
| Cross-module typeclass metadata and imports | Stable | `test/typeclass/`, `test/module/` | Typeclass/import metadata survives module boundaries. |
| Deriving: `Equatable`, `Hashable`, `Orderable`, `Convertible` (to `Text`), `Map`, `Bind`, `Unwrap` | Stable | `test/deriving/` | Structural deriving works on generic and recursive types; a generic type's instance requires the class of each type parameter. Container deriving supports focused union shapes. |
| Operator-backed typeclass dispatch: arithmetic and bitwise classes, `Convertible`, `Concatenable`, `Countable`, `Equatable`, `Orderable` | Stable | `test/typeclass/`, `test/prelude/`, `test/as_operator/` | The implementation mixes builtin lowering with constrained dispatch depending on the concrete types. |

## Operators

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Arithmetic, logical, bitwise, and comparison operators | Stable | `test/expression/`, `test/typeclass/`, `projects/marmotc/tests/lexer/` | Conventional precedence; arithmetic and bitwise overloads use operation classes with associated result types, equality uses `Equatable`, and ordering uses `Orderable`. |
| Cast operator: `as` | Stable | `test/as_operator/`, `test/typeclass/` | Covers builtin primitive casts and constrained generic conversions. |
| Concatenation: `++` for `Text` and `Array<T>` | Stable | `test/expression/`, `test/prelude/`, `test/typeclass/` | Constrained generic code can lower through `Concatenable<T>`. |
| Length operator: `#` | Stable | `test/for_loop/`, `test/prelude/`, `test/hashmap/`, `test/hashset/` | Arrays are builtin; `List`, `Map`, `Set`, and generic `Countable` paths also exist. |
| Reference creation, read, and write: `ref`, `*`, `:=` | Stable | `test/cell/`, `test/optimizer/`, `projects/marmotc/tests/utility/FormatterTests.cpp` | `ref value` creates a reference, `*reference` reads it, and `reference := value` writes its contents and returns `Unit`. Binding assignment and compound assignment are unavailable. |

## Modules, FFI, Packages, and Diagnostics

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Modules, named imports, `use`, exports, privacy, and qualified access | Stable | `test/module/`, `projects/marmotc/tests/module/`, `projects/marmotc/tests/parser/` | Folders define modules. Imports and use directives are file-local. Exports publish module names. |
| Module diagnostics: circular imports, unresolved imports, missing exports, duplicate modules | Stable | `test/module/`, `projects/marmotc/tests/module/`, `projects/marmotc/tests/compiler/` | The compiler emits specific error codes for these cases. |
| `foreign` declarations and VM intrinsics (`CALL_INTRINSIC`) | Stable | `test/ffi/`, `test/prelude/` | Intrinsics use the `Intrinsics.def` table and operate on VM values. |
| Dynamic package FFI (`CALL_FOREIGN`) | Experimental | `test/integration/NativeLibraryTests.cpp`, `format/mmc/fixtures/native.mmc` | Each argument's and the result's marshalling kind comes from the `foreign` declaration's types (`Text` as a C string, `Array<T>` as an array view, an `Array<Text>` result as C strings); see [FFI ABI](ffi-abi.md). A native function takes at most four arguments. |
| Native libraries (`foreign ... from "library"`, `package.marmot` `[ffi]`) | Experimental | `test/integration/NativeLibraryTests.cpp`, `projects/marmot/src/execution/plan/tests.rs`, `scripts/testing/cli_contracts.py` | Source names the library; the `.mmc` records it with its `thread_safe` flag and checksum. `marmotvm` finds and loads it before the program starts through `--library`, `--library-path`, `MARMOT_LIBRARY_PATH` or the declaring module's directory; `marmotc` never does. Without a prebuilt file the tool builds a missing or out-of-date one with `[build].command`. |
| Structured compiler warnings/errors and diagnostic codes | Stable | `projects/marmotc/tests/compiler/`, `projects/marmotvm/tests/runtime/`, `test/static_analyzer/` | Warnings and errors are aggregated in `CompilerReport` instead of being printed ad hoc. |
| Machine-readable warnings and compiler-report JSON | Stable | `projects/marmotc/tests/compiler/`, `test/static_analyzer/`, `scripts/testing/cli_contracts.py` | `*.warnings.json` fixtures exercise the warning-stream path, and CLI contract checks cover `marmotc.exe check --format json`. |
| Static-analyzer warnings: `UnusedLocal`, `NameShadowing`, `IntegerOverflow` | Stable | `projects/marmotc/tests/static_analyzer/`, `test/static_analyzer/` | Warnings are preserved even when a later compile stage fails. |
| Projects (`project.marmot`, `[project]` fallback, `marmot.lock`), package resolution and `marmot init` | Experimental | `projects/marmot/tests/` | The `marmot` tool's tests cover manifest lookup and precedence, resolution, vendoring, lockfiles, test discovery and scaffolding. |

## Standard Library

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| Prelude ADTs: `Option`, `Result`, `List` | Stable | `test/prelude/`, `test/match/` | These are the core public prelude data types. |
| Typed `IO`, `System`, and `DateTime` wrappers | Stable | `test/prelude/` | The public surface prefers `Option` and `Result` wrappers over sentinel values. |
| `TextUtil`, `ArrayUtil`, `Path`, and `Math` helpers | Stable | `test/prelude/`, `test/ffi/` | Text and array helpers use VM intrinsics. Native system and math functions use `marmotstdlib`. |
| `Map` and `Set` | Stable | `test/hashmap/`, `test/hashset/` | Persistent: `With` and `Without` return a new collection. Keys rely on `Hashable` and `Equatable`. |
| Helper/typeclass modules: `Concatenable`, `Convertible`, `Countable`, `Equatable`, `Hashable`, `Iterable`, `Orderable`, `Panic` | Stable | `test/prelude/`, `test/typeclass/`, `test/hashmap/`, `test/hashset/` | Some modules mostly define reusable class surfaces and expect user code to supply instances. |

## Concurrency

| Feature | Status | Primary Coverage | Notes |
|---------|--------|------------------|-------|
| `Concurrency::Spawn`, `Concurrency::Join` | Stable | `test/concurrency/` | The `Spawn(argument, F)` primitive takes `F` as a value and spreads a tuple argument across several parameters, so `(a, b) \|> Concurrency::Spawn(F)` pipes. `Join` wraps a private primitive and returns `Result<T, WorkerError>`, including worker failures and cancellation. `ParallelMap` and bounded `TryParallelMap` use both. |
| `Concurrency::MakeChannel(cap)` | Stable | `test/concurrency/` | Creates a typed bounded channel, taking `T` from context (`def ch : Channel<Int> = ...`). `T` must satisfy `Transferable`. Replaces the `channel<T>(cap)` keyword. |
| Channel send and receive | Stable | `test/concurrency/` | `Concurrency::Send` returns `Bool`. `Concurrency::Receive` returns `Option<T>`. |
| `Worker<T>` and `Channel<T>` types | Stable | `test/concurrency/` | Opaque handle types with compile-time type parameter tracking. |
| Constrained instances | Stable | `test/typeclass/` | `instance C<T> where D<T>` — an instance may require constraints on its own type parameters, resolved recursively and across module boundaries. |
| `Indexable<C, I>` typeclass | Stable | `test/typeclass/` | `x[i]` resolves through `Indexable` for any type with an instance, arrays included. Two type parameters, so a container may be indexed by something other than `Int`. |
| Generic lambdas | Stable | `test/generics/` | `fn<T>(x: T) -> T where C<T> => e`. Bound by a `def`, at the top level or inside a body, it is specialized at each use and may capture locals. An anonymous one is a single value, whose types its context decides. A generic function used as a value is its specialization for that value's type, which must come from where it is used: `def bound = identity` needs its type written. |
| `Transferable<T>` typeclass | Stable | `test/concurrency/` | Applies to scalars, arrays and channels with transferable elements, and functions with transferable captures. Derivable for structs and unions. |
| `deriving (Transferable)` | Stable | `test/concurrency/` | Generates a marker instance. Runtime transfer uses the same aggregate shapes as garbage collection. |
| `Concurrency::Close`, `Discard`, `IsDone`, `Cancel` | Stable | `test/concurrency/` | Ordinary Marmot functions wrapping private primitives. `Discard` closes a channel and drops unread messages. |
| Timed and multi-channel receive | Stable | `test/concurrency/success/channel_receive_until/channel_receive_until.mmt`, `test/concurrency/success/channel_receive_any/channel_receive_any.mmt` | `ReceiveUntil` and `ReceiveAny` distinguish timeout, channel closure, and a received message. A past deadline gives an immediate attempt. |
| Worker cancellation (`Concurrency::Cancel`) | Stable | `test/concurrency/`, `test/integration/WorkerCancellationTests.cpp` | Running code checks for cancellation at loop back-edges, tail calls, returns, and after foreign calls. Cooperative scheduling wakes parked workers. A running `RunProcess`, blocking stdin, and synchronous third-party calls must finish before the worker can observe cancellation. |
| Isolated-worker runtime | Stable | `test/concurrency/`, `projects/marmotvm/tests/runtime/` | Per-VM isolation of heap, GC, stacks, globals, and string cache. The default uses one OS thread per spawned worker. |
| Cooperative worker scheduling | Experimental | `python scripts/dev.py gate --only cooperative`, `projects/marmotvm/tests/runtime/WorkerSchedulerTests.cpp` | Opt in with `marmotvm run <program.mmc> --cooperative-workers`. `--worker-threads N` sets the scheduler thread count, including the calling thread. See [Multicore Runtime](multicore-runtime.md#relationship-to-os-threads). |
