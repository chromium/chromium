# `repro.json` (version 1)

Every report attaches one `repro.json` with everything a machine needs to
reproduce the bug, so the report itself stays plain prose for humans. Every key
is required; use JSON `null` for "none". Unknown extra keys only give a tip.

## Keys

| Key                | Allowed values                                                                                                |
| ------------------ | ------------------------------------------------------------------------------------------------------------- |
| `version`          | `1`                                                                                                           |
| `environment`      | `chrome-desktop` or `d8` (automated), or a manual environment (below)                                         |
| `binary`           | `chrome` or `d8`; `null` for manual environments                                                              |
| `build`            | `asan`, `release`, `dcheck`; `msan`, `ubsan`, `hwasan`, `mte`, `official` go to a human                       |
| `flags`            | List of switches, may be `[]`. d8 puts `--run-as-security-poc` (or `--run-as-sandbox-security-poc`) first     |
| `poc`              | Attached `poc.html`, `index.html`, or `poc.js`; `null` when `server` serves the page inline                   |
| `server`           | `{"file": "server.py", "port": 8000}` or `null`                                                               |
| `patch`            | `"patch.diff"` (reproduction aid, never a fix) or `null`                                                      |
| `proposed_fix`     | Attached `.diff` / `.patch` with `fix` in the name, or `null`                                                 |
| `operating_system` | Non-empty list of `Linux`, `Windows`, `macOS`, `Android`, `ChromeOS`, `iOS`, `Fuchsia` (`Linux` preferred)    |
| `arch`             | `x64`, `arm64`, `x86`, `arm`                                                                                  |
| `chrome_version`   | `x.x.x.x`; d8 also accepts a V8 version `x.x.x`                                                               |
| `crash_log`        | Attached symbolized trace (`asan.txt`, `logcat.txt`, `tombstone.txt`) or `null`; recommended, tip only        |
| `preconditions`    | Short setup description (policy, profile, `chrome://flags`, `/etc/hosts`, hardware, other software) or `null` |
| `user_interaction` | `null` when the PoC needs no input with the listed `flags`; otherwise each gesture a person must make         |

Rules worth knowing:

- A `server.port` other than `8000` blocks automated reproduction only;
  `py.server_contract` checks that the script listens on the stated port.
- An attached `patch.diff` or `*fix*` diff must be declared.
- Turning off the sandbox in `flags` (`--no-sandbox`, `--disable-gpu-sandbox`,
  `--no-zygote-sandbox`, `--disable-seccomp-filter-sandbox`,
  `--disable-namespace-sandbox`, `--disable-setuid-sandbox`) fails report
  quality only: a bug that needs the sandbox off is not a security bug.
- Selecting SwiftShader in `flags` (`--use-angle=swiftshader`,
  `--use-angle=swiftshader-webgl`, `--use-vulkan=swiftshader`,
  `--enable-unsafe-swiftshader`) fails both report quality and automated
  reproduction.
- `debug` (`is_debug=true`) is not supported for `chrome` or `d8`. Use `dcheck`
  (`is_asan=false is_debug=false dcheck_always_on=false v8_dcheck_always_on=true`)
  for V8 `DCHECK` crashes. `is_debug=true` in the report's build arguments fails
  report quality.
- An ASan build with `DCHECK`s on is not supported. `asan` with a `crash_log`
  that shows only a V8 `DCHECK` failure fails, and `is_asan=true` next to
  `dcheck_always_on=true` or `v8_dcheck_always_on=true` in the report's build
  arguments fails report quality. Set `dcheck_always_on=false` in ASan and
  release builds; it defaults to `true` in builds that are not official builds.
- `release`, `official`, `dcheck`, or `mte` with a sanitizer trace in
  `crash_log` fails.
- `mte` is a build that shows the crash through Arm memory tagging (MTE). It
  needs `"arch": "arm64"`, and a human reproduces it.
- `null` for `user_interaction` or `preconditions` fails when the report steps
  say "click" or edit `/etc/hosts`.
- `user_interaction` is `null` when the PoC triggers with no input when run with
  the listed `flags`. Otherwise it lists each gesture a person must make (click,
  key press, permission grant, install). A text that says no gesture is needed
  (`"None"`, `"None with these flags"`) fails; put explanations in the report.
- For `chrome-desktop`, a `user_interaction` other than `null` routes the report
  to a human (`auto_repro: MANUAL`). For `d8` it fails report quality.

## Attachment names

| Purpose                    | Name                                               |
| -------------------------- | -------------------------------------------------- |
| HTML entry                 | `poc.html` or `index.html` (also with `server.py`) |
| d8 entry                   | `poc.js`                                           |
| HTTP server                | `server.py`                                        |
| Reproduction aid           | `patch.diff`                                       |
| Proposed fix (triage only) | Any `.diff` / `.patch` with whole-word `fix`       |
| VRP flag proof             | `vrp-flag.json`, `poc.html`                        |
| VRP flag crash PoC         | `poc-asan.html` or `poc-mte.html`                  |
| Anything else              | Flat descriptive names; no archives, no folders    |

