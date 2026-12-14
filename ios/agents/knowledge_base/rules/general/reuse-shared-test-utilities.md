---
name: ios/reuse-shared-test-utilities
description: Reuse existing shared test helpers, fakes, and fixtures across //ios tests instead of hand-rolling local duplicates
rubric: testing
severity: nit
citations:
  - path: ios/best_practices.md
    heading: Testing Best Practices
    quote: Reuse existing shared fakes, fixtures, and helpers across unit, integration, and EarlGrey tests instead of hand-rolling local duplicates
---

**Rule.** Across `//ios/` tests (`*_unittest.mm`, `*_egtest.mm`,
`*_inttest.mm`), reuse existing shared fakes, fixtures, and helpers (under
`//ui/base/test/ios/`, `//ios/web/public/test/fakes/`, `//ios/testing/`,
`//ios/chrome/test/`, or the feature's `test/`/`testing/` target) instead of
hand-rolling local duplicates. Before flagging, verify that a shared equivalent
exists within allowed `DEPS` and cite its path and symbol, or confirm the same
helper is duplicated across multiple test files; do not flag small single-test
helpers with no shared equivalent. View-hierarchy lookup in `//ios/chrome` unit
tests is covered by `ios/use-uikit-test-util-for-view-lookup`.

**Why.** Reusing shared test utilities cuts boilerplate, avoids subtle drift
between ad-hoc helpers, and keeps test maintenance centralized. See
`ios/best_practices.md#testing-best-practices`.

## Examples

Bad:

```cpp
// 1. Redefining a fake or builder already provided by shared test support:
class LocalFakeFooService : public FooService {
 public:
  bool IsEnabled() const override { return true; }
};

// 2. Hand-rolling a test image builder duplicated in ui_image_test_utils.h:
UIImage* CreateTestImage() {
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(1, 1)];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* ctx) {
    [[UIColor blackColor] setFill];
    [ctx fillRect:CGRectMake(0, 0, 1, 1)];
  }];
}
```

Good:

```cpp
#import "ios/chrome/browser/foo/model/fake_foo_service.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

// 1. Reuse the shared fake from the feature's test-support target:
FakeFooService foo_service;

// 2. Reuse the shared image helper:
UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
    CGSizeMake(1, 1), UIColor.blackColor);
```
