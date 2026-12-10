---
name: build/format-links-in-build-docs
rubric: readability
severity: nit
---

**Rule.** Format links in Markdown docs so they work in Gitiles:

- Files in the same Gitiles repository: use relative or `/`-rooted paths, not
  `source.chromium.org`.
- Line links or search queries: use `source.chromium.org`, pinning line links to
  a commit with `;drc=<sha>` (never legacy `cs.chromium.org`).
- Separately checked-out `DEPS` repositories (e.g. `third_party/catapult`): use
  an absolute Gitiles URL.

**Why.** Gitiles only renders the current repository, so relative links into
`DEPS` subrepositories 404. Unpinned line links drift as files change, and
`cs.chromium.org` is a legacy redirect.

## Examples

Bad:

```markdown
See [writing_gn_templates.md](https://source.chromium.org/chromium/chromium/src/+/main:build/docs/writing_gn_templates.md),
[compile_java.py](https://cs.chromium.org/chromium/src/build/android/gyp/compile_java.py?l=30),
and the [devil README](/third_party/catapult/devil/README.md).
```

Good:

```markdown
See [writing_gn_templates.md](docs/writing_gn_templates.md),
[compile_java.py](https://source.chromium.org/chromium/chromium/src/+/main:build/android/gyp/compile_java.py;l=46;drc=5dc479e73c3c9c03b59f324b2e349b8bd008401f),
and the [devil README](https://chromium.googlesource.com/catapult/+/HEAD/devil/README.md).
```
