# Module system

A directory containing Marmot source files defines one module. All regular `.mmt`
files directly in that directory belong to it. A child directory forms a separate
module when it contains source files.

```text
src/
  App/
    Main.mmt
  Graphics/
    Color.mmt
    Blend.mmt
    Image/
      Decode.mmt
```

`Graphics` includes `Color.mmt` and `Blend.mmt`. `Graphics.Image` includes
`Decode.mmt`. The examples below show individual files from module directories.

## Module names and imports

The module name is the directory's path relative to its configured source root,
with dots between directory names. A manifest's `module_namespace` prefixes
these names and names the root directory's own module. An unprefixed source root
holds named module directories. Module names use dot-separated identifiers.

`marmot` supplies source roots and import search paths in the
[build plan](plan-file.md). A standalone build uses the entry module's parent
directory and the directories from `MARMOT_PATH`. If two roots contain a module,
the nearer root determines its name. A registered namespace resolves through
its own root. An import that matches multiple directories is ambiguous.

```marmot
import { IO, Graphics.Image }
use IO.{PrintLine}
```

`import` names a module and enables qualified access, such as `IO::PrintLine`,
in that file. `use` makes the given exported names available without their
qualifier in that file. A sibling file declares its own imports and uses.
Parent and child modules import each other explicitly.

## Definitions and exports

Top-level definitions are available throughout their own module. Two files
defining the same name follow the same duplicate-name rules as definitions in
one file. `export` publishes the module's public names. An export list can name
definitions from any file in the module. Each exported name has one entry in the
module's export lists.

```marmot
export { Color, Blend }
```

An importer can use exported values, types and constructors. An unexported name
is accessible only inside its defining module. Nominal types carry that
module's identity. Exporting a union type makes its constructors available.

A qualified export names its origin explicitly. The file containing it must
import the origin, and the origin must export the name.

```marmot
import { Graphics.Image }
export { Graphics.Image::Decode }
```

The exported name is an alias for the original definition. A re-exported
nominal type keeps its originating identity. An importer of the facade can
use the alias through the facade's module name.

Typeclass instances follow the existing ownership and coherence rules across
a module and its dependencies. Multiple imports of the same instance share
one instance. Conflicting instances are diagnosed.

## Module initialization

Direct named functions and foreign declarations are available before module
initialization. Types, typeclasses and instances can be declared in any file.
The checker visits the files in filename order. A reference checked before
its definition needs a written type.
A module may have one file containing top-level executable expressions and
value initializers. The compiler reports initializers in two separate files.
Value definitions, including calls returning functions, initialize in source
order in that file. A function called during initialization can only read
values that have already initialized.

Dependencies initialize before their importers, once each. When several
modules are ready, initialization uses canonical module-name order.
Import cycles are rejected.

## Examples

```marmot-test name=module-system/flexible_placement path=.doc_examples/module_system/flexible_placement.mmt
def LocalHelper = fn(x: Int) -> Int => x + 1;

import { IO }
export { LocalHelper }
use IO.{PrintLine}
PrintLine((LocalHelper(41)) as Text);
```

```marmot-test name=module-system/qualified_access path=.doc_examples/module_system/qualified_access.mmt module=ModuleQualifiedAccess
import { IO }

IO::PrintLine("Hello");
```

```marmot-test name=module-system/use_access path=.doc_examples/module_system/use_access.mmt module=ModuleUseAccess
import { IO }
use IO.{PrintLine}

PrintLine("Hello");
```
