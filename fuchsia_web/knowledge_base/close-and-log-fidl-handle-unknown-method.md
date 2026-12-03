---
name: fuchsia_web/close-and-log-fidl-handle-unknown-method
description: "Log the unknown method ordinal and close/handle unknown FIDL calls properly in Fuchsia handle_unknown_method overrides."
rubric: correctness
severity: should_fix
---

**Rule.** When implementing Fuchsia FIDL server `handle_unknown_method`
handlers, log the unknown method ordinal (e.g. `metadata.method_ordinal` or
`ordinal`) along with the interface name using `LOG(ERROR)`. When provided a
completer (`fidl::UnknownMethodCompleter::Sync& completer`), explicitly close
the channel by calling `completer.Close(ZX_ERR_NOT_SUPPORTED)` rather than
leaving the completer uninvoked.

**Why.** In Fuchsia FIDL C++ bindings, flexible methods dispatch unknown
ordinals to `handle_unknown_method`. Failing to invoke the completer can leave
the client hanging awaiting a response or leave the channel in an unhandled
state, while closing with `ZX_ERR_NOT_SUPPORTED` cleanly terminates the
interaction and logging the method ordinal facilitates diagnosing protocol
version mismatches.

## Examples

Bad:

```cpp
void CastResolver::handle_unknown_method(
    fidl::UnknownMethodMetadata<fuchsia_component_resolution::Resolver>
        metadata,
    fidl::UnknownMethodCompleter::Sync& completer) {
  LOG(ERROR) << __func__;
}
```

Good:

```cpp
void CastResolver::handle_unknown_method(
    fidl::UnknownMethodMetadata<fuchsia_component_resolution::Resolver>
        metadata,
    fidl::UnknownMethodCompleter::Sync& completer) {
  LOG(ERROR) << "Unknown method called on CastResolver. Ordinal: "
             << metadata.method_ordinal;
  completer.Close(ZX_ERR_NOT_SUPPORTED);
}
```
