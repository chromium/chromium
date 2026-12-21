---
name: ios/prefer-sys-utf8-to-nsstring
description: Convert between NSString* and UTF-8/UTF-16 C++ strings using base/strings/sys_string_conversions.h helpers instead of Cocoa C-string methods, %s format specifiers, .UTF8String, or NSData byte casts.
rubric: readability
severity: should_fix
---

**Rule.** Convert between `NSString*` and UTF-8/UTF-16 C++ strings
(`std::string`, `std::string_view`, `std::u16string`, `std::u16string_view`)
using `base/strings/sys_string_conversions.h` helpers
(`base::SysUTF8ToNSString`, `base::SysUTF16ToNSString`,
`base::SysNSStringToUTF8`, `base::SysNSStringToUTF16`). Do not convert C++
strings to `NSString*` via Cocoa C-string methods (`+stringWithUTF8String:`,
`-initWithUTF8String:`, `+stringWithCString:encoding:`,
`-initWithCString:encoding:`) or `%s` in `+stringWithFormat:`. To format a C++
string in `+stringWithFormat:`, use `%@` with `base::SysUTF8ToNSString` or
`base::SysUTF16ToNSString`. Do not convert `NSString*` to a C++ string via
`.UTF8String` or by casting `NSData` bytes from `-dataUsingEncoding:`. Calling
`-dataUsingEncoding:` is fine when you need an `NSData*`.

**Why.** `base::SysUTF8ToNSString` and `base::SysUTF16ToNSString` convert string
views directly using fixed UTF-8/UTF-16 encodings. Cocoa C-string methods
require null-terminated buffers, and `%s` in `+stringWithFormat:` uses the
system default encoding, not UTF-8. `base::SysNSStringToUTF8` and
`base::SysNSStringToUTF16` return an empty string on `nil` or conversion
failure. `.UTF8String` returns `nullptr` on `nil` or encoding failure, and
passing `nullptr` to `std::string` is undefined behavior. Casting `NSData` bytes
risks UTF-16 BOM prefixes and misaligned or null pointers.

## Examples

Bad:

```cpp
// Variant 1: Converting C++ strings to NSString* via Cocoa C-string methods or
// a "%s" format specifier.
- (void)updateWithConfig:(const ExampleConfig&)config {
  _language = [NSString stringWithUTF8String:config.language.c_str()];
  _userName = [[NSString alloc] initWithUTF8String:config.user_name.c_str()];
  _key = [NSString stringWithFormat:@"example.%s", config.key.c_str()];
}

// Variant 2: Converting NSString* to C++ strings via .UTF8String or NSData byte
// casts.
- (void)runQuery:(NSString*)searchText script:(NSString*)javascript {
  std::string query = searchText.UTF8String;
  NSData* data = [javascript dataUsingEncoding:NSUTF16StringEncoding];
  const char16_t* utf16 = reinterpret_cast<const char16_t*>(data.bytes);
  std::u16string script(utf16, data.length / sizeof(char16_t));
  _service->Run(query, script);
}
```

Good:

```cpp
// Variant 1: Converting C++ strings to NSString* with base::SysUTF8ToNSString.
- (void)updateWithConfig:(const ExampleConfig&)config {
  _language = base::SysUTF8ToNSString(config.language);
  _userName = base::SysUTF8ToNSString(config.user_name);
  _key = [NSString
      stringWithFormat:@"example.%@", base::SysUTF8ToNSString(config.key)];
}

// Variant 2: Converting NSString* to C++ strings with base::SysNSStringToUTF8
// and base::SysNSStringToUTF16.
- (void)runQuery:(NSString*)searchText script:(NSString*)javascript {
  std::string query = base::SysNSStringToUTF8(searchText);
  std::u16string script = base::SysNSStringToUTF16(javascript);
  _service->Run(query, script);
}
```
