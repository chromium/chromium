use core::fmt;
use core::mem::ManuallyDrop;

#[repr(C)]
union DiplomatResultValue<T, E> {
    ok: ManuallyDrop<T>,
    err: ManuallyDrop<E>,
}

/// A [`Result`]-like type that can be passed across the FFI boundary
/// as a value. Used internally to return [`Result`]s and [`Option`]s
/// from functions.
///
/// In `#[diplomat::bridge]` function signatures, prefer returning standard [`Result<T, E>`]
/// instead; Diplomat will automatically convert it to `DiplomatResult<T, E>`. This type
/// cannot be used in Diplomat structs.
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
///         // Preferred: use `Result<T, E>` in function signatures
///         pub fn bar() -> Result<i32, ()> {
///             Ok(42)
///         }
///
///         // Equivalent without sugar:
///         pub fn bar_explicit() -> DiplomatResult<i32, ()> {
///             Ok(42).into()
///         }
///     }
/// }
/// ```
#[repr(C)]
pub struct DiplomatResult<T, E> {
    value: DiplomatResultValue<T, E>,
    /// Whether the result is `Ok`.
    ///
    /// Note: Mutating this field directly in Rust is unsound, and this field will become
    /// private in `diplomat-runtime` 1.0 ([#1239](https://github.com/rust-diplomat/diplomat/issues/1239)).
    /// Prefer calling [`DiplomatResult::is_ok()`] or [`DiplomatResult::is_err()`].
    pub is_ok: bool,
}

/// A type to represent `Option<T>` over FFI.
///
/// Used internally to handle `Option<T>` arguments and return types, and needs to be
/// used explicitly for optional struct fields of non-reference types (primitives, structs,
/// enums, and slices).
///
/// In `#[diplomat::bridge]` function signatures (and for optional references to opaque types
/// like `Option<&T>`), prefer using standard [`Option<T>`] instead.
///
/// # Examples
///
/// ```rust
/// #[diplomat::bridge]
/// mod ffi {
///     pub struct MyStruct {
///         pub field: DiplomatOption<i32>,
///     }
///
///     impl MyStruct {
///         pub fn print(self) {
///             if let Some(val) = self.field.into_option() {
///                 println!("{val}");
///             }
///         }
///     }
///
///     #[diplomat::opaque]
///     pub struct Foo;
///
///     impl Foo {
///         // In function signatures, prefer `Option<T>`:
///         pub fn print(val: Option<i32>) {
///             if let Some(val) = val {
///                 println!("{val}");
///             }
///         }
///     }
/// }
/// ```
pub type DiplomatOption<T> = DiplomatResult<T, ()>;

impl<T, E> DiplomatResult<T, E> {
    /// Returns `true` if the result is `Ok`.
    #[inline]
    pub const fn is_ok(&self) -> bool {
        self.is_ok
    }

    /// Returns `true` if the result is `Err`.
    #[inline]
    pub const fn is_err(&self) -> bool {
        !self.is_ok
    }

    pub fn as_ref(&self) -> Result<&T, &E> {
        // Safety: we're only accessing the union variants when the flag is correct
        unsafe {
            if self.is_ok {
                Ok(&self.value.ok)
            } else {
                Err(&self.value.err)
            }
        }
    }
}

impl<T> DiplomatOption<T> {
    /// Helper for converting into an Option to avoid trait ambiguity errors with Into
    #[inline]
    pub fn into_option(self) -> Option<T> {
        self.into()
    }

    /// Helper for converting into an Option with the inner type converted
    #[inline]
    pub fn into_converted_option<U: From<T>>(self) -> Option<U> {
        self.into_option().map(Into::into)
    }

    pub fn map<U, F>(self, f: F) -> DiplomatOption<U>
    where
        F: FnOnce(T) -> U,
    {
        self.into_option().map(f).into()
    }
}

impl<T: Clone, E: Clone> Clone for DiplomatResult<T, E> {
    fn clone(&self) -> Self {
        unsafe {
            if self.is_ok {
                Ok((*self.value.ok).clone()).into()
            } else {
                Err((*self.value.err).clone()).into()
            }
        }
    }
}

