#![no_std]

//! The [Diplomat](https://rust-diplomat.github.io/diplomat/) runtime crate.
//!
//! This crate provides Diplomat-specific types for crates writing `#[diplomat::bridge]` modules.
//! Include this in any crate that also depends on `diplomat`, since `#[diplomat::bridge]`
//! will generate code that relies on types from here.
//!
//! # Type Overview
//!
//! - **Option and Result**: [`DiplomatResult<T, E>`] (FFI-safe `Result`) and [`DiplomatOption<T>`] (type alias for [`DiplomatResult<T, ()>`]).
//! - **Slices**: [`DiplomatSlice<'a, T>`] (`&'a [T]`), [`DiplomatSliceMut<'a, T>`] (`&'a mut [T]`), and [`DiplomatOwnedSlice<T>`] (`Box<[T]>`).
//! - **String input**: These all map to appropriate string types across FFI. See "String types" below
//!    - Unvalidated UTF-8: [`DiplomatUnvalidatedUtf8Slice<'a>`] (`&'a [u8]`), [`DiplomatOwnedUnvalidatedUtf8Slice`] (`Box<[u8]>`)
//!    - Unvalidated UTF-16: [`DiplomatUnvalidatedUtf16Slice<'a>`] (`&'a [u16]`), [`DiplomatOwnedUnvalidatedUtf16Slice`]  (`Box<[u16]>`)
//!    - Validated UTF-8: [`DiplomatValidUtf8Slice<'a>`] (`&'a str`), [`DiplomatOwnedValidUtf8Slice`] (`Box<str>`)
//!    - Unvalidated stringy DSTs: [`DiplomatUnvalidatedUtf8`] (`[u8]`), [`DiplomatUnvalidatedUtf16`] (`[u16]`), for convenient use with `&` and `Box` as function parameters.
//! - **String output**: [`DiplomatWrite`] and [`DiplomatWrite16`]
//! - **Primitive buffer output**: [`DiplomatWriteGeneric<T>`]
//! - **Callbacks**: [`support::Callback<ReturnType>`] (FFI-safe callback handle).
//! - **Scalars**: [`DiplomatChar`] (`u32`) and [`DiplomatByte`] (`u8`).
//!
//! Note that many of these are type aliases; using these types instead of the type alias signals that Diplomat is expected to
//! generate the equivalent type on the other side. For example, using `DiplomatChar` will signal that a language's `char` type is
//! to be used, even if the actual type seen by rust is an unvalidated `u32`.
//!
//! In `#[diplomat::bridge]` function signatures, standard Rust types ([`Result<T, E>`], [`Option<T>`],
//! `&[T]`, `&mut [T]`, `Box<[T]>`, `&str`, and `Box<str>`) suffice: Diplomat will automatically
//! convert them to their FFI-safe `diplomat_runtime` equivalents. The `Diplomat*` slice and option
//! types only need to be written explicitly when used inside Diplomat structs (or in slices of strings).
//!
//! # String types
//!
//! More documentation on this can be found in [the book][book-strings].
//!
//! Different backends have different string norms:
//! - C++ has `std::string` and `std::u16string`, which have no strict validity requirements but are usually UTF-8 and UTF-16 respectively
//! - JS, Dart, C#, and Java/Kotlin natively have UTF-16 strings but allow unpaired surrogates
//! - Python marks the string encoding at runtime
//! - Rust and Swift (not yet in Diplomat) have required-valid-UTF8 string types
//!
//! Different backends set different combinations of the `utf8_strings` and `utf16_strings` features to signal what is going on here.
//! Most UTF-16 backends when asked to convert to UTF-8 will anyway produce valid UTF-8, so if you care about performance here you probably
//! do not wish to revalidate those.
//!
//! The core rule is: if you need a validated string, use the validated types, if you don't need a validated string, use the unvalidated types.
//! You can use  the`utf8_strings` and `utf16_strings` cfg toggles to do more fine-grained per-backend stuff if you want.
//!
//! Beyond valid/unvalid, these types work in different contexts. This is set up so that you can use more ergonomic types like `&str`
//! in function parameters (where Diplomat is able to convert to an FFI safe type), but have fallback types to use in structs and `DiplomatSlice`
//! as needed.
//!
//! In this table, "Slice" refers to slice types like `&[u8]`, "DST" ([Dynamically sized type](https://doc.rust-lang.org/reference/dynamically-sized-types.html))
//! refers to unsized types like `[u8]`, and "Owned" refers to types like
//! `Box<[u8]>`. "In structs" / etc refers to where the type is allowed to be used: can it be used as the field of a Diplomat struct,
//! can/ought it be used in a function parameter, and can it be nested inside a `&[T]` or `DiplomatSlice<T>` (for when you wish to represent types like `&[&str]`).
//!
//! | Encoding           | Kind  | Types                                | In structs  | In function parameters                  | In `DiplomatSlice`  |
//! |--------------------|-------|--------------------------------------|-------------|-----------------------------------------|---------------------|
//! | Unvalidated UTF-8  | Slice | `DiplomatUnvalidatedUtf8Slice`       | ✅          | Prefer `&DiplomatUnvalidatedUtf8`       | ✅                  |
//! |                    | Owned | `DiplomatOwnedUnvalidatedUtf8Slice`  | ✅          | Prefer `Box<DiplomatUnvalidatedUtf8>`   | ❌                  |
//! |                    | DST   | `DiplomatUnvalidatedUtf8`            | ❌          | ✅                                      | ❌                  |
//! | Unvalidated UTF-16 | Slice | `DiplomatUnvalidatedUtf16Slice`      | ✅          | Prefer `&DiplomatUnvalidatedUtf16`      | ✅                  |
//! |                    | Owned | `DiplomatOwnedUnvalidatedUtf16Slice` | ✅          | Prefer `Box<DiplomatUnvalidatedUtf16>`  | ❌                  |
//! |                    | DST   | `DiplomatUnvalidatedUtf16`           | ❌          | ✅                                      | ❌                  |
//! | Validated UTF-8    | Slice | `DiplomatValidUtf8Slice`             | ✅          | Prefer `&str`                           | ✅                  |
//! |                    | Owned | `DiplomatOwnedValidUtf8Slice`        | ✅          | Prefer `Box<str>`                       | ❌                  |
//! |                    | DST   | `str`                                | ❌          | ✅                                      | ❌                  |
//!
//!
//!  [book-strings]: https://rust-diplomat.github.io/diplomat/types/slices.html#strings-utf8_strings-and-utf16_strings
//!
//! # Features
//!
//! The `log` feature enables logging support, currently enabled via the wasm-only `diplomat_init()`.
//!
//! The `jvm-callback-support` feature should be enabled if building Diplomat for use in the JVM, for
//! a Diplomat-based library that uses callbacks.

