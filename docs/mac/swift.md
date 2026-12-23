# Using Swift in Chrome on macOS

[TOC]

Swift compilation (`swift_source_set`) is supported in Chromium macOS builds
([crrev.com/c/8891879](https://crrev.com/c/8891879),
[crbug.com/573300010](https://crbug.com/573300010)) using the hermetic
open-source Swift toolchain (`//third_party/swift-toolchain`). No extra
`args.gn` flags are needed.

## When to Use Swift

* **Do use Swift** for thin shims around **Swift-only macOS system APIs** that
  have no C or Objective-C equivalent (for example, `CryptoKit` or
  `FoundationModels`).
* **Don't use Swift** for general browser logic, UI, or cross-platform code.
* **Don't use Swift/C++ interop:** `enable_swift_cxx_interop`,
  `swift_cxx_import`, and `cxx_import_deps` are intentionally blocked on macOS
  and will fail the build (GN assertion error). Always bridge between C++ and
  Swift through Objective-C++ (`.mm`).

## Quick Start: Calling a Swift-Only macOS API from C++

Mac Swift code uses a 3-layer boundary:

```text
Chromium C++ (.h / .cc) <--> Objective-C++ (.mm) <--> Swift shim (.swift) --> macOS SDK API
```

### Step 1: Write a thin Swift shim (`.swift`)

Subclass `NSObject` and expose the entry points with `@objc(...)`.

* Always give the `@objc(...)` class name a **unique module prefix** (e.g.,
  `MyFeatureSwiftShim`), because Objective-C has no namespaces—all class names
  share one global runtime namespace.
* Guard APIs introduced after Chromium's `mac_deployment_target` (defined in
  [/build/config/mac/mac_sdk.gni](/build/config/mac/mac_sdk.gni)) with
  `if #available(macOS ..., *)` or `@available(macOS ..., *)`.

```swift
// my_feature/mac/my_feature_shim.swift
// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

@objc(MyFeatureSwiftShim)
public final class MyFeatureSwiftShim: NSObject {
  // Swift automatically bridges String <-> NSString* and Int <-> NSInteger.
  @objc public static func greet(_ name: String) -> String {
    // Call your Swift-only macOS SDK API here.
    return "Hello, \(name)!"
  }
}
```

### Step 2: Wire it up in `BUILD.gn`

Import `//build/config/apple/swift_source_set.gni`, declare a
`swift_source_set`, and depend on it from your Objective-C++ `source_set`:

```gn
# my_feature/mac/BUILD.gn
import("//build/config/apple/swift_source_set.gni")

swift_source_set("my_feature_swift") {
  sources = [ "my_feature_shim.swift" ]
  frameworks = [
    "Foundation.framework",
    # Add any Swift-only framework you import, e.g. "CryptoKit.framework"
  ]
}

source_set("mac") {
  sources = [
    "my_feature_mac.h",
    "my_feature_mac.mm",
  ]
  deps = [
    ":my_feature_swift",
    "//base",
  ]
}
```

> **Tip — Generated Objective-C header naming:** A target
> `swift_source_set("my_feature_swift")` inside `//my_feature/mac/BUILD.gn`
> automatically generates `gen/my_feature/mac/my_feature_swift.h`. Import it
> from `.mm` files as `#import "my_feature/mac/my_feature_swift.h"`.

`swift_source_set` automatically attaches `//build/config/mac:swift_runtime`
(`$mac_sdk_path/usr/lib/swift`) so binaries linking your target resolve macOS's
built-in Swift runtime stubs without affecting non-Swift targets.

### Step 3: Call Swift from Objective-C++ (`.mm`)

For pure C++ (`.cc`) callers, keep Objective-C and Swift out of the public `.h`
header (`.mm` callers can import the generated Swift header directly):

```cpp
// my_feature/mac/my_feature_mac.h
#ifndef MY_FEATURE_MAC_MY_FEATURE_MAC_H_
#define MY_FEATURE_MAC_MY_FEATURE_MAC_H_

#include <string>

namespace my_feature {

std::string GreetFromSwift(const std::string& name);

}  // namespace my_feature

#endif  // MY_FEATURE_MAC_MY_FEATURE_MAC_H_
```

In your `.mm` file, `#import` the generated Swift header and convert types at
the boundary:

```objectivec
// my_feature/mac/my_feature_mac.mm
#include "my_feature/mac/my_feature_mac.h"

#import <Foundation/Foundation.h>

#include "base/strings/sys_string_conversions.h"
#import "my_feature/mac/my_feature_swift.h"

namespace my_feature {

std::string GreetFromSwift(const std::string& name) {
  NSString* result =
      [MyFeatureSwiftShim greet:base::SysUTF8ToNSString(name)];
  return base::SysNSStringToUTF8(result);
}

}  // namespace my_feature
```

Common Chromium type conversions across the `.mm` ↔ Swift boundary:

* **Strings:** `base::SysUTF8ToNSString` / `base::SysNSStringToUTF8`
  (`/base/strings/sys_string_conversions.h`).
* **Bytes (`Data` ↔ `NSData*` ↔ `base::span`):** `base::apple::NSDataToSpan`
  (`/base/apple/foundation_util.h`) and
  `[NSData dataWithBytes:span.data() length:span.size()]`.
* **Storing Swift/ObjC objects on a C++ class (if needed for `.cc` callers):**
  Use an `ObjCStorage` pimpl struct (see
  [Mixing C++ and Objective-C](mixing_cpp_and_objc.md)).

## Optional: Letting Swift Call Back Into Objective-C (`bridge_header`)

Most of the time, C++ just calls Swift and gets a value back (or passes a
completion block for async calls), so you don't need a bridging header.

If your Swift code needs to call back into Chromium C++ (or use custom
Objective-C types defined in Chromium), expose that interface as pure
Objective-C (such as an `@protocol`) in a bridging header and implement it in
your `.mm` file:

1. **Create a pure Objective-C `.h` file** — no C++ syntax (`namespace`,
   `std::string`, C++ headers, etc.), since `swiftc` parses it in Objective-C
   mode:

   ```objectivec
   // my_feature/mac/my_feature_bridge.h
   #import <Foundation/Foundation.h>

   @protocol MyFeatureValueProvider <NSObject>
   - (NSInteger)providedValue;
   @end
   ```

2. **Add it to `BUILD.gn`** in a small `source_set` listed under `public_deps`
   (so `gn check` knows which target owns the header) and set `bridge_header`:

   ```gn
   source_set("my_feature_bridge") {
     sources = [ "my_feature_bridge.h" ]
     frameworks = [ "Foundation.framework" ]
   }

   swift_source_set("my_feature_swift") {
     bridge_header = "my_feature_bridge.h"
     sources = [ "my_feature_shim.swift" ]
     public_deps = [ ":my_feature_bridge" ]
     frameworks = [ "Foundation.framework" ]
   }
   ```

3. **Use the protocol directly in `.swift`** — no `import` line is needed
   (`bridge_header` passes `-import-objc-header`, making the declarations
   visible to every `.swift` file in the target).

4. **Implement the protocol in your `.mm` file** — since `.mm` is compiled by
   Chromium's `clang++` as Objective-C++, its methods can freely hold and call
   Chromium C++ code.

### Working In-Tree Example

For a complete checked-in example in Chromium, see:

* [/base/apple/BUILD.gn](/base/apple/BUILD.gn)
* [/base/apple/test/swift_test_bridge.h](/base/apple/test/swift_test_bridge.h)
* [/base/apple/test/swift_test_helper.swift](/base/apple/test/swift_test_helper.swift)
* [/base/apple/swift_unittest.mm](/base/apple/swift_unittest.mm)

## Style and Building

* **Style:** Follow the [Chromium Swift style guide](/styleguide/swift/swift.md)
  ([Google Swift style guide](https://google.github.io/swift/)).
* **Build & run tests:** Build and run tests normally with no special GN args:

  ```bash
  autoninja -C out/Default base_unittests
  ./out/Default/base_unittests --gtest_filter='SwiftTest.*'
  ```

## Known Limitations & Gotchas

| Gotcha | Details & What to Do Instead |
| :--- | :--- |
| **No Swift/C++ interop** | `enable_swift_cxx_interop`, `swift_cxx_import`, and `cxx_import_deps` fail GN assertions on macOS. Bridge via Objective-C++ (`.mm`). |
| **No closed-source Apple Swift macros** | Mac builds use open-source `swiftc` (`//third_party/swift-toolchain`), not Xcode's `swiftc`. Built-in compiler attributes (`@objc`, `@available`, `@Sendable`, `@MainActor`) and open-source macros (`@Observable`) **work**, but closed-source Apple macro plugins (`@Generable`, `@Guide`, `#Predicate`, `@State`, `@Entry`, `@Animatable`, etc.) **fail to compile**. Call the underlying non-macro SDK APIs directly (e.g., `LanguageModelSession.respond(to:)` or a runtime `GenerationSchema`). |
| **No Swift 5.9 parameter packs (`repeat each T`) on macOS 13** | macOS builds pass `-runtime-compatibility-version none` so we don't depend on Xcode's static `libswiftCompatibilityPacks.a` library. Don't use Swift variadic generics (`repeat each`) unless guarded by `@available(macOS 14, *)`, or the link will fail. |
