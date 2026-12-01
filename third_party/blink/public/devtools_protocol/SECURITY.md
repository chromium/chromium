# Chrome DevTools Protocol (CDP) Security Framework

This document outlines the security goals, boundaries, and threat model for the Chrome DevTools Protocol (CDP) and the DevTools Frontend. It is intended to help security researchers and AI agents understand the context around DevTools security and evaluate whether a finding constitutes an actionable vulnerability.

## Scope

This policy applies to the Chrome DevTools Protocol (CDP) `.pdl` schema definitions and protocol scripts in `//third_party/blink/public/devtools_protocol/`. It takes precedence over [Security for Agents](/docs/security/security-for-agents.md) for CDP protocol surface definitions in this directory.

Implementation directories on each side of the CDP process and trust boundaries maintain concise subcomponent delta guides, which take precedence over this protocol-level overview for their covered paths:
* [`//third_party/blink/renderer/core/inspector/SECURITY.md`](/third_party/blink/renderer/core/inspector/SECURITY.md) (Blink renderer inspector core, probes, and module inspector agents)
* [`//third_party/blink/public/mojom/devtools/SECURITY.md`](/third_party/blink/public/mojom/devtools/SECURITY.md) (cross-process DevTools Mojo interfaces and issue/console data types)
* [`//content/browser/devtools/SECURITY.md`](/content/browser/devtools/SECURITY.md) (Browser-process CDP target, session, and domain host)
* [`//content/services/devtools_media_encoding_service/SECURITY.md`](/content/services/devtools_media_encoding_service/SECURITY.md) (sandboxed Utility-process DevTools media encoding service)
* [`//chrome/browser/devtools/SECURITY.md`](/chrome/browser/devtools/SECURITY.md) (Chrome embedder DevTools bindings, workspace helpers, and remote debugging; `chrome.debugger` extension client hosts live in `//chrome/browser/extensions/api/debugger/`)
* [`//chrome/browser/resources/inspect/SECURITY.md`](/chrome/browser/resources/inspect/SECURITY.md) (`chrome://inspect` WebUI frontend resources)
* [`//components/devtools/SECURITY.md`](/components/devtools/SECURITY.md) (shared DevTools pipe and protocol-client helpers)
* [`//third_party/inspector_protocol/SECURITY.md`](/third_party/inspector_protocol/SECURITY.md) (`crdtp` CBOR/JSON parser, serializer, and command dispatcher)
* `//v8/src/inspector/SECURITY.md` (V8 Inspector JavaScript debugger, runtime evaluation, and profiler domains)

## DevTools Security Goals

### DevTools Frontend (and its extensions)
* **Opening DevTools should have no side-effects** (except a few well-defined cases, e.g., loading source maps) so that it doesn't leak user data over the network.
* **The DevTools Renderer is considered trusted.** We enforce that it has no direct network access (especially to load images) to protect this boundary. Because the DevTools renderer is inherently trusted, **a report that requires an attacker to already have access to a DevTools renderer is not considered a vulnerability.**

### Chrome DevTools Protocol (CDP)
* Access is explicitly controlled and authorized.
* Access is limited by the scope of attached targets (e.g., related targets like subframes or workers).
* Access is distinguished between CDP domains.
* Access to browser-level features and internal WebUI should be requested explicitly and never granted across a trust boundary (i.e., to a Chrome extension).
* It should **never** be possible to:
  * Run an executable file.
  * Interact with non-web parts of Chrome.
  * Interact with any other software outside of the browser.
  * Invoke the CDP implementation in the browser without a client attached.

## Evaluating Potential Vulnerabilities

When assessing a potential security issue, please consider the following:

1. **Initial Access Requires Trust:** All CDP and DevTools components require a specific, non-trivial user action to be active (e.g., user opens DevTools, installs a Chrome Extension, or runs Chrome with a debugging port or pipe).
2. **Trusted DevTools Renderer:** If a bug allows an attacker who already has access to the DevTools renderer to perform privileged actions, this is an expected behavior of the system, not a security bug.
3. **Data Access Outside Boundaries:** Providing access to data outside the security boundary (e.g., local filesystem paths) is acceptable if we can guarantee that the user *already has access to it*.
4. **Memory Corruption:** Memory corruption in the page renderer via DevTools/CDP is no more severe than memory corruption via regular JavaScript. However, memory corruption in the browser or DevTools renderer itself is a high-priority issue.
   * Per Chromium's [Severity Guidelines](/docs/security/severity-guidelines.md#TOC-High-severity), High Severity (`S1`) applies when an untrusted web page or compromised web renderer triggers memory corruption in the Browser process, the DevTools renderer, or the inspected renderer / V8 Inspector with minimal user interaction (e.g., opening DevTools), or escapes the renderer sandbox.
   * Per Chromium's [Severity Guidelines](/docs/security/severity-guidelines.md#TOC-Low-severity), Low Severity (`S3`) applies when triggering memory corruption or boundary bypasses requires complex manual steps in the DevTools UI or assumes an already-established CDP connection (such as a Chrome Extension with the `debugger` permission sending crafted CDP command sequences). Deterministic safe release `CHECK` or `SBXCHECK` crashes and non-V8 `DCHECK` failures reachable only via CDP commands without release memory corruption are functional bugs rather than security vulnerabilities.
   * Client capability boundaries across CDP are enforced in the Browser process via `content::DevToolsAgentHostClient`. Restricted clients (such as `chrome.debugger` extensions) cannot attach to the browser-wide target or disallowed target URLs, cannot read or write unauthorized host files, and cannot invoke trusted-only domains or unsafe operations.
5. **Social Engineering vs. Security:** Tricking a user into performing unsafe actions (e.g., pasting malicious code) is classified as a UX or social engineering problem, not a security vulnerability.
6. **AI-produced Output:** External links produced by LLM models in DevTools are not rendered clickable to minimize data exfiltration risk. Non-clickable links do not constitute an increased security risk and are evaluated the same way as social engineering issues.
7. **Detecting DevTools:** We make a best effort approach to prevent websites from detecting whether DevTools is open, but do not prioritize this. There are many subtle ways to detect DevTools, and while in many cases we can find workarounds, we avoid getting into an arms race that provides little user value.

### Out of scope (non-bugs)

This section is **additive** to //docs/security/security-for-agents.md and
//docs/security/rules.md. Absence from this list does not imply a finding is
out of scope.

* **Authorized target-control actions by trusted CDP clients:** Inspecting or mutating DOM, JavaScript runtime state, network requests/headers, or storage within the attached target's `StoragePartition`, or navigating/reloading the inspected tab from the bundled DevTools UI or an explicit `--remote-debugging-port` / `--remote-debugging-pipe` session, is intended product functionality. Reports demonstrating unauthorized cross-`StoragePartition` or cross-`Profile` data leaks, unauthorized host file access, or privilege escalation from an untrusted CDP client remain in scope.
* **Schema-only `.pdl` definitions without a reachable handler flaw:** Defining a command, parameter, or event in `//third_party/blink/public/devtools_protocol/*.pdl` is not a vulnerability on its own unless an implementing handler omits required client-trust, origin, or memory-safety checks.

## Reporting Vulnerabilities

To report a security issue, please follow the [Chromium security bug reporting guidelines](https://www.chromium.org/Home/chromium-security/reporting-security-bugs/). When filing your report, please mention that the issue is related to the Chrome DevTools Protocol or DevTools Frontend.

We recognize issues as vulnerabilities only when they violate the security goals and boundaries outlined above. Issues that have a security impact only when an attacker has already bypassed the DevTools renderer trust boundary or relies on social engineering are generally not treated as actionable security vulnerabilities.

Security vulnerabilities may be submitted directly via [Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review [Security for Agents](/docs/security/security-for-agents.md).
