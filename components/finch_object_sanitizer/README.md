# Finch Object Sanitizer

Finch Object Sanitizer (FOS) selectively mitigates memory safety issues
(such as Use-After-Free) at runtime for targeted allocation call sites by
routing allocations from specified sites into PartitionAlloc's intended-leak
root.

## Enabling

FOS is controlled by the `FinchObjectSanitizer` `base::Feature` (disabled by
default) and its `config` field-trial parameter. When the feature is disabled,
the parameter is empty, or no configured block matches the current process
type, no allocator shim dispatch is installed.

### Limitations

- FOS only takes effect in builds where PartitionAlloc is the `malloc()`
  implementation and the allocator shim receives `alloc_token` IDs
  (`use_partition_alloc_as_malloc` and `shim_supports_alloc_token`). This
  excludes component, sanitizer, Cronet and Windows debug builds, and builds
  with `optimize_for_size`, which is the default on Android (except
  `is_high_end_android`), CastOS and Fuchsia. See
  `//build/config/sanitizers/alloc_token.gni`.
- On Apple platforms only C++ `operator new` call sites can be hardened. The
  `alloc_token` variants of `malloc()`, `calloc()`, `realloc()` and the other C
  allocation functions go through the malloc zone, which does not receive the
  token.
- The intended-leak root has no thread cache and no MTE tagging, and never
  reuses a freed slot. Hardening a frequently used allocation site therefore
  adds lock contention and makes memory use grow for as long as the process
  runs.

## Configuration format

Configuration is a JSON object mapping process-type patterns to dictionaries of
`alloc_token` IDs (base-10 unsigned integers, excluding reserved token `0`) to
mitigation names:

```json
{
  "*": {
    "100": "intended_leak"
  },
  "renderer": {
    "200": "intended_leak"
  },
  "utility.network*": {
    "300": "intended_leak"
  }
}
```

### Supported mitigations

- `"intended_leak"`: routes allocations to PartitionAlloc's intended-leak root.

Only exact canonical names are accepted; unknown names are logged and dropped.

### Process matching and precedence

Blocks matching the current process type (`base::allocator::GetProcessTypeIdentifier()`)
are merged in descending specificity order:

1. Longest matched prefix first across exact `process_type` matches, dotted
   base-type matches (e.g. `"utility"` for `"utility.<subtype>"`), and
   trailing-`*` prefix wildcards (e.g. `"utility.network*"`).
2. On equal matched prefix length, literal matches take precedence over
   wildcards (e.g. `"utility"` beats `"utility*"`).
3. The global `"*"` block last.

Earlier (more specific) valid entries take precedence over later ones for the
same token.
