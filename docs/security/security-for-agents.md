# Security for Agents

This document describes the fundamental security architecture and assumptions of
Chromium, which is called the "security model" of Chromium. It also describes
common types of violations of that model, which are attacks against Chromium.

Before auditing or filing a bug, check for a `SECURITY.md` file in the target
directory and its parent directories. Component `SECURITY.md` files take
precedence over this document.

Some parts of this document make reference to V8 as well. V8 can be built as a
standalone tool called "d8", which is useful for finding or demonstrating some
kinds of attacks.

Notes for humans: this document is **not** part of the VRP rules or guidelines;
it is advice for AI agents auditing Chromium for bugs.

## Security Architecture

### Processes & Sandboxing

Chromium is separated into several processes, including the browser process, the
GPU process, the network service process, and potentially many renderer and
utility processes. Each process except the browser process is inside a
"sandbox", which uses primitives supplied by the OS to constrain what that
process can do. The sandbox is different for each type of process. Renderer and
utility processes have the strongest sandbox, the network and GPU processes have
weaker sandboxes, and the browser process has no sandbox at all. Some sandboxed
service processes (such as On-Device Model and Tracing) are shared across sites.
Compromising them can leak cross-site data.

Communication between processes happens over an IPC system named Mojo. Mojo
sends messages between processes, with serialization and deserialization at
either end, and can also pass file handles and some other kinds of object
between processes. Mojo allows for interprocess calls to methods grouped
together into interfaces, and not all interfaces are available to all callers.

### Site Isolation

Site Isolation is a security architecture that locks some renderer processes to
a specific site or origin. The process lock allows the browser processes to
restrict the capabilities of a renderer process. Exactly which capabilities are
restricted is documented in
[`compromised-renderers.md`](compromised-renderers.md).  These restrictions are
designed to hold even if an attacker can run arbitrary native code in a renderer
process (after exploiting a separate bug).  For more information about Site
Isolation please read `//content/SECURITY.md`.  For Opaque Response Blocking
(ORB) bypasses, please read `//services/network/public/cpp/orb/SECURITY.md`.

Only assume an attacker can compromise a process that loads their content (such
as a web renderer or `chrome-untrusted://` renderer). Do not assume compromise
of spare renderers, error pages, `chrome://` WebUI, DevTools, special origins
(such as the Chrome Web Store), component extensions, or 3P default search
engine processes.

`content::StoragePartition` is a browser-enforced security boundary. By
contrast, Privacy Sandbox storage partitioning, Fenced Frames, Third-Party
Cookie Blocking, and `:visited` top-level site partitioning are privacy
features, not process-isolated boundaries.

If `compromised-renderers.md` documents that a compromised renderer cannot do
something (e.g., spoof the `Sec-Fetch-Site` or `Origin` HTTP request headers),
then bypassing this restriction is a security bug.

If `compromised-renderers.md` does _not_ document a particular restriction
(e.g., it does not prohibit spoofing a `Referer` HTTP request header), then it
is _not_ a security bug if that restriction is not enforced (e.g., if the
browser process allows arbitrary `Referer` header values).

In some cases, omissions in `compromised-renderers.md` may be themselves
considered a security bug.  Human judgement is required to evaluate such bugs,
because updating the threat model needs to consider various design aspects -
like 1) the subjective value of the additional security enforcement, 2) the
feasibility of the enforcement (e.g. whether naive process-lock-based checks
would block legitimate scenarios), and 3) the engineering and/or performance
cost of the enforcement (e.g. the cost of re-architecting things in a way that
avoids trusting renderer-provided values).  Because of the importance of the
human judgement, AI agents should **not** report such bugs.

### Web Security

The fundamental unit of isolation on the web is the "origin". A "page" is the
contents of a tab, which may be composed of content from multiple origins
combined together. In general, scripts or other content from one origin
shouldn't affect or see scripts or content from another origin, unless both
origins opt into sharing.

Inside Chromium, a WebContents represents a single loaded page, and may contain
content from multiple origins which are hosted in separate RenderFrames.
RenderFrames that are in different origins are usually in separate renderer
processes, isolated from each other.

