---
name: ios/use-import-instead-of-include
description: 'In Objective-C++ (.mm) files under ios/, use #import instead of #include for all headers, with angle brackets for system and standard library headers and quotes for project headers'
rubric: readability
severity: blocking
citations:
  - path: ios/best_practices.md
    heading: Headers, Imports, and Declaration Order
    quote: Never use `#include` in Objective-C++ (`.mm`) files, even for C or C++ headers; always use `#import`.
  - path: styleguide/objective-c/objective-c.md
    heading: '#import and #include in the `ios/` directory'
    quote: '\#import directive can be used to import C++ and Objective-C headers for all source code in the `ios/` directory. This differs from the Google Objective-C Style Guide, which requires using #include directive for C++ headers.'
  - path: styleguide/c++/c++.md
    heading: Platform-specific code
    quote: 'Repeat the standard `#include` order within this section: ```c++ #include "foo/foo.h" #include <stdint.h> #include <algorithm> #include "base/strings/utf_string_conversions.h"```'
---

**Rule.** In Objective-C++ (`.mm`) files under `ios/`, use `#import` instead of
`#include` for all headers, including C/C++ project headers, `*.mojom.h`
bindings, and standard library headers. Use angle brackets for system SDK
headers (`#import <UIKit/UIKit.h>`) and for C++ standard library headers without
`.h` (`#import <string>`). After the file's own corresponding `.h` header, place
system and standard library imports above other quoted project headers,
separating groups with a blank line. This rule applies only to `.mm` files;
leave `#include` in `.cc` and `.h` files unchanged.

**Why.** Chromium's iOS style guide and `ios/PRESUBMIT.py` require `#import` in
`.mm` files so Objective-C++ translation units include every header once with
uniform syntax. Using angle brackets and this import grouping matches Chromium
include ordering and keeps `clang-format` sorting predictable. See
`ios/best_practices.md#headers-imports-and-declaration-order` and
`styleguide/objective-c/objective-c.md`.

## Examples

Bad:

```cpp
// Variant 1: Using #include for project headers and Mojo bindings in a .mm file.
#include "ios/chrome/browser/foo/model/foo.mojom.h"
#include "ios/web/public/webui/web_ui_ios_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

// Variant 2: Using #include or quoted imports below project headers for stdlib.
#import "ios/web/public/web_state.h"
#import "string.h"
#include <memory>
```

Good:

```cpp
// Good (foo.mm): The file's own header first, then system SDK and C++ standard
// library headers in angle brackets, then other quoted project headers and Mojo
// bindings, all using #import.
#import "ios/chrome/browser/foo/model/foo.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string>

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/foo/model/foo.mojom.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/webui/web_ui_ios_controller.h"
#import "mojo/public/cpp/bindings/pending_receiver.h"
```
