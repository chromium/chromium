# Quarantined AI Agent Harness Infrastructure

## Overview

This directory contains the generic, subsystem-agnostic AI Agent Harness
infrastructure for Chromium. The purpose of this harness is to:

1. Provide supplemental information to agents that is not inherently possible by
   the agent alone. Or, would require a lot of searching (and thus context
   wasting) to find.
2. Provide a basic design / plan / implement / review model to aid in
   ai-assisted development that span multiple conversations and CLs.

The harness provides a per-project structure:

- A location to document all directories / code locations relevant to a product
  area that is easily available to agents, and a way to find this from those
  code locations.
- A location to put supplemental information for developing in a product area
  (like non-obvious testing procedures, project-specific procedures, etc).
- A project agent that automatically loads the above context.

The harness provides shared:

- Templates for designs, plans, and reviews
- Multi-CL project orchestration skill
  ([harness-project](skills/harness-project/SKILL.md))
- Doc writing skill ([harness-doc-writer](skills/harness-doc-writer/SKILL.md))
  and design reviewing agent
- Shared code review agents
  ([`code_reviewer.md`](/agents/agents/code_reviewer.md) and
  [`security_reviewer.md`](/agents/agents/security_reviewer.md)) and skills
  ([`code-review`](/agents/skills/code-review/SKILL.md) and
  [`security-review`](/agents/skills/security-review/SKILL.md)), registered in
  `_harness/agents.json` and `_harness/skills.json`
- Project harness bootstrap
  ([harness-bootstrap](skills/harness-bootstrap/SKILL.md)) and updater
  ([harness-updater](skills/harness-updater/SKILL.md)) skills

Finally, this provides a place to put all skills & agents a team member of this
project should have included for agentic work in their area (in the
`_agents/skills.json` and `_agents/agents.json` files).

The harness is **quarantined** within `components/webapps/_agents/_harness/` as
a pilot implementation. By keeping reusable templates, personas, and skills
self-contained here, initial changes avoid modifying the shared repository root
while remaining structurally identical for future promotion.

## Directory Structure

```
_harness/
├── README.md                 # This file
├── DESIGNS.md                # Standard design doc template
├── PLANS.md                  # Standard execution plan template
├── REVIEWS.md                # Design/plan review lenses & report format
├── agents.json               # Manifest registering harness and shared personas
├── agents/                   # Reusable review personas (Markdown)
│   └── chromium_design_reviewer.md # Independent design & plan reviewer
├── skills.json               # Manifest registering harness and shared skills
├── skills/                   # Reusable harness skills
│   ├── harness-bootstrap/    # Project harness skeleton scaffolder
│   ├── harness-doc-writer/   # Design/Plan authoring & review loop
│   ├── harness-project/      # Design -> Plan -> Stack -> Chain Review
│   └── harness-updater/      # Link audit & freshness maintenance
├── designs/                  # Harness's own design documentation
│   └── 2026-08-25-webapps-ai-harness-mvp-design.md  # (historical MVP)
└── plans/                    # Harness's own execution plans
    └── 2026-08-25-webapps-ai-harness-mvp-plan.md    # (historical MVP)
```

## Goals

- Standardize a way to structure supplementary agent documentation.
- Standardize a place for a project/team to put custom or recommended
  skills/agents that all team members should have available.
- Facilitate project-specific agent (backed by a project skill) that contains
  pointers to all relevant context for a project in Chromium.
- Facilitate the design - plan - implement agentic development model.

## Non-Goals

- Exhaustively document how to write code or tests in Chromium, or for that
  product area.
- Document rules, methods, procedures, etc that the model can already inherently
  know or do.

## Multi-CL Project Workflow

The [harness-project](skills/harness-project/SKILL.md) skill drives multi-CL
projects through five phases:

1. **Design:** Author a [design](DESIGNS.md) using [REVIEWS.md](REVIEWS.md)
   standards until human approval.
2. **Plan:** Create an [execution plan](PLANS.md) and audit milestone splits.
3. **Milestone loop:** Implement, test, and code-review each stacked CL.
4. **Chain review:** Audit the full stack and refine branches autonomously.
5. **Closeout:** Hand off for Gerrit review and run
   [harness-updater](skills/harness-updater/SKILL.md).