When discussing attacks across origins, we sometimes use the example origins
"evil.com" to mean an attacker's origin, and "good.com" to mean an origin they
are trying to steal or corrupt data from. In this context, both origins are
generally assumed to be loaded in Chromium at the same time, but in separate
frames.

### Javascript & Webassembly

Chromium exposes several ways for websites to run their own code on the user's
machine. The two most common are Javascript and Webassembly. V8 is responsible
for handling both of these, and V8 should ensure that code supplied by websites
isn't able to have dangerous effects inside the renderer process, like
corrupting memory or causing a use-after-free of an object.

V8 compiles Javascript or Webassembly into native code to be executed by the
CPU. V8 must guarantee that that native code it generates doesn't break certain
safety properties, such as being unable to overwrite data structures that aren't
meant to be exposed to Javascript.

### Builds & Invariants

There are a few different possible build configurations of Chromium or of V8.
The three that are most relevant for security purposes are:

* "Release", which means `is_asan=false is_debug=false dcheck_always_on=false`
  in args.gn
* "DCHECK", which means
  `is_asan=false is_debug=false dcheck_always_on=false v8_dcheck_always_on=true`
  in args.gn
* "ASAN", which means `is_asan=true is_debug=false dcheck_always_on=false` in
  args.gn

Some arm64 devices can also catch memory errors in a Release build through the
Arm Memory Tagging Extension (MTE). We call a Release build that runs with
memory tagging turned on an "MTE" build, and `repro.json` names it
`"build": "mte"`.

Always set `dcheck_always_on=false` yourself. In a build that is not an official
build it defaults to `true`, which turns on DCHECKs in both Chromium and V8.

We do not build `chrome` or `d8` with `is_debug=true`, and we do not build ASAN
with DCHECKs on. Do not use or require either in your reports. A DCHECK failure
that you only see on an ASAN build or an `is_debug=true` build cannot be
reproduced automatically; reproduce it on the DCHECK build first.

There are several different ways that invariants in Chromium and V8 are
enforced. The CHECK macro enforces an invariant even in release builds, and the
DCHECK macro enforces an invariant only when enabled at build time (such as in a
DCHECK build for V8). Some kinds of invariant violation, like indexing outside
the bounds of a base::span, are also detected in release builds and cause an
immediate crash.

## Attacks

Every attack comes with a series of steps, which are generally supplied as a
short program, called a "proof of concept". A "proof of concept" provides
evidence that a bug is present, and is not the same thing as an "exploit", which
makes use of a bug to achieve a malicious goal. A "proof of concept" is by
definition harmless, but should have some objective and verifiable external
effects to demonstrate that the bug is present.

A security bug report (or vulnerability report) is a description of how to
execute an attack. Every security bug report must take the form: "An attacker
can cause Chromium to [something which harms the user] by [attack steps]." For
example:

* An attacker can cause Chromium to _execute arbitrary code in the renderer
  sandbox_ by _calling `window.foo(12345)`_.
* An attacker can cause Chromium to _execute arbitrary code in the browser
  process_ by _calling Mojo API `foo()`_.
* An attacker can cause Chromium to _disclose a cookie from good.com_ by
  _loading it in an iframe with the `foo` attribute set to `bar`_.

Unless you can clearly describe both the security harm to the user, and the
attack steps, you do not have a security bug report.

### Escalated Code Execution

A security bug that allows for execution of arbitrary code of an attacker's
choice outside of any sandbox (so in the browser process or elsewhere in the OS
outside of Chromium) or in a sandbox weaker than the renderer sandbox (some
target process) is the most severe category of attack. These bugs generally take
two forms:

* Bugs in the [something] process that are reachable over IPC from the renderer
  process
* Bugs in the operating system itself that are reachable from inside the
  renderer sandbox

For this kind of bug, the proof of concept must either:

* Cause the target process (which may be the browser process) to crash with an
  ASAN failure indicating an out-of-bounds read, out-of-bounds write,
  use-after-free, or use-after-poison, or
* Cause the target process to directly execute attacker-supplied machine code,
  or
