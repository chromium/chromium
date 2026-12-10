#!/usr/bin/env python3

# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import json
import pathlib
import subprocess
import shlex
import shutil
import os
import signal
import sys
import re
import time

# Set up path to be able to import action_helpers.
sys.path.append(
    os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        os.pardir,
        os.pardir,
        os.pardir,
        'build',
    )
)
import action_helpers

# This script wraps rustc for (currently) these reasons:
# * To work around some ldflags escaping performed by ninja/gn
# * To remove dependencies on some environment variables from the .d file.
# * To enable use of .rsp files.
# * To work around two gn bugs on Windows
# * Saving `rustc` command-line flags and environment, so that it can be reused
#   when invoking `cc_bindings_from_rs`, `clippy-driver`, or
#   `build/rust/apply_fixes.py`.
# * Copying `--crate-type=dylib` outputs to where the runtime linker can find
#   them (see `--runtime-copy` below).
#
# LDFLAGS ESCAPING
#
# This script performs a simple function to work around some of the
# parameter escaping performed by ninja/gn.
#
# rustc invocations are given access to {{rustflags}} and {{ldflags}}.
# We want to pass {{ldflags}} into rustc, using -Clink-args="{{ldflags}}".
# Unfortunately, ninja assumes that each item in {{ldflags}} is an
# independent command-line argument and will have escaped them appropriately
# for use on a bare command line, instead of in a string.
#
# This script converts such {{ldflags}} into individual -Clink-arg=X
# arguments to rustc.
#
# RUSTENV dependency stripping
#
# When Rust code depends on an environment variable at build-time
# (using the env! macro), rustc spots that and adds it to the .d file.
# Ninja then parses that .d file and determines that the environment
# dependency means that the target always needs to be rebuilt.
#
# That's all correct, but _we_ know that some of these environment
# variables (typically, all of them) are set by .gn files which ninja
# tracks independently. So we remove them from the .d file.
#
# RSP files:
#
# We want to put the ninja/gn variables (e.g. {{rustflags}}, {{rustdeps}},
# and/or {{externs}}) in an RSP file. Unfortunately, they are space-separated
# variables but Rust requires a newline-separated input. This script duly makes
# the adjustment. This works around the following GN issue:
# TODO(https://crbug.com/gn/42440152): fix this
#
# WORKAROUND WINDOWS BUGS:
#
# On Windows platforms, this temporarily works around some issues in gn.
# See comments inline, linking to the relevant gn fixes.
#
# Usage:
#   rustc_wrapper.py --rustc <path to rustc> --depfile <path to .d file>
#      -- <normal rustc args> LDFLAGS {{ldflags}} RUSTENV {{rustenv}}
# The LDFLAGS token is discarded, and everything after that is converted
# to being a series of -Clink-arg=X arguments, until or unless RUSTENV
# is encountered, after which those are interpreted as environment
# variables to pass to rustc (and which will be removed from the .d file).
#
# Both LDFLAGS and RUSTENV **MUST** be specified, in that order, even if
# the list following them is empty.
#
# TODO(https://github.com/rust-lang/rust/issues/73632): avoid using rustc
# for linking in the first place. Most of our binaries are linked using
# clang directly, but there are some types of Rust build product which
# must currently be created by rustc (e.g. unit test executables). As
# part of support for using non-rustc linkers, we should arrange to extract
# such functionality from rustc so that we can make all types of binary
# using our clang toolchain. That will remove the need for most of this
# script.

# Regex for a line that specifies inter-file dependencies in a `.d` file.
#
# The syntax for such files follows the Makefile syntax and a regex is not
# necessarily the best way to parse the lines. But this is what we started
# with and it worked reasonably well so far. The main known issue is that
# spaces in filenames are not supported.
#
# Other notes:
# * We rely on greediness of `*` and `+`
# * "#" is rejected as the first character to reject lines like
#   `# env-dep:OUT_DIR=foo/bar`.
FILE_RE = re.compile("^([^# ][^ ]*):( .+)?$")


