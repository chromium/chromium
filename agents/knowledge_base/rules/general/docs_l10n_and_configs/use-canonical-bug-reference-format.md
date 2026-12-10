---
name: general/use-canonical-bug-reference-format
rubric: readability
severity: nit
---

**Rule.** Use canonical public bug formats in comments, TODOs, and docs:

- TODOs: `TODO(crbug.com/<id>): Description.` (or
  `TODO: crbug.com/<id> - Description.`, without a second colon).
- Bug links: `crbug.com/<id>` or `https://crbug.com/<id>`.
- Internal-only bugs: `b/<id>` only when the issue is not publicly visible.
- Bug-filing links: `https://issues.chromium.org/issues/new?...`.
- Avoid in new or edited lines: direct or account-indexed IssueTracker URLs
  (`issues.chromium.org/issues/<id>`, `issues.chromium.org/u/<n>/issues/<id>`),
  retired Monorail URLs (`bugs.chromium.org/p/chromium/...`), and corp-only
  forms (`crbug` without `.com`, `g-issues.chromium.org`, or `go/` unless
  explicitly targeting Googlers).

**Why.** Corp-only hostnames fail outside Google's network, `/u/<n>/` links
force a specific multi-login session index, and Monorail URLs rely on legacy
redirects.

## Examples

Bad:

```python
# TODO: crbug.com/40192027: Remove once all callers are migrated.
# See https://issues.chromium.org/u/1/issues/368070343
# File bugs at https://g-issues.chromium.org/issues/new?component=1456789
```

Good:

```python
# TODO(crbug.com/40192027): Remove once all callers are migrated.
# See https://crbug.com/368070343
# File bugs at https://issues.chromium.org/issues/new?component=1456789
```
