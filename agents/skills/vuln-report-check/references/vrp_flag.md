# VRP flag proof (`vrp-flag.json`)

A report that proves a controlled read or write with Chrome's `--vrp-flags`
switch attaches four files. Two show that the bug is real, as in any other
report, and two show the higher impact. The
[VRP FAQ](../../../../docs/security/vrp-faq.md#Demonstrating-controlled-read-or-write)
describes the program; this file is the exact format the checker applies.

| File                              | What it is                                                       |
| --------------------------------- | ---------------------------------------------------------------- |
| `poc-asan.html` or `poc-mte.html` | Crash PoC: a minimized page that crashes an ASan or an MTE build |
| `repro.json`                      | How to run the crash PoC ([format](repro_config.md))             |
| `poc.html`                        | Page that proves the controlled read or write                    |
| `vrp-flag.json`                   | What `poc.html` proves and how to run it                         |

Attach only one crash PoC. Use an MTE crash PoC only where an ASan build is not
feasible for the issue. Attaching `vrp-flag.json` is what marks a VRP flag
report; no `repro.json` key names it.

## `vrp-flag.json`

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

| Key                     | Allowed values                                                                                                |
| ----------------------- | ------------------------------------------------------------------------------------------------------------- |
| `flag`                  | `read` or `write`                                                                                             |
| `params.process`        | `browser`, `network`, `gpu`, or `renderer`                                                                    |
| `params.poc`            | Attached `.html` page other than the crash PoC. The VRP FAQ asks for `poc.html`; another name does not fail   |
| `params.chrome_version` | `x.x.x.x`, equal to `chrome_version` in `repro.json` character for character                                  |
| `params.os`             | `win`, `mac`, or `linux`; `operating_system` in `repro.json` lists the same one (`Windows`, `macOS`, `Linux`) |
| `params.arch`           | `x64` or `arm64`, in any letter case                                                                          |
| `params.command_line`   | List of switches that each start with `-`; may be empty or left out                                           |

`poc.html` runs with the switches in `params.command_line`, not with `flags`
from `repro.json`. A page that uses Mojo needs `--enable-blink-features=MojoJS`
there.

## `repro.json` in a VRP flag report

`repro.json` describes the crash PoC only. It follows the
[usual format](repro_config.md), with these extra rules:

- `"build": "asan"` with `"poc": "poc-asan.html"`, or `"build": "mte"` with
  `"poc": "poc-mte.html"`, in lowercase.
- `"environment": "chrome-desktop"`, `"patch": null`, and `"server": null`.
- `operating_system` spells every name exactly as in the keys table of the usual
  format.
- `flags` holds only the switches the crash PoC needs: leave out
  `--enable-blink-features=MojoJS` when the crash reproduces without it. It has
  at most 64 switches of at most 1024 characters, and no `--vrp-flags`.

## Other rules

- Each of the two JSON files is at most 64 KiB.
- Each page is checked the way Chrome loads it; see [poc_html.md](poc_html.md).
- Any broken rule fails both axes. A valid proof goes to a human
  (`auto_repro: MANUAL`). A proof with a failed `auto_repro` check is
  `NOT_READY`.

## Keeping the rules in sync

The same rules are written in three places. Change them together:

- this file;
- `_vrp_flag_problems` in `checks/repro_config.py`;
- "Demonstrating controlled read or write" in the VRP FAQ.

Chrome's report intake applies the same rules, so tell the owners of this skill
when a rule changes.
