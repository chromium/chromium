# Extensions Security

For information about the extensions security model, in particular what is and
is not considered a security vulnerability, refer to the
[extensions security FAQ](https://chromium.googlesource.com/chromium/src/+/main/extensions/docs/security_faq.md).

## Content Script Visibility Is Not a Security Boundary

**Keeping content script contents confidential from renderer processes in the
same `BrowserContext` is NOT within our threat model.** Content script delivery
does not guarantee per-site, per-frame, or per-process secrecy of script source
code or metadata.

Do **not** file security bugs for the following behaviors, even when framed as
information disclosure (such as CWE-200), a Same-Origin Policy violation, or a
Site Isolation bypass, and even when demonstrated with a compromised renderer:

* **Scripts for non-matching sites or frames:** A renderer process in the same
  `BrowserContext` having access to JavaScript, CSS, or metadata (names, IDs,
  URL patterns, or globs) for a content script that cannot execute on any site
  or frame loadable in that process (for example, due to `matches` rules,
  including in site-isolated subframe processes).
* **Secrets embedded in content scripts:** Reports that assume an app or
  extension developer places sensitive data, such as secret tokens or API keys,
  in a content script's inline code or referenced files. Extension development
  guidance warns developers against leaking data to renderer processes.
  Protecting such data is the developer's responsibility, not a browser security
  issue.
* **Partially handled script filtering:** Some paths that load content scripts
  restrict script delivery to certain renderer processes. This filtering is
  optional in terms of security. **Do not cite existing delivery filtering as
  evidence of an enforced security boundary or report unfiltered sibling paths
  as security bugs.**

These exclusions only cover the **confidentiality of content script contents
and metadata**. For example, the following are still considered issues:
unauthorized script *execution* in an uncompromised renderer process where match
rules or permissions forbid it, and unauthorized access to a file or resource by
laundering the load through content script loaders.