# Equivalent of python3.9 built-in
def remove_lib_suffix_from_l_args(text):
    if text.startswith("-l") and text.endswith(".lib"):
        return text[: -len(".lib")]
    return text


# Equivalent of python3.9 built-in
def remove_lib_suffix_from_extern_args(text):
    if text.endswith(".dll.lib"):
        # Trimmed:
        # * `--extern=foo=foo.dll.lib`    -> `text.startswith("--extern")`
        # * `--extern`, `foo=foo.dll.lib` -> `"=" in text`
        #
        # Not trimmed:
        # * `-Clink-arg=./atomic.dll.lib` -> `not text.startswith("-")`
        if text.startswith("--extern=") or (
            "=" in text and not text.startswith("-")
        ):
            return text[: -len(".lib")]
    return text


def remove_gn_escaping_from_rsp_args(arg):
    """Remove GN escaping from the `arg`."""

    # `--cfg=feature=\"foo\"` => `--cfg=feature="foo"`
    arg = arg.replace(r'\"', '"')

    # `"foo bar"` => `foo bar` (Rust-style `.rsp` file expects one flag per line
    # so it doesn't need to worry about escaping whitespace (unlike
    # default-GN-style `.rsp` file where flags are separated by whitespace).
    if arg.startswith('"') and arg.endswith('"'):
        arg = arg[1 : len(arg) - 1]

    return arg


def normalize_path(path, abs_build_root):
    """Returns normalized `path` ('/' + relative to build root)."""

    # str.removeprefix() does not exist before python 3.9.
    def remove_prefix(text, prefix):
        if text.startswith(prefix):
            return text[len(prefix) :]
        return text

    return os.path.relpath(
        os.path.normpath(remove_prefix(path, abs_build_root))
    ).replace('\\', '/')


def _is_pgo_codegen_opt(opt):
    return (
        opt == "profile-generate"
        or opt.startswith("profile-generate=")
        or opt.startswith("profile-use=")
    )


def split_pgo_flags(args):
    """Splits PGO flags out of `args`.

    Returns `(filtered_args, pgo_flags, profile_use_paths)`. PGO flags are
    withheld from `.rsp.rust` and `.rustflags.json` so secondary metadata tools
    (Clippy, `apply_fixes.py`, Crubit) do not require `.profdata` inputs or
    churn on profile rolls, then appended back for the `rustc` invocation.

    Note: callers still need the `.profdata` file in GN `inputs` so Ninja and
    Siso/RBE track and upload it; `profile_use_paths` only registers it in
    `verify_inputs`.
    """
    filtered = []
    pgo_flags = []
    profile_use_paths = []
    i = 0
    while i < len(args):
        arg = args[i]
        if arg.startswith("-C") and _is_pgo_codegen_opt(arg[2:]):
            pgo_flags.append(arg)
            if arg.startswith("-Cprofile-use="):
                path = arg[len("-Cprofile-use=") :]
                if path:
                    profile_use_paths.append(path)
            i += 1
            continue
        if (
            arg == "-C"
            and i + 1 < len(args)
            and _is_pgo_codegen_opt(args[i + 1])
        ):
            next_arg = args[i + 1]
            pgo_flags.extend([arg, next_arg])
            if next_arg.startswith("profile-use="):
                path = next_arg[len("profile-use=") :]
                if path:
                    profile_use_paths.append(path)
            i += 2
            continue
        filtered.append(arg)
        i += 1
    return filtered, pgo_flags, profile_use_paths


def normalize_depline(depline, abs_build_root):
    """Returns `depline` with normalized file paths.

    Path normalization is needed to avoid "absolute path in deps ... request is
    not relocatable" error.

    If `depline` doesn't describe file/path dependencies (e.g. describes an
    `env-dep`) then an unmodified `depline` is returned.
    """
    m = FILE_RE.match(depline)
    if not m:
        return depline

    lhs_file = m.group(1)
    rhs_group = m.group(2)
    if rhs_group:
        rhs_files = rhs_group.split()
    else:
        rhs_files = []

    lhs_file = normalize_path(lhs_file, abs_build_root)
    rhs_files = [normalize_path(f, abs_build_root) for f in rhs_files]

    if rhs_files:
        rhs_files = " ".join(rhs_files)
        return f"{lhs_file}: {rhs_files}"
    else:
        return f"{lhs_file}:"


