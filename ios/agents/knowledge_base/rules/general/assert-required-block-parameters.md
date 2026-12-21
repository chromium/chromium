---
name: ios/assert-required-block-parameters
description: Assert required parameters whose values are Objective-C blocks with CHECK at entry; for optional ones, check for nil before calling them instead of using CHECK.
rubric: correctness
severity: should_fix
citations:
  - path: styleguide/objective-c/objective-c.md
    heading: Nullability annotations in the `ios/` directory
    quote: Nullability annotations, such as `nonnull` and `nullable`, may not be used in the `ios/` directory. This differs from the Google Objective-C Style Guide, which permits these annotations.
  - path: styleguide/c++/checks.md
    heading: Invariant-verification mechanisms
    quote: Prefer `CHECK()` and `NOTREACHED()` over `DCHECK()`s as they ensure that if an invariant fails, the program does not continue in an unexpected state, and we hear about the failure either through a test failure or a crash report.
---

**Rule.** Assert required parameters whose values are Objective-C blocks with
`CHECK(block)` at entry, not `DCHECK`. This applies to the parameter receiving a
block, not the parameters of a block itself. When execution can safely recover,
use `CHECK(block, base::NotFatalUntil::M...)` with an `if (!block)` fallback.
For optional parameters whose values are Objective-C blocks, do not
`CHECK(block)`: guard every direct call against `nil` (including in `else` and
early-return branches), or handle `nil` with the default behavior.

**Why.** Messaging a `nil` Objective-C object is a safe no-op, and C++
`base::OnceCallback::Run()` / `base::RepeatingCallback::Run()` already
`CHECK(!is_null())` internally, but calling a `nil` Objective-C block crashes
with `EXC_BAD_ACCESS`. Because `//ios/` disallows `nonnull`/`nullable`
annotations, the compiler cannot check block nullability. Asserting required
blocks with `CHECK()` at entry catches `nil` before the block is stored or
invoked later, whereas `DCHECK()` is stripped from production builds. Guarding
optional blocks prevents unguarded calls on alternate paths while allowing valid
`nil` callers. See `ios/best_practices.md#null-checks-and-assertions-check`.

## Examples

Bad:

```cpp
// Variant 1: Required block stored without CHECK at entry.
using HeightResolverBlock = CGFloat (^)(void);

- (instancetype)initWithHeightResolver:(HeightResolverBlock)heightResolver {
  self = [super init];
  if (self) {
    _heightResolver = [heightResolver copy];
  }
  return self;
}

// Variant 2: Optional block called without a nil guard in an else branch.
- (void)dismissAnimated:(BOOL)animated completion:(ProceduralBlock)completion {
  UIViewController* presentingViewController = self.presentingViewController;
  if (presentingViewController) {
    [presentingViewController dismissViewControllerAnimated:animated
                                                 completion:completion];
  } else {
    completion();  // Crashes with EXC_BAD_ACCESS if caller passed nil.
  }
}

// Variant 3: Optional block with a default for nil asserted with CHECK.
// Proceeds when `conditionBlock` is nil or returns true.
- (void)performActionWithCondition:(ConditionBlock)conditionBlock {
  CHECK(conditionBlock);
  if (conditionBlock()) {
    [self performAction];
  }
}
```

Good:

```cpp
// Variant 1: Assert required block at entry.
using HeightResolverBlock = CGFloat (^)(void);

- (instancetype)initWithHeightResolver:(HeightResolverBlock)heightResolver {
  CHECK(heightResolver);
  self = [super init];
  if (self) {
    _heightResolver = [heightResolver copy];
  }
  return self;
}

// Variant 2: Guard optional block before calling it directly.
- (void)dismissAnimated:(BOOL)animated completion:(ProceduralBlock)completion {
  UIViewController* presentingViewController = self.presentingViewController;
  if (presentingViewController) {
    [presentingViewController dismissViewControllerAnimated:animated
                                                 completion:completion];
  } else if (completion) {
    completion();
  }
}

// Variant 3: Handle nil optional block with default behavior.
// Proceeds when `conditionBlock` is nil or returns true.
- (void)performActionWithCondition:(ConditionBlock)conditionBlock {
  if (!conditionBlock || conditionBlock()) {
    [self performAction];
  }
}
```
