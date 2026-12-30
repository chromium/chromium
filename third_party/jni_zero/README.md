# JNI Zero

A zero-overhead (or better!) middleware for JNI. Works on JVMs, but the focus is
Android.

Recommended pre-reading: https://developer.android.com/ndk/guides/jni-tips

Googlers, see: go/jnizero.

[TOC]

## Overview

JNI (Java Native Interface) is the mechanism that enables Java code to call
native functions, and native code to call Java functions.

- Native code calls into Java using apis from `<jni.h>`, which basically mirror
  Java's reflection APIs.
- Java code calls native functions by declaring body-less functions with the
  `native` keyword, and then calling them as normal Java functions.

JNI Zero generates boiler-plate code with the goal of making our code:

1. easier to write,
2. typesafe,
3. more optimizable.

### Why Python?

Using an annotation processor instead of Python to generate code would give
perfect type information, but would mean that C++ files that depend on JNI Zero
output would be blocked on Java compiles to finish before they can begin. To
avoid such a slowdown compile times, JNI Zero uses regular expressions to parse
.java files. It also does not have any knowledge of the classpath when resolving
types.

In order to ensure that Python resolves types correctly, JNI Zero has an
annotation processor that validates that Python correctly resolved the relevant
types.

## Usage

You must call `jni_zero::InitVM(vm)` before using any generated JNI methods
(generally done from `JNI_OnLoad`).

### Using JNIEnv

The conventional way to deal with `JNIEnv*` instances is to:

- Pass along the one provided to native entrypoints, or
- Use `vm->GetEnv()` / `vm->AttachCurrentThread()` to retrieve them elsewhere.

On Android (ARM64 big/mid cores), JNI lookup options have different tradeoffs:

- `vm->GetEnv()` takes ~60-90 ns because ART acquires a reader lock for JVMTI
  hooks on every call.