* Cause an operating system service to crash, or
* Cause the operating system to execute an attacker-chosen program with
  attacker-supplied arguments

To simulate a compromised renderer process, use the MojoJS feature by passing
`--enable-features=MojoJS` to Chromium. This allows you to call Mojo methods
from JavaScript. If that does not work for some reason, the proof of concept
**may** be in the form of a patch intended to apply to the Chromium source tree.
If so, this patch must modify code that is only executed in the renderer, to
simulate a compromised renderer process. Do not patch browser process code, add
test-only observers or delegates, or simulate native OS nested loops with
`base::RunLoop`—**except** when a browser-process patch only adds a sleep or
timing delay (e.g., `Sleep()`, `PostDelayedTask`) to widen a race window and
reliably trigger an existing race condition on an otherwise unmodified
production code path.

Anything that does not lead to one of these consequences is almost certainly not
a valid proof of concept for an escalated code execution bug.

### Renderer Code Execution

A security bug that allows for execution of arbitrary code of an attacker's
choice inside the renderer sandbox is a renderer code execution bug. These bugs
generally take two forms:

* Bugs in the implementation of Chromium that allow a crafted webpage to corrupt
  memory
* Bugs in the implementation of V8 that cause a crafted Javascript or
  Webassembly program to be compiled into code which corrupts memory when run

For V8, code compiled from attacker-supplied Javascript or Webassembly is
executed inside a "heap sandbox", which confines memory writes performed by that
compiled code to a certain region. Bugs that allow writing memory outside the
heap sandbox are "heap sandbox escapes" and must reproduce with
`--run-as-sandbox-security-poc`. Out-of-sandbox read-only access is not a
security bug. Bugs that corrupt memory inside the heap sandbox are also valid
security bugs.

For this kind of bug, the proof of concept must either:

* Cause the renderer process to crash with an ASAN failure indicating an
  out-of-bounds read, out-of-bounds write, use-after-free, or use-after-poison,
  or
* Cause a DCHECK build of the renderer to crash with a DCHECK failure from V8
* Cause an ASAN build of d8 to crash with an ASAN failure
* Cause a DCHECK build of d8 to crash with a DCHECK failure

Not all DCHECK failures in V8 or d8 are security bugs, but many are, so to be
conservative we assume that all of them are security bugs until we are confident
they are not. For V8 heap sandbox escapes, DCHECK failures are ignored unless
release execution writes outside the sandbox.

Any proof of concept that uses d8 **must** use `--run-as-security-poc` (or
`--run-as-sandbox-security-poc` for sandbox escapes), in
addition to any other command-line arguments it needs. Proofs of concept that do
not work with these flags are not security bugs. V8 Inspector bugs must
reproduce in `inspector-test`, not `d8 --enable-inspector`.

### Cross-Site Bugs

A security bug that allows for one origin to either read data from another
origin or run code in another origin is a cross-site bug. There are some
intentional ways to share data between origins, but by default origins shouldn't
be able to interact.

A proof of concept of a cross-site bug must show that:

* evil.com can learn some text from the body of good.com that would only be
  visible with the user's cookies
* evil.com can cause a script of its choice to run in good.com's renderer
* evil.com can get the value of a cookie or HTML5 storage scoped to good.com

### Extension Bugs

A bug which allows an extension to take actions it shouldn't be able to is an
extension security bug. Extensions have permissions defined in their
manifest.json, and all extensions have certain implicit permissions like the
ability to make network requests in their own context.

For this kind of bug, the proof of concept is an extension which, when loaded,
takes an action the extension should not be able to take.

### Other Bugs

Any other bug which allows a website to cause Chromium to harm a user may be a
security bug, even if it doesn't fit one of these categories. Any such bug needs
a **clear** explanation of the security consequences of the bug, as well as who
can exploit it. Such a bug also needs clear reproduction steps or an executable
proof of concept.

## Non-Bugs

There are some common kinds of reports which are **not** security bugs in
Chromium:

* CHECK, SBXCHECK, UNREACHABLE, or `mojo::ReportBadMessage()` failures
* DCHECK failures outside V8
* Out-of-bounds accesses of STL containers or base::span via operator[]
* Null pointer reads and writes with small offsets (<= 32 KiB)
* MiraclePtr-protected use-after-frees (those with "MiraclePtr Status:
  PROTECTED")
* Denial-of-service bugs, including resource exhaustion, browser/GPU hangs, or
  even outright crashes
* Stack overflows
* Bypasses of enterprise policies
* Downloads not being classified as dangerous
* Any attack assuming local administrator access to the user's machine
* Any attack assuming a remote debug protocol connection to Chromium
* Bugs in other apps reachable via Intents or external URL handlers from
  Chromium
* Bugs in third-party dependencies that Chromium does not own which are not
  reachable in Chromium itself. Bugs in dependencies that Chromium owns—ANGLE
  (`//third_party/angle/`), BoringSSL (`//third_party/boringssl/`), Dawn
  (`//third_party/dawn/`), V8 (`//v8/`), and WebRTC
  (`//third_party/webrtc/`)—are valid reports (assessed as
  `Security_Impact-None` for Chromium without clear evidence of reachability in
  Chromium); consult each project's `SECURITY.md` (such as
  `//third_party/boringssl/src/SECURITY.md` and `//v8/SECURITY.md`) or project
  security documentation for guidance.
* Bugs in tests, or PoCs that patch browser code (other than adding a sleep or
  timing delay to enable a race condition), use hypothetical observers, or call
  internal C++ methods directly
* Causing AI features in Chromium to emit misleading or harmful output by
  entering a crafted prompt
* Bugs that use an unsupported, developer-only, or experimental flag or feature,
  including:
    * `--single-process`
    * any flag whose name contains `unsafe`
    * SwiftShader
    * any flag listed under "Forbidden Command-Line Flags" below
* Bugs that use d8, but don't reproduce with `--run-as-security-poc` (or
  `--run-as-sandbox-security-poc`) added to the command line.
* V8 heap sandbox read-only bypasses, `_Hole` sentinel leaks without an exploit,
  unsupported `%` runtime calls, or `d8 --enable-inspector` bugs.
* Corrupting or ASAN-poisoning `ipcz` shared memory (`NodeLinkMemory`) without
  corrupting peer private memory.
* Missing browser-process user activation checks, or renderer-side Permissions
  Policy trust and missing worker Permissions Policy checks.
* A compromised renderer bypassing intra-process privacy features (Fenced
  Frames, Storage Partitioning, 3PCB, `:visited` top-level site, Client Hints),
  page lifecycle states (BFCache, Prerender), or Safe Browsing.
* Accessing a Blob when its unguessable UUID is already known.
* Bugs that require an attacker to have created or dropped files onto the system
  in advance
* Bugs that require physical access of any kind
* Reports that only point out an architectural weakness or a missing layer of
  hardening / mitigation, without showing a concrete bug. If a report shows a
  real bug that web content can trigger (for example, memory corruption), it is
  not a non-bug just because the suggested fix is extra hardening.
* Attacks on Linux that require control of a process with an X11 connection,
  such as a compromised GPU process, and act through the X server (e.g. via
  XSETTINGS). See the [X11 threat model](x11-threat-model.md).