```mermaid
flowchart LR
  subgraph human["Human-gated"]
    design["1. Design"]
  end
  subgraph auto["Autonomous"]
    plan["2. Plan"] --> inner["3. Milestone loop<br/>(implement → code review)"]
    inner --> outer["4. Chain review"]
    outer -. "plan / split / test / doc fix" .-> inner
  end
  design -- approved --> plan
  plan -. "design flaw" .-> design
  outer -- "design change or blocker" --> stop["Stop: escalate"]
  outer -- "chain approved" --> handoff["5. Hand off → Gerrit → closeout"]
```

## How to Use

Initially, the harness for a project should be extremely minimal (and can be
scaffolded by pointing your agent at
[`skills/harness-bootstrap/SKILL.md`](skills/harness-bootstrap/SKILL.md)).

- AGENTS.md files:
  - Start without 'rules' or 'gotchas'.
  - Simple directory mappings with links to the relevant agent/README.md/docs.
- <project>-dev Skill:
  - Starts minimal: links to the hub `AGENTS.md` and shared harness workflow
    skills.
- <project>\_agent agent:
  - Auto-includes the skill and AGENTS.md file as rules, and gives basic framing
    for the product area.

The 'harness-updater' skill attempts to help with changes to the harness. It
will automatically attempt to do things like fix broken links, but it is not
intended to suggest other changes (as the fact that it suggests them means they
usually don't need to be in there). However, when users determine information
should be in the project harness, it can help suggest where it should go.

The harness should only be added to if agents repeatedly miss key information or
make a mistake. In this case, try to imagine what information or context they
did not have, and ask the agent to use the harness updater skill to figure out
what should be changed to help. Think of everything here as *supplemental*
information.

### Choosing Where Information Lives

Place each piece of guidance in one authoritative location based on when agents
and contributors discover it:

1. **Hub and spoke `AGENTS.md` (zero-config, walk-up discovery):** Directory
   maps, explicit file-path links to on-demand docs and skills, and only
   cross-cutting "wrong-door" gotchas backed by repeated observed mistakes. Link
   skills by file path (repo-root-relative `/...` from spokes outside the hub
   directory), not bare skill name, so external agents that have not inherited
   `_agents/skills.json` can still read them.
2. **`README.md` and topic docs (zero-config, on-demand):** System architecture
   and data flows, with clickable links to key headers. Agents do not auto-load
   `README.md`; direct them to it with a clear trigger ("Before doing X, read
   Y") from `AGENTS.md` or `<project>-dev/SKILL.md`.
3. **Header comments (zero-config, read at call sites):** Per-class invariants,
   usage contracts, and deprecation pointers. Prefer compiler, visibility, or
   `DEPS` enforcement over prose when practical.
4. **`_agents/skills/<project>-dev/SKILL.md` (opt-in auto-load; zero-config via
   file link):** Team workflow, build, and testing procedures. Adopting
   `_agents/` manifests and `<project>_agent` is optional for teams whose main
   goal is guiding external or automated contributors rather than running the
   full multi-CL harness workflow.
5. **`COMMON_METADATA` `agentic_review` rules and skills (auto-run on every
   CL):** Colocate atomic yes/no checks in `knowledge_base/*.md` next to each
   `COMMON_METADATA` hub and narrow them with `content_patterns` when scoping
   broader directories. Because `content_patterns` only match added lines, omit
   `content_patterns` and scope by path whenever the bug is a missing call or
   check. When wiring a shared rule into another hub's `COMMON_METADATA`, add a
   `# Keep in sync with <file>` comment on each copied group. Reserve
   `review_capability_skills` for whole-control-flow checks, and keep review
   skills out of `_agents/skills.json` so they do not bloat interactive
   sessions. Split production and test rules with `path_expression_exclusion`.
   Overlap between authoring docs (prevention) and review rules (detection) is
   expected. Keep each authoring rule in only one of items 1 to 4.

### AGENTS.md files

Each project has a 'hub' AGENTS.md file, and then relevant directories can have
a 'spoke' AGENTS.md file that points back to the hub.

- 1-2 sentence summary.
- (spoke-only) Link to the 'hub' AGENTS.md file.
- Code architecture map of relevant directories, a brief summary of their
  responsibility, and a link to the AGENTS.md file (if exists) and README.md
  file (if exists)
  - This is usually hub-only, but it's totally ok for a spoke directory with its
    own subsystem folders to have this section. Especially if those subsystems
    aren't really relevant to the main hub project.
- A list of supplemental rules / gotchas / future plans for this directory /
  subsystem.
  - Note: Product-area workflows and deeper rules live in the product area
    skill. Because `_agents/skills.json` is opt-in, link that skill by file path
    (repo-root-relative `/...` from spokes outside the hub directory) from
    `AGENTS.md`, and keep short cross-cutting "wrong-door" gotchas in
    `AGENTS.md` when external contributors and agents also need to see them.

While not all agents eagerly load these, they are very visible to agents, and
should be kept as short and succinct as possible.

### \<project>-dev SKILL.md

Each project has a development skill. This is the place to put supplemental
information specific to the whole project or development in this product area.
As mentioned above, this is *supplemental* information, so it starts minimal,
linking to the hub `AGENTS.md` and shared harness workflow skills. Over time, it
is a good place to put common testing gotchas, non-obvious project styles,
procedures, etc.

### \<project>\_agent Agent

Each project has an agent, which automatically loads the hub AGENTS.md file and
\<project>-dev skill into context. It can also provide a place to provide some
minimal framing context if desired. The main goal here is that this agent
deterministically loads the project context, allowing for easy development or
reviewing immediately.

### `_agents/skills.json`

While listing the \<project>-dev skill, this also provides a place for the team
or TL to put skills they want ALL team members to have access to.

### `_agents/agents.json`

Similarly, while listing the \<project>\_agent, this provides a place for the
team or TL to put agents they want ALL team members to have access to.

### "Adding" a project to your AI config

To enable a project's harness in your workspace, add `"inherits"` entries for
`<PRODUCT_AREA_DIR>/_agents/agents.json` and
`<PRODUCT_AREA_DIR>/_agents/skills.json` to your workspace root `.agents/`
configuration files.

#### 1. Configure `.agents/agents.json`

Put an `"inherits"` entry for your project in your `.agents/agents.json` file:

```json
{
  "inherits": [
    {
      "path": "<PRODUCT_AREA_DIR>/_agents/agents.json"
    }
  ]
  , ... your other stuff...
}
```

Run from `src/`:

```bash
PRODUCT_AREA_DIR="<path from src/ to product area here>"
command -v jq >/dev/null 2>&1 || { echo "Error: jq is required but not installed." >&2; false; } && {
  mkdir -p .agents
  [ -s .agents/agents.json ] || echo "{}" > .agents/agents.json
  jq --arg p "${PRODUCT_AREA_DIR%/}/_agents/agents.json" \
    'if (.inherits // []) | any(.path? == $p) then . else .inherits += [{"path": $p}] end' \
    .agents/agents.json > .agents/agents.json.tmp && mv .agents/agents.json.tmp .agents/agents.json
}
```

#### 2. Configure `.agents/skills.json`

Put an `"inherits"` entry for your project in your `.agents/skills.json` file:

```json
{
  "inherits": [
    {
      "path": "<PRODUCT_AREA_DIR>/_agents/skills.json"
    }
  ]
  , ... your other stuff...
}
```

Run from `src/`:

```bash
PRODUCT_AREA_DIR="<path from src/ to product area here>"
command -v jq >/dev/null 2>&1 || { echo "Error: jq is required but not installed." >&2; false; } && {
  mkdir -p .agents
  [ -s .agents/skills.json ] || echo "{}" > .agents/skills.json
  jq --arg p "${PRODUCT_AREA_DIR%/}/_agents/skills.json" \
    'if (.inherits // []) | any(.path? == $p) then . else .inherits += [{"path": $p}] end' \
    .agents/skills.json > .agents/skills.json.tmp && mv .agents/skills.json.tmp .agents/skills.json
}
```

## Future Considerations

- Rules and information might become unnecessary without us knowing! Eval
  processes are likely required to know when removing rules is OK, but this is
  hard and would have to be per-project. For future thinking.

## Promotion Roadmap

Once this harness model is vetted in `components/webapps/` and adopted across
additional subsystems (e.g. `components/autofill/`, `components/omnibox/`), this
directory will be promoted to the repository root:

1. Move contents of `components/webapps/_agents/_harness/` to repo-root
   `_agents/`.
2. Update project `AGENTS.md` and manifests (`agents.json`, `skills.json`) to
   inherit from `_agents/`.
3. Update the `harness-bootstrap` scaffolder skill to inherit from `_agents/`
   and introduce the central `HARNESS_INDEX.md`.