impl<T, E> Drop for DiplomatResult<T, E> {
    fn drop(&mut self) {
        // SAFETY: `self.is_ok` identifies the initialized union variant, and `Drop::drop`
        // runs once per value, so [`ManuallyDrop::drop`](https://doc.rust-lang.org/core/mem/struct.ManuallyDrop.html#method.drop)
        // drops the active field in place without duplicating a drop.
        unsafe {
            if self.is_ok {
                ManuallyDrop::drop(&mut self.value.ok);
            } else {
                ManuallyDrop::drop(&mut self.value.err);
            }
        }
    }
}

impl<T, E> From<Result<T, E>> for DiplomatResult<T, E> {
    fn from(result: Result<T, E>) -> Self {
        match result {
            Result::Ok(ok) => DiplomatResult {
                value: DiplomatResultValue {
                    ok: ManuallyDrop::new(ok),
                },
                is_ok: true,
            },

            Result::Err(err) => DiplomatResult {
                value: DiplomatResultValue {
                    err: ManuallyDrop::new(err),
                },
                is_ok: false,
            },
        }
    }
}

impl<T> From<Option<T>> for DiplomatOption<T> {
    fn from(option: Option<T>) -> Self {
        option.ok_or(()).into()
    }
}

impl<T> From<DiplomatOption<T>> for Option<T> {
    fn from(result: DiplomatOption<T>) -> Self {
        Result::<T, ()>::from(result).ok()
    }
}

impl<T, E> From<DiplomatResult<T, E>> for Result<T, E> {
    fn from(result: DiplomatResult<T, E>) -> Result<T, E> {
        let mut result = ManuallyDrop::new(result);
        // SAFETY: `result.is_ok` identifies the initialized union variant, and wrapping
        // `result` in `ManuallyDrop` suppresses `DiplomatResult::drop` so
        // [`ManuallyDrop::take`](https://doc.rust-lang.org/core/mem/struct.ManuallyDrop.html#method.take)
        // moves the active field out without a subsequent double-drop.
        unsafe {
            if result.is_ok {
                Ok(ManuallyDrop::take(&mut result.value.ok))
            } else {
                Err(ManuallyDrop::take(&mut result.value.err))
            }
        }
    }
}

impl<T: fmt::Debug, E: fmt::Debug> fmt::Debug for DiplomatResult<T, E> {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        self.as_ref().fmt(f)
    }
}

#[cfg(test)]
mod tests {
    extern crate std;

    use alloc::boxed::Box;
    use core::cell::Cell;

    use super::*;

