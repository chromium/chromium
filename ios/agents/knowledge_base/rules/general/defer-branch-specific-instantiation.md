---
name: ios/defer-branch-specific-instantiation
description: Defer costly allocations, side-effecting calls, blocks, callbacks, and HandlerForProtocol lookups into the branch that uses them or after early returns
rubric: design
severity: nit
citations:
  - path: ios/architecture/commands.md
    heading: Type Safety and Command Handlers
    quote: '`HandlerForProtocol(dispatcher, ProtocolName)` verifies at runtime (`CHECK`) that `dispatcher` is currently dispatching for `ProtocolName` and returns `dispatcher` cast to `id<ProtocolName>`.'
---

**Rule.** Defer costly allocations, side-effecting calls, blocks, callbacks, and
`HandlerForProtocol` lookups into the branch that uses them or after early
returns. Use `if`/`else` or a ternary expression instead of computing a costly
fallback and overwriting it in a branch. Flag hoisted work only when deferring
avoids real wasted cost, side effects, or a premature `HandlerForProtocol`
`CHECK` without hurting readability. Do not flag cheap locals, property reads,
simple getters, or pointer lookups (like `GetForProfile`) hoisted for
readability, or values read before mutating code.

**Why.** Each path through a function should run only the costly or
side-effecting work it uses. Deferring allocations, callbacks, and side effects
avoids wasted work on untaken paths without sacrificing readable control flow.
`HandlerForProtocol` `CHECK`s that the dispatcher is dispatching for the
protocol, so a lookup hoisted above an early return can fail on a path that
never sends the command.

## Examples

Bad:

```cpp
// Variant 1: Precomputed fallback overwritten in a branch.
UIColor* ResolveAccentColor(int color_id, bool use_palette) {
  UIColor* color = BuildDefaultAccentColor(color_id);
  if (use_palette) {
    color = [[FooColorPalette alloc] initWithColorId:color_id].primaryColor;
  }
  return color;
}

// Variant 2: Command handler lookup hoisted above an early return.
- (void)showFooSheetIfEligible {
  id<FooCommands> fooHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), FooCommands);
  if ([self isOffTheRecord]) {
    return;
  }
  [fooHandler showFooSheet];
}

// Variant 3: Heap allocation hoisted above an early return.
void StartFooSync(FooService* service, bool enabled) {
  auto request = std::make_unique<FooSyncRequest>();
  if (!enabled) {
    return;
  }
  service->Start(std::move(request));
}
```

Good:

```cpp
// Variant 1: Build only the color that is returned.
UIColor* ResolveAccentColor(int color_id, bool use_palette) {
  return use_palette
             ? [[FooColorPalette alloc] initWithColorId:color_id].primaryColor
             : BuildDefaultAccentColor(color_id);
}

// Variant 2: Look up the command handler after the early return.
- (void)showFooSheetIfEligible {
  if ([self isOffTheRecord]) {
    return;
  }
  id<FooCommands> fooHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), FooCommands);
  [fooHandler showFooSheet];
}

// Variant 3: Allocate the request after the early return.
void StartFooSync(FooService* service, bool enabled) {
  if (!enabled) {
    return;
  }
  auto request = std::make_unique<FooSyncRequest>();
  service->Start(std::move(request));
}
```
