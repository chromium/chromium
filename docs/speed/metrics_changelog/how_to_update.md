# How to Update Web Vitals Changelogs

The guidelines, inclusion criteria, and format for updating the changelogs in
this directory live in the
[`update-web-vitals-changelog`](/agents/skills/update-web-vitals-changelog/SKILL.md)
skill, which serves as both the human reference and the AI agent skill.

## Using with an AI Agent

Enable the `update-web-vitals-changelog` skill (and optionally
[`chrome-releases`](/agents/skills/chrome-releases/SKILL.md) for Chrome
milestone and Stable release-date lookups and
[`crbug`](/agents/skills/crbug/SKILL.md) for public bug-visibility checks)
following [`//agents/skills/README.md`](/agents/skills/README.md). Agents
working in this directory also auto-discover [`AGENTS.md`](AGENTS.md).

## Reviews

Send changelog CLs to
[`//third_party/blink/renderer/core/timing/OWNERS`](/third_party/blink/renderer/core/timing/OWNERS).
Changes to `docs/speed/metrics_changelog/*.md` also automatically notify the
`speed_metrics_changelog` group in [`//WATCHLISTS`](/WATCHLISTS).
