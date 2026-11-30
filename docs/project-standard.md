# Project Standard

This document defines the standard layout and manifest for a Marmot project or
package workspace.

## Active Manifest

`marmot` looks for a manifest starting in the source file's directory and
walking up. Project commands start in the current directory. In each directory
it checks `project.marmot` before `package.marmot`.

The nearest workspace wins. A package workspace takes its entry module from
`[package.modules].main`. Its source, package, and prelude directories default
to `.`, `packages`, and `MarmotPrelude`.

## Manifest

Example:

```toml
[project]
name = "MyApp"
entry = "src/Main"
source_dir = "src"
packages_dir = "packages"
prelude_dir = "MarmotPrelude"
marmot_path = ["registry", "../shared-packages"]
registries = ["https://github.com/ZhongLienong/marmot-packages"]

[dependencies]
Greeter = "^1.2.0"
Image = ">=0.4.0, <0.5.0"

[test]
dir = "test"
timeout_ms = 30000
```

### Fields

- `name` (optional) is the project name that `marmot init` writes.
- `entry` (optional): entry module directory for tooling
- `source_dir` (optional): source directory for project modules. When omitted,
  Marmot uses the conventional `src` directory.
- `packages_dir` (optional): project-local vendored package directory. This is
  where `marmot install` writes resolved packages as
  `packages/<name>-<version>/`. When omitted, Marmot uses the conventional
  `packages` directory.
- `prelude_dir` (optional): directory containing `MarmotPrelude`. When omitted,
  Marmot uses the conventional `MarmotPrelude` directory.
- `marmot_path` (optional): extra search paths and package index roots, relative
  to the project root unless absolute
- `registries` (optional): GitHub repositories whose releases resolution may
  download; see [Registries](package-system.md#registries). When omitted,
  Marmot uses `https://github.com/ZhongLienong/marmot-packages`.
- `[dependencies]` (optional): top-level table of direct package dependencies,
  mapping package names to version constraints
- `[test].dir` (optional): test directory used by `marmot test`. Defaults to
  `test`.
- `[test].timeout_ms` (optional): per-test timeout budget enforced by
  `marmot test`. Defaults to `30000`; `marmot test --timeout-ms N` overrides it.

Dependency constraints use the same syntax as `package.marmot`, including caret,
tilde, exact, comparison, and compound ranges.

## Layout

```text
MyApp/
  project.marmot
  marmot.lock
  src/
  test/
  packages/
  MarmotPrelude/
  native/
  README.md
```

`marmot.lock` is written after dependency resolution. `packages/` contains the
vendored package sources that back the current local package workflow.

## Package Workflow

Projects declare direct dependencies in the top-level `[dependencies]` table.
You can edit that table manually or use the CLI:

- `marmot install`
- `marmot install <package> [--version <constraint>]`
- `marmot update [package]`
- `marmot remove <package>`
- `marmot list`

`marmot install` resolves direct and transitive dependencies, vendors the chosen
versions into `packages/`, and writes `marmot.lock`.

Packages no root on disk provides are downloaded from the project's
registries. Keep the vendored `packages/` directory to reproduce the locked
versions exactly.

## Module Naming

Module names mirror directories relative to `source_dir`.

`src/Foo/Bar/` defines `Foo.Bar`.

If you keep modules at the project root, set `source_dir = "."`.
With `module_namespace = "Foo"` in `[project]` or `[package]`, the source
root supplies that namespace. In that layout, `src/Bar/` defines
`Foo.Bar`. The source root itself defines `Foo` when it contains source files.

## Search Paths

Inside a project, the `marmot` tool gives the compiler its search paths in a
build plan, built from the resolved package graph and the active manifest, in
this order:

1. `source_dir`
2. resolved package directories in dependency order
3. `marmot_path` entries from the active manifest
4. `prelude_dir`
5. existing `MARMOT_PATH` entries from the environment

Existing environment entries are appended after project-managed paths, duplicate
paths are removed, and missing directories are skipped.

`packages_dir` is no longer treated as a single flat import root during project
resolution. Instead, Marmot resolves packages first and then adds each selected
package directory to the search path individually.

## Project Initialization

Use the CLI to scaffold a project:

```text
marmot init [path] [--name <project_name>]
```

This creates:

- `project.marmot`
- `src/Main/Main.mmt`
- `test/`
- `packages/`
- `.gitignore` with `/target/`, if no `.gitignore` exists
