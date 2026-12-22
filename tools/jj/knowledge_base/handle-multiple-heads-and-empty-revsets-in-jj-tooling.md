---
name: tools/handle-multiple-heads-and-empty-revsets-in-jj-tooling
description: "When processing, pushing, or resolving revision sets in Jujutsu (jj) tooling (tools/jj/), check for empty revision sets and handle all branch heads (such as commits without mutable descendants) rather than indexing the first revision ([0]) and assuming a single linear commit chain."
rubric: correctness
severity: should_fix
---

**Rule.** When processing, pushing, or resolving revision sets in Jujutsu (`jj`)
tooling (`tools/jj/`), check for empty revision sets and handle all branch heads
(such as commits without mutable descendants) rather than indexing the first
revision (`[0]`) and assuming a single linear commit chain. Emit a fatal error
or diagnostic when a revision set resolves to empty, and iterate over all
distinct head commits when pushing or executing operations across the revset.

**Why.** Revision expressions can match multiple independent branches or resolve
to an empty set. Assuming a single linear chain and taking only the first commit
silently drops sibling branches from uploads and operations, while indexing into
an empty revision list causes runtime index errors.

## Examples

Bad:

```cpp
# Assuming a single linear head and non-empty result
to_upload = jj_log(revs, templates={'commit_id': 'commit_id'})
upload_head = to_upload[0]['commit_id']
cmd = ['git', 'push', 'origin', f'{upload_head}:refs/for/main']
run_command(cmd)
```

Good:

```cpp
to_upload = jj_log(
    revs,
    templates={'commit_id': 'commit_id', 'mutable_parents': MUTABLE_PARENTS},
)
if not to_upload:
  fatal(f'{revs} resolved to the empty set')

# Identify and upload all heads (commits without mutable descendants)
mutable_parents = {
    p for c in to_upload for p in c['mutable_parents']
}
for change in to_upload:
  if change['commit_id'] not in mutable_parents:
    cmd = ['git', 'push', 'origin', f'{change["commit_id"]}:refs/for/main']
    run_command(cmd)
```