extern crate alloc;

use alloc::alloc::Layout;

#[cfg(all(target_arch = "wasm32", target_os = "unknown"))]
mod wasm_glue;

mod write;
pub use write::{
    diplomat_array_write_create, diplomat_buffer_write_create, diplomat_buffer_write_destroy,
    DiplomatWrite, DiplomatWrite16, DiplomatWriteGeneric,
};
mod slices;
pub use slices::{
    DiplomatOwnedSlice, DiplomatOwnedUnvalidatedUtf16Slice, DiplomatOwnedUnvalidatedUtf8Slice,
    DiplomatOwnedValidUtf8Slice, DiplomatSlice, DiplomatSliceMut, DiplomatUnvalidatedUtf16Slice,
    DiplomatUnvalidatedUtf8Slice, DiplomatValidUtf8Slice,
};

// TODO(#958, #1329) remove these before 1.0
#[doc(hidden)]
#[deprecated(note = "use DiplomatOwnedUnvalidatedUtf8Slice instead")]
pub use DiplomatOwnedUnvalidatedUtf8Slice as DiplomatOwnedStrSlice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatUnvalidatedUtf16 instead")]
pub use DiplomatUnvalidatedUtf16 as DiplomatStr16;
#[doc(hidden)]
#[deprecated(note = "use DiplomatUnvalidatedUtf16Slice instead")]
pub use DiplomatUnvalidatedUtf16Slice as DiplomatStr16Slice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatUnvalidatedUtf8 instead")]
pub use DiplomatUnvalidatedUtf8 as DiplomatStr;
#[doc(hidden)]
#[deprecated(note = "use DiplomatUnvalidatedUtf8Slice instead")]
pub use DiplomatUnvalidatedUtf8Slice as DiplomatStrSlice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatValidUtf8Slice instead")]
pub use DiplomatValidUtf8Slice as DiplomatUtf8StrSlice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatOwnedUnvalidatedUtf16Slice instead")]
pub type DiplomatOwnedStr16Slice<'a> = DiplomatOwnedUnvalidatedUtf16Slice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatOwnedValidUtf8Slice instead")]
pub use DiplomatOwnedValidUtf8Slice as DiplomatOwnedUtf8StrSlice;
#[doc(hidden)]
#[deprecated(note = "use DiplomatOwnedValidUtf8Slice instead")]
pub use DiplomatOwnedValidUtf8Slice as DiplomatOwnedUTF8StrSlice;
mod callback;

