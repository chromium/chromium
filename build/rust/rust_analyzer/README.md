# rust-analyzer Integration

This document explains how to set up
[`rust-analyzer`](https://rust-analyzer.github.io/) for Chromium, and how the
integration scripts in this directory work.

## Output directory

`rust-analyzer` analyzes not just source files, but also generated code, build
configs, and compiled code (e.g. from proc macros or dependencies). This means
that to get full information, it needs an actual working output directory in
which Chromium can be built.

This has a few consequences:

1. You must choose a specific directory for it to use.
2. It only sees information from a single build configuration.
3. Its information can get out of date if the directory hasn't been rebuilt in
   a while.

We provide scripts for connecting `rust-analyzer` to that directory. Since you
need to keep build artifacts up to date for `rust-analyzer` to work, it's best
to use the output directory that you normally build in.

## Setup

These instructions are for VSCode. For other setups, see
[Alternatives](#alternatives).

1. [Set up VSCode for Chromium](/docs/vscode.md#setup-for-chromium), if you
   haven't already. This gives you a `.vscode/` directory with Chromium's
   settings and tasks. Make sure to:
   1. Install the `rust-analyzer` extension.
   1. Copy the tasks from
   [//tools/vscode/tasks.json](/tools/vscode/tasks.json) to your `.vscode/tasks.json`.
   1. Copy at least the `rust` and `rust-analyzer` settings from from
   [//tools/vscode/settings.json](/tools/vscode/settings.json) to your `.vscode/settings.json`.
1. In `.vscode/settings.json`, make sure `chrome.outputDir` points to the
   output directory you chose. This is the same setting that the build and
   test tasks use. Its default is the `out/current_link` symlink, which the
   `0-set_chrome_output_directory` task creates; you can also set it to a specific
   directory:

   ```json
   "chrome.outputDir": "${workspaceFolder}/out/<your directory>",
   ```

1. Run the `12-refresh_rust_analyzer` task: open the Command Palette
   (`Ctrl+Shift+P`, or `Cmd+Shift+P` on macOS), select `Tasks: Run Task`, and
   pick the task from the list. This runs `gn gen` with `--export-rust-project`
   added to the flags the directory was generated with, and builds all proc
   macros.
1. Open a Rust file, or restart `rust-analyzer` if one was already open.
   `rust-analyzer` will load all of Chromium's Rust code, which takes a few
   seconds.

If you have a `rust-project.json` symlink in `src/` from an earlier version of
these instructions, it's no longer used and you can delete it.

## Alternatives

### Running the script directly

If you don't want to use a VSCode task, you can run the script behind it
yourself:

```bash
python3 build/rust/rust_analyzer/refresh.py <output directory>
```

It will re-use the previous output directory if you run it again without any
arguments. `rust-analyzer` uses whichever directory the script was last given.

### Other editors

Note that this section is untested. If you try it and have problems (or
succeed!), feel free to edit it.

Use `third_party/rust-toolchain/bin/rust-analyzer` as the language server,
with `src/` as the workspace root, and give it the settings below. See
[//tools/vscode/settings.json](/tools/vscode/settings.json) for more details.

```json
{
  "workspace": {
    "discoverConfig": {
      "command": [
        "third_party/cpython3/host/bin/python3",
        "build/rust/rust_analyzer/project.py"
      ],
      "progressLabel": "Chromium",
      "filesToWatch": ["reload.stamp"]
    }
  },
  "files": { "watcher": "server" },
  "cargo": { "buildScripts": { "rebuildOnSave": false } },
  "rustfmt": {
    "overrideCommand": [
      "/path/to/src/third_party/rust-toolchain/bin/rustfmt"
    ]
  }
}
```

Then run the refresh script on your output directory, as described above.

## Troubleshooting

If `rust-analyzer` seems to be giving wrong results, it's likely because
something is out of date in the output directory or `rust-analyzer`'s
current view of the project. Try these steps one at a time:

1. Build whichever crate you're working on using Ninja/Siso.
1. Run the `12-refresh_rust_analyzer` task again.
1. Restart `rust-analyzer` using `rust-analyzer: Restart server` from
   the Command Palette.

If a whole file is underlined with a warning, that means the check failed
entirely, usually because the crate or one of its dependencies needs to be
built. Hover over the warning to see what to build. If you'd rather not see
these warnings, add this to `.vscode/settings.json`:

```json
"rust-analyzer.check.ignore": ["chromium::needs_build"],
```

## Known issues

* After a build regenerates GN's files or generates Rust code for the first
  time, you won't see compiler errors until you save again. This is because
  the first save only makes `rust-analyzer` reload the project.
* After a proc macro is rebuilt, `rust-analyzer` keeps using the old version
  until you restart it, or run
  `rust-analyzer: Rebuild proc macros and build scripts` from the Command
  Palette (despite the name, you still need to rebuild the proc macro manually
  first).
* Formatting on save formats the whole file, not just the lines you changed.
  `git cl format` does the same for Rust
  ([crbug.com/1440869](https://crbug.com/1440869)). Formatting on save also
  doesn't respect the `ignore` list in `//.rustfmt.toml`, because `rustfmt`
  can't apply it to text that's passed in by an editor. If a file is getting
  formatted inappropriately, you can avoid this using the
  `File: Save without Formatting` command in VSCode.
* When cross-compiling, `rust-analyzer` analyzes the standard library for the
  output directory's default target platform, and shares that copy across all
  toolchains (including host-toolchain crates such as proc macros). Type
  layouts shown on hover also use the host platform unless you set
  `rust-analyzer.cargo.target` in `.vscode/settings.json` to the target
  triple, e.g. `"x86_64-pc-windows-msvc"`.

## How it works

`rust-analyzer` is designed to work with Cargo. The scripts in this directory
connect it to the GN build instead:

* `refresh.py` is the script behind the `12-refresh_rust_analyzer` VSCode
  task. It runs `gn gen` and builds the proc macros. Since it involves
  building things in the output directory, it's never run automatically.
* `project.py` is the script that we tell `rust-analyzer` to run to load the project.
  It reads the `rust-project.json` that GN wrote, fixes up the parts that
  `rust-analyzer` can't use as-is, and tells `rust-analyzer` to run `check.py`
  whenever a file is saved. The other two scripts also use its code, e.g. to
  look up which output directory to use.
* `check.py` compiles the saved file's crate with `rustc` (or `clippy-driver`,
  if the build uses Clippy). Before that, it checks whether a build has
  changed anything that `rust-analyzer` needs to reload. If so, it tells
  `rust-analyzer` to reload, and doesn't compile anything.

The scripts manage some persistent state (e.g. what output directory to look
at). This is stored in `//.cache/rust-analyzer/`, like `clangd` does.

For more details, see the comments at the top of each script.

## What happens when

* **When you open the first Rust file**, `rust-analyzer` loads the project.
* **When you save a Rust file**, its crate is checked with the compiler, and
  any errors or warnings show up in the editor. If your editor formats on
  save, the whole file is also formatted with the toolchain's `rustfmt`,
  using the settings in `//.rustfmt.toml`.
* **After a build regenerates GN's files, or generates Rust code for the first
  time**, `rust-analyzer` reloads the project the next time you save (see
  [Known issues](#known-issues)).
* **After a build regenerates code that already existed**, `rust-analyzer`
  picks up the changes right away.
* **After a build rebuilds a proc macro**, `rust-analyzer` keeps using the old
  one until reloaded (see [Known issues](#known-issues)).

### What is it actually checking when I save a file?

The check invokes `rustc` to compile that file's crate just far enough to get
warnings and errors, similar to `cargo check`. It uses the flags from the
crate's last build in the output directory. If the output directory has
`enable_rust_clippy = true` in its `args.gn` (as recommended by
[Clippy in Chromium](/docs/rust/clippy.md)), the check also runs Clippy.

There are a few caveats:

* The check uses the versions of the files on disk, so if you have unsaved
  changes in multiple files, you'll get spurious outputs until you save all
  of them.
* The check uses the flags from the last real build of the crate, and does
  not recompile dependencies. If you're working on multiple crates, or if
  you haven't built in a while, it's a good idea to recompile the crate
  yourself using Ninja/Siso to make sure everything is up-to-date.
* If you change the build configuration (different `gn args`, adding a
  dependency, etc.), you'll need to rebuild the crate first.

If the crate can't be checked at all, e.g. because it or its dependencies need
to be built, the whole file gets a warning that says what to build. See
[Troubleshooting](#troubleshooting) for details.

The check doesn't write anything to the output directory, so it's safe to run
while a build is in progress.

## Testing

The scripts have unit tests (`*_unittest.py`), which run on presubmit. They
use made-up project files and compiler output, so they can't tell whether
`rust-analyzer` still behaves the way the scripts expect. After changing the
scripts, or if something seems broken after a toolchain roll, try these in
VSCode:

1. Run the `12-refresh_rust_analyzer` task and open a Rust file. Once
   `rust-analyzer` has loaded, "Go to Definition" on something from the
   standard library (e.g. `String`) should open a file under
   `//third_party/rust-toolchain/`.
2. Add `pub fn demo() { let _x: u32 = "text"; }` to a file whose crate has
   been built, and save. A "mismatched types" error should appear on `"text"`,
   and go away once you remove the line and save again.
