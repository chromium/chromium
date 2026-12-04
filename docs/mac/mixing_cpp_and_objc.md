# Mixing C++ and Objective-C

The Mac is in an unusual position of having most of its relevant UI APIs be in a
different language than the one used for its core code. Navigating boundaries
between C++ and Objective-C can be tricky.

## Approved methods

### Use Objective-C++

Using Objective-C++ works well for Mac-only implementation files. If a file is
named with a `.mm` extension, then it will be compiled as an Objective-C++ file.
Within such a file usage of Objective-C and C++ can be intermixed.

If Objective-C++ works in the context needed, it is the preferred way to
accomplish mixing of C++ and Objective-C.

### Use the pimpl idiom

The [pimpl idiom](https://en.wikipedia.org/wiki/Opaque_pointer#C++) is a
standard way to hide the implementation of a C++ class from its users, exposing
nothing but an implementation pointer in the header file. Usually it is used for
compatibility (e.g. hiding implementation details), but it’s useful in Chromium
for hiding the Objective-C implementation details in the `.mm` implementation
file and removing them from the `.h` file which might need to be included in a
different `.cc` implementation file and which thus cannot have any Objective-C
in it, even in a `private:` block.

The standard boilerplate for doing this is named
[`ObjCStorage`](https://source.chromium.org/search?q=ObjCStorage&ss=chromium).

In the header file, a nested struct is forward-declared for use by a
`std::unique_ptr`:

```cpp
class UtilityObjectMac {
  // ...
 private:
  struct ObjCStorage;
  std::unique_ptr<ObjCStorage> objc_storage_;
};
```

and in the implementation `.mm` file, have that nested class host all the Obj-C
instance variables:

```cpp
struct UtilityObjectMac::ObjCStorage {
  id appkit_token;
  NSWindow* window;
};

UtilityObjectMac::UtilityObjectMac()
    : objc_storage_(std::make_unique<ObjCStorage>()) {
  objc_storage_->appkit_token = [NSFramework registerTheThing: //...
  // ...
```

This moves all of the Objective-C code into an Objective-C++ file at the cost of
a secondary allocation and indirection on use.

### Use `/ui/gfx/apple/owned_objc.h` types

It is, unfortunately, a common pattern in Chromium code to use macros and
typedefs to declare a platform-neutral name for a core platform UI type (e.g.
`ui/gfx/native_ui_types.h`’s `gfx::NativeView`, `ui/events/platform_event.h`’s
`ui::PlatformEvent`) and then for pure C++ code to pass those types around. For
that case, where the previous approach can’t be used, the wrappers in
`/ui/gfx/apple/owned_objc.h` can be used.

## Banned methods

### Banned: Double-declaration

There was a technique, called double-declaration, that was historically used.
For example:

```objectivec
#ifdef __OBJC__
@class NSImage;
#else
class NSImage;
#endif  // __OBJC__

// ... with the NSImage type used in functions, struct members, etc.
```

With this double-declaration, these types can be used from both C++ and
Objective-C. However, the price that is paid is that this is a violation of the
[ODR](https://en.wikipedia.org/wiki/One_Definition_Rule).

Specifically, this can get dangerous with Objective-C ARC enabled, where a
pointer to a type declared this way will be treated by C++ as a raw pointer
while simultaneously being treated by Objective-C as a smart pointer with
retain/release semantics.

This is a banned practice. Do not introduce any usage of this technique.

### Banned: Inclusion of `<objc/*>`

Do not include `<objc/objc.h>` or any other file in `<objc/*>` for the purpose
of getting an `id` type in a header file that needs to be included by both C++
and Objective-C code.

Not only does this not avoid any of the pitfalls of the double-declaration
technique, it adds several.

First, the `id` type you get isn’t actually seen as equivalent by the
Objective-C compiler to the “real” `id` type, even though it is “correctly”
defined.

Second, if the file is compiled with Objective-C ARC disabled, then the `id`
type has the ARC ownership annotations `#define`-d away, causing even more
conflicts.

If your header file is only included in Objective-C files, get an `id` type by
`#import`ing the usual framework headers (e.g. `<Foundation/Foundation.h>`). If
your header file needs to be included by C++ code, use one of the approved
methods above to get your Objective-C types out of the header. It is a banned
practice to include `<objc/*>` headers to get an `id` type.
