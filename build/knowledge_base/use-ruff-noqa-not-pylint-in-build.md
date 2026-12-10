---
name: build/use-ruff-noqa-not-pylint-in-build
rubric: readability
severity: nit
---

**Rule.** Python under `//build` is linted by Ruff (`CheckRuff` in
`build/PRESUBMIT.py`), not Pylint. Flag new `# pylint: disable=...` comments
(use `# noqa: <CODE>` instead; the colon is required), bare `# noqa` comments
without a rule code, and `# noqa` comments made obsolete by the change. When a
suppression is not obvious, add a trailing reason comment (e.g.
`# noqa: <CODE>  # <reason>`).

**Why.** Ruff ignores `# pylint: disable` directives, bare `# noqa` suppresses
every diagnostic on the line, and stale suppressions hide future regressions
(`build/.ruff.toml` does not enable `RUF100`).

## Examples

Bad:

```python
sys.path.append(_BUILD_ANDROID)
import devil_chromium  # pylint: disable=wrong-import-position

try:
    os.remove(stamp_path)
except FileNotFoundError:  # noqa: E722
    pass
```

Good:

```python
sys.path.append(_BUILD_ANDROID)
import devil_chromium  # noqa: E402

try:
    os.remove(stamp_path)
except FileNotFoundError:
    pass
```
