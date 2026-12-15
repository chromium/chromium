---
name: ios/avoid-invariant-parameters-in-helpers
description: Omit a constructor, initializer, or helper parameter when the callee can derive its value or every caller passes the same value
rubric: design
severity: should_fix
---

**Rule.** Omit a constructor, initializer, or helper parameter when the callee
can derive its value or every caller passes the same value. Derive the value
from another parameter that determines it, such as a field of a config argument
or a mode implied by a null argument. Read state that the receiver holds from
`self` or `this`. Hardcode a constant that every caller passes, including a
default argument that no caller overrides. Keep a parameter when a protocol,
callback type, or base class fixes the signature, and add one when a caller
needs a different value.

**Why.** A signature should list only the inputs that differ between callers.
Each value then has one source, so two arguments cannot contradict each other,
and every parameter marks a choice that some caller makes differently.

## Examples

Bad:

```cpp
// Variant 1: Parameter derivable from another constructor argument.
class FooClient {
 public:
  // `scope` is already determined by `config`.
  FooClient(FooClientId client_id,
            FooClientScope scope,
            const FooConfig& config);
};

// Variant 2: Mode flag derivable from a nullable initializer argument.
// Standalone mode is active if and only if `inputConfig` is `nil`.
- (instancetype)initWithInputConfig:(FooInputConfig*)inputConfig
                   isStandaloneMode:(BOOL)isStandaloneMode;

// Variant 3: Default flag that no caller overrides.
void ConfigureSession(base::OnceClosure completion,
                      bool include_history = true);

// Variant 4: Helper on `self` called with the same constant by every caller.
- (void)scrollToTopAnimated:(BOOL)animated {
  CGPoint topOffset = CGPointMake(0, -_scrollView.adjustedContentInset.top);
  [_scrollView setContentOffset:topOffset animated:animated];
}

- (void)didTapHeader {
  // Every caller passes `YES`.
  [self scrollToTopAnimated:YES];
}

// Variant 5: Helper on `self` taking state that the receiver holds.
- (UIMenu*)buildMenuForSection:(FooSection)section
                  includeShare:(BOOL)includeShare {
  NSMutableArray<UIMenuElement*>* actions = [[NSMutableArray alloc] init];
  [actions addObject:[self openActionForSection:section]];
  if (includeShare) {
    [actions addObject:[self shareAction]];
  }
  return [UIMenu menuWithChildren:actions];
}

- (void)reloadUI {
  // Every caller passes `[self canShare]`.
  _actionButton.menu = [self buildMenuForSection:FooSectionPrimary
                                    includeShare:[self canShare]];
}
```

Good:

```cpp
// Variant 1: Derive `scope` from `config` inside the constructor.
class FooClient {
 public:
  FooClient(FooClientId client_id, const FooConfig& config);
};

// Variant 2: Derive standalone mode from `inputConfig` internally.
- (instancetype)initWithInputConfig:(FooInputConfig*)inputConfig {
  self = [super init];
  if (self) {
    _inputConfig = inputConfig;
  }
  return self;
}

- (BOOL)isStandaloneMode {
  return _inputConfig == nil;
}

// Variant 3: Drop the flag. The definition always includes history.
void ConfigureSession(base::OnceClosure completion);

// Variant 4: Hardcode the constant inside the helper.
- (void)scrollToTop {
  CGPoint topOffset = CGPointMake(0, -_scrollView.adjustedContentInset.top);
  [_scrollView setContentOffset:topOffset animated:YES];
}

- (void)didTapHeader {
  [self scrollToTop];
}

// Variant 5: Read the state from `self` inside the helper.
- (UIMenu*)buildMenuForSection:(FooSection)section {
  NSMutableArray<UIMenuElement*>* actions = [[NSMutableArray alloc] init];
  [actions addObject:[self openActionForSection:section]];
  if ([self canShare]) {
    [actions addObject:[self shareAction]];
  }
  return [UIMenu menuWithChildren:actions];
}

- (void)reloadUI {
  _actionButton.menu = [self buildMenuForSection:FooSectionPrimary];
}
```