- `vm->AttachCurrentThread(&env, nullptr)` takes ~3-5 ns when already attached
  (backed by Bionic's fixed ART thread TLS slot), **but** when attaching an
  unattached native thread with `nullptr` args, ART assigns `"Thread-N"` and
  overwrites the OS thread name (`prctl(PR_SET_NAME)`).
- Native ELF `thread_local` (`minSdkVersion >= 29`) takes ~1.5-2.5 ns, whereas
  emulated TLS (`__emutls_get_address` on `minSdkVersion < 29`) takes ~4-6 ns.

JNI Zero optimizes `JNIEnv*` lookups in two ways:

1. `jni_zero::AttachCurrentThread()` uses a `thread_local` flag to preserve the
   OS thread name via `prctl(PR_GET_NAME)` on first attachment, and calls
   `vm->AttachCurrentThread(&env, nullptr)` thereafter. Safe even when host-app
   threads detach directly via `JavaVM::DetachCurrentThread()` and later
   re-attach (though re-attaching after a direct `DetachCurrentThread()` without
   `jni_zero::DetachCurrentThread()` resets the OS thread name to `"Thread-N"`).
2. Uses `[[gnu::const]]` and `__builtin_assume` on `JNIEnv*` lookups
   (`jni_zero::AttachCurrentThread()` and internal wrapper lookups) to optimize
   away repeated lookups within the same scope once a `JNIEnv*` is known
   (detaching and re-attaching within the same inlined function frame across
   `JNIEnv*` lookups is unsupported).

As a result, optimal binary size and performance are achieved by having JNI Zero
wrappers retrieve `JNIEnv*` internally on demand rather than pass an `env`
parameter through call chains.

### Java Smart Pointers

Pointers to Java objects must be registered with JNI in order to prevent garbage
collection from invalidating them.

To help with this, JNI Zero provides the following smart pointers:

- `ScopedJavaLocalRef<>` - When lifetime is the current function's scope.
- `ScopedJavaGlobalRef<>` - When lifetime is longer than the current function's
  scope.
- `LeakedJavaGlobalRef<>` - For singletons (avoids having a destructor).
- `ScopedJavaGlobalWeakRef<>` - Weak reference (does not prevent garbage
  collection).
- `JavaRef<>` - Non-owning parameter type that accepts any of the above without
  creating a new JNI reference. Pass by value (`JavaRef<T>`). Do not store in
  fields/containers or bind into async callbacks.

Android limits each process to 51,200 live global references and 51,200 live
weak global references, and aborts the process when either table overflows.
Avoid `ScopedJavaGlobalRef<>` and `ScopedJavaGlobalWeakRef<>` members in classes
that can have hundreds of live instances or more. Potential alternatives are
keeping the Java object alive from Java (e.g. in a static map keyed by an ID
stored by native code, removing the entry when the native object is destroyed)
or having Java pass the object to native when needed.

`jni.h` provides a limited number of types to represent Java objects. E.g.:

- `jobject`
- `jstring`
- `jthrowable`
- `jclass`

To provide type-safety, JNI Zero generates subclasses for all referenced Java
classes. E.g.:

- `JList`
- `JMap`
- `JMyClass`

Each of these types is defined in a C++ namespace under `JNI::` that mirrors its
Java package (e.g. `JNI::org::example::JMyClass`), and is aliased to the
top-level scope on a first-come basis.

Example usage:

```
jni_zero::ScopedJavaLocalRef<JList> GetValues(jni_zero::JavaRef<JMap> map) {
    ...
}
```

These custom subclasses are defined in a generated `ClassName_shared_jni.h`
header so that they can be used from header files without pulling in all of the
method-calling-related codegen (which lives in `ClassName_jni.h`).

### Native Smart Pointers (Safe JNI Pointers)

Pointers to C++ objects should be passed across JNI using typed safe pointer
wrappers (`JniUniquePtr<T>`, `JniRawPtr<T>`, `JniPtr<T>`). Passing raw `long`
addresses is a legacy pattern that bypasses compile-time type checks and
use-after-free protections; prefer safe pointers for new and migrated code.

To associate a Java type with a C++ pointer type, extend `JniTypeToken`:

```java
@JniType("::foo::MyClass")
interface NativeMyClass extends JniTypeToken {}
```

| Ownership Model      | Java Type         | C++ Type                    | Description                                                                                                                                                                                                                                                             |
| :------------------- | :---------------- | :-------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Owned                | `JniUniquePtr<T>` | `jni_zero::JniUniquePtr<T>` | Java owns the C++ object. Construct in C++ with `jni_zero::MakeUnique<T>(args...)` or `jni_zero::MakeUnique(std::move(unique_ptr))`. Java must call `destroy()` when done.                                                                                              |
| Long-borrowed        | `JniRawPtr<T>`    | `jni_zero::JniRawPtr<T>`    | C++ owns the object; Java retains a reference across JNI calls. Construct in C++ with `jni_zero::MakeRaw(ptr)`. Java must call `release()` when done to drop the reference without deleting the C++ object. Do not store `jni_zero::JniRawPtr<T>` as a C++ class field. |
| Short-borrowed       | `JniPtr<T>`       | `T*`                        | Temporary borrow valid for a single JNI call. Both `JniUniquePtr<T>` and `JniRawPtr<T>` implement `JniPtr<T>`. When passed to `@CalledByNative`, the reference is automatically invalidated when the call returns.                                                      |
| Raw address (Legacy) | `long`            | `int64_t`                   | Legacy unchecked pointer value (`reinterpret_cast<int64_t>(ptr)`).                                                                                                                                                                                                      |

#### Signature Rules

- **`@NativeMethods` parameters**: Always declare safe pointer parameters as
  `JniPtr<T>` (C++ receives `T*`). Callers can pass a `JniUniquePtr<T>`,
  `JniRawPtr<T>`, or `JniPtr<T>` instance. Declaring `JniUniquePtr<T>` or
  `JniRawPtr<T>` as a `@NativeMethods` parameter type is a parse error.
- **`@NativeMethods` return types**: Return `JniUniquePtr<T>` or `JniRawPtr<T>`
  from C++ (`jni_zero::JniUniquePtr<T>` or `jni_zero::JniRawPtr<T>`).
- **`@CalledByNative` parameters**: Declare `JniPtr<T>` (C++ passes `T*`),
  `JniRawPtr<T>` (C++ passes `jni_zero::JniRawPtr<T>`), or `JniUniquePtr<T>`
  (C++ passes `jni_zero::JniUniquePtr<T>&&`).
- **`@CalledByNative` return types**: Always declare safe pointer return types
  as `JniPtr<T>` (C++ receives `T*`). The Java method may return a held
  `JniUniquePtr<T>`, `JniRawPtr<T>`, or `JniPtr<T>`.
- **Nullability and arrays**: A C++ `nullptr` translates into a Java `null`.
  Safe pointers follow the same nullability rules as other reference types: in
  `@NullMarked` code they are non-null unless annotated `@Nullable`. Safe
  pointer array types (such as `JniPtr<T>[]`) are not supported.

### Calling Java -> Native

- For each JNI method:
  - C++ stubs are generated that forward to C++ functions that you must write.
    By default the C++ functions you are expected to implement are not
    associated with a class.
  - If the first parameter represents a C++ receiver object, the bindings do not
    call a static function; instead they dereference the pointer and invoke the
    corresponding member method on that C++ object:
    - **Safe pointer receiver**: Declare the first parameter as
      `JniPtr<NativeMyClass> self` (the parameter name must be `self`).
      `@Nullable` and `@NativeClassQualifiedName` cannot be used on `self`.
    - **Raw `long` receiver (Legacy)**: Declare the first parameter as
      `long native${OriginalClassName}` (or annotate the method with
      `@NativeClassQualifiedName`).

To add JNI to a class:

1. Create a nested-interface annotated with `@NativeMethods` that contains the
   declaration of the corresponding static methods you wish to have implemented.
2. Call native functions using `${OriginalClassName}Jni.get().${method}()`
3. In C++ code, add: `#include "${OriginalClassName}_jni.h"`
   - The path will depend on the location of the `generate_jni` build rule that
     lists your Java source code.
   - The header should generally be included last, as it must appear after
     headers that define types used in `@JniType` annotations.
4. Add `DEFINE_JNI(JavaClassName)` to the bottom of your `.cc` file
5. Implement the native methods.
   - If unsure of what the signatures should look like, inspect the generated
     `_jni.h` file.
   - The naming scheme is
     - Non-class methods: `JNI_${ClassName}_${UpperCamelCaseMethod}`
     - Class methods: `${OriginalClassName}::${UpperCamelCaseMethod}`

#### Example:

**Java**

```java
class MyClass {
  @JniType("::MyClass")
  interface NativeMyClass extends JniTypeToken {}

  private JniUniquePtr<NativeMyClass> mNative;
  private long mLegacyNativePointer;

  // Cannot be private. Must be package or public.
  @NativeMethods
  /* package */ interface Natives {
    JniUniquePtr<NativeMyClass> init();
    void foo(List<String> list);
    double bar(int a, int b);
    // Member dispatch: parameter must be named |self|.
    void nonStatic(JniPtr<NativeMyClass> self);
    // Raw long member dispatch: either the |MyClass| part of |nativeMyClass|
    // must match the native class name, or @NativeClassQualifiedName("MyClass")
    // must be used. If the native class is nested, use
    // @NativeClassQualifiedName("FooClassName::BarClassName") and name the
    // parameter |nativePointer|.
    void nonStaticLegacy(long nativeMyClass);
  }

  void callNatives() {
    // MyClassJni is generated by the generate_jni rule.
    // Storing MyClassJni.get() in a field defeats some of the desired R8
    // optimizations, but local variables are fine.
    Natives jni = MyClassJni.get();
    mNative = jni.init();
    jni.foo(List.of("hi"));
    jni.bar(1, 2);
    jni.nonStatic(mNative);
    jni.nonStaticLegacy(mLegacyNativePointer);
  }

  void destroy() {
    mNative.destroy();
  }
}
```

**C++**

```c++
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "<path to BUILD.gn>/<generate_jni target name>/MyClass_jni.h"

class MyClass {
public:
  // The JNIEnv* parameter is optional.
  void NonStatic(JNIEnv* env);
  void NonStaticLegacy(JNIEnv* env);
};

namespace { // Can also declare each with `static`

jni_zero::JniUniquePtr<MyClass> JNI_MyClass_Init(JNIEnv* env) {
  return jni_zero::MakeUnique<MyClass>();
}

// The JNIEnv* parameter is optional.
void JNI_MyClass_Foo(JNIEnv* env, jni_zero::JavaRef<JList> list) {
  ...
}

void JNI_MyClass_Bar(int32_t a, int32_t b) {
  ...
}

} // namespace

void MyClass::NonStatic(JNIEnv* env) { ... }
void MyClass::NonStaticLegacy(JNIEnv* env) { ... }

DEFINE_JNI(MyClass)
```

### Calling Native -> Java

1. Annotate some methods with `@CalledByNative`, the generator will now generate
   stubs in `${OriginalClassName}_jni.h` header to call into those java methods
   from cpp.

2. In C++ code, `#include` the header `${OriginalClassName}_jni.h`. (The path
   will depend on the location of the `generate_jni` build rule that lists your
   Java source code).

3. Call the generated methods using the `ClassNameJni` class or the `JClassName`
   type.

   - **Constructors:**
     `ScopedJavaLocalRef<JMyClass> obj = MyClassJni::New(env, ...);`
   - **Static Methods:** `MyClassJni::staticMethod(env, ...);`
   - **Instance Methods:** `obj->instanceMethod(env, ...);`

**Note**: For test-only methods, use `@CalledByNativeForTesting` which will
ensure that it is stripped in our release binaries.

#### Example:

**Java**

```java
class MyClass {
  @CalledByNative MyClass() {}

  @CalledByNative int method() {
      return 0;
  }
}
```

**C++**

```c++
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "<path to BUILD.gn>/<generate_jni target name>/MyClass_jni.h"

void Example() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    jni_zero::ScopedJavaLocalRef<JMyClass> ref = MyClassJni::New(env);
    ref->method(env);
}
```

#### Legacy Syntax

Calling methods like: `Java_ClassName_methodName(env, ...)`.

This syntax is deprecated and does not use `jobject` subclasses. Pass
`--omit-legacy-called-by-natives` to `from-source` and `from-jar` to stop
emitting these functions (enabled by default in Chromium via the
`omit_legacy_called_by_natives` GN arg). Support will be dropped once all usages
are migrated.

### Accessing Java Fields

Annotate fields with `@AccessedByNative` to generate `Get_<field>` and
`Set_<field>` accessors in `${OriginalClassName}_jni.h` (`final` fields only
generate `Get_<field>`):

- **Static Fields:** `MyClassJni::Get_sField(env)` /
  `MyClassJni::Set_sField(env, value)`
- **Instance Fields:** `obj->Get_mField(env)` / `obj->Set_mField(env, value)`

`@JniType` can also be used on fields for automatic type conversion.

#### Example:

**Java**

```java
class MyClass {
  @AccessedByNative static int sCount;
  @AccessedByNative final @JniType("std::string") String mName = "default";
  @AccessedByNative int mValue;
}
```

**C++**

```c++
void Example(JNIEnv* env, jni_zero::JavaRef<JMyClass> obj) {
  MyClassJni::Set_sCount(env, MyClassJni::Get_sCount(env) + 1);

  std::string name = obj->Get_mName(env);
  obj->Set_mValue(env, 42);
  int32_t value = obj->Get_mValue(env);
}
```

### Automatic Type Conversions using @JniType {#jnitype}

Normally, JNI Zero maps Java types to C++ types as follows:

| Java Type          | C++ Type        |
| :----------------- | :-------------- |
| `String`           | `jstring`       |
| `Throwable`        | `jthrowable`    |
| `Class`            | `jclass`        |
| `Any other object` | `jobject`       |
| `boolean`          | `bool`          |
| `byte`             | `int8_t`        |
| `char`             | `uint16_t`      |
| `short`            | `int16_t`       |
| `int`              | `int32_t`       |
| `long`             | `int64_t`       |
| `float`            | `float`         |
| `double`           | `double`        |
| `T[]`              | `jobjectArray`  |
| `boolean[]`        | `jbooleanArray` |
| `short[]`          | `jshortArray`   |
| `...`              | `...`           |

By annotating a parameter or a return type with `@JniType("cpp_type_here")` the
generated code will convert from the JNI type to the type listed inside the
annotation.

`@JniType` can be used to convert primitives to enums, or Java types to C++
types. Conversions are keyed by both the Java type and C++ type (for example,
`String <-> std::string` and `URI <-> std::string` can coexist as separate
`ToJniTrait` / `FromJniTrait` specializations).

Annotating your class with `@JNINamespace("foo")` will result in a
`using namespace ::foo;` being added to the codegen, allowing for `@JniType`
strings to be reference types that are defined in a namespace.

#### Example Usage

**Java**

```java
class MyClass {
  @NativeMethods
  interface Natives {
    void foo(
            @JniType("std::string") String convertedString,
            @JniType("std::vector<std::string>") String[] convertedStrings,
            @JniType("myModule::CPPClass") MyClass convertedObj,
            @JniType("std::vector<myModule::CPPClass>") MyClass[] convertedObjects);
  }
}
```

**C++**

```c++
#include "third_party/jni_zero/jni_zero.h"
#include "<path to BUILD.gn>/<generate_jni target name>/MyClass_jni.h"

void JNI_MyClass_Foo(JNIEnv* env,
                     const std::string&,
                     const std::vector<std::string>>&,
                     myModule::CPPClass&&,
                     const std::vector<myModule::CPPClass>&) {
  ...
}
```

#### Built-in Conversions

JNI Zero provides built-in conversions for several common C++ and Java types.
Boxed-primitive traits (`Boolean`, `Integer`, `Long`, `Float`, `Double`) are
provided by `third_party/jni_zero/common_apis.h` (included automatically via
`third_party/jni_zero/jni_zero.h`). Container and `std::optional` traits live
within `third_party/jni_zero/default_conversions.h`.

| C++ Type           | Java Type          |
| :----------------- | :----------------- |
| `std::optional<T>` | `@Nullable T`      |
| `std::vector<T>`   | `T[]` or `List<T>` |
| `std::map<K, V>`   | `Map<K, V>`        |
| `bool`             | `Boolean` (boxed)  |
| `int32_t`          | `Integer` (boxed)  |
| `int64_t`          | `Long` (boxed)     |
| `float`            | `Float` (boxed)    |
| `double`           | `Double` (boxed)   |

Note: `std::vector<T>` and `std::map<K, V>` conversions work by recursively
calling `ToJniType` / `FromJniType` on their elements.

Note: When going from C++ -> Java, any collection-like container should work
(e.g. `std::set`).

For Chromium-specific types (like `std::string` or `base::OnceClosure`), see
[README.chromium.md](README.chromium.md).

#### Implementing Conversion Traits

Conversion traits must exist for types that appear in `@JniType`. Forgetting to
`#include` the header that defines it will result in a compile error.

Specialize `jni_zero::ToJniTrait<JType, CppType>` and
`jni_zero::FromJniTrait<CppType, JType>` in `namespace jni_zero`
(`third_party/jni_zero/type_conversions.h`).

Example conversion trait:

```c++
#include "third_party/jni_zero/jni_zero.h"
#include "path/to/MyClass_shared_jni.h"

namespace jni_zero {

template <>
struct FromJniTrait<MyCppType, ::JNI::org::example::JMyClass> {
  static MyCppType Convert(JNIEnv* env,
                           JavaRef<::JNI::org::example::JMyClass> input) {
    // JNIEnv* may be omitted if the conversion does not need it.
  }
};

template <>
struct ToJniTrait<::JNI::org::example::JMyClass, MyCppType> {
  static ScopedJavaLocalRef<::JNI::org::example::JMyClass> Convert(
      JNIEnv* env,
      const MyCppType& input) {
    // JNIEnv* may be omitted if the conversion does not need it.
  }
};

}  // namespace jni_zero
```

For built-in `std::optional<T>`, array, `JList`/`JCollection`/`JSet`, and `JMap`
traits, include `third_party/jni_zero/default_conversions.h` (boxed-primitive
traits are already included via `third_party/jni_zero/jni_zero.h`).

#### Nullability

All non-primitive default JNI C++ types (e.g. `jstring`, `jobject`) are pointer
types (i.e. nullable). Some C++ types (e.g. `std::string`) are not pointer types
and thus cannot be `nullptr`. This means some conversion functions that return
non-nullable types have to handle the situation where the passed in java type is
null.

### Exposing Native Methods

There are two ways to have native methods be found by Java:

1. Explicitly register the name -> function pointer mapping using JNI's
   `RegisterNatives()` function.
2. Export the symbols from the shared library, and let the runtime resolve them
   on-demand (using `dlsym()`) the first time a native method is called.

(2) Is generally preferred due to a smaller code size and less up-front work,
but (1) is sometimes required (e.g. when OS bugs prevent `dlsym()` from
working). Both ways are supported.

### JNI Registration for Precompiled Libraries (e.g., AARs)

When integrating third-party libraries (distributed as AARs/Jars) that contain
JNI, you might need to manually register their native methods. E.g. this is
required if the native code lives in the app's "base" split, while the Java code
lives in a non-base split.

JNI Zero provides the `gen-register-natives` command to scan precompiled `.jar`
files (extracted from AARs), find all `native` methods using `javap`, and
generate a C++ header with a custom `RegisterNatives` function.

### Exposing Java Methods and Fields

JNI Zero ships with R8 configs that disable renaming of symbols that use
`@CalledByNative` or `@AccessedByNative`.

### Testing Mockable Natives

```java
/**
 * Tests for {@link AnimationFrameTimeHistogram}
 */
@RunWith(RobolectricTestRunner.class)
public class AnimationFrameTimeHistogramTest {
    // Optional: Resets test overrides during tearDown().
    // Not needed when using Chrome's test runners.
    @Rule public JniResetterRule jniResetterRule = new JniResetterRule();

    @Mock
    AnimationFrameTimeHistogram.Natives mNativeMock;

    @Before
    public void setUp() {
        MockitoAnnotations.initMocks(this);
        AnimationFrameTimeHistogramJni.setInstanceForTesting(mNativeMock);
    }

    @Test
    public void testNatives() {
        AnimationFrameTimeHistogram hist = new AnimationFrameTimeHistogram("histName");
        hist.startRecording();
        hist.endRecording();
        verify(mNativeMock).saveHistogram(eq("histName"), any(long[].class), anyInt());
    }
}
```

When mocking `@NativeMethods` that return `JniUniquePtr<T>` or `JniRawPtr<T>`,
use `JniUniquePtr.createForTesting()` or `JniRawPtr.createForTesting()` (or the
`(long fakePtr)` overloads) to construct test handles whose `destroy()` and
`release()` methods do not invoke native code.

### Namespacing GEN_JNI (for APK Splits, or apk_under_test)

Each `generate_final_jni` target results in a single `GEN_JNI` class. If you use
JNI Zero in both and `Test.apk` and an `ApkUnderTest.apk`, or with isolated
splits, then each APK should have its own `GEN_JNI`.

To accomplish this, set `module_name = "name"` in all `generate_jni` targets, as
well as the final `generate_final_jni` target. This will result in
`<module_name>_GEN_JNI`.

### How to Know if Native is Loaded?

You must call `System.loadLibrary("libname")` before making JNI calls, and it is
up to each application to do so. Using an app's `Application` subclass is a good
place to do this.

#### Chrome-specific Guidance

- Be careful of logic in early initialization where native has not yet been
  loaded.
- For tests, JNI Zero's check to ensure that all C++ implementations of JNI
  methods are included is disabled (due to too many violations). If you hit a
  `UnsatisfiedLinkError`, it's likely that you are missing a `deps` entry onto
  the code that implements that C++ side of a JNI method.

When you hit a scenario leading to an exception, relocate (or defer) the
appropriate call to be made to a place where (or time when) you know the native
libraries have been initialized (eg. `onStartWithNative`, `onNativeInitialized`
etc).

Avoid calling `LibraryLoader.isInitialized()` / `LibraryLoader.isLoaded()`,
because the tell you only whether `System.loadLibray()` has been called, and
often return "true" in Robolectric tests, which contain only a small number of
JNI methods.

One robust solution is to use your own "`sIsNativeReady`" flag that is set via a
`@CalledByNative` method.

### Additional Guidelines / Advice

Minimize the surface API between the two sides. Rather than calling multiple
functions across boundaries, call only one (and then on the other side, call as
many little functions as required).

If a Java object owns a native one, store the pointer via
`JniUniquePtr<NativeClassName>` and call `destroy()` when done (legacy code
stores a raw `long mNativeClassName` field and calls a dedicated native method
to delete the object).

## JNI Benchmarking

Refer to the
[performance README.](https://source.chromium.org/chromium/chromium/src/+/main:third_party/jni_zero/benchmarks/README.md)

## Under the Hood

### Native -> Java (@CalledByNative)

For `@CalledByNative`, R8 configs are used to prevent removal & obfuscation of
Java symbols. C++ functions are generated that use JNI APIs to invoke the
functions.

In non-multiplexed builds, each `@CalledByNative` stub generates inline string
literals (for method names and signatures) and local `static std::atomic` caches
for `jclass` and `jmethodID`.

When JNI multiplexing is enabled (release mode), `generate_final_jni()`
optimizes `@CalledByNative` calls by pooling metadata at link time:

- Class names, method names, and method signatures are deduplicated into shared
  string pools (`kClassNameStringPool`, `kMethodNameStringPool`,
  `kDescriptorStringPool`).
- Descriptor metadata and class offsets are stored in compact tables
  (`kCbnDescriptors`, `kClassNameOffsets`).
- Cached `jclass` and `jmethodID` atomic variables (`cached_jclasses`,
  `cached_method_ids`) are defined once in the final registration file rather
  than duplicated per call site.
- Stubs in generated headers look up classes and method IDs by index, reducing
  the per-stub size vs. non-pooled stubs.

Note: `generate_jar_jni()` codegen is not pooled. Because JAR generation creates
bindings for all public methods (many of which are never called), keeping them
standalone allows `--gc-sections` to strip unreferenced methods and strings.

#### Weak Called-by-Natives

Some standalone native tools and test binaries (e.g. `sandbox_linux_unittests`,
`quic_server`) depend on core libraries like `//base` or `//net` without having
a Java component or a `generate_final_jni()` target.

Setting `use_weak_called_by_natives = true` on `generate_jni` emits
`@CalledByNative` functions with `[[gnu::weak]]` fallback implementations. If
linked into a standalone binary without `generate_final_jni()`, these weak
symbols allow the binary to link. If linked into a binary that includes a
`generate_final_jni()` step, the pooled multiplexed implementations override the
weak stubs.

### Java -> Native (@NativeMethods)

JNI Zero has 2 primary modes for `@NativeMethods`. In each, we insert a "proxy"
class per annotated class which allows us to fake for tests and optimize better.
We insert a class with the name of `<EnclosingClass>Jni`, and this class is just
a testable shim into the "real" `GEN_JNI` class. This `GEN_JNI` class is
generated at the registration step, and how the registration works is different
in different modes.

For examples, we will imagine we have the following two classes:

```java
class org.foo.Foo {
  @NativeMethods
  interface Natives {
    int f();
  }
}
class org.bar.Bar {
  @NativeMethods
  interface Natives {
    int b();
  }
}
```

Which will have the 2 `generate_jni` steps output something like:

```java
// Java .srcjar outputs
class FooJni {
  public int f() {
    return GEN_JNI.org_foo_Foo_f();
  }
}
class BarJni {
  public int b() {
    return GEN_JNI.org_bar_Bar_b();
  }
}
```

```c++
// C++ header outputs
class FooJni {
int Java_GEN_JNI_org_foo_Foo_f() {
  return JNI_Foo_f(); // User implements this native function.
}
int Java_GEN_JNI_org_bar_Bar_b() {
  return JNI_Bar_b(); // User implements this native function.
}
```

#### Debug Mode

In debug mode, the `GEN_JNI` is a file containing `native` methods that match
every single `@NativeMethods` from every `generate_jni` in our program.

```java
class GEN_JNI {
  public static native int org_foo_Foo_f();
  public static native int org_bar_Bar_b();
}
```

#### Release Mode

In release mode, the `GEN_JNI.java` is just a callthrough shim to `N.java` (a
short name to reduce size), and `N` uses multiplexing by signature type to
reduce the number of JNI functions. Then, we generate a C++ file with matching
names to the smaller list of functions in `N`, which de-multiplexes back into
the original functions.

```java
class GEN_JNI {
  public static int org_foo_Foo_f() {
    return N._I(0);
  }
  public static int org_bar_Bar_b() {
    return N._I(1);
  }
}
class N {
  public static native int _I(int switchNum);
}
```

```C++
// Generated C++ to be compiled into the final binary.
int Java_N__1V(int32_t switch_num) {
  switch (switch_num) {
    case 0:
      return org_foo_Foo_f();
    case 1:
      return org_bar_Bar_b();
  }
}
```

We also have the concept of "priority" classes, which are classes which need to
be in the front of the multiplexing numbers. This is not a performance thing,
it's so that Chrome can support multiple ABIs with a single Java file - we put
the smaller (subset) ABI switch numbers first, and the superset ABI's unique
classes get the final switch numbers.

### Per-File Natives

This was added to make transitioning to JNI Zero easier. It allows using
`@NativeMethods` without needing a registration step at the cost of extra binary
size by putting the `native` methods directly in the `FooJni` classes.

Example:

```java
class FooJni {
  public static int f() {
    nativeF();
  }
  public static native nativeF();
}
class BarJni {
  public static int b() {
    nativeB();
  }
  public static native nativeB();
}
```

### Legacy Modes

#### Hashed Names

This was our old release mode. `GEN_JNI` would call into `N`, just as it does
for our current release mode, but instead of multipelxing, we'd just take a
short hash of the name so we have shorter exported string literals. This would
also change the output of the headers made by `generate_jni`, as they needed to
likewise have a hashed name generated.

```java
class GEN_JNI {
  public static int org_foo_Foo_f() {
    return N.MaQxW612();
  }
  public static int org_bar_Bar_b() {
    return N.M2R2WaZb();
  }
}
class N {
  public static native int MaQxW612();
  public static native int M2R2WaZb();
}
```

### Placeholder .jar Files

In the original design of JNI Zero, generated `.java` files would be included
directly into the `android_library` target that contains the annotated classes.
This was necessary because the generated files can reference any type that the
host source files can. If it were a separate library, then we'd have a circular
dependency (the codegen depends on the original, and the original depends on the
codegen).

The main downside of using a single target is that the generated `FooJni`
classes refer to a placeholder "`GEN_JNI`" class, which the host library then
needs to mark as compile-only (e.g. with `jar_excluded_patterns`). Another
downside is that if one `android_library` depends on two `generate_jni` srcjars,
the compiler complains of duplicate `GEN_JNI.java` classes.

To address both of these downsides, we now generate separate `android_library`
targets for the generated code. To avoid a circuclar dependency, we generate
placeholder (compile-only) files for each type referenced by the generated code.
See
[`testPlaceholdersOverlapping-placeholder.srcjar.golden`](test/golden/testPlaceholdersOverlapping-placeholder.srcjar.golden)
for an example.

## Changing JNI Zero

- Python golden tests live in `test/integration_tests.py`
- A working demo app exists as `sample:jni_zero_sample_apk` and this app is
  tested in `sample:jni_zero_sample_apk_test`.
- Compile-only tests exist in `test:jni_zero_compile_check_apk`
- We are a Chromium project developed in the Chromium repo, but we intend to
  have no dependencies on Chromium, to allow this project to be easily portable.
- `jni_zero.py` contains our flags and is the entry point, `jni_generator.py` is
  the main file for the per-library generation step, and
  `jni_registration_generator.py` is the main file for the whole-program
  registration step.
