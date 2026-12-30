# Severity Guidelines for Security Issues

[TOC]

Vendors shipping products based on Chromium might wish to rate the severity of
security issues in the products they release. This document contains guidelines
for how to rate these issues. Check out our
[security release management page](https://www.chromium.org/Home/chromium-security/security-release-management)
for guidance on how to release fixes based on severity.

This guide provides project-wide rules for Chromium. Before rating an issue,
also check any `SECURITY.md` file in the affected component's directory (or
ancestor directories) for component-specific threat models, mitigations, and
non-bugs.

Mitigating factors will generally reduce an issue's severity by one level:

* Unusual or unlikely user interaction will normally reduce severity by one
  level. This means interaction which may sometimes occur, but would not be
  typical of an average user engaging with Chrome or a particular feature in
  Chrome, nor could a user be easily convinced to perform by a persuasive web
  page (e.g., clicking "Request Desktop Site", dragging and dropping a file to
  a victim origin, or surviving a session restore).

Substantial mitigating factors will generally reduce an issue's severity by
two levels:

* Not web accessible, reliant solely on direct UI interaction to trigger.
* Requiring profile destruction or browser shutdown will normally reduce
  severity by two levels.
* Renderer contexts (sandboxed frames, PDF processes, MHTML
  subframes, or error page processes), which already lack access to sensitive
  site data.

Bugs that require implausible interaction, interactions a user would not
realistically be convinced to perform, will generally be downgraded to a
functional bug and not considered a security bug.

Conversely, we do not consider it a mitigating factor if a vulnerability applies
only to a particular group of users. For instance, a Critical vulnerability is
still considered Critical even if it applies only to Linux or to those users
running with accessibility features enabled.

Also note that most crashes do not indicate vulnerabilities. Chromium is
designed to crash in a controlled manner (e.g., with a ```__debugBreak```) when
memory is exhausted or in other exceptional circumstances.

## Critical severity (S0) {#TOC-Critical-severity}

Critical severity (S0) issues allow an attacker to read or write arbitrary
resources (including but not limited to the file system, registry, network,
etc.) on the underlying platform, with the user's full privileges.

Example bugs:

* Memory corruption in the browser process
  ([319125](https://crbug.com/319125#c10)) which is directly or indirectly
  reachable from web content without compromising the renderer.
* Memory corruption in an unsandboxed GPU process when it is reachable directly
  from web content without compromising the renderer
  ([1420130](https://crbug.com/1420130), [1427865](https://crbug.com/1427865)).
  ([On some platforms we consider the GPU process 'sandboxed'](../../docs/security/process-sandboxes-by-platform.md);
  web-reachable Android GPU bugs are always S0.)
* A bug that enables web content to read arbitrary local files
  ([962500](https://crbug.com/962500)).
* Exploit chains made up of multiple bugs that can lead from web contents to
  code execution outside of the sandbox ([416449](https://crbug.com/416449)).
  Note that the individual bugs that make up the chain can have lower severity
  ratings.

## High severity (S1) {#TOC-High-severity}

High severity (S1) vulnerabilities allow an attacker to execute code in the
context of, or otherwise impersonate other origins or read cross-origin data.

Bugs which would normally be critical severity with unusual mitigating factors
may be rated as high severity. For example, renderer sandbox escapes fall into
this category as their impact is that of a critical severity bug, but they
require the precondition of a compromised renderer. (Bugs which involve using
[MojoJS](../../mojo/public/js/README.md) to trigger an exploitable browser
process crash usually fall into this category). Only processes into which an
attacker can legitimately load their own content (e.g. a web renderer or
`chrome-untrusted://` renderer) may be assumed compromised as a precondition;
do not assume compromise of spare renderers, error pages, `chrome://` WebUI,
DevTools, special origins (e.g. Chrome Web Store), component extensions, or 3P
default search engine processes.

### Memory Safety

* A bug that allows arbitrary code execution within the confines of the sandbox.
  * memory corruption in the renderer process ([570427](https://crbug.com/570427)).
  * memory corruption in v8.
  * DCHECK correctness failures in v8 that reproduce with `--run-as-security-poc`.
  * memory corruption in the gpu process where it is sandboxed ([468936](https://crbug.com/468936)).
* Memory corruption in the browser process, DevTools renderer, or V8
  Inspector/heap via Chrome DevTools Protocol (CDP) with minimal user
  interaction (e.g., opening DevTools).
* Memory corruption in the browser or another high privileged process (e.g. a
  GPU or network process on a [platform where they're not sandboxed](../../docs/security/process-sandboxes-by-platform.md)),
  that can only be triggered from a compromised renderer,
  leading to a sandbox escape ([1393177](https://crbug.com/1393177),
  [1421268](https://crbug.com/1421268)).
* Compromising (from web content) a sandboxed service process shared across sites
  that handles cross-site or sensitive data (e.g., On-Device Model Service or Tracing
  Service).
* Controlled read of 16 or more bytes of data from the browser, gpu or network
  process by a compromised renderer.
* Memory corruption from web contents in the browser or another high privileged
  process (e.g. GPU or network process on a [platform where they're not sandboxed](../../docs/security/process-sandboxes-by-platform.md))
  that requires specific, but common, user interaction, such as granting a
  permission ([455735](https://crbug.com/455735)).
* Kernel memory corruption that could be used as a sandbox escape from a
  compromised renderer ([377392](https://crbug.com/377392)).

### Web Platform & UX

* A bug that allows full circumvention of the same origin policy. Universal XSS
bugs fall into this category, as they allow script execution in the context of
an arbitrary origin ([534923](https://crbug.com/534923)). (Site isolation bypasses
protected by the renderer process lock are not included.)
  * A universal XSS bypass is either a universal CSP bypass, a universal Strict
    CSP bypass or a universal TrustedTypes bypass.
  * A universal XSS bypass means that it allows arbitrary script execution: i.e.
    from arbitrary URLS, or from any HTTP/HTTPS URL, or from any data:/ URL, or
    any inline script.
  * A universal bypass does not require pre-conditions beyond the attacker have
    the ability to parser-insert elements or iframes (threat model for CSP).
* Site Isolation and privilege boundary bypasses:
  * Cross-site execution contexts unexpectedly sharing a renderer process or
    committing in an insufficiently isolated process
    ([863069](https://crbug.com/863069), [886976](https://crbug.com/886976)).
  * Cross-site, cross-`StoragePartition`, or cross-`Profile` data disclosure
    ([917668](https://crbug.com/917668), [927849](https://crbug.com/927849)),
    including leaking cross-origin Blob UUIDs or partitioned `:visited` link
    salts.
  * Injecting or intercepting input events across cross-origin or cross-process
    frames from a compromised renderer.
  * A compromised web renderer gaining access to extension APIs, or a
    compromised `chrome-untrusted://` / `<webview>` guest renderer gaining
    unauthorized `chrome://` WebUI capabilities.
  * Exposing Gaia OAuth2 tokens to unauthorized processes or web content.
* Complete control over the apparent origin in the omnibox where the misleading
  site can be interacted with ([76666](https://crbug.com/76666)).

### Other

* A bug in a standard install that allows a user to system privilege escalation
  with no preconditions.

## Medium severity (S2) {#TOC-Medium-severity}

Medium severity (S2) bugs allow attackers to read or modify limited amounts of
information, or are not harmful on their own but potentially harmful when
combined with other bugs. This includes information leaks that could be useful
in potential memory corruption exploits, or exposure of sensitive user
information that an attacker can exfiltrate. Bugs that would normally be rated
at a higher severity level with unusual mitigating factors may be rated as
medium severity.

A bug with the precondition of browser shutdown or profile destruction should
be considered to have a maximum severity of Medium (S2) and could potentially be
reduced by other mitigating factors.

Certain vulnerabilities in [sandboxed GPU shader compilers](#TOC-Sandboxed-shader-compilers)
should be marked as medium severity.

### Memory Safety

* V8 correctness issues where different compiler tiers return different results.
* V8 Heap Sandbox bypasses demonstrating out-of-sandbox write access
  (reproducible with `--run-as-sandbox-security-poc`). Out-of-sandbox read-only
  access is not considered a security bug.
* Vulnerabilities confined to the sandboxed WebNN Compiler process
  (`kWebNNModelCompilation`), or GPU process vulnerabilities that assume a
  compromised WebNN compiler process.
* Memory corruption that requires a specific extension to be installed
([313743](https://crbug.com/313743)).
* Memory corruption in the browser process, requiring a non-standard flag and
  user interaction ([1255332](https://crbug.com/1255332)).

### Web Platform & UX

* An HSTS bypass ([461481](https://crbug.com/461481)).
* A bypass of the same origin policy for pages that meet several preconditions
  ([419383](https://crbug.com/419383)).
* Exploiting an IPC or browser feature to navigate to disallowed privileged URLs
  (e.g., `chrome://` or `file://`).
* Bypassing `SameSite` cookie protections enforced via Site Isolation.
* Web-exposed `:visited` link leaks across partitions (excluding self-links)
  without a compromised renderer.
* A bug that allows arbitrary pages to bypass security interstitials, excluding
  HTTPS-first mode interstitials, for which a bypass is considered a functional,
  non-security bug.
  ([540949](https://crbug.com/540949)).
* A bug that allows an attacker to reliably read or infer complete browsing history
  ([381808](https://crbug.com/381808)).
* An XSS bypass that has one the following mitigating factors that makes it less
  severe than a universal XSS bypass:
  * The policy being bypassed is more lax than strict CSP, but does still
    provide some amount of mitigation (i.e. it does not use * or unsafe-inline).
  * The attacker script being allowed to execute is not arbitrary.
  * The bypass requires uncommon preconditions to happen beyond the threat model
    of CSP (i.e. more than the ability to parser insert elements).
* Complete control of the displayed omnibox url from a compromised renderer, while
  the site hosted in that renderer can receive user input and interaction.

### Other

* A bug in a standard install that allows breaking the user/user boundary on an
  OS where this is enforced, with no preconditions.

## Low severity (S3) {#TOC-Low-severity}

Low severity (S3) vulnerabilities are usually bugs that would normally be a
higher severity, but which have extreme mitigating factors or highly limited
scope.

### Memory Safety

* An uncontrolled single-byte out-of-bounds read in any process
  ([128163](https://crbug.com/128163)).
* Any out-of-bounds read in a renderer process
  ([281480](https://crbug.com/281480)). Note that ASAN READs
  are treated as WRITEs unless they are small-sized reads.
* Memory corruption in a renderer process that requires specific user
  interaction, such as dragging an object ([303772](https://crbug.com/303772)).
* Memory corruption in the browser process, triggered by a browser shutdown that
  is not reliably triggered and/or is difficult to trigger ([1230513](https://crbug.com/1230513)).
* Memory corruption in the browser process from a compromised renderer that
  requires browser shutdown to trigger.
* Memory corruption in the browser process which requires an extension with the
  debugger permission.
* Vulnerabilities in the V8 Inspector / DevTools requiring complex manual steps
  in the DevTools UI or assuming an already-established CDP connection.
* An uncontrolled uninitialized memory read in the browser, network or gpu
  process where the values are passed to a compromised renderer via IPC
  ([469151](https://crbug.com/469151)). Note that evidence of an
  controlled leak of 16 or more bytes of data from the browser, network or gpu
  process is High Severity.

### Web Platform & UX

* A bug that allows web content to draw over browser UI
  ([550047](https://crbug.com/550047)).
* A bug that reduces the effectiveness of the sandbox
  ([338538](https://crbug.com/338538)).
* Bypass requirement for a user gesture without a compromised renderer
  ([256057](https://crbug.com/256057)). (Missing browser-process user activation
  checks are not currently considered security bugs; see
  [40091540](https://crbug.com/40091540).)
* Partial CSP bypass. This is either:
  * The bypass of an extremely lax CSP ([534570](https://crbug.com/534570)).
  * or a CSP bypass that is very limited in scope (requires pre-conditions and
    does not allow arbitrary script execution).
* A limited extension permission bypass ([169632](https://crbug.com/169632)).
* An omnibox spoof where only certain URLs can be displayed, or with other
  mitigating factors ([265221](https://crbug.com/265221)).
* A UI spoof on a surface other than the omnibox or the site information panel
  ([421690383](https://issues.chromium.org/issues/421690383)), including a
  compromised renderer supplying unvalidated strings via IPC to secondary native
  UI surfaces (e.g., file picker dialog titles).
* A bug that allows an attacker to reliably read or infer limited browsing
  history.
* Cross-origin side channels or token leaks without direct data reads (e.g.,
  layout or cache sniffing, or leaking a `RemoteFrameToken` / `LocalFrameToken`
  to an unauthorized process).
* A bug that allows local network access without the LNA permission.
* Spoofs that hide important warnings under other obvious UI elements.
* Split-view dialog confusion.
* Clickjacking and enterjacking bugs of any kind (rapid clicks, holding
  down a key, etc) ([400923](https://issues.chromium.org/issues/40092362)). Any
  complex gestures or preconditions render these usability bugs and not security
  issues.
* FSA (File System Access API) blocklist bypasses.

## Can't impact Chrome users by default {#TOC-No-impact}

If the bug can't impact Chrome users by default, this is denoted instead by
the **Security-Impact_None** hotlist (hotlistID: 5433277). See
[the security labels document](security-labels.md#TOC-Security_Impact-None)
for more information. The bug should still have a severity set according
to these guidelines.

## Not a security bug {#TOC-Not-a-security-bug}

The [security FAQ](faq.md) covers many of the cases that we do not consider to
be security bugs, such as [denial of service](faq.md#TOC-Are-denial-of-service-issues-considered-security-bugs-)
and, in particular, null pointer dereferences with consistent fixed offsets.

## "MiraclePtr" protection against use-after-free {#TOC-MiraclePtr}

["MiraclePtr"](../../base/memory/raw_ptr.md) is a technology designed to
deterministically prevent exploitation of use-after-free bugs. Address
sanitizer is aware of MiraclePtr and will report on whether a given
use-after-free bug is protected or not:

```
MiraclePtr Status: NOT PROTECTED
No raw_ptr<T> access to this region was detected prior to the crash.
```

or

```
MiraclePtr Status: PROTECTED
The crash occurred while a raw_ptr<T> object containing a dangling pointer was being dereferenced.
MiraclePtr should make this crash non-exploitable in regular builds.
```

If a bug is marked `MiraclePtr Status:PROTECTED`, it is not considered a
security issue. It should be converted to type:Bug and assigned to the
appropriate engineering team as functional issue.

## Sandboxed GPU Shader Compilers {#TOC-Sandboxed-shader-compilers}

If a GPU shader compiler is in a separate process outside the GPU process and
sandboxed, the overall attack surface of a vulnerability in that specific
compiler may be much lower than an in-GPU-process shader compiler. Unlike the
renderer process, which can make hundreds of different IPCs to the browser
process, a well sandboxed shader compiler process can make a very limited number
of IPCs back to the GPU process. Furthermore, code execution in a sandboxed GPU
shader compiler is now limited to writing arbitrary shaders, which is a much
lower threat surface than code execution in the GPU process as a whole.

Currently, only the Metal shader compiler is in its own sandboxed process, so
vulnerabilities that would otherwise be high severity should be considered
medium severity if they are specific to that compiler.

Vulnerabilities specific to the Metal shader compiler will typically call into
the `MTLCompiler` in the stack trace, and a PoC will only be reproducible on
MacOS devices. An example of a stack trace specific to the metal shader compiler
can be found at ([40074630](https://crbug.com/40074630)).

## Prioritization {#TOC-SLOs}

### Critical (S0)

Critical Severity (S0) issues are normally assigned Priority **P0** and assigned
to the current stable milestone (or earliest milestone affected). For critical
severity bugs, [SheriffBot](https://www.chromium.org/issue-tracking/autotriage)
will automatically assign the milestone.

**For critical severity (S0) vulnerabilities, we aim to deploy the patch to all
Chrome users in under 30 days.**

Critical vulnerability details may be made public in 60 days, in accordance with
Google's general [vulnerability disclosure
recommendations](https://security.googleblog.com/2010/07/rebooting-responsible-disclosure-focus.html),
or [faster (7
days)](https://security.googleblog.com/2013/05/disclosure-timeline-for-vulnerabilities.html)
if there is evidence of active exploitation.

### High (S1)

High Severity (S1) issues are normally assigned Priority **P1** and assigned to
the current stable milestone (or earliest milestone affected). For high severity
bugs, [SheriffBot](https://www.chromium.org/issue-tracking/autotriage) will
automatically assign the milestone.

**For high severity (S1) vulnerabilities, we aim to deploy the patch to all
Chrome users in under 60 days.**

### Medium (S2)

Medium Severity (S2) issues are normally assigned Priority **P1** and assigned
to the current stable milestone (or earliest milestone affected). If the fix
seems too complicated to merge to the current stable milestone, they may be
assigned to the next stable milestone.

### Low (S3)

Low Severity (S3) issues are normally initially assigned Priority **P3**.
Milestones can be assigned to low severity bugs on a case-by-case basis, but
they are not normally merged to Stable or Beta branches.

After a bug has been at low severity (S3) for 30 days:

* It becomes exempt from the usual rule requiring security bugs to be assigned
  to a developer.
* It will be made visible to everyone in <edit-bug-access@chromium.org> (i.e.,
  all chromium committers), rather than just the security team.

This policy is intended to strike a balance between ensuring bugs are triaged
and fixed in a timely manner and ensuring that low severity bugs are visible for
opportunistic fixes by engineers who happen to be working in the affected area.

### Priority for in the wild vulnerabilities {#TOC-itw-pri}

If there is evidence of a weaponized exploit or active exploitation in the wild,
the vulnerability is considered a P0 priority - regardless of the severity
rating -with a SLO of 7 days or faster. Our goal is to release a fix in a
Stable channel update of Chrome as soon as possible.

### Security-Impact_None

Bugs which have **Security-Impact_None** are exempt from the usual fix timelines
given in this document. These bugs are often in experimental, prototype, or
unfinished features, some of which have very long development timelines, and
setting fix deadlines for them doesn't improve security outcomes for users.
Instead, teams are expected to fix these bugs before default-enabling these
features.
