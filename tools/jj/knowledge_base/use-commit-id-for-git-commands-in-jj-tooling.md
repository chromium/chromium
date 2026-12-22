---
name: tools/use-commit-id-for-git-commands-in-jj-tooling
description: "When querying Jujutsu (jj) revision metadata via jj_log or templates to pass to Git CLI commands (such as git fetch --shallow-exclude=...), extract and pass the Git commit hash (commit_id) rather than the Jujutsu change identifier (change_id)."
rubric: correctness
severity: should_fix
---

**Rule.** When querying Jujutsu (`jj`) revision metadata via `jj_log` or
templates to pass to Git CLI commands (such as `git fetch
--shallow-exclude=...`), extract and pass the Git commit hash (`commit_id`)
rather than the Jujutsu change identifier (`change_id`). Reserve `change_id` for
Jujutsu-native commands and change tracking.

**Why.** Jujutsu `change_id`s track logical changes across revision evolutions
within `jj` and are not recognized by Git. Passing a `change_id` to Git CLI
commands causes Git invocations to fail due to unknown revision or object
errors.

## Examples

Bad:

```cpp
history_limit = jj_log(
    revisions='parents(fork_point(parents(mutable())))',
    templates={'change_id': 'change_id'},
    ignore_working_copy=True,
)
args.append(f'--shallow-exclude={history_limit[0]["change_id"]}')
```

Good:

```cpp
history_limit = jj_log(
    revisions='parents(fork_point(parents(mutable())))',
    templates={'commit_id': 'commit_id'},
    ignore_working_copy=True,
)
args.append(f'--shallow-exclude={history_limit[0]["commit_id"]}')
```