def verify_inputs(depline, sources, abs_build_root):
    """Verify everything used by rustc (found in `depline`) was specified in the
    GN build rule (found in `sources` or `inputs`).

    TODO(danakj): This allows things in `sources` that were not actually used by
    rustc since third-party packages sources need to be a union of all build
    configs/platforms for simplicity in generating build rules. For first-party
    code we could be more strict and reject things in `sources` that were not
    consumed.
    """

    # Collect the files that rustc says are needed.
    found_files = {}
    m = FILE_RE.match(depline)
    if m and m.group(2):
        files = m.group(2)
        found_files = {
            normalize_path(f, abs_build_root): f for f in files.split()
        }
    # Get which ones are not listed in GN.
    missing_files = found_files.keys() - sources

    if not missing_files:
        return True

    # The matching did a bunch of path manipulation to get paths relative to the
    # build dir such that they would match GN. In errors, we will print out the
    # exact path that rustc produces for easier debugging and writing of stdlib
    # config rules.
    for file_files_key in missing_files:
        gn_type = "sources" if file_files_key.endswith(".rs") else "inputs"
        print(
            f'ERROR: Rust source file or input not in GN {gn_type}: '
            + f'{found_files[file_files_key]}',
            file=sys.stderr,
        )
    print(
        'NOTE: See `//docs/rust/build_errors_guide.md` for more information.',
        file=sys.stderr,
    )
    return False


def PrepareRustEnvForExecution(env: dict[str, str]) -> None:
    """Converts values stored in the `env` dictionary to absolute paths,
    merges in system environment variables (with target-specific variables
    taking precedence), and prepends the active Python directory to PATH."""
    for k, v in env.items():
        # Paths need to be relative at gn/ninja level (for compatibility with
        # distributed builds), but it's okay to use absolute paths below gn/ninja
        # level.  And because some paths need to be absolute, we make all of them
        # absolute.  Examples of environment-variable-stored paths that need to be
        # absolute:
        #
        # * `OUT_DIR` (because `rustc` resolves `include!` in relation to `.rs`
        #   files - see https://crbug.com/448040713#comment6).
        # * `SDKROOT` - see https://crbug.com/442128549
        if v and os.path.exists(v):
            env[k] = os.path.abspath(v)

    # Merge in os.environ. Keys already in env take precedence over os.environ.
    for k, v in os.environ.items():
        env.setdefault(k, v)

    python_dir = os.path.dirname(os.path.abspath(sys.executable))
    env['PATH'] = python_dir + os.pathsep + env.get('PATH', os.defpath)


def _SaveRustEnvAndFlags(path, rustenv, rustflags):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = {'rustenv': rustenv, 'rustflags': rustflags}
    with action_helpers.atomic_output(
        path, 'w', encoding='utf-8', only_if_changed=False
    ) as json_file:
        json.dump(data, json_file, indent=4)


def LoadRustEnvAndFlags(path):
    """Loads previously dumped env and flags (see --dump-rustc-env-and-flags."""
    with open(path, "r", encoding='utf-8') as json_file:
        data = json.load(json_file)
    rustenv = data["rustenv"]
    rustflags = data["rustflags"]
    return rustenv, rustflags


# TODO(https://crbug.com/590642761): Remove this temporary Windows timeout and
# diagnostic logging once the Windows rustc hang root cause is fixed.
_WINDOWS_RUSTC_TIMEOUT_SECONDS = 30 * 60
_HELPER_TIMEOUT_SECONDS = 30
_TERMINATE_WAIT_SECONDS = 10
_WIN_PROCTREE_PS_CMD = (
    '[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false; '
    'Get-CimInstance Win32_Process | '
    'Select-Object ProcessId,ParentProcessId,Name,ThreadCount,'
    'UserModeTime,KernelModeTime,CommandLine | '
    'ConvertTo-Json -Compress'
)


