// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! **Explicit numeric conversions, for use instead of `as`.**
//!
//! Depending on the types involved, `as` silently truncates, wraps, saturates,
//! or rounds. The traits in this crate force the user to specify their intended
//! behavior, avoiding hidden logic errors.
//!
//! ```
//! chromium::import! {
//!     "//base:safe_conversions";
//! }
//!
//! use safe_conversions::{FloatCast, IntCast};
//!
//! // Integers
//! assert_eq!(0x1_2345_6789u64.wrapping_as::<u32>(), 0x2345_6789);
//! assert_eq!((-5i64).saturating_as::<u64>(), 0);
//! assert_eq!(300usize.checked_as::<u8>(), None);
//! assert_eq!(15usize.strict_as::<u16>(), 15); // Panics if out of range.
//!
//! // Floats
//! assert_eq!(((1u32 << 24) + 1).checked_exact_as::<f32>(), None);
//! assert_eq!(((1u32 << 24) + 1).lossy_as::<f32>(), 2f32.powi(24));
//! assert_eq!(0.5f64.exact_as::<f32>(), 0.5); // Panics if inexact.
//! assert_eq!(2.5f64.checked_exact_as::<i32>(), None);
//! assert_eq!(2.5f64.round().exact_as::<i32>(), 3); // Round explicitly first.
//! ```
//!
//! # Relationship to `std`
//!
//! The [`IntCast`] methods mirror `std`'s unstable `integer_casts` methods
//! (<https://github.com/rust-lang/rust/issues/157388>); they have the same
//! semantics, and the same names with `_cast` replaced by `_as`. Once they
//! are stabilized, we can switch to the `std` versions everywhere.
//!
//! The [`FloatCast`] methods deliberately do *not* mirror `std`, because
//! `std`'s planned float conversions round or truncate silently. Therefore,
//! we ban the `std` methods in `//build/config/clippy.toml`.

use std::any::type_name;
use std::fmt::Display;

mod sealed {
    /// Restricts the traits in this crate to the primitive number types, so
    /// nothing else can implement them.
    pub trait Sealed {}
}

// ---------------------------------------------------------------------------
// Integer to integer
// ---------------------------------------------------------------------------

/// Indicates that `Self` is a primitive integer type, which can be converted
/// to any primitive integer type `T` with the methods below. The methods differ
/// only in what they do when the value is outside `T`'s range.
pub trait IntCast: sealed::Sealed + Copy + Display {
    /// Converts to `T` by keeping the low bits, like `as`.
    ///
    /// Use this when wrapping is the intended behavior, for example to take
    /// the low 32 bits of a 64-bit value.
    #[inline]
    fn wrapping_as<T: IntCastTarget<Self>>(self) -> T {
        T::wrapping_from(self)
    }

    /// Converts to `T`, clamping to `T::MIN..=T::MAX`.
    #[inline]
    fn saturating_as<T: IntCastTarget<Self>>(self) -> T {
        T::saturating_from(self)
    }

    /// Converts to `T`, or returns `None` if the value is out of range.
    #[inline]
    fn checked_as<T: IntCastTarget<Self>>(self) -> Option<T> {
        T::checked_from(self)
    }

    /// Converts to `T`, panicking if the value is out of range.
    #[inline]
    #[track_caller]
    fn strict_as<T: IntCastTarget<Self>>(self) -> T {
        match T::checked_from(self) {
            Some(value) => value,
            None => panic!("{self} is out of range for {}", type_name::<T>()),
        }
    }
}

/// Indicates that `Self` is a primitive integer type that values of the
/// integer type `Src` can be converted to. This does the work behind
/// [`IntCast`]'s methods, which callers should use instead.
#[doc(hidden)]
pub trait IntCastTarget<Src>: sealed::Sealed + Sized {
    /// See [`IntCast::wrapping_as`].
    fn wrapping_from(src: Src) -> Self;
    /// See [`IntCast::saturating_as`].
    fn saturating_from(src: Src) -> Self;
    /// See [`IntCast::checked_as`].
    fn checked_from(src: Src) -> Option<Self>;
}