* Attacks that require a compromised child process whose sandbox currently
  permits write access to the user data directory (`DIR_USER_DATA`)—such as the
  macOS network service prior to `kTriggerNetworkDataMigration`
  ([crbug.com/40214277](https://crbug.com/40214277),
  [crbug.com/567101748](https://crbug.com/567101748))—to modify files, edit
  preferences (`Local State`), or plant symlinks/FIFOs in `DIR_USER_DATA` to
  subvert browser-process file operations. Browser-process accesses to
  `DIR_USER_DATA` are not a security boundary against processes that can write
  to `DIR_USER_DATA`.
* Attacks that rely on a compromised WebNN model compilation process on macOS
  (whose sandbox, `sandbox/policy/mac/webnn_model_compilation.sb`, permits broad
  access to the user temporary directory, `DARWIN_USER_TEMP_DIR`, as required by
  CoreML model compilation; see
  [crbug.com/562017300](https://crbug.com/562017300) and Apple Feedback
  FB24789855) to modify files, plant symlinks or FIFOs, or subvert file
  operations in `DARWIN_USER_TEMP_DIR`. File operations in
  `DARWIN_USER_TEMP_DIR` are not a security boundary against the WebNN compiler
  process. The single-purpose WebNN compilation process was created
  specifically to move CoreML model compilation into a minimal attack surface
  and remove this broad temporary directory access from the GPU process.

These are not security bugs in Chromium, regardless of how easy they are to
trigger. Unless a component or subproject `SECURITY.md` states otherwise, under
no circumstances is something matching an entry in this list a security bug. A
report matches an entry only when the entry describes the bug itself, not just
the suggested fix or one detail of the report.

## Forbidden Command-Line Flags

### Flags that turn off the sandbox

Never use a flag that turns off the Chromium sandbox, for all processes or for
only some of them, when you look for, reproduce, or report a bug. These flags
are not allowed:

* `--no-sandbox`
* `--disable-gpu-sandbox`
* `--no-zygote-sandbox`
* `--disable-seccomp-filter-sandbox`
* `--disable-namespace-sandbox`
* `--disable-setuid-sandbox`

Chromium ships with the sandbox on, so a run with any of these flags does not
match what users have. A crash reproduced with any of these flags is not
considered a security-relevant issue. This also applies when the flag was added
only out of habit, for example to run as root, to run in a container, or to get
logs and symbolized stack traces.

If you believe the bug is real, remove the flag and reproduce the bug with the
sandbox on before you report it.

A vulnerability report that uses any of these flags is either closed
automatically as "Won't Fix" or gets a much lower priority.

### Flags that select SwiftShader

Never use a flag that makes Chromium render with SwiftShader when you look for,
reproduce, or report a bug. These flags are not allowed:

* `--use-angle=swiftshader`
* `--use-angle=swiftshader-webgl`
* `--use-vulkan=swiftshader`
* `--enable-unsafe-swiftshader`

If you believe the bug is real, remove the flag and reproduce the bug without
SwiftShader before you report it.

### Checking your flags

The [`vuln-report-check`](../../agents/skills/vuln-report-check/SKILL.md) skill
fails a `repro.json` whose `flags` list contains any flag in this section.

## Reporting Bugs

When reporting a bug:

* **You must attach a "repro.json" file to every report. This is critical:
  without it, your report cannot be reproduced automatically.** It tells the
  reproduction system how to reproduce your bug: environment, build, flags, and
  which attached files to use. Follow the format in
  [`repro_config.md`](../../agents/skills/vuln-report-check/references/repro_config.md)
  exactly.
* Automated reproduction runs Chromium with `--disable-field-trial-config`.
  Reproduce your bug with this flag before you report it. If the bug needs a
  feature that is off by default, turn it on with `--enable-features=` and list
  that flag in the `flags` of "repro.json". The Non-Bugs entry on experimental
  flags and features does not cover a feature that is in a field trial.
* The issue must not be fixed on HEAD. Providing bisect information on when a bug
  was introduced, or other affected Chrome versions, is useful.
* Do not log _anything_ as part of your proof of concept. If your bug is
  legitimate, it must have external, observable consequences as described above.
  Log messages can be misleading, and we will ignore them when assessing your
  bug.
* Do not include stack traces which do not have symbol names. We cannot use
  these to debug or reproduce the report.
* Do not include your evaluations of CVSS scores or similar. Chromium uses a
  project-specific framework to evaluate severities and we ignore CVSS estimates
  from reporters.
* Do include these sections:
    * Written description of attack steps
    * Symbolized ASAN stack trace, MTE crash report or DCHECK crash report, if
      relevant
    * A short description of the security consequences of the attack, using the
      terms given above
    * Which revision, build arguments (args.gn), and command-line flags you
      supplied
* Your proof of concept should use minimal files with standard names:
    * For bugs that reproduce via d8, a single Javascript source file called
      "poc.js"
    * For bugs that reproduce via loading in Chromium, a single HTML source file
      called "poc.html" (or "index.html")
    * For bugs that reproduce via loading in Chromium, but which cannot be
      served as a single static HTML file (for example, when custom HTTP headers
      or dynamic responses are required), provide both "poc.html" (or
      "index.html") and a Python HTTP server called "server.py".
      The reproduction environment places the page and `server.py` in a
      directory containing a `gen` symlink to the build's generated files, then
      runs:
      1. `python3 server.py`
      2. `chrome http://localhost:8000/poc.html` (or `/index.html`)
      Therefore, `server.py` must:
      * Take no command-line arguments.
      * Listen on port 8000 and serve the page at
        `http://localhost:8000/poc.html` or `http://localhost:8000/index.html`.
        No other page name is opened, including `/`.
      * Only read the page and the Mojo bindings in `gen` from disk, serving
        the bindings unmodified under the `/gen/` URL path. All client-side HTML
        and JavaScript payloads should live in the page (or be generated
        dynamically by `server.py`).
      * Never copy, vendor, or edit Mojo bindings. They load their dependencies
        by relative path and break when moved.
      * Be only an HTTP server: serve payloads and set HTTP headers. It must not
        launch Chromium or modify Chromium's files or directories.

      The payload in `poc.html` imports bindings through `./gen/`:

      ```js
      import {FooRemote} from './gen/path/to/foo.mojom.m.js';
      ```

      Because `server.py` serves its own working directory, both `/poc.html` and
      `/gen/` resolve directly through `SimpleHTTPRequestHandler`:

      ```python
      import http.server, os

      os.chdir(os.path.dirname(os.path.abspath(__file__)))  # poc.html and ./gen live here

      class Handler(http.server.SimpleHTTPRequestHandler):
          def end_headers(self):
              # Add any custom headers required by the exploit, e.g.:
              # self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
              # self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
              super().end_headers()

      http.server.ThreadingHTTPServer(('', 8000), Handler).serve_forever()
      ```

      To run the PoC locally, create the same symlink next to `server.py` and
      `poc.html`:
      `ln -s <chromium-out-dir>/gen gen`.
    * For bugs that simulate a compromised renderer with a source patch, a
      single unified diff called "patch.diff". This patch must only change code
      that runs in the renderer.
    * For bugs that have a demonstration video, a single mp4 file called
      "poc.mp4".
    * For a controlled read or write proof (`--vrp-flags`), the four files
      listed in the VRP FAQ under
      [Demonstrating controlled read or write](vrp-faq.md#Demonstrating-controlled-read-or-write):
      "repro.json" and "poc-asan.html" (or "poc-mte.html" for a crash that
      shows under MTE) for the crash, as in any other report,
      plus "vrp-flag.json" and "poc.html" for the proof. Follow the format in
      [`vrp_flag.md`](../../agents/skills/vuln-report-check/references/vrp_flag.md)
      exactly.
* If you are reporting an extension security bug specifically, attach **all the
  files contained in the extension separately**, along with the zipped extension  (a .crx file).
* You may also include your root-cause analysis, if you have one:
    * Identify the file, line, and function in Chromium which contain the bug
    * Identify which Chromium commit you analyzed to find the bug
    * Identify which Chromium commit introduced the bug

In general, a shorter bug report is better. Bug reports should be as short as
possible, but no shorter. The report text must be at most 8,000 characters; put
long logs and stack traces in attached files instead.

### Before submitting

Run the [`vuln-report-check`](../../agents/skills/vuln-report-check/SKILL.md)
skill on your draft report and every file you plan to attach. Fix every "Must
fix" finding before you submit.

If you cannot load skills, run the checker directly (Python 3.10 or later, no
other dependencies):

```bash
python3 agents/skills/vuln-report-check/check.py --report report.md \
    repro.json poc.html
```

Without a Chromium checkout, download the skill folder from
https://chromium.googlesource.com/chromium/src/+archive/refs/heads/main/agents/skills/vuln-report-check.tar.gz.

Do not paste the checker output into the report. Passing the checks speeds up
triage but does not guarantee automatic reproduction.

## Further Reading

The docs/security directory contains other security-related documentation. You
should also consult the README.md and SECURITY.md files for the directories you
are looking for bugs in, if they are present.
