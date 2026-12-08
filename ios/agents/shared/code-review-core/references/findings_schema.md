# Findings Format

Write the review result to the `output` path as a single JSON object:

```json
{
  "verdict": "needs_work",
  "summary": "One paragraph: what the change does, the overall assessment, and the most important findings.",
  "kb_rules_matched": 12,
  "findings": [
    {
      "file": "ios/chrome/browser/foo/coordinator/foo_mediator.mm",
      "start_line": 101,
      "end_line": 104,
      "severity": "blocking",
      "rule_id": null,
      "message": "What breaks and when, in one sentence.\n\nThe evidence, then the fix."
    }
  ]
}
```

| Field                     | Meaning                                                                                                                         |
| ------------------------- | ------------------------------------------------------------------------------------------------------------------------------- |
| `verdict`                 | `lgtm` (no findings), `lgtm_with_nits` (only `nit` findings), or `needs_work` (any `blocking` or `should_fix` finding).         |
| `summary`                 | Plain text, no more than one paragraph.                                                                                         |
| `kb_rules_matched`        | The count printed by `resolve_kb.py`.                                                                                           |
| `findings`                | Ordered by severity (`blocking`, then `should_fix`, then `nit`).                                                                |
| `file`                    | Repository-relative path as it appears in the diff. Use `/COMMIT_MSG` for commit message findings.                              |
| `start_line` / `end_line` | Line numbers in the new version of the file (right side of the diff). Use the same value for single-line findings.              |
| `severity`                | `blocking` (crashes, use-after-free, data loss, broken behavior, or a `blocking` KB rule), `should_fix`, or `nit`.              |
| `rule_id`                 | The KB rule id (for example `ios/blocks-must-not-capture-strong-self`) when the finding comes from a KB rule, otherwise `null`. |
| `message`                 | Starts with `[rule_id]` when `rule_id` is set. Markdown, written as described in "Write the message" in `method.md`.            |
