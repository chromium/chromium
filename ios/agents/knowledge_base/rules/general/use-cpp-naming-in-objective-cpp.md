---
name: ios/use-cpp-naming-in-objective-cpp
description: In Objective-C++ (.h, .mm), match naming, acronym casing, and boolean types (BOOL with YES/NO vs. bool with true/false) to the enclosing Objective-C or C++ scope
rubric: readability
severity: should_fix
citations:
  - path: styleguide/objective-c/objective-c.md
    heading: Objective-C++ style matches the language
    quote: Within an Objective-C++ source file, follow the style for the language of the function or method you're implementing. In order to minimize clashes between the differing naming styles when mixing Cocoa/Objective-C and C++, follow the style of the method being implemented. For code in an `@implementation` block, use the Objective-C naming rules. For code in a method of a C++ class, use the C++ naming rules. For C functions and constants defined in a namespace, use C++ style, even if most of the file is Objective-C. `TEST` and `TEST_F` macros expand to C++ methods, so even if a unit test is mostly testing Objective-C objects and methods, the test should be written using C++ style.
  - path: ios/best_practices.md
    heading: Style and Reference Guides
    quote: Code in `//ios/` follows these upstream style and engineering guides except where noted in this document
---

**Rule.** Match identifier naming and boolean types to the enclosing Objective-C
or C++ scope rather than the types used. In Objective-C scopes (`@interface`,
`@implementation`, protocols), use `lowerCamelCase` for methods, properties,
parameters, locals, and `_ivars`, uppercase acronyms (`openURL:`, `cardCVC`,
`_PDFVisible`, `(const GURL&)URL`), and `BOOL` with `YES`/`NO` (never
`TRUE`/`FALSE` or `== YES`). In C++ scopes (free functions, C++ classes/structs,
`TEST`/`TEST_F`), use `snake_case` locals and parameters, `snake_case_` class
members, `snake_case` struct members, `kCamelCase` constants, and `bool` with
`true`/`false`. Name C++ functions `PascalCase()`, except cheap inline
`snake_case()` / `set_snake_case()` accessors. Match surrounding C++ acronym
casing and keep callback `bool`/`BOOL` consistent per C++ service wrapper.

**Why.** Objective-C++ follows the enclosing construct's style so Cocoa methods
match UIKit and Foundation APIs (`NSURL`, `BOOL`) while C++ code and GoogleTest
bodies follow Chromium C++ conventions. Using `YES`/`NO` in Objective-C and
`true`/`false` in C++ avoids non-standard `TRUE`/`FALSE` macros and unreliable
`== YES` checks. See `styleguide/objective-c/objective-c.md` and
`ios/best_practices.md#style-and-reference-guides`.

## Examples

Bad:

```cpp
// Variant 1: C++ snake_case, bool, and non-uppercase acronyms in Objective-C.
@interface FooCoordinator : ChromeCoordinator
@property(nonatomic, copy) NSString* cardCvc;
@property(nonatomic, weak) id<FooPIPCommands> pipHandler;
@property(nonatomic, readonly) bool hasInitialItemIDs;
@end

@implementation FooCoordinator
- (void)openURL:(const GURL&)url freType:(FooFREType)freType withSync:(bool)sync_enabled {
  _pdfVisible = YES;
  FooColorID colorId = FooColorID::kGrey;
  std::string requestId = self.testServer->GetRequestId();
  row.collapsed = false;
  [fooHandler dismissFooAnimated:FALSE];
}
- (BOOL)isFooGroupAllowed {
  BOOL isEmpty = fooItem.detailText.length <= 1;
  return isEmpty == YES ? false : true;
}
@end

// Variant 2: BOOL in a completion block wrapping a C++ service whose sibling
// callbacks use bool.
@interface FooMetadataWrapper : NSObject
- (void)fetchMetadataForPageURL:(const GURL&)URL
                     completion:(void (^)(FooPageMetadata*, BOOL))completion;
@end

// Variant 3: camelCase helper function and camelCase/BOOL/YES in TEST_F.
id<GREYMatcher> fooTitleMatcher(UIViewController* baseViewController) {
  return grey_accessibilityID(@"foo_title");
}
TEST_F(FooViewTest, SymbolWithPointSize) {
  const CGFloat fooIconSize = 16.0;
  UIImage* testImage = [FooSymbolHelper symbolWithPointSize:fooIconSize];
  BOOL shouldSync = YES;
  fooBrowserAgent->ShowOverlay(YES);
}
```

Good:

```cpp
// Variant 1: lowerCamelCase, BOOL, and uppercase acronyms in Objective-C.
@interface FooCoordinator : ChromeCoordinator
@property(nonatomic, copy) NSString* cardCVC;
@property(nonatomic, weak) id<FooPIPCommands> PIPHandler;
@property(nonatomic, readonly) BOOL hasInitialItemIDs;
@end

@implementation FooCoordinator
- (void)openURL:(const GURL&)URL FREType:(FooFREType)FREType withSync:(BOOL)syncEnabled {
  _PDFVisible = YES;
  FooColorID colorID = FooColorID::kGrey;
  std::string requestID = self.testServer->GetRequestId();
  row.collapsed = NO;
  [fooHandler dismissFooAnimated:NO];
}
- (BOOL)isFooGroupAllowed {
  BOOL isEmpty = fooItem.detailText.length <= 1;
  return !isEmpty;
}
@end

// Variant 2: Completion block matches the C++ service's bool like its siblings.
@interface FooMetadataWrapper : NSObject
- (void)fetchMetadataForPageURL:(const GURL&)URL
                     completion:(void (^)(FooPageMetadata*, bool))completion;
@end

// Variant 3: PascalCase helper, snake_case params/locals, kConstant, and bool.
namespace {
id<GREYMatcher> FooTitleMatcher(UIViewController* base_view_controller) {
  return grey_accessibilityID(@"foo_title");
}
}  // namespace

TEST_F(FooViewTest, SymbolWithPointSize) {
  constexpr CGFloat kFooIconSize = 16.0;
  UIImage* test_image = [FooSymbolHelper symbolWithPointSize:kFooIconSize];
  bool should_sync = true;
  foo_browser_agent_->ShowOverlay(true);
}
```
