# Tips and tricks for a nice Rust development experience

## Using rust-analyzer

[`rust-analyzer`](https://rust-analyzer.github.io/) is the standard language
server for Rust, providing IDE features like code navigation, autocompletion,
and inline type hints. Because it's designed to work
with Cargo out of the box, using it with Chromium's GN build takes some extra
setup, described in
[//build/rust/rust_analyzer/README.md](/build/rust/rust_analyzer/README.md).
The instructions there are for VSCode, though other editors should work as
well.

## Suppressing unused code warnings

We don't want to commit Rust code with unused variables,
but work-in-progress changes often temporarily have unused code.
The following options exist for dealing with unused code warnings:

* Avoid warnings by prefixing
  unused variables, parameters, and other APIs
  with an underscore character
  (e.g. using `_foo` rather than `foo` as the name).
* Temporarily insert `#![allow(unused)] /* DO NOT
  SUBMIT */` at the top of the affected `.rs` files.
  * See `rustc -W help` for a list of warnings covered by the `unused` group
    of warnings.
  * You can also use `#![warn(...)]` to still see the warnings, but avoid
    treating them as errors.
* Locally set `treat_warnings_as_errors = false` in your `args.gn`.
  This will affect all Rust and Clippy warnings (as well as C/C++ warnings).

## Better Gerrit experience for 100-columns-wide code

Rust Style Guide
[allows](https://doc.rust-lang.org/style-guide/index.html?highlight=100%20characters#indentation-and-line-width)
up to 100-characters-wide lines
([just like Java](https://source.android.com/docs/setup/contribute/code-style#limit-line-length)).
If Gerrit is configured for 80-characters-wide lines, it can lead to a
suboptimal user experience.  This can be resolved by changing Gerrit settings
(e.g. at <https://chromium-review.googlesource.com/settings>) as follows:

* Diff Preferences => Diff width: 101
* Edit Preferences => Columns: 100
