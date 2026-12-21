---
name: ios/capitalize-all-words-in-pascal-case-names
description: Capitalize every word and omit underscores in PascalCase C++ and Objective-C identifiers (types, functions, and GoogleTest names; not variables), keeping Objective-C acronyms all-caps.
rubric: readability
severity: nit
citations:
  - path: styleguide/c++/c++.md
    heading: Chromium C++ style guide
    quote: Chromium follows the Google C++ Style Guide unless an exception is listed below.
  - path: styleguide/objective-c/objective-c.md
    heading: Chromium Objective-C and Objective-C++ style guide
    quote: Chromium follows the [Google Objective-C style guide](https://google.github.io/styleguide/objcguide.html) unless an exception is listed below.
  - path: styleguide/objective-c/objective-c.md
    heading: Objective-C++ style matches the language
    quote: '`TEST` and `TEST_F` macros expand to C++ methods, so even if a unit test is mostly testing Objective-C objects and methods, the test should be written using C++ style.'
  - path: third_party/googletest/src/docs/faq.md
    heading: Why should test suite names and test names not contain underscore?
    quote: GoogleTest reserves underscore (`_`) for special-purpose keywords, such as the `DISABLED_` prefix
---

**Rule.** Capitalize every word and omit underscores (`_`) in PascalCase
(UpperCamelCase) identifiers. This applies only to C++ classes, structs, enums,
functions, and methods; Objective-C `@interface` and `@protocol` declarations;
and GoogleTest suite and test names (`TEST`, `TEST_F`, `TEST_P`). It does not
apply to `snake_case` C++ variables or `lowerCamelCase` Objective-C variables,
properties, or methods, and does not change which identifiers use PascalCase.
Capitalize multi-word terms (`DataSource`, `WebState`, `ViewController`) and
short words (`On`, `From`, `With`, `Is`). In GoogleTest names, keep underscores
only for `DISABLED_` and `MAYBE_` prefixes; replace other tokens (like
`MODE_DEFAULT_`) or separators with PascalCase. In C++, preserve all-caps or
title-case acronyms (`URL`/`Url`, `HTML`/`Html`, `ID`/`Id`); in Objective-C, use
all-caps (`URL`, `HTML`, `ID`).

**Why.** Google's C++ and Objective-C style guides omit underscores and
capitalize every word in PascalCase names for consistency and searchability.
Objective-C uses all-caps acronyms to match Cocoa (`NSURL`); C++ also allows
title-case. GoogleTest reserves underscores for `DISABLED_` prefixes, and
Chromium uses `MAYBE_` for conditional disabling.

## Examples

Bad:

```cpp
// Variant 1: Short words left lowercase in C++ functions and test names.
void LoadDatafromDisk();
bool ShouldProcessRequestforURL();

TEST_F(ExampleUtilTest, ChecksURLStateWhenURLisValid) {
  // ...
}

// Variant 2: Uncapitalized word boundary inside multi-word C++ and Objective-C
// type and protocol names.
class ExampleWebstateObserver;

@protocol ExampleDatasource <NSObject>
@end

@interface ExampleViewcontroller : UIViewController
@end

// Variant 3: Underscores or all-caps tokens inside GoogleTest names.
TEST_F(ExampleScriptTest, MODE_DEFAULT_RunsScriptOnLoad) {
  // ...
}

TEST_F(ExampleUtilTest, ChecksURLState_WhenValid) {
  // ...
}
```

Good:

```cpp
// Variant 1: Every word capitalized; acronym casing preserved.
void LoadDataFromDisk();
bool ShouldProcessRequestForURL();

TEST_F(ExampleUtilTest, ChecksURLStateWhenURLIsValid) {
  // ...
}

// Variant 2: Every word capitalized in multi-word C++ and Objective-C names.
class ExampleWebStateObserver;

@protocol ExampleDataSource <NSObject>
@end

@interface ExampleViewController : UIViewController
@end

// Variant 3: PascalCase words without underscores in GoogleTest names.
TEST_F(ExampleScriptTest, DefaultModeRunsScriptOnLoad) {
  // ...
}

TEST_F(ExampleUtilTest, ChecksURLStateWhenValid) {
  // ...
}
```