def _DefaultRustcTimeoutSeconds():
    # Guard against infrequent local rustc hangs on Windows bots where a single
    # stuck action otherwise blocks until the 2h recipe step timeout. Gate on
    # the host OS rather than `--target-windows` so Linux cross-compiles and
    # Linux RBE workers are unaffected.
    return _WINDOWS_RUSTC_TIMEOUT_SECONDS if sys.platform == 'win32' else None


def _FormatFileStatus(path, now):
    try:
        st = os.stat(path)
    except OSError as e:
        return 'missing' if isinstance(e, FileNotFoundError) else f'error ({e})'
    age = max(0.0, now - st.st_mtime)
    return f'exists ({st.st_size} bytes, mtime {age:.1f}s ago)'


def _FormatWindowsProcessTree(root_pid, procs):
    by_pid = {
        p['ProcessId']: p for p in procs if p.get('ProcessId') is not None
    }
    if root_pid not in by_pid:
        return ['  (process not found in snapshot)']
    children = {}
    for pid, p in by_pid.items():
        ppid = p.get('ParentProcessId')
        if ppid is not None and ppid != pid:
            children.setdefault(ppid, []).append(pid)

    lines = []
    visited = {root_pid}
    stack = [(0, root_pid)]
    while stack:
        depth, pid = stack.pop()
        p = by_pid[pid]
        line = (
            f"{'  ' * (depth + 1)}pid={pid} ppid={p.get('ParentProcessId')} "
            f"exe={p.get('Name') or '<unknown>'} threads={p.get('ThreadCount')}"
        )
        user, kernel = p.get('UserModeTime'), p.get('KernelModeTime')
        if user is not None and kernel is not None:
            line += (
                f' user={int(user) / 1e7:.2f}s kernel={int(kernel) / 1e7:.2f}s'
            )
        cmdline = ' '.join(str(p.get('CommandLine') or '').split())
        if cmdline:
            if len(cmdline) > 256:
                cmdline = cmdline[:253] + '...'
            line += f' cmd={cmdline}'
        lines.append(line)
        for child_pid in sorted(children.get(pid, ()), reverse=True):
            if child_pid not in visited:
                visited.add(child_pid)
                stack.append((depth + 1, child_pid))
    return lines


def _DumpWindowsProcessTree(root_pid):
    r = subprocess.run(
        [
            'powershell.exe',
            '-NoProfile',
            '-NonInteractive',
            '-Command',
            _WIN_PROCTREE_PS_CMD,
        ],
        capture_output=True,
        text=True,
        encoding='utf-8-sig',
        errors='replace',
        timeout=_HELPER_TIMEOUT_SECONDS,
        check=False,
    )
    if r.returncode != 0:
        raise RuntimeError(
            f'powershell exited {r.returncode}: {(r.stderr or "").strip()}'
        )
    stdout = (r.stdout or '').strip()
    data = json.loads(stdout) if stdout else []
    return _FormatWindowsProcessTree(
        root_pid, [data] if isinstance(data, dict) else data
    )


def _TerminateProcessTree(proc):
    killed = False
    if sys.platform == 'win32':
        try:
            r = subprocess.run(
                ['taskkill.exe', '/F', '/T', '/PID', str(proc.pid)],
                capture_output=True,
                text=True,
                errors='replace',
                timeout=_HELPER_TIMEOUT_SECONDS,
                check=False,
            )
            for line in ((r.stdout or '') + (r.stderr or '')).splitlines():
                if line.strip():
                    print(f'NOTE: taskkill: {line.strip()}', file=sys.stderr)
            killed = r.returncode == 0
        except Exception as e:
            print(f'NOTE: taskkill failed: {e}', file=sys.stderr)
    if not killed:
        try:
            proc.kill()
        except OSError as e:
            print(f'NOTE: kill failed for pid={proc.pid}: {e}', file=sys.stderr)
    try:
        proc.wait(timeout=_TERMINATE_WAIT_SECONDS)
    except subprocess.TimeoutExpired:
        print(
            f'WARNING: pid={proc.pid} did not exit within '
            f'{_TERMINATE_WAIT_SECONDS}s after termination',
            file=sys.stderr,
        )
    sys.stderr.flush()


