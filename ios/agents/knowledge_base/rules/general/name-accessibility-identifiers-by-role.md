---
name: ios/name-accessibility-identifiers-by-role
description: Name new accessibility identifier constants by feature and UI role with an AccessibilityIdentifier (or Identifier) suffix, and set each string literal to its symbol name without the leading k
rubric: readability
severity: should_fix
---

**Rule.** Name new accessibility identifier constants
`k<Feature><Role>AccessibilityIdentifier` (or `k<Feature><Role>Identifier`), not
with a shorter suffix such as `Id`, `ID`, or `A11yID`. For `<Role>`, use the
element's role in the UI, such as `SaveButton` or `SettingsIcon`. Leave out the
view class that implements the element, such as `ImageView`, and any state the
element passes through, such as `Loading`. Do not repeat a word between
`<Feature>` and `<Role>`. Set each constant's string literal to its symbol name
without the leading `k`.

**Why.** UI tests find elements by accessibility identifier. The feature prefix
keeps the global constant and the runtime identifier unique when several
features are on screen together. A name based on the element's role stays
accurate when the view hierarchy or the element's state changes. A literal
matching the symbol name without the leading `k` keeps identifiers consistent
and lets engineers find the constant from test failure logs.

## Examples

Bad:

```cpp
// Variant 1: Constant name does not follow `k<Feature><Role>` plus suffix.
// No feature prefix.
extern NSString* const kCloseButtonAccessibilityIdentifier;
// Repeats `Settings` and names the view class.
extern NSString* const kSettingsFooSettingsIconImageViewAccessibilityIdentifier;
// Names a state of the button and shortens the suffix.
extern NSString* const kFooFormLoadingSaveButtonA11yID;

// Variant 2: Literal diverges from the symbol name or keeps the leading `k`.
NSString* const kFooSummaryCellAccessibilityIdentifier = @"SummaryCellId";
NSString* const kFooDownloadedItemsAccessibilityIdentifier =
    @"kFooDownloadedItemsAccessibilityIdentifier";
```

Good:

```cpp
// Variant 1: Feature prefix, UI role, and AccessibilityIdentifier suffix.
extern NSString* const kFooCloseButtonAccessibilityIdentifier;
extern NSString* const kFooSettingsIconAccessibilityIdentifier;
extern NSString* const kFooFormSaveButtonAccessibilityIdentifier;

// Variant 2: Literal matches the symbol name without the leading `k`.
NSString* const kFooSummaryCellAccessibilityIdentifier =
    @"FooSummaryCellAccessibilityIdentifier";
NSString* const kFooDownloadedItemsAccessibilityIdentifier =
    @"FooDownloadedItemsAccessibilityIdentifier";
```
