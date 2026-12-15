---
name: ios/avoid-redundant-std-string-to-nsstring-conversion
description: Avoid redundant conversions between C++ strings and NSString*; keep a string in its current type until an API requires the other type, then convert it once
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Language Choice
    quote: In `//ios/`, "Objective-C" always means Objective-C++ (`.mm`), which allows freely mixing Objective-C and C++. Plain Objective-C (`.m`) is not used outside `//ios/third_party/`.
  - path: ui/base/README.md
    heading: //ui/base
    quote: 'l10n: localization APIs used throughout all of chromium, especially the widely-used `l10n_util::GetString*` functions'
---

**Rule.** Avoid redundant conversions between C++ strings and `NSString*`: keep
a string in its current type until an API requires the other type, then convert
it once. Test emptiness with `.empty()` on a C++ string and `.length` on an
`NSString*`, and build C++ strings with `base::StrCat()` or
`base::StringPrintf()`, not `+stringWithFormat:`. Create literals and localized
strings (`l10n_util::GetStringUTF8()`, `l10n_util::GetStringUTF16()`,
`l10n_util::GetNSString()`) in the type their caller takes. An internal helper
that passes its string argument to a C++ API takes a C++ string type such as
`std::string_view`, unless its callers already hold an `NSString*`. Convert an
`NSString*` once before comparing it against several C++ constants.

**Why.** Objective-C++ lets code mix C++ and Objective-C freely, so a string
needs converting only where it passes between a C++ API and an Objective-C API.
Each extra conversion allocates and transcodes a new string and clutters the
call site.

## Examples

Bad:

```cpp
// Variant 1: Redundant conversions for an emptiness check and a localized
// string.
std::u16string ResolveTitle(const std::u16string& title) {
  if (base::SysUTF16ToNSString(title).length == 0) {
    return base::SysNSStringToUTF16(
        l10n_util::GetNSString(IDS_EXAMPLE_UNTITLED));
  }
  return title;
}

// Variant 2: Internal helper takes an NSString* only to convert it for a C++
// API.
- (void)recordMemoryUsage:(int)memoryMB {
  [self recordHistogram:@"IOS.Example.MemoryMB" memoryMB:memoryMB];
}

- (void)recordHistogram:(NSString*)name memoryMB:(int)memoryMB {
  if (memoryMB <= 0) {
    return;
  }
  base::UmaHistogramMemoryMB(base::SysNSStringToUTF8(name), memoryMB);
}

// Variant 3: Converting each C++ constant across conditional branches.
void HandleAction(NSString* action) {
  if ([action isEqualToString:base::SysUTF8ToNSString(kActionOpen)]) {
    HandleOpen();
  } else if ([action isEqualToString:base::SysUTF8ToNSString(kActionClose)]) {
    HandleClose();
  }
}
```

Good:

```cpp
// Variant 1: Check .empty() and load the localized string as std::u16string.
std::u16string ResolveTitle(const std::u16string& title) {
  if (title.empty()) {
    return l10n_util::GetStringUTF16(IDS_EXAMPLE_UNTITLED);
  }
  return title;
}

// Variant 2: Internal helper takes the C++ string type its C++ API takes.
- (void)recordMemoryUsage:(int)memoryMB {
  [self recordHistogram:"IOS.Example.MemoryMB" memoryMB:memoryMB];
}

- (void)recordHistogram:(std::string_view)name memoryMB:(int)memoryMB {
  if (memoryMB <= 0) {
    return;
  }
  base::UmaHistogramMemoryMB(name, memoryMB);
}

// Variant 3: Convert the NSString* once and compare in C++.
void HandleAction(NSString* action) {
  const std::string action_string = base::SysNSStringToUTF8(action);
  if (action_string == kActionOpen) {
    HandleOpen();
  } else if (action_string == kActionClose) {
    HandleClose();
  }
}
```
