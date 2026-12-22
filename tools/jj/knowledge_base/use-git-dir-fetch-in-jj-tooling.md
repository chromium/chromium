---
name: tools/use-git-dir-fetch-in-jj-tooling
description: "In Jujutsu (jj) tooling and synchronization scripts, locate the underlying Git repository root via jj git root and execute git --git-dir=<path> fetch rather than using jj git fetch."
rubric: correctness
severity: should_fix
---

**Rule.** In Jujutsu (`jj`) tooling and synchronization scripts, locate the
underlying Git repository root via `jj git root` and execute `git
--git-dir=<path> fetch` rather than using `jj git fetch`.

**Why.** `jj git fetch` exhibits behavioral and refspec differences compared to
standard Git fetch, particularly across secondary Jujutsu workspaces. Querying
the Git root via `jj git root` and passing `--git-dir` directly to `git fetch`
guarantees consistent and predictable refspec fetching across both primary and
secondary workspaces.

## Examples

Bad:

```cpp
# Invoking jj git fetch directly in the workspace
run_jj(['git', 'fetch', '-b', 'main', '--remote', 'origin'],
       ignore_working_copy=True)
```

Good:

```cpp
# Query the git root and invoke git fetch with explicit --git-dir
git_dir = run_jj(['git', 'root'],
                 ignore_working_copy=True,
                 stdout=subprocess.PIPE,
                 text=True).stdout.strip()
run_command(['git', f'--git-dir={git_dir}', 'fetch', 'origin', 'main'])
```