## Manual environments

Valid reports that a human reproduces (`auto_repro: MANUAL`). Set `binary: null`
and add the extra keys. If the bug also reproduces with desktop Linux `chrome`
or `d8`, suggest describing that setup instead.

| Environment        | Extra keys                                                                                                  |
| ------------------ | ----------------------------------------------------------------------------------------------------------- |
| `content_shell`    | `commit`, `gn_args`                                                                                         |
| `chrome-android`   | `device`, `os_version`, `package`, `apk`, `command_line` (may be `null`), `poc_delivery`                    |
| `android-webview`  | `device`, `os_version`, `webview_provider`, `host_app`, `webview_settings`                                  |
| `chrome-ios`       | `device`, `os_version`, `chrome_specific_code`                                                              |
| `chromeos`         | `device`, `os_version`, `channel`, `device_mode`, `account`, `entry_point`                                  |
| `chrome-extension` | `manifest_version`, `install_method`, `permissions`; `user_interaction` required; attach the unpacked files |
| `fuzzer`           | `fuzz_target`, `testcase`, `commit`                                                                         |

Unit and browser tests are not accepted as an environment.

## Examples

Standalone HTML:

```json
{
  "version": 1,
  "environment": "chrome-desktop",
  "binary": "chrome",
  "build": "asan",
  "flags": ["--enable-blink-features=MojoJS"],
  "poc": "poc.html",
  "server": null,
  "patch": null,
  "proposed_fix": null,
  "operating_system": ["Linux"],
  "arch": "x64",
  "chrome_version": "142.0.7444.59",
  "crash_log": "asan.txt",
  "preconditions": null,
  "user_interaction": null
}
```

Changes for other setups (keep the other keys):

```json
{"server": {"file": "server.py", "port": 8000}}
{"user_interaction": "Click Allow in the permission prompt, then press Enter."}
{"environment": "d8", "binary": "d8", "poc": "poc.js", "chrome_version": "13.2.152",
 "flags": ["--run-as-security-poc", "--allow-natives-syntax"]}
{"environment": "chrome-android", "binary": null, "operating_system": ["Android"],
 "arch": "arm64", "device": "Pixel 8", "os_version": "Android 15",
 "package": "com.android.chrome", "apk": "play-store", "command_line": null,
 "poc_delivery": "adb reverse tcp:8000 tcp:8000"}
```

VRP flag proof: attach four files. `repro.json` describes the crash PoC, as it
describes the PoC of any other report. The crash PoC is named `poc-asan.html`
when it crashes an ASan build (`"build": "asan"`) and `poc-mte.html` when it
crashes an MTE build (`"build": "mte"`). Attach only one of the two. `flags` in
`repro.json` holds only the switches that page needs: leave out
`--enable-blink-features=MojoJS` when the crash reproduces without it.
`vrp-flag.json` names the page that proves the controlled read or write in
`params.poc`; name that page `poc.html`. No config key names `vrp-flag.json`.

```json
{
  "flag": "read",
  "params": {
    "process": "browser",
    "poc": "poc.html",
    "chrome_version": "142.0.7444.59",
    "os": "linux",
    "arch": "x64",
    "command_line": ["--enable-blink-features=MojoJS"]
  }
}
```

Rules for a VRP flag proof (any broken rule fails both axes):

- `flag` is `read` or `write`. `params.process` is `browser`, `network`, `gpu`,
  or `renderer`.
- `params.poc` is an attached `.html` file other than `poc-asan.html` and
  `poc-mte.html`. The VRP FAQ asks for `poc.html`; another name is not a
  failure.
- `params.os` is `win`, `mac`, or `linux`, and `operating_system` in
  `repro.json` lists the same system (`win` = `Windows`, `mac` = `macOS`,
  `linux` = `Linux`), with every name spelled exactly as in the keys table.
- `params.arch` is `x64` or `arm64`, in any letter case.
- `params.chrome_version` equals `chrome_version` in `repro.json`, character for
  character.
- `params.command_line` is a list of switches that each start with `-`. It may
  be empty or left out.
- `repro.json` has `"build": "asan"` with `"poc": "poc-asan.html"`, or
  `"build": "mte"` with `"poc": "poc-mte.html"` (lowercase). Only one of the two
  pages is attached. It also has `"environment": "chrome-desktop"`,
  `"patch": null`, and `"server": null`. Its `flags` has at most 64 switches of
  at most 1024 characters, and no `--vrp-flags`.
- Each of the two JSON files is at most 64 KiB.
- A valid proof goes to a human (`auto_repro: MANUAL`). A proof with a failed
  `auto_repro` check is `NOT_READY`.
