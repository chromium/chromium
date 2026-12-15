---
name: ios/remove-unused-member-variables-and-teardown
description: Remove unused member variables, ivars, private properties, and constructor or initializer parameters, along with their dead updates and teardown
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Modifying Existing and Legacy Code
    quote: Fix small issues in code you touch—typos in comments or identifiers, method grouping, or dead methods and classes. When deleting dead code, also delete any newly unreferenced helpers, `#import` directives, and `BUILD.gn` dependencies.
---

**Rule.** Remove unused member variables, ivars, private properties, and
constructor or initializer parameters. This includes non-trivial C++ members
(such as `base::WeakPtrFactory`, callbacks, and smart pointers), write-only
members, and ivars left `nil` after their view was removed, along with the
messages still sent to them. Delete teardown calls and methods that only reset
unused members. Do not store parameters used only during initialization. Keep
parameters that a superclass or protocol requires, and members whose destructor
does the work, such as `base::ScopedObservation` or
`base::CallbackListSubscription`.

**Why.** Members, parameters, and teardown show what an object owns and depends
on, so dead ones mislead readers. Clang does not report them:
`-Wunused-private-field` skips non-trivial C++ members, Objective-C ivars, and
members that are assigned or reset. Chromium also builds with
`-Wno-unused-parameter`, and messages to `nil` ivars silently no-op. See
`ios/best_practices.md#modifying-existing-and-legacy-code`.

## Examples

Bad:

```cpp
// Variant 1: Unused ivars, dead initializer parameter, and nil-ivar update.
@implementation FeatureViewController {
  UIImageView* _promoView;  // View removed, but ivar retained.
  int _index;               // Stored in init, never read.
}

- (instancetype)initWithIndex:(int)index {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _index = index;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorNamed:kBackgroundColor];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  // Dead update on always-nil ivar.
  _promoView.layer.cornerRadius = _promoView.bounds.size.height / 2.0;
}

@end

// Variant 2: Unused non-trivial C++ members, construction-only member, and
// orphaned teardown.
class DataExporter {
 public:
  explicit DataExporter(const PrefService& prefs)
      : prefs_(prefs),
        enabled_(prefs_->GetBoolean(kExportEnabledPref)),
        weak_factory_(this) {}

  void Export();
  void Stop() { timeout_closure_.Cancel(); }

 private:
  const raw_ref<const PrefService> prefs_;  // Only read in the constructor.
  const bool enabled_;
  base::CancelableOnceClosure timeout_closure_;      // Never scheduled.
  base::WeakPtrFactory<DataExporter> weak_factory_;  // Never used.
};
```

Good:

```cpp
// Variant 1: Omit unused ivars, initializer parameter, and nil-ivar update.
@implementation FeatureViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorNamed:kBackgroundColor];
}

@end

// Variant 2: Use construction-only parameters directly; omit unused members
// and orphaned teardown.
class DataExporter {
 public:
  explicit DataExporter(const PrefService& prefs)
      : enabled_(prefs.GetBoolean(kExportEnabledPref)) {}

  void Export();

 private:
  const bool enabled_;
};
```
