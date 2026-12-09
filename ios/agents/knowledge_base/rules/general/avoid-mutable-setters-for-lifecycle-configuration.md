---
name: ios/avoid-mutable-setters-for-lifecycle-configuration
description: Pass newly introduced write-once lifecycle configuration to constructors or designated initializers instead of mutable setters, without duplicating existing mutable models
rubric: correctness
severity: should_fix
citations:
  - path: docs/patterns/builder-and-parameter-bundle.md
    heading: The Builder & Parameter Bundle Patterns
    quote: The builder and parameter bundle patterns allow for giving a class a lot of configuration options at compile time, while leaving the runtime API small and the runtime constraints clear.
  - path: ios/architecture/coordinators.md
    heading: Parent Ownership of Lifecycle
    quote: Prior to calling `-start`, the parent initializes the child coordinator with its `baseViewController` and `Browser` (and sets any required configuration properties).
  - path: ios/architecture/mediators.md
    heading: Model Updates Through the Mediator
    quote: 'The view controller conforms to `DownloadToolbarConsumer` and exposes weak properties for its `dataSource` and `mutator`:'
---

**Rule.** Pass newly introduced write-once lifecycle configuration (modes,
flags, identifiers, or metrics) to constructors or designated initializers
instead of mutable C++ setters or readwrite Objective-C properties. Include
scalar and enum options whose zero value is a valid case, using dedicated
initializers or a parameter bundle for distinct option subsets. Do not duplicate
an existing mutable model or configuration object into an immutable copy just to
avoid setters. This rule also excludes coordinator properties set before
`-start` and weak `consumer`, `mutator`, `dataSource`, and `<name>Handler`
wiring properties.

**Why.** Constructors and designated initializers make creation atomic and let
the compiler enforce required write-once lifecycle configuration. Because C++
and Objective-C zero-initialize omitted fields, a missing setter call for a
scalar or enum silently selects a valid-looking `0`/`NO` default. Reusing
existing mutable models avoids redundant parallel types. Pre-start coordinator
configuration and weak mediator, view controller, and command handler properties
are documented injection seams.

## Examples

Bad:

```cpp
// C++: setter leaves mode unconfigured; omitted calls keep kStandard.
class FooModel {
 public:
  void SetMode(FooMode mode) { mode_ = mode; }

 private:
  FooMode mode_ = FooMode::kStandard;
};

// Objective-C: value-type configuration mutated after construction.
@interface FooItem : NSObject
@property(nonatomic, assign) FooMetric metric;
@end

FooItem* item = [[FooItem alloc] init];
item.metric = FooMetric::kEnterprise;
```

Good:

```cpp
// C++: the mode is a constructor argument and never reassigned.
class FooModel {
 public:
  explicit FooModel(FooMode mode) : mode_(mode) {}

 private:
  const FooMode mode_;
};

// Objective-C: configuration is passed to the designated initializer.
@interface FooItem : NSObject
@property(nonatomic, readonly) FooMetric metric;
- (instancetype)initWithMetric:(FooMetric)metric NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

FooItem* item = [[FooItem alloc] initWithMetric:FooMetric::kEnterprise];

// Sanctioned wiring seams (not flagged): weak consumer, mutator, dataSource,
// and command handler properties (as well as pre-start coordinator setup).
@interface FooViewController : UIViewController <FooConsumer>
@property(nonatomic, weak) id<FooMutator> mutator;
@property(nonatomic, weak) id<FooCommands> fooHandler;
@end
```