    #[derive(Debug, Clone, PartialEq, Eq)]
    struct DropCounter<'a>(&'a Cell<usize>, Box<i32>);

    impl<'a> DropCounter<'a> {
        fn new(count: &'a Cell<usize>, val: i32) -> Self {
            Self(count, Box::new(val))
        }
    }

    impl Drop for DropCounter<'_> {
        fn drop(&mut self) {
            self.0.set(self.0.get() + 1);
        }
    }

    #[test]
    fn drop_result_once() {
        let ok_drops = Cell::new(0);
        let err_drops = Cell::new(0);
        {
            let _ok: DiplomatResult<DropCounter, DropCounter> =
                Ok(DropCounter::new(&ok_drops, 1)).into();
            let _err: DiplomatResult<DropCounter, DropCounter> =
                Err(DropCounter::new(&err_drops, 2)).into();
            assert_eq!(ok_drops.get(), 0);
            assert_eq!(err_drops.get(), 0);
        }
        assert_eq!(ok_drops.get(), 1);
        assert_eq!(err_drops.get(), 1);
    }

    #[test]
    fn from_diplomat_result_drops_once() {
        let ok_drops = Cell::new(0);
        let res: Result<DropCounter, DropCounter> =
            DiplomatResult::from(Ok(DropCounter::new(&ok_drops, 10))).into();
        assert_eq!(ok_drops.get(), 0);
        assert_eq!(*res.as_ref().unwrap().1, 10);
        drop(res);
        assert_eq!(ok_drops.get(), 1);

        let err_drops = Cell::new(0);
        let res: Result<DropCounter, DropCounter> =
            DiplomatResult::from(Err(DropCounter::new(&err_drops, 20))).into();
        assert_eq!(err_drops.get(), 0);
        assert_eq!(*res.as_ref().unwrap_err().1, 20);
        drop(res);
        assert_eq!(err_drops.get(), 1);
    }

    #[test]
    fn option_conversions_drop_once() {
        let some_drops = Cell::new(0);
        let opt: DiplomatOption<DropCounter> = Some(DropCounter::new(&some_drops, 3)).into();
        let std_opt = opt.into_option();
        assert_eq!(some_drops.get(), 0);
        assert_eq!(*std_opt.as_ref().unwrap().1, 3);
        drop(std_opt);
        assert_eq!(some_drops.get(), 1);

        let none_opt: DiplomatOption<DropCounter> = None.into();
        assert!(none_opt.into_option().is_none());

        #[derive(Debug)]
        struct Wrapper<'a>(DropCounter<'a>);
        impl<'a> From<DropCounter<'a>> for Wrapper<'a> {
            fn from(c: DropCounter<'a>) -> Self {
                Self(c)
            }
        }

        let conv_drops = Cell::new(0);
        let opt: DiplomatOption<DropCounter> = Some(DropCounter::new(&conv_drops, 4)).into();
        let converted: Option<Wrapper> = opt.into_converted_option();
        assert_eq!(conv_drops.get(), 0);
        assert_eq!(*converted.as_ref().unwrap().0 .1, 4);
        drop(converted);
        assert_eq!(conv_drops.get(), 1);

        let none_conv: DiplomatOption<DropCounter> = None.into();
        assert!(none_conv.into_converted_option::<Wrapper>().is_none());
    }

    #[test]
    fn option_map_drops_once() {
        let in_drops = Cell::new(0);
        let out_drops = Cell::new(0);

        let mapped = DiplomatOption::from(Some(DropCounter::new(&in_drops, 5))).map(|c| {
            let val = *c.1 + 1;
            drop(c);
            assert_eq!(in_drops.get(), 1);
            DropCounter::new(&out_drops, val)
        });
        assert_eq!(in_drops.get(), 1);
        assert_eq!(out_drops.get(), 0);
        let out = mapped.into_option().unwrap();
        assert_eq!(*out.1, 6);
        drop(out);
        assert_eq!(in_drops.get(), 1);
        assert_eq!(out_drops.get(), 1);

        let none_mapped = DiplomatOption::<DropCounter>::from(None).map(|_| unreachable!());
        assert!(none_mapped.into_option().is_none());
    }

    #[test]
    fn option_map_panic_drops_once() {
        let in_drops = Cell::new(0);
        let opt = DiplomatOption::from(Some(DropCounter::new(&in_drops, 7)));
        let res = std::panic::catch_unwind(std::panic::AssertUnwindSafe(move || {
            let _ = opt.map(|_c| -> DropCounter<'_> {
                panic!("boom");
            });
        }));
        assert!(res.is_err());
        assert_eq!(in_drops.get(), 1);
    }

    #[test]
    fn clone_drops_once_each() {
        let ok_drops = Cell::new(0);
        let orig_ok: DiplomatResult<DropCounter, DropCounter> =
            Ok(DropCounter::new(&ok_drops, 8)).into();
        let cloned_ok = orig_ok.clone();
        assert_eq!(ok_drops.get(), 0);
        drop(orig_ok);
        assert_eq!(ok_drops.get(), 1);
        drop(cloned_ok);
        assert_eq!(ok_drops.get(), 2);

        let err_drops = Cell::new(0);
        let orig_err: DiplomatResult<DropCounter, DropCounter> =
            Err(DropCounter::new(&err_drops, 9)).into();
        let cloned_err = orig_err.clone();
        assert_eq!(err_drops.get(), 0);
        drop(orig_err);
        assert_eq!(err_drops.get(), 1);
        drop(cloned_err);
        assert_eq!(err_drops.get(), 2);
    }
}
