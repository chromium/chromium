---
name: ios/hook-up-coordinator-presentation-methods
description: Wire new or refactored coordinator presentation methods, commands, and test utilities to active callers from the integration point inward, and delete orphaned methods
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Ordering Stacked CLs
    quote: When splitting a feature across a chain of CLs, start from the integration point in existing code and build inward. For example, when adding a new UI feature, introduce the coordinator and wire it into its parent coordinator first, then add the view controller and mediator in follow-up CLs.
  - path: ios/best_practices.md
    heading: Modifying Existing and Legacy Code
    quote: Fix small issues in code you touch—typos in comments or identifiers, method grouping, or dead methods and classes. When deleting dead code, also delete any newly unreferenced helpers, `#import` directives, and `BUILD.gn` dependencies.
  - path: docs/cl_tips.md
    heading: Encapsulate complexity, but don’t over-abstract
    quote: However, do not over-design abstractions for an unknown future. Allowing for extensibility when it’s not necessary, creating abstractions where something concrete would suffice, or reaching for a design pattern when something simpler would work equally well adds unnecessary complexity to the codebase.
---

**Rule.** Wire new or refactored coordinator presentation methods, protocol
commands, `AppInterface` endpoints, and test utilities to active callers in the
same CL. Do not land speculative methods, empty stubs, or test accessors ahead
of callers. When splitting a feature across stacked CLs, build inward from the
integration point (for example, wire a coordinator into its parent before adding
its view controller and mediator). Check the CL description before flagging
uncalled entry points; skip intentionally split stacked or preparatory CLs and
shared base test-fixture helpers. When removing call sites, delete orphaned
methods and `*ForTesting()` / `*_for_testing()` accessors with their
declarations.

**Why.** Dynamic dispatch, external linkage, and test-only visibility prevent
the compiler from catching uncalled Objective-C methods, `AppInterface` helpers,
and test accessors. Building stacked CLs inward from the integration point keeps
every new entry point exercised and reviewable in context. Removing orphaned
methods and test accessors keeps public headers and test interfaces aligned with
active behavior. See `ios/best_practices.md#ordering-stacked-cls` and
`ios/best_practices.md#modifying-existing-and-legacy-code`.

## Examples

Bad:

```cpp
// Variant 1: Presentation method defined but never wired into routing logic.
// In foo_flow_coordinator.mm:
- (void)showSubmenu {
  [_childMenuCoordinator start];
}
// In foo_flow_mediator.mm:
- (void)flowStepDidComplete {
  // Bug: nothing ever invokes -showSubmenu.
  [self.fooFlowHandler completeFlow];
}

// Variant 2: Uncalled EarlGrey AppInterface helper or stub ahead of callers.
@interface FooAppInterface : NSObject
+ (BOOL)isFooUndoEnabled;  // No test callers in the change.
@end
- (void)cancelFooRequest {
  // TODO(crbug.com/123456): Wire stub ahead of integration.
}

// Variant 3: Retaining dead test accessor after removing its last caller.
// In foo_data_model.h (after migrating tests off this accessor):
FooSubUpdater* get_sub_updater_for_testing() {
  return sub_updater_.get();
}
```

Good:

```cpp
// Variant 1: Mediator dispatches a local command (FooFlowCommands) that the
// coordinator implements and wires into routing.
// In foo_flow_mediator.mm:
- (void)flowStepDidComplete {
  if ([self shouldShowSubmenu]) {
    [self.fooFlowHandler showSubmenu];
    return;
  }
  [self.fooFlowHandler completeFlow];
}
// In foo_flow_coordinator.mm:
#pragma mark - FooFlowCommands
- (void)showSubmenu {
  [_childMenuCoordinator start];
}

// Variant 2: Land test APIs and command methods alongside active callers.
@interface FooAppInterface : NSObject
+ (void)resetFooTestStore;  // Actively called by tests in this change.
@end
- (void)cancelFooRequest {
  [_fooSheetCoordinator stop];
  _fooSheetCoordinator = nil;
}

// Variant 3: Delete dead test accessors when their last call site is removed.
// (Removed get_sub_updater_for_testing() from foo_data_model.h and its
// implementation rather than retaining dead code.)
```