/// Types that Diplomat uses internally
///
/// Users should not need to reference these directly.
pub mod support {
    pub use crate::callback::Callback;
    pub use crate::write::AbiCompatibleForWrite;

    /// 🔌 \[C API\] Frees a `Box<[u8]>` that was returned across FFI as a raw `(ptr, len)`
    /// pair (e.g. via `DiplomatOwnedSlice<u8>`).
    ///
    /// Currently this is used by the `.NET` backend when Rust returns `Box<[u8]>` across FFI. Other
    /// backends may eventually use this as well for highly efficient byte slice transfer.
    ///
    /// Primarily to be called by generated FFI bindings, not Rust code, but is available if needed.
    ///
    /// # Safety
    /// - `ptr`/`len` must be the raw parts of a `Box<[u8]>` that Rust allocated and handed across
    ///   FFI; this reconstructs that box and drops it, so the same allocator that made it frees it.
    /// - Must not be called more than once for the same `ptr`.
    #[no_mangle]
    pub unsafe extern "C" fn diplomat_owned_slice_u8_destroy(ptr: *mut u8, len: usize) {
        if !ptr.is_null() {
            drop(alloc::boxed::Box::from_raw(
                core::ptr::slice_from_raw_parts_mut(ptr, len),
            ));
        }
    }

    /// 🔌 \[C API\] Whether a `&[u8]` is a `&str`.
    ///
    /// Primarily to be called by generated FFI bindings, not Rust code, but is available if needed.
    ///
    /// # Safety
    /// - `ptr` and `size` must be a valid `&[u8]`
    #[no_mangle]
    pub unsafe extern "C" fn diplomat_is_utf8_str(ptr: *const u8, size: usize) -> bool {
        core::str::from_utf8(core::slice::from_raw_parts(ptr, size)).is_ok()
    }
}

// TODO(#958) remove these before 1.0
#[doc(hidden)]
#[deprecated(note = "use support::diplomat_owned_slice_u8_destroy instead")]
pub use support::diplomat_owned_slice_u8_destroy;
#[doc(hidden)]
#[deprecated(note = "use support::AbiCompatibleForWrite instead")]
pub use support::AbiCompatibleForWrite as DiplomatAbiCompatible;
#[doc(hidden)]
#[deprecated(note = "use support::Callback instead")]
pub use support::Callback as DiplomatCallback;

// TODO: remove when next making ABI breakages
#[doc(hidden)]
#[deprecated(note = "use support::diplomat_is_utf8_str instead")]
#[no_mangle]
pub unsafe extern "C" fn diplomat_is_str(ptr: *const u8, size: usize) -> bool {
    support::diplomat_is_utf8_str(ptr, size)
}
#[doc(hidden)]
#[deprecated(note = "use diplomat_array_write_create instead")]
#[no_mangle]
pub unsafe extern "C" fn diplomat_simple_write(buf: *mut u8, buf_size: usize) -> DiplomatWrite {
    diplomat_array_write_create(buf, buf_size)
}

mod result;
pub use result::{DiplomatOption, DiplomatResult};

pub mod rust_interop;

/// Like [`char`], but unvalidated.
///
/// Rust's [`char`] has validity invariants (it must be a valid Unicode scalar value)
/// that are not safe to assume across FFI. Diplomat users can use `DiplomatChar` (`u32`)
/// to avoid validation overhead across FFI while still mapping to a character type in
/// the target language.
///
/// # Examples
///
/// ```rust
/// #[diplomat::bridge]
/// mod ffi {
///     #[diplomat::opaque]
///     pub struct Foo;
///
///     impl Foo {
///         pub fn print_char(ch: DiplomatChar) {
///             println!("{:?}", char::from_u32(ch));
///         }
///     }
/// }
/// ```
pub type DiplomatChar = u32;

