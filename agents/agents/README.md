# Chromium Agents

This directory contains reusable agent and subagent definitions for Chromium
development.

## Agents

- [`code_reviewer.md`](code_reviewer.md): Subagent that reviews local diffs,
  commits, branches, or Gerrit CLs using
  [`code-review`](/agents/skills/code-review/SKILL.md) (with
  [`references/gerrit_review.md`](/agents/skills/code-review/references/gerrit_review.md)
  for Gerrit CLs), delegating in-tree rules review to
  [`ruled_code_reviewer.md`](ruled_code_reviewer.md) and security-sensitive
  changes to [`security_reviewer.md`](security_reviewer.md).
- [`ruled_code_reviewer.md`](ruled_code_reviewer.md): Subagent that audits
  changes against directory-specific in-tree Knowledge Base rules and review
  skills using [`ruled-code-review`](/agents/skills/ruled-code-review/SKILL.md).
- [`security_reviewer.md`](security_reviewer.md): Subagent that audits changes
  for security vulnerabilities and sibling variations using
  [`security-review`](/agents/skills/security-review/SKILL.md).

## Register Agents

[`agents/core_agents.json`](/agents/core_agents.json) registers a subset of the
agents in this directory, listed by file name in `include_only`. If your agent
setup adds that file to `inherits` in the checkout's `.agents/agents.json`, the
listed agents are picked up after your next sync. To register another agent, add
its file name to `include_only`.

Otherwise, run this from `src/` to add the inherit yourself:

```bash
mkdir -p .agents
[ -s .agents/agents.json ] || echo '{}' > .agents/agents.json
jq 'if (.inherits // []) | any(.path? == "agents/core_agents.json") then .
    else .inherits += [{"path": "agents/core_agents.json"}] end' \
  .agents/agents.json > .agents/agents.json.tmp &&
  mv .agents/agents.json.tmp .agents/agents.json
```

Team harness manifests can list `agents/agents` as an entry directly.
