# Finch Object Sanitizer

Finch Object Sanitizer (FOS) selectively mitigates memory safety issues
(such as Use-After-Free) at runtime for targeted allocation call sites by
routing allocations from specified sites into PartitionAlloc's intended-leak
root.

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