/// Like [`str`], but unvalidated.
///
/// This is a dynamically sized type (`[u8]`) meant to be used behind `&` or `Box<T>`
/// in `#[diplomat::bridge]` function inputs (`&DiplomatUnvalidatedUtf8` or `Box<DiplomatUnvalidatedUtf8>`).
/// It maps to the target language's string type without requiring UTF-8 validation
/// (if validated UTF-8 is acceptable, standard `&str` or `Box<str>` suffices).
///
/// Because `&DiplomatUnvalidatedUtf8` is not `repr(C)`, it cannot be placed directly in a
/// Diplomat struct; use [`DiplomatUnvalidatedUtf8Slice`] in structs (or in slices of strings)
/// instead.
///
/// # Examples
///
/// ```rust
/// #[diplomat::bridge]
/// mod ffi {
///     #[diplomat::opaque]
///     pub struct Foo;
///
///     impl Foo {
///         pub fn print(text: &DiplomatUnvalidatedUtf8) {
///             println!("{text:?}");
///         }
///     }
///
///     // In structs, use `DiplomatUnvalidatedUtf8Slice`:
///     pub struct MyStruct<'a> {
///         pub text: DiplomatUnvalidatedUtf8Slice<'a>,
///     }
///
///     impl<'a> MyStruct<'a> {
///         pub fn print(self) {
///             println!("{:?}", &*self.text);
///         }
///     }
/// }
/// ```
pub type DiplomatUnvalidatedUtf8 = [u8];

/// Like `Wstr`, but unvalidated.
///
/// This is a dynamically sized type (`[u16]`) meant to be used behind `&` or `Box<T>`
/// in `#[diplomat::bridge]` function inputs (`&DiplomatUnvalidatedUtf16` or `Box<DiplomatUnvalidatedUtf16>`).
/// It maps to the target language's string type without requiring UTF-16 validation.
///
/// Because `&DiplomatUnvalidatedUtf16` is not `repr(C)`, it cannot be placed directly in a
/// Diplomat struct; use [`DiplomatUnvalidatedUtf16Slice`] in structs (or in slices of strings)
/// instead.
///
/// # Examples
///
/// ```rust
/// #[diplomat::bridge]
/// mod ffi {
///     #[diplomat::opaque]
///     pub struct Foo;
///
///     impl Foo {
///         pub fn print(text: &DiplomatUnvalidatedUtf16) {
///             println!("{text:?}");
///         }
///     }
///
///     // In structs, use `DiplomatUnvalidatedUtf16Slice`:
///     pub struct MyStruct<'a> {
///         pub text: DiplomatUnvalidatedUtf16Slice<'a>,
///     }
///
///     impl<'a> MyStruct<'a> {
///         pub fn print(self) {
///             println!("{:?}", &*self.text);
///         }
///     }
/// }
/// ```
pub type DiplomatUnvalidatedUtf16 = [u16];

/// Like [`u8`], but interpreted explicitly as a raw byte as opposed to a numerical value.
///
/// This matters for languages like JavaScript or Dart, where there's only a single numeric
/// type, but special types for byte buffers. When a regular numerical 8-bit integer
/// suffices, use standard [`u8`] instead.
///
/// # Examples
///
/// ```rust
/// #[diplomat::bridge]
/// mod ffi {
///     #[diplomat::opaque]
///     pub struct Foo;
///
///     impl Foo {
///         pub fn print_bytes(bytes: &[DiplomatByte]) {
///             println!("{bytes:?}");
///         }
///     }
/// }
/// ```
pub type DiplomatByte = u8;

/// 🔌 \[C API\] Allocates a buffer of a given size in Rust's memory.
///
/// Primarily to be called by generated FFI bindings, not Rust code, but is available if needed.
///
/// # Safety
/// - The allocated buffer must be freed with [`diplomat_free()`].
#[no_mangle]
pub unsafe extern "C" fn diplomat_alloc(size: usize, align: usize) -> *mut u8 {
    alloc::alloc::alloc(Layout::from_size_align(size, align).unwrap())
}

/// 🔌 \[C API\] Frees a buffer that was allocated in Rust's memory.
///
/// Primarily to be called by generated FFI bindings, not Rust code, but is available if needed.
///
/// # Safety
/// - `ptr` must be a pointer to a valid buffer allocated by [`diplomat_alloc()`].
#[no_mangle]
pub unsafe extern "C" fn diplomat_free(ptr: *mut u8, size: usize, align: usize) {
    alloc::alloc::dealloc(ptr, Layout::from_size_align(size, align).unwrap())
}
