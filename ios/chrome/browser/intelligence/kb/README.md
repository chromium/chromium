# iOS Code Review Knowledge Base

> **Frozen — do not land new rules or rule exclusions here.** Land new rules and
> `//ios`-wide `exclude_rules` entries in
> [`//ios/agents/knowledge_base/`](/ios/agents/knowledge_base/README.md) instead
> (crbug.com/576358854). Once migration completes, this directory and the
> `mixins:` lines that point here will be removed.

This directory holds the knowledge base (KB) of code review rules for `//ios`.
Each rule is a short Markdown file that an automated reviewer evaluates against
the added lines of a CL; findings cite the rule by its `name` (for example
`[ios/coordinator-teardown-disconnects-mediator-in-stop]`).

The rules restate what the iOS documentation already requires — primarily
[`//ios/best_practices.md`](/ios/best_practices.md) and
[`//ios/architecture/`](/ios/architecture/README.md) — in a form that can be
matched to concrete code. When a rule and the documentation disagree, the
documentation wins and the rule must be fixed.

## Layout

```
ios/chrome/browser/intelligence/kb/
  COMMON_METADATA      # agentic_review capability_groups that wire the rules
  README.md
  chrome/              # rules specific to the //ios/chrome application layer
                       # (coordinators, mediators, consumers, commands, profiles,
                       # browser-scoped services, assets)
  general/             # rules for all of //ios (Objective-C++ and C++ hygiene,
                       # lifetimes, GN/DEPS, testing, comments)
```

`COMMON_METADATA` groups the rules by the files they apply to
(`path_expression`, matched against the repository-relative paths modified by a
CL) and is generated from the rule metadata; edit it by hand only to adjust a
rule's scope.

## Opting a directory in

All directories under `//ios` are already automatically reviewed with the
reviewed rules in
[`//ios/agents/knowledge_base/`](/ios/agents/knowledge_base/README.md) via
`//ios/DIR_METADATA`.

While the remaining experimental (unreviewed) rules in this directory finish
migrating to `//ios/agents/knowledge_base/`, a directory under `//ios` can
optionally opt in to them by adding only this directory's `COMMON_METADATA`
mixin to its `DIR_METADATA` (do not re-import
`//ios/agents/knowledge_base/COMMON_METADATA`, which is already inherited from
`//ios/DIR_METADATA`):

```
# //ios/chrome/browser/<feature>/DIR_METADATA
# TODO(crbug.com/576358854): Remove //ios/chrome/browser/intelligence/kb/COMMON_METADATA
# once the knowledge base has fully landed in //ios/agents/knowledge_base/.
mixins: "//ios/chrome/browser/intelligence/kb/COMMON_METADATA"
```

Rules apply to the files of that directory (and its subdirectories) that match
their path expressions. A directory can suppress an inherited rule with
`exclude_rules` in its own `agentic_review` block. See
[`//ios/agents/knowledge_base/README.md`](/ios/agents/knowledge_base/README.md)
and the
[DIR_METADATA documentation](https://chromium.googlesource.com/infra/infra/+/main/go/src/infra/tools/dirmd/README.md)
for details.

## Rule format

````
---
name: ios/<slug>              # cited in findings; the file is <slug>.md
description: <one-sentence summary of when and how the rule applies>
rubric: design                # correctness | safety | security | design |
                              # readability | testing | perf | change_scope
severity: should_fix          # blocking | should_fix | nit
citations:                    # optional governing doc/header references
- path: ios/best_practices.md
  heading: <Section Heading>
  quote: <Verbatim excerpt supporting the rule>
---

**Rule.** What to do or not do, precisely enough to be checked.

**Why.** The rationale, ending with a `See ...` pointer to the governing
documentation when one exists.

## Examples

Bad:

```cpp
// A minimal snippet showing the anti-pattern.
```

Good:

```cpp
// The same snippet, fixed.
```
````

Conventions that every rule follows:

- One convention per rule; prose wrapped at 80 columns; symbols in backticks.
- `blocking` is reserved for rules the documentation states as must/never or
  that prevent crashes and use-after-free; style conventions are `should_fix` or
  `nit`.
- Examples use real `//ios` APIs (verified against `origin/main`) or obvious
  placeholders (`FooMediator`, `kFooConstant`); no internal project names.
- Objective-C examples follow the Objective-C conventions (`BOOL`, acronyms in
  capitals such as `URL`); C++ examples follow Chromium C++ style.

## Adding or changing rules or exclusions

This directory is frozen. Do not add or edit rules or `exclude_rules` here;
`//ios`-wide inherited-rule exclusions (`exclude_rules`) and new or updated KB
rules live in
[`//ios/agents/knowledge_base/`](/ios/agents/knowledge_base/README.md) instead.