macro_rules! impl_int_cast {
    // Implement the two marker traits, and then implement all pairs of conversion traits.
    ($($src:ty),*) => {$(
        impl sealed::Sealed for $src {}
        impl IntCast for $src {}
        impl_int_cast!(@to $src => u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize);
    )*};
    (@to $src:ty => $($dst:ty),*) => {$(
        impl IntCastTarget<$src> for $dst {
            #[inline]
            #[allow(
                clippy::cast_lossless,
                clippy::cast_possible_truncation,
                clippy::cast_possible_wrap,
                clippy::cast_sign_loss,
                clippy::unnecessary_cast,
                reason = "Wrapping is the expected behavior"
            )]
            fn wrapping_from(src: $src) -> Self {
                src as $dst
            }

            #[inline]
            fn saturating_from(src: $src) -> Self {
                match <$dst>::try_from(src) {
                    Ok(value) => value,
                    // Only a signed source can be below the target's range.
                    Err(_) if src < <$src>::default() => <$dst>::MIN,
                    Err(_) => <$dst>::MAX,
                }
            }

            #[inline]
            fn checked_from(src: $src) -> Option<Self> {
                <$dst>::try_from(src).ok()
            }
        }
    )*};
}

impl_int_cast!(u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize);

// ---------------------------------------------------------------------------
// Conversions involving floats
// ---------------------------------------------------------------------------

impl sealed::Sealed for f32 {}
impl sealed::Sealed for f64 {}

/// Indicates that `Self` is a primitive number type, which can be converted
/// to/from `f32` or `f64` with the methods below. Floats can also be converted
/// to any primitive integer type, but only exactly.
pub trait FloatCast: sealed::Sealed + Copy + Display {
    /// Converts to the float type `F`, rounding to the nearest representable
    /// value.
    ///
    /// Values too large for `F` become infinity, and NaN stays NaN.
    ///
    /// If you want to convert from a float to an integer, round first (e.g.
    /// with `round()` or `floor()`), then do an exact conversion.
    #[inline]
    fn lossy_as<F: LossyCastTarget<Self>>(self) -> F {
        F::lossy_from(self)
    }

    /// Converts to `T`. Returns `None` if `T` cannot represent `self` exactly.
    ///
    /// Converting to an integer requires a whole number in `T`'s range, so
    /// fractions, NaN and infinities return `None`. Converting between floats
    /// keeps NaN as NaN, and infinities as infinities.
    #[inline]
    fn checked_exact_as<T: ExactCastTarget<Self>>(self) -> Option<T> {
        T::checked_exact_from(self)
    }

    /// Converts to `T`. Panics if `T` cannot represent `self` exactly.
    ///
    /// See [`checked_exact_as`](Self::checked_exact_as) for details.
    #[inline]
    #[track_caller]
    fn exact_as<T: ExactCastTarget<Self>>(self) -> T {
        match T::checked_exact_from(self) {
            Some(value) => value,
            None => panic!("{self} is not exactly representable as {}", type_name::<T>()),
        }
    }
}

/// Indicates that values of type `Src` can be converted to `Self` whenever
/// `Self` represents them exactly. Don't use this directly.
#[doc(hidden)]
pub trait ExactCastTarget<Src>: sealed::Sealed + Sized {
    /// See [`FloatCast::checked_exact_as`].
    fn checked_exact_from(src: Src) -> Option<Self>;
}

/// Indicates that `Self` is a float type that values of type `Src` can be
/// rounded to. Don't use this directly.
#[doc(hidden)]
pub trait LossyCastTarget<Src>: sealed::Sealed + Sized {
    /// See [`FloatCast::lossy_as`].
    fn lossy_from(src: Src) -> Self;
}

macro_rules! impl_float_cast {
    ($($t:ty),*) => {$(impl FloatCast for $t {})*};
}

impl_float_cast!(u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize, f32, f64);

