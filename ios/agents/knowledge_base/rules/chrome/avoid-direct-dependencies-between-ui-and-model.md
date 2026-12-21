---
name: ios/avoid-direct-dependencies-between-ui-and-model
description: In ios/chrome/browser/, ui/ must not depend on model/ or coordinator/, and model/ must not depend on coordinator/, ui/, or ui_bundled/.
rubric: design
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Feature Subdirectories
    quote: '`ui/` must never depend on `coordinator/` or `model/`. Additional subdirectories (such as `public/` or `test/`) may be created for constants, feature flags, or EarlGrey test helpers that sit outside the three layers.'
  - path: ios/best_practices.md
    heading: Architecture Pattern Best Practices
    quote: '**Model layer (`model/`):** Owns domain state, persistence, and background observation (keyed services, browser agents, tab helpers). Never coupled to specific UI implementations.'
  - path: ios/architecture/README.md
    heading: Layers
    quote: 'Layers divide code into areas of responsibility, with rules about which layers can depend on which: higher layers may use the APIs of lower layers, but not vice versa. Code in a lower layer can therefore be understood and tested without any knowledge of the layers above it, and code in a higher layer needs to understand only the interfaces of the lower layers it uses.'
  - path: ios/chrome/browser/shared/README.md
    heading: Shared folder
    quote: Note that coordinators/mediators have access to all sub-folders, so if you are adding code related to the UI but that coordinators/mediators will also use, the correct folder is `ui/`.
  - path: ios/chrome/browser/shared/public/README.md
    heading: Shared public folder
    quote: 'This is code that is used by all layers of our architecture or "public" API of a layer (for example: commands as public API of the UI, flags as it is shared by all layers...).'
---

**Rule.** In `ios/chrome/browser/`, do not add `#import`/`#include`, `DEPS`, or
`BUILD.gn` dependencies from `ui/` to `model/` or `coordinator/`, or from
`model/` to `coordinator/`, `ui/`, or `ui_bundled/`. Define protocols, enums,
type aliases, and data types shared by `ui/` and `coordinator/` in `ui/`,
without referencing `model/` types. When `model/` needs a delegate or observer,
define that interface in `model/`. Place constants, feature flags, or types in
`public/` when shared by `ui/` and `model/`, or in `model/` when shared only by
`model/` and `coordinator/`. EarlGrey tests (`*_egtest.mm` and `eg2_tests`
targets) are exempt.

**Why.** `coordinator/` (coordinators and mediators) sits above `ui/` and
`model/` to connect them, while `ui/` and `model/` remain separate lower layers.
`public/` holds cross-layer APIs and definitions outside the three layers.
One-way dependencies let `ui/` and `model/` be understood and tested in
isolation and prevent dependency cycles. See
`ios/best_practices.md#feature-subdirectories` and
`ios/architecture/coordinators.md#directory-structure-and-dependencies`.

## Examples

Bad:

```cpp
// Variant 1: UI depending on model/ for a model enum.
// ios/chrome/browser/foo/ui/BUILD.gn:
deps = [ "//ios/chrome/browser/foo/model" ]
// ios/chrome/browser/foo/ui/foo_consumer.h:
#import <Foundation/Foundation.h>

#import "ios/chrome/browser/foo/model/foo_service.h"

@protocol FooConsumer <NSObject>
- (void)setStatus:(FooService::Status)status;
@end

// Variant 2: UI depending on coordinator/ for a shared protocol.
// ios/chrome/browser/foo/ui/BUILD.gn:
deps = [ "//ios/chrome/browser/foo/coordinator" ]
// ios/chrome/browser/foo/ui/foo_view_controller.mm:
#import "ios/chrome/browser/foo/coordinator/foo_mutator.h"

// Variant 3: Model depending on ui/ for a delegate protocol.
// ios/chrome/browser/foo/model/BUILD.gn:
deps = [ "//ios/chrome/browser/foo/ui" ]
// ios/chrome/browser/foo/model/DEPS:
include_rules = [
  "+ios/chrome/browser/foo/ui/foo_view_controller_delegate.h",
]
// ios/chrome/browser/foo/model/foo_tab_helper.h:
#import "ios/chrome/browser/foo/ui/foo_view_controller_delegate.h"

class FooTabHelper : public web::WebStateUserData<FooTabHelper> {
 public:
  void SetDelegate(id<FooViewControllerDelegate> delegate);
};

// Variant 4: Model importing a coordinator/ header for a shared constant.
// ios/chrome/browser/foo/coordinator/foo_mediator.h:
inline constexpr char kFooItemTimeKey[] = "foo.item_time";
// ios/chrome/browser/foo/model/foo_client.mm:
#import "ios/chrome/browser/foo/coordinator/foo_mediator.h"
```

Good:

```cpp
// Variant 1: UI-layer enum defined in ui/, with no model/ dependency.
// ios/chrome/browser/foo/ui/foo_consumer.h:
#import <Foundation/Foundation.h>

// Status of the feature displayed by the consumer.
enum class FooStatus {
  kIdle,
  kActive,
};

@protocol FooConsumer <NSObject>
// Sets the displayed status.
- (void)setStatus:(FooStatus)status;
@end

// Variant 2: Protocol shared by ui/ and coordinator/ defined in ui/.
// ios/chrome/browser/foo/ui/foo_view_controller.mm:
#import "ios/chrome/browser/foo/ui/foo_mutator.h"

// Variant 3: Delegate protocol defined in model/.
// ios/chrome/browser/foo/model/foo_tab_helper_delegate.h:
#import <Foundation/Foundation.h>

class FooTabHelper;
class GURL;

@protocol FooTabHelperDelegate <NSObject>
// Called when `tabHelper` detects content for `URL`.
- (void)fooTabHelper:(FooTabHelper*)tabHelper
    didDetectContentForURL:(const GURL&)URL;
@end

// ios/chrome/browser/foo/model/foo_tab_helper.h:
@protocol FooTabHelperDelegate;

class FooTabHelper : public web::WebStateUserData<FooTabHelper> {
 public:
  void SetDelegate(id<FooTabHelperDelegate> delegate);
};

// Variant 4: Constant shared by model/ and coordinator/ placed in model/
// (or public/ if ui/ also uses it).
// ios/chrome/browser/foo/model/foo_constants.h:
inline constexpr char kFooItemTimeKey[] = "foo.item_time";
// ios/chrome/browser/foo/model/foo_client.mm:
#import "ios/chrome/browser/foo/model/foo_constants.h"
```
