# iOS Code Review Core

`code-review-core` reviews one diff of Chrome for iOS code and writes findings
as JSON. It is the shared review step used by code-review workflow skills (such
as local diff review and Gerrit review workflows).

Improvements to the review method, the checklist, or the KB resolution here
apply to all workflows that load it.

It lives in `shared/` rather than `skills/` on purpose: workflow skills load its
`INSTRUCTIONS.md` by path, and keeping it out of `skills/` stops agents from
discovering it as a standalone, user-facing skill.

Diffs from nested repositories only get the rules their own `DIR_METADATA` chain
imports: the forced iOS KB applies to `ios/` paths only. Repositories that are
not in the local checkout get no KB rules (`--local-files=remote`).

## Contents

| Path                            | Purpose                                                                                                                                                                                                                                                                                                                    |
| ------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `INSTRUCTIONS.md`               | Inputs, outputs, and steps.                                                                                                                                                                                                                                                                                                |
| `scripts/resolve_kb.py`         | Resolves KB rules and domain skills for a diff without `dirmd` (Git checkouts only). Besides the `DIR_METADATA` chain, always applies the iOS KB to `ios/` diffs (`FORCED_IOS_KB_METADATA`). Other KB rules, including `agents/knowledge_base/rules/general/`, only apply through `DIR_METADATA` imports, as with `dirmd`. |
| `references/method.md`          | How to review.                                                                                                                                                                                                                                                                                                             |
| `references/checklist.md`       | iOS items not covered by KB rules, plus a safety net for high-severity topics.                                                                                                                                                                                                                                             |
| `references/kb_checker.md`      | Brief for the KB Checker subagent.                                                                                                                                                                                                                                                                                         |
| `references/findings_schema.md` | Output format.                                                                                                                                                                                                                                                                                                             |

## Testing

```bash
PYTHONDONTWRITEBYTECODE=1 vpython3 scripts/resolve_kb_unittest.py
```
