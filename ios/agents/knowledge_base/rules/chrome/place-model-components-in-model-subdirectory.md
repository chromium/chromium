---
name: ios/place-model-components-in-model-subdirectory
description: Place model-layer classes in <feature>/model/ (or shared/model/ for cross-feature code), and place feature UI protocols and UI item classes in <feature>/ui/ (or shared/ui/).
rubric: design
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Feature Subdirectories
    quote: '`model/`: Model-layer classes (keyed services, tab helpers, browser agents).'
  - path: ios/architecture/coordinators.md
    heading: Directory Structure and Dependencies
    quote: Because the `ui/` directory must not depend on `coordinator/` or `model/`, any protocol or data class definitions shared between `coordinator/` and `ui/`—such as consumer, consumer data source, and mutator protocols, composite item classes, and local command protocols—must be declared in headers located in `ui/`.
  - path: ios/chrome/browser/shared/README.md
    heading: Shared folder
    quote: 'This folder contains the code shared by several features. Please add code to one of subfolder: * `coordinator/` if the code is *only* shared by coordinators/mediators * `model/` if the code is *only* shared by model objects * `ui/` if the code is *only* shared by ui elements * `public/` if the code is shared by all Note that coordinators/mediators have access to all sub-folders, so if you are adding code related to the UI but that coordinators/mediators will also use, the correct folder is `ui/`.'
---

**Rule.** Place model-layer classes in `<feature>/model/` (or `shared/model/`
for cross-feature code). This covers keyed services and their factories (such as
`TypedProfileKeyedServiceFactoryIOS`), `web::WebStateUserData` tab helpers,
`BrowserUserData` browser agents, model observers, and domain models. Never
place them in `coordinator/`, `ui/`, `ui_bundled/`, the feature root, `public/`,
or `ios/public/provider/` (reserved for downstream provider APIs). Place feature
UI protocols (`*Consumer`, `*DataSource`, `*Mutator`, and local `*Commands`) and
UI item classes in `<feature>/ui/` (or `shared/ui/`), never in `model/` or
`coordinator/`. Existing `ui_bundled/` features may keep UI types there until
split.

**Why.** Separating layers into subdirectories lets `DEPS` enforce dependency
boundaries. `model/` owns domain state, persistence, and services independently
of UI and coordinators, while `public/` holds cross-layer constants and flags
importable by `ui/`. Because `ui/` must not depend on `coordinator/` or
`model/`, declaring UI items and feature protocols in `ui/` lets `ui/` and
`coordinator/` share them. See `ios/best_practices.md#feature-subdirectories`
and `ios/architecture/coordinators.md#directory-structure-and-dependencies`.

## Examples

Bad:

```cpp
// Variant 1: Tab helper placed in coordinator/ instead of model/.
// ios/chrome/browser/foo/coordinator/foo_tab_helper.h
class FooTabHelper : public web::WebStateUserData<FooTabHelper> {
  /* ... */
};

// Variant 2: Service in ios/public/provider/, factory at feature root, and
// observer in public/.
// ios/public/provider/chrome/browser/foo/foo_service.h
class FooService : public KeyedService { /* ... */ };

// ios/chrome/browser/foo/foo_service_factory.h
class FooServiceFactory final
    : public TypedProfileKeyedServiceFactoryIOS<FooServiceFactory,
                                                FooService> {
  /* ... */
};

// ios/chrome/browser/foo/public/foo_tab_helper_observer.h
class FooTabHelperObserver : public base::CheckedObserver { /* ... */ };

// Variant 3: UI item class in model/ and consumer protocol in coordinator/
// instead of ui/.
// ios/chrome/browser/foo/model/foo_item.h
@interface FooItem : NSObject
@property(nonatomic, copy) NSString* title;
@end

// ios/chrome/browser/foo/coordinator/foo_consumer.h
@protocol FooConsumer <NSObject>
- (void)setItems:(NSArray<FooItem*>*)items;
@end
```

Good:

```cpp
// Variant 1: Tab helper placed in model/.
// ios/chrome/browser/foo/model/foo_tab_helper.h
class FooTabHelper : public web::WebStateUserData<FooTabHelper> {
  /* ... */
};

// Variant 2: Service, factory, and observer placed in model/.
// ios/chrome/browser/foo/model/foo_service.h
class FooService : public KeyedService { /* ... */ };

// ios/chrome/browser/foo/model/foo_service_factory.h
class FooServiceFactory final
    : public TypedProfileKeyedServiceFactoryIOS<FooServiceFactory,
                                                FooService> {
  /* ... */
};

// ios/chrome/browser/foo/model/foo_tab_helper_observer.h
class FooTabHelperObserver : public base::CheckedObserver { /* ... */ };

// Variant 3: UI item class and consumer protocol placed in ui/, imported by
// both ui/ and coordinator/.
// ios/chrome/browser/foo/ui/foo_item.h
@interface FooItem : NSObject
@property(nonatomic, copy) NSString* title;
@end

// ios/chrome/browser/foo/ui/foo_consumer.h
@protocol FooConsumer <NSObject>
- (void)setItems:(NSArray<FooItem*>*)items;
@end
```