def RunRustc(cmd, env, output_path, depfile_path, timeout_seconds=None):
    """Runs `rustc` and dumps diagnostics if it exceeds `timeout_seconds`."""
    proc = subprocess.Popen(cmd, env=env)
    try:
        return subprocess.CompletedProcess(
            cmd, proc.wait(timeout=timeout_seconds)
        )
    except subprocess.TimeoutExpired:
        try:
            now = time.time()
            print(
                f'ERROR: `{os.path.basename(cmd[0])}` (pid={proc.pid}) timed '
                f'out after {timeout_seconds:g}s while building {output_path}\n'
                f'NOTE: rustc binary: {cmd[0]}\n'
                f'NOTE: output {output_path}: '
                f'{_FormatFileStatus(output_path, now)}\n'
                f'NOTE: depfile {depfile_path}: '
                f'{_FormatFileStatus(depfile_path, now)}',
                file=sys.stderr,
                flush=True,
            )
            if sys.platform == 'win32':
                lines = _DumpWindowsProcessTree(proc.pid)
                print('NOTE: active process tree at timeout:', file=sys.stderr)
                for line in lines:
                    print(line, file=sys.stderr)
                sys.stderr.flush()
        except Exception as e:
            print(
                f'NOTE: timeout diagnostics failed: {e}',
                file=sys.stderr,
                flush=True,
            )
        finally:
            _TerminateProcessTree(proc)
        sys.exit(124)
    except BaseException:
        try:
            proc.kill()
            proc.wait(timeout=_TERMINATE_WAIT_SECONDS)
        except (OSError, subprocess.TimeoutExpired):
            pass
        raise


def HandleReturnCode(completed_process, rustc_env_and_flags=None):
    """Takes `completed_process` returned by `subprocess.run(..., check=False)`
    and if `returncode` is non-zero, then prints some diagnostic info and
    calls `sys.exit(...)`.  This routine helps to avoid confusing signal-based
    and exit-code-based failure conditions - see https://crbug.com/493357693.

    If the `returncode` is non-zero and the optional `rustc_env_and_flags`
    argument is present, then `_RecommendApplyFixesScript` will be called to
    suggest using a script to apply machine-applicable fixes.
    """
    if completed_process.returncode == 0:
        return

    process_path = completed_process.args[0]
    process_name = os.path.basename(process_path)
    return_code = completed_process.returncode
    if return_code < 0:
        signal_code = -return_code
        try:
            signal_name = signal.Signals(signal_code).name
        except:  # noqa: E722
            signal_name = "<unrecognized signal>"
        print(
            f'ERROR: `{process_name}` was terminated by '
            f'signal {signal_code} ({signal_name})',
            file=sys.stderr,
        )
        sys.exit(128 + signal_code)  # like `$?` in `bash`
    else:
        exit_code = return_code
        print(
            f'ERROR: `{process_name}` exited with '
            f'a non-zero exit code: {exit_code}',
            file=sys.stderr,
        )
        if rustc_env_and_flags:
            _RecommendApplyFixesScript(process_path, rustc_env_and_flags)
        sys.exit(exit_code)


def _RecommendApplyFixesScript(tool, rustc_env_and_flags):
    source_root = os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        os.pardir,
        os.pardir,
        os.pardir,
    )
    rel_build_dir = os.path.relpath(os.getcwd(), source_root)

    print(
        "NOTE: To apply machine-applicable fix suggestions (if any), run:",
        file=sys.stderr,
        end='',
    )
    print(" build/rust/apply_fixes.py", file=sys.stderr, end='')
    print(f" {rel_build_dir}", file=sys.stderr, end='')
    print(f" {os.path.basename(tool)} {rustc_env_and_flags}", file=sys.stderr)