macro_rules! impl_float_int_casts {
    ($($int:ty),*) => {$(
        // Float to integer.
        impl ExactCastTarget<f64> for $int {
            #[inline]
            #[allow(
                clippy::cast_lossless,
                clippy::cast_possible_truncation,
                clippy::cast_precision_loss,
                clippy::cast_sign_loss,
            )]
            fn checked_exact_from(src: f64) -> Option<Self> {
                // An `f64` converts to `Self` exactly iff it's a whole number
                // within `Self`'s range.
                //
                // Range check: MIN and MAX + 1 are both powers of two, so they're
                // always exactly representable as `f64`. Thus we can check that
                // `MIN <= src < MAX + 1`. We can't do `src <= MAX` because `MAX`
                // may not be exactly representable.
                const MIN: f64 = <$int>::MIN as f64;
                // Convoluted way to compute MAX + 1 as an `f64`, since doing
                // `MAX + 1` before casting would overflow, and casting `MAX`
                // directly might lose information.
                const MAX_PLUS_ONE: f64 = 2.0 * (<$int>::MAX / 2 + 1) as f64;
                // MAX + 1 is at most `2^BITS`, which only fits in an `f64` if
                // it's below `2^MAX_EXP`. Otherwise it would overflow to
                // infinity.
                const _: () = assert!(<$int>::BITS.cast_signed() < f64::MAX_EXP);
                // Infinities are out of range, and NaN fails every comparison,
                // so this rejects both.
                if !(MIN..MAX_PLUS_ONE).contains(&src) {
                    return None;
                }
                // Whole number check: `as` truncates, so `src` is whole iff
                // converting the result back gives `src` again.
                let truncated = src as $int;
                (truncated as f64 == src).then_some(truncated)
            }
        }

        impl ExactCastTarget<f32> for $int {
            #[inline]
            fn checked_exact_from(src: f32) -> Option<Self> {
                // Every `f32` converts to `f64` exactly.
                Self::checked_exact_from(f64::from(src))
            }
        }

        // Also implement int -> float casts
        impl_float_int_casts!(@to_float $int => f32, f64);
    )*};
    (@to_float $int:ty => $($flt:ty),*) => {$(
        // Integer to float.
        impl LossyCastTarget<$int> for $flt {
            #[inline]
            #[allow(
                clippy::cast_lossless,
                clippy::cast_precision_loss,
                reason = "Rounding is the expected behavior"
            )]
            fn lossy_from(src: $int) -> Self {
                src as $flt
            }
        }

        impl ExactCastTarget<$int> for $flt {
            #[inline]
            fn checked_exact_from(src: $int) -> Option<Self> {
                // An integer converts exactly iff its significant bits
                // (from the highest to lowest 1 bits) fit into the float's
                // mantissa, and it isn't too large for the float's exponent.

                let magnitude = src.abs_diff(0);

                // For small float types, the source type may have values that
                // fit in the mantissa, but need a larger exponent than is
                // available.
                if const { <$int>::BITS.cast_signed() > <$flt>::MAX_EXP } {
                    if magnitude.bit_width().cast_signed() > <$flt>::MAX_EXP {
                        return None;
                    }
                }

                // Otherwise, if every value of the source type fits in the mantissa,
                // then we're done.
                if <$int>::BITS <= <$flt>::MANTISSA_DIGITS {
                    return Some(Self::lossy_from(src));
                }

                // `checked_ilog2` is the position of the highest 1 bit (or
                // `None` for zero), and `trailing_zeros` is the position of
                // the lowest 1 bit.
                let significant_bits = match magnitude.checked_ilog2() {
                    None => 0,
                    Some(highest_one_bit) => highest_one_bit - magnitude.trailing_zeros() + 1,
                };

                (significant_bits <= <$flt>::MANTISSA_DIGITS).then(|| Self::lossy_from(src))
            }
        }
    )*};
}

impl_float_int_casts!(u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize);

// Casting from a float to an equal or wider float is always exact
macro_rules! impl_widening_float_casts {
    ($($src:ty => $dst:ty),*) => {$(
        impl LossyCastTarget<$src> for $dst {
            #[inline]
            fn lossy_from(src: $src) -> Self {
                Self::from(src)
            }
        }

        impl ExactCastTarget<$src> for $dst {
            #[inline]
            fn checked_exact_from(src: $src) -> Option<Self> {
                Some(Self::from(src))
            }
        }
    )*};
}

impl_widening_float_casts!(f32 => f32, f32 => f64, f64 => f64);

// For f64 -> f32, we need to be careful.
impl LossyCastTarget<f64> for f32 {
    #[inline]
    #[allow(clippy::cast_possible_truncation, reason = "Rounding is the expected behavior")]
    fn lossy_from(src: f64) -> Self {
        src as f32
    }
}

impl ExactCastTarget<f64> for f32 {
    #[inline]
    fn checked_exact_from(src: f64) -> Option<Self> {
        // The conversion is exact iff converting back gives the original value.
        // NaN never equals itself, but it converts to NaN, so it counts as
        // exact.
        let rounded = Self::lossy_from(src);
        (f64::from(rounded) == src || src.is_nan()).then_some(rounded)
    }
}
