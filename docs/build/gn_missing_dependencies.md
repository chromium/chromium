# GN Missing Dependencies

This document outlines how to investigate and resolve GN missing dependencies, which cause intermittent build failures. These errors are highly flaky—typically only manifesting on highly parallelized builds.

If a builder's `check generated headers after compile` step failed, see
[gn check Errors](#gn-check-errors).

## The Symptoms

**The Failure:** If a target starts compiling before its unlisted dependency finishes generating, the build fails with an error like this:

```
[22664/70808] CXX obj/components/bar/baz.o
../../third_party/llvm-build/Release+Asserts/bin/clang++ ...
components/bar/baz.cc:12891:32: fatal error: 'components/foo/foo_features.h' file not found
#include "components/foo/foo_features.h"
         ^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
1 error generated.
```

**The False Success:** If the dependency happens to finish generating first, or if the generated file already exists from a previous run, the build succeeds and hides the bug.

## Reliable Reproduction

To reliably reproduce a missing dependency:
1.  **Clean the build directory:**
    ```bash
    gn clean out/Default
    ```
2.  **Build only the failing target:**
    Build only the target containing the failing source file (from the error message):
    ```bash
    autoninja -C out/Default obj/components/bar/baz.o
    ```

If the dependency is missing, this will fail 100% of the time on a clean build.

## Investigation Workflow

### 1. Find the Generating Target
Use `gn refs` to find which GN target generates the missing header:
```bash
gn refs out/Default //out/Default/gen/components/foo/foo_features.h --relation=output
```
This should return the generating target (e.g., `//components/foo:foo_features`).

### 2. Get the Suggestion using `gn suggest`
GN's `gn suggest` tool can analyze the build graph and suggest the exact dependency change:
```bash
gn suggest out/Default //components/bar/baz.cc=components/foo/foo_features.h
```

**Example Output:**
```
Suggestion: Add deps = [ "//components/foo:foo_features" ] to :baz (defined at //components/bar/BUILD.gn:10)
```

Apply the suggestion to the corresponding `BUILD.gn` file.

## gn check Errors {#gn-check-errors}

`gn gen --check` already checks the includes of handwritten files before
compile. Builders with the `check generated headers after compile` step also
run `gn check --check-generated` on the compiled targets and their transitive
deps, which checks the includes of generated files that exist in the build
directory (under `//out/<dir>/gen/`).

A generated file includes a header that its target does not depend on:

```
ERROR at //out/Default/gen/components/bar/baz_features.h:1:11: Include not allowed.
#include "components/foo/foo_features.h"
          ^----------------------------
It is not in any dependency of
  //components/bar:baz_features
The include file is in the target(s):
  //components/foo:foo_features
which should somehow be reachable.
This might be a false alarm if you are using conditional include. See "gn help nogncheck".
Suggestion: Add public_deps = [ "//components/foo:foo_features" ] to :baz_features (defined at //components/bar/BUILD.gn:3)
  (`gn edit "add public_deps //components/foo:foo_features" //components/bar:baz_features`)

To automatically apply suggestions, add --fix.
```

The header is reachable only through a private dependency:

```
ERROR at //out/Default/gen/components/bar/baz_gen.cc:1:11: Can't include this header from here.
#include "components/foo/foo_features.h"
          ^----------------------------
The target:
  //components/bar:baz_gen
is including a file from the target:
  //components/foo:foo_features
...
Dependency chain (there may also be others):
  //components/bar:baz_gen -->
  //components/mid:mid --[private]-->
  //components/foo:foo_features

Suggestion: Add deps = [ "//components/foo:foo_features" ] to :baz_gen (defined at //components/bar/BUILD.gn:34)
```

To fix it, add the dependency from the `Suggestion:` line, or `--fix` to let GN
add it. GN suggests `public_deps` when the including file is a public header,
so that targets including it can also include its headers. For the second
error, making the intermediate target's dependency public
(`//components/mid:mid` here) also works.

`mojom()` targets accept only mojom targets in `deps` and `public_deps`. When a
`.mojom.h` includes a non-mojom header from a typemap's `traits_headers`, add
the dependency to that typemap's `traits_public_deps` instead. Re-run
`gn check` after `--fix` to confirm that the edit took effect.

To reproduce it locally, build the generated file by its path in the build
directory, then run `gn check` on its target:

```bash
autoninja -C out/Default gen/components/bar/baz_features.h
gn check out/Default //components/bar:baz_features --check-generated
```

## Verification

Re-run the reproduction steps to verify the fix. The build, or `gn check`,
should now succeed.