def ExpandNestedRustStyleRspFiles(rsp_args):
    # `rustc` doesn't support using `@<file.rsp>` from **inside** `@another.rsp`.
    # And things like `@cargo_flags.rs` (see build script handling inside
    # `cargo_crate.gni`) may end up in `rustflags`.  And since `rustflags` are
    # **also** put into an rsp file, we have to undo the undesirable nesting.
    new_rsp_args = []
    for arg in rsp_args:
        if arg.startswith('@'):
            with open(arg[1:], 'r') as nested_rsp_file:
                # Nested rsp files are expected to conform to `rustc` requirements and
                # therefore there is no need any additional processing/unescaping/etc.
                new_rsp_args += [line.rstrip() for line in nested_rsp_file]
        else:
            new_rsp_args.append(arg)
    return new_rsp_args


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument('--rustc', required=True, type=pathlib.Path)
    parser.add_argument('--depfile', required=True, type=pathlib.Path)
    parser.add_argument('--rsp', type=pathlib.Path, required=True)
    parser.add_argument('--target-windows', action='store_true')
    parser.add_argument(
        '--dump-rustc-env-and-flags', type=pathlib.Path, required=True
    )
    parser.add_argument('-v', action='store_true')

    # Explicitly intercept `-o` and `--emit` to prevent them from getting
    # saved via `_SaveRustEnvAndFlags`.  This helps to avoid overwriting
    # these outputs when reusing the command-line flags for `clippy-driver`.
    parser.add_argument('-o', type=pathlib.Path, required=True)
    parser.add_argument('--emit', type=str, required=True)

    # Path where a copy of the `-o` output should be written.
    #
    # Used by `tool("rust_dylib")` in `//build/toolchain/gcc_toolchain.gni`,
    # `//build/toolchain/apple/toolchain.gni`, and
    # `//build/toolchain/win/toolchain.gni`: `rustc` looks for a
    # `--crate-type=dylib` output in `{{output_dir}}` (e.g. in the sysroot for
    # the `std` crate), but the runtime linker looks for it next to the
    # executables (in the root build directory).  In the GCC and Apple
    # toolchains the copy is the `link_output` (used by C++ dependents) and the
    # original is the `depend_output` (used by Rust dependents for `--extern`).
    # Having a `link_output` that differs from the `depend_output` makes GN
    # list the copy in `solibs` of C++ dependents (like `.so` vs `.so.TOC` of
    # `tool("solink")`).  This e.g. lets Siso know which shared libraries are
    # needed to run an executable during the build.
    parser.add_argument('--runtime-copy', type=pathlib.Path)

    parser.add_argument('args', metavar='ARG', nargs='+')

    args = parser.parse_args()

    remaining_args = args.args

    ldflags_separator = remaining_args.index("LDFLAGS")
    rustenv_separator = remaining_args.index("RUSTENV", ldflags_separator)
    # Sometimes we duplicate the SOURCES list into the command line for debugging
    # issues on the bots.
    try:
        sources_separator = remaining_args.index("SOURCES", rustenv_separator)
    except:  # noqa: E722
        sources_separator = None
    rustc_args = remaining_args[:ldflags_separator]
    ldflags = remaining_args[ldflags_separator + 1 : rustenv_separator]
    rustenv = remaining_args[rustenv_separator + 1 : sources_separator]

    abs_build_root = os.getcwd().replace('\\', '/') + '/'
    is_windows = sys.platform == 'win32' or args.target_windows

    rustc_args.extend(["-Clink-arg=%s" % arg for arg in ldflags])

    with open(args.rsp) as rspfile:
        rsp_args = [l.rstrip() for l in rspfile.read().split(' ') if l.rstrip()]  # noqa: E741

    sources_separator = rsp_args.index("SOURCES")
    sources = set(rsp_args[sources_separator + 1 :])
    rsp_args = rsp_args[:sources_separator]

    if is_windows:
        # Work around for "-l<foo>.lib", where ".lib" suffix is undesirable.
        # Full fix will come from https://gn-review.googlesource.com/c/gn/+/12480
        rsp_args = [remove_lib_suffix_from_l_args(arg) for arg in rsp_args]
        rustc_args = [remove_lib_suffix_from_l_args(arg) for arg in rustc_args]
        # Work around for "--extern std=.../std_std.dll.lib`, where ".lib" suffix is
        # undesirable.  See also https://crbug.com/498216362#comment9
        rsp_args = [remove_lib_suffix_from_extern_args(arg) for arg in rsp_args]
        rustc_args = [
            remove_lib_suffix_from_extern_args(arg) for arg in rustc_args
        ]
    rsp_args = [remove_gn_escaping_from_rsp_args(arg) for arg in rsp_args]
    rsp_args = ExpandNestedRustStyleRspFiles(rsp_args)
    rustc_args, cmd_pgo_flags, cmd_profile_paths = split_pgo_flags(rustc_args)
    rsp_args, rsp_pgo_flags, rsp_profile_paths = split_pgo_flags(rsp_args)
    for profile_path in cmd_profile_paths + rsp_profile_paths:
        sources.add(normalize_path(profile_path, abs_build_root))
    out_rsp = str(args.rsp) + ".rust"
    with open(out_rsp, 'w') as rspfile:
        # rustc needs the rsp file to be separated by newlines. Note that GN
        # generates the file separated by spaces:
        # https://bugs.chromium.org/p/gn/issues/detail?id=249,
        rspfile.write("\n".join(rsp_args))
    rustc_args.append(f'@{out_rsp}')

    rustenv = dict([item.split("=", 1) for item in rustenv])  # list to dict
    _SaveRustEnvAndFlags(args.dump_rustc_env_and_flags, rustenv, rustc_args)
    PrepareRustEnvForExecution(rustenv)

    # Add `--emit`, `-o`, and PGO flags into the `rustc` invocation
    # (but do this _after_ the `_SaveRustEnvAndFlags` call above).
    rustc_args += [
        "--emit",
        args.emit,
        "-o",
        args.o,
        *cmd_pgo_flags,
        *rsp_pgo_flags,
    ]

    if args.v:
        print(
            ' '.join(f'{k}={shlex.quote(v)}' for k, v in rustenv.items()),
            args.rustc,
            shlex.join(rustc_args),
        )
    # TODO(https://crbug.com/590642761): Revert to subprocess.run once the
    # temporary Windows rustc hang diagnostics are no longer needed.
    r = RunRustc(
        [args.rustc, *rustc_args],
        env=rustenv,
        output_path=args.o,
        depfile_path=args.depfile,
        timeout_seconds=_DefaultRustcTimeoutSeconds(),
    )
    HandleReturnCode(r, args.dump_rustc_env_and_flags)

    final_depfile_lines = []
    dirty = False
    with open(args.depfile, encoding="utf-8") as d:
        # Figure out which lines we want to keep in the depfile. If it's not the
        # whole file, we will rewrite the file.
        env_dep_re = re.compile("# env-dep:(.*)=.*")
        for line in d:
            m = env_dep_re.match(line)
            if m and m.group(1) in rustenv.keys():
                dirty = True  # We want to skip this line.
            else:
                new_line = normalize_depline(line, abs_build_root)
                dirty = dirty or (new_line != line)
                final_depfile_lines.append(new_line)

    # Verify each dependent file is listed in sources/inputs.
    for line in final_depfile_lines:
        if not verify_inputs(line, sources, abs_build_root):
            return 1

    if dirty:  # we made a change, let's write out the file
        with action_helpers.atomic_output(
            args.depfile, only_if_changed=False
        ) as output:
            output.write("\n".join(final_depfile_lines).encode("utf-8"))

    if args.runtime_copy:
        # Replace the copy atomically, so that an interrupted build doesn't
        # leave a truncated file behind, and so that the copy gets a new inode
        # (overwriting a signed Mach-O file in place can break macOS code
        # signature checks).
        with action_helpers.atomic_output(
            args.runtime_copy, only_if_changed=False
        ) as tmp:
            tmp.close()
            shutil.copy2(args.o, tmp.name)


if __name__ == '__main__':
    sys.exit(main())
