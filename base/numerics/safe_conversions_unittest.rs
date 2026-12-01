// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//base:safe_conversions";
}

use rust_gtest_interop::prelude::*;
use safe_conversions::{FloatCast, IntCast};

// Note that Rust gtests can't test panics, because a panic aborts the whole
// test binary. So `strict_as` and `exact_as` are only tested with values that
// succeed. They're implemented using `checked_as` and `checked_exact_as` in any
// case.

// ---------------------------------------------------------------------------
// Integer to integer
// ---------------------------------------------------------------------------

// Checks every `IntCast` method for converting `$value` (of type `$src`) to
// each `$target` type.
//
// The expected results depend on whether `$value` fits in `$target`, i.e.
// whether `$target::MIN <= $value <= $target::MAX`. To compare numbers of
// different types, this converts them all to `i128` (not `u128`, because
// `$value` and `$target::MIN` can be negative). Very large `u128`s are
// instead tested by `IntCastLargeU128`.
macro_rules! check_int_casts {
    ($value:expr, $src:ty => $($target:ty),*) => {$({
        // Give each `($src, $target)` pair its own function to avoid
        // `clippy::large_unopt_stack_frames` (otherwise, we'd allocate
        // too much stack space in unoptimized builds).
        fn check_pair(value: $src) {
            let context = format!("{value} as {}", stringify!($target));

            // Does `value` fit in `$target`?
            let value_i128 = i128::try_from(value).unwrap();
            let target_min_i128 = i128::try_from(<$target>::MIN).unwrap();
            // `u128::MAX` doesn't fit in `i128`, so clamp it to `i128::MAX`.
            // That doesn't change the comparison, since `value_i128` is at most
            // `i128::MAX` anyway.
            let target_max_i128 = i128::try_from(<$target>::MAX).unwrap_or(i128::MAX);
            let fits = (target_min_i128..=target_max_i128).contains(&value_i128);

            // `checked_as` returns the same number as a `$target` if it fits,
            // and `None` if it doesn't. `strict_as` returns the same number.
            let expected_checked_as = fits.then(|| <$target>::try_from(value).unwrap());

            expect_eq!(value.checked_as::<$target>(), expected_checked_as, "{context}");

            if let Some(expected_strict_as) = expected_checked_as {
                expect_eq!(value.strict_as::<$target>(), expected_strict_as, "{context}");
            }

            // `saturating_as` returns the same number if it fits, and otherwise
            // whichever end of `$target`'s range is closest.
            let expected_saturating_as = match expected_checked_as {
                Some(same_number) => same_number,
                None if value_i128 < target_min_i128 => <$target>::MIN,
                None => <$target>::MAX,
            };
            expect_eq!(value.saturating_as::<$target>(), expected_saturating_as, "{context}");

            // `wrapping_as` is meant to do the same as `as`, which keeps the
            // low bits.
            #[allow(
                clippy::cast_lossless,
                clippy::cast_possible_truncation,
                clippy::cast_possible_wrap,
                clippy::cast_sign_loss,
                clippy::unnecessary_cast,
            )]
            let expected_wrapping_as = value as $target;
            expect_eq!(value.wrapping_as::<$target>(), expected_wrapping_as, "{context}");
        }
        check_pair($value);
    })*};
}

// Runs `check_int_casts!` with every integer type as the target.
macro_rules! check_int_casts_to_every_type {
    ($value:expr, $src:ty) => {
        check_int_casts!(
            $value, $src => u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize
        );
    };
}

/// Inputs for the integer tests. We test the three values around each end of
/// the type's range (MIN and MAX, +/- 1). Values above `i128::MAX` are tested
/// in `IntCastLargeU128`.
fn range_edges() -> Vec<i128> {
    // 0 is also `u128::MIN`.
    let mut edges = vec![0, i128::MIN, i128::MAX];
    macro_rules! push_edges {
        ($($t:ty),*) => {$(
            edges.push(i128::try_from(<$t>::MIN).unwrap());
            edges.push(i128::try_from(<$t>::MAX).unwrap());
        )*};
    }
    push_edges!(u8, u16, u32, u64, usize, i8, i16, i32, i64, isize);
    let mut values: Vec<i128> = edges
        .iter()
        .flat_map(|&edge| [edge.checked_sub(1), Some(edge), edge.checked_add(1)])
        .flatten()
        .collect();
    values.sort_unstable();
    values.dedup();
    values
}

// For the wider source types, every range edge that fits in the source type
// (see `range_edges`), converted to every integer type.
#[gtest(RustSafeConversionsTest, IntCastRangeEdges)]
fn test_int_cast_range_edges() {
    macro_rules! check_sources {
        ($($src:ty),*) => {$(
            for value in range_edges().into_iter().filter_map(|edge| <$src>::try_from(edge).ok()) {
                check_int_casts_to_every_type!(value, $src);
            }
        )*};
    }
    check_sources!(u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize);
}

// `check_int_casts!` uses `i128` as its common type for comparisons, so it
// can't check `u128` values above `i128::MAX`. Just do it manually here.
#[gtest(RustSafeConversionsTest, IntCastLargeU128)]
fn test_int_cast_large_u128() {
    expect_eq!(u128::MAX.wrapping_as::<u8>(), u8::MAX);
    expect_eq!(u128::MAX.wrapping_as::<i128>(), -1);
    expect_eq!(u128::MAX.saturating_as::<i128>(), i128::MAX);
    expect_eq!(u128::MAX.saturating_as::<u64>(), u64::MAX);
    expect_eq!(u128::MAX.checked_as::<i128>(), None);
    expect_eq!(u128::MAX.checked_as::<u128>(), Some(u128::MAX));
    expect_eq!(u128::MAX.strict_as::<u128>(), u128::MAX);

    // 2^127, the smallest `u128` that doesn't fit in `i128`.
    let above_i128 = i128::MAX.cast_unsigned() + 1;
    expect_eq!(above_i128.wrapping_as::<i128>(), i128::MIN);
    expect_eq!(above_i128.saturating_as::<i128>(), i128::MAX);
    expect_eq!(above_i128.checked_as::<i128>(), None);
}

// Typical uses, as readable examples.
#[gtest(RustSafeConversionsTest, IntCastExamples)]
fn test_int_cast_examples() {
    // Keep the low 32 bits.
    expect_eq!(0x1_2345_6789u64.wrapping_as::<u32>(), 0x2345_6789);
    // Reinterpret the low 32 bits as signed, ignoring the high bits.
    expect_eq!(0xABCD_EF01_FFFF_FFF4u64.wrapping_as::<i32>(), -12);
    expect_eq!(usize::MAX.saturating_as::<u32>(), u32::MAX);
    expect_eq!((-5i64).saturating_as::<u64>(), 0);
    expect_eq!(300usize.checked_as::<u8>(), None);
    expect_eq!(15usize.strict_as::<u16>(), 15);

    // The target type can be inferred.
    let inferred: u16 = 1234u64.strict_as();
    expect_eq!(inferred, 1234);
}

// ---------------------------------------------------------------------------
// Conversions involving floats
// ---------------------------------------------------------------------------

// `checked_exact_as::<f32>()` should return the integer as an `f32` if `f32`
// can hold it exactly, and `None` otherwise. This tests every `u32` and `i32`
// near the places where that's easiest to get wrong.
//
// The expected result comes from `as`, which rounds to the nearest `f32`: the
// integer fits iff converting the rounded value back gives the same integer.
#[gtest(RustSafeConversionsTest, IntToF32NearPrecisionLimits)]
fn test_int_to_f32_near_precision_limits() {
    #[allow(clippy::cast_possible_truncation, clippy::cast_precision_loss)]
    // An alternate way to figure out what we expect the cast result to be.
    fn expected_f32(integer: i64) -> Option<f32> {
        let rounded = integer as f32;
        (rounded as i64 == integer).then_some(rounded)
    }

    // Every integer within 4096 of `point`. Near 2^32, consecutive `f32`s are
    // 256 apart, so even there this includes many integers that `f32` can
    // hold, and many it can't.
    let near = |point: i64| point - 4096..=point + 4096;
    let inputs = [
        // `f32` holds every integer up to 2^24, but not 2^24 + 1.
        near(1 << 24),
        // Above 2^24, the gap between consecutive `f32`s doubles at each power
        // of two.
        near(1 << 25),
        near(1 << 31),
        // `as` rounds `u32::MAX` up to 2^32.
        near(u32::MAX.into()),
        // Negative values, because the implementation works on the magnitude.
        near(-(1 << 24)),
        near(-(1 << 25)),
        // `i32::MIN`'s magnitude doesn't fit in `i32`.
        near(i32::MIN.into()),
    ];
    for integer in inputs.into_iter().flatten() {
        let expected = expected_f32(integer);
        // Test the integer as a `u32` and as an `i32`, if it fits.
        if let Ok(value) = u32::try_from(integer) {
            expect_eq!(value.checked_exact_as::<f32>(), expected, "{value}u32");
        }
        if let Ok(value) = i32::try_from(integer) {
            expect_eq!(value.checked_exact_as::<f32>(), expected, "{value}i32");
        }
    }
}

// Hand-picked integer -> float cases.
#[gtest(RustSafeConversionsTest, IntToFloatExamples)]
fn test_int_to_float_examples() {
    // `f32` holds every integer up to 2^24, but only some above that.
    expect_eq!((1u32 << 24).checked_exact_as::<f32>(), Some(2f32.powi(24)));
    expect_eq!(((1u32 << 24) + 1).checked_exact_as::<f32>(), None);
    expect_eq!(((1u32 << 24) + 2).checked_exact_as::<f32>(), Some(2f32.powi(24) + 2.0));
    expect_eq!((1usize << 24).exact_as::<f32>(), 2f32.powi(24));
    // Zero has no 1 bits, which the implementation handles separately.
    expect_eq!(0u64.exact_as::<f32>(), 0.0);
    // Every value of a small type fits, so this skips the check.
    expect_eq!(i8::MIN.exact_as::<f32>(), -128.0);

    // Large values are exact if their significant bits (from the highest 1 bit
    // to the lowest) fit in the mantissa, regardless of how big they are.
    expect_eq!((1u64 << 40).checked_exact_as::<f32>(), Some(2f32.powi(40)));
    // -2^63 has one significant bit, and its magnitude doesn't fit in `i64`.
    expect_eq!(i64::MIN.checked_exact_as::<f32>(), Some(-(2f32.powi(63))));
    expect_eq!(u64::MAX.checked_exact_as::<f32>(), None);
    // The largest `u128` that fits.
    let largest_u128 = u128::MAX << 104;
    expect_eq!(largest_u128.checked_exact_as::<f32>(), Some(f32::MAX));
    // `as` would round this up to infinity.
    expect_eq!(u128::MAX.checked_exact_as::<f32>(), None);

    // `f64` holds every integer up to 2^53, but only some above that.
    expect_eq!((1u64 << 53).checked_exact_as::<f64>(), Some(2f64.powi(53)));
    expect_eq!(((1u64 << 53) + 1).checked_exact_as::<f64>(), None);
    expect_eq!(((1u64 << 53) + 2).checked_exact_as::<f64>(), Some(2f64.powi(53) + 2.0));
    // The largest `u64` that fits: 53 one bits, then 11 zeros.
    let largest_u64 = u64::MAX << 11;
    expect_eq!(largest_u64.checked_exact_as::<f64>(), Some(2f64.powi(64) - 2f64.powi(11)));
    expect_eq!((largest_u64 + 1).checked_exact_as::<f64>(), None);
    expect_eq!(u128::MAX.checked_exact_as::<f64>(), None);

    // `lossy_as` rounds instead.
    expect_eq!(((1u32 << 24) + 1).lossy_as::<f32>(), 2f32.powi(24));
}

#[gtest(RustSafeConversionsTest, FloatToFloat)]
fn test_float_to_float() {
    expect_eq!(0.5f64.checked_exact_as::<f32>(), Some(0.5));
    // 0.1 has no exact binary representation, and `f64`'s approximation of it
    // has more significant bits than `f32` can hold.
    expect_eq!(0.1f64.checked_exact_as::<f32>(), None);
    expect_eq!(0.1f64.lossy_as::<f32>(), 0.1f32);
    // The sign of zero is kept.
    expect_true!((-0.0f64).checked_exact_as::<f32>().is_some_and(f32::is_sign_negative));
    // The largest `f32`.
    expect_eq!(f64::from(f32::MAX).checked_exact_as::<f32>(), Some(f32::MAX));
    // The smallest normal `f32`.
    expect_eq!(f64::from(f32::MIN_POSITIVE).checked_exact_as::<f32>(), Some(f32::MIN_POSITIVE));
    // The smallest subnormal `f32`.
    let tiny = f32::from_bits(1);
    expect_eq!(f64::from(tiny).checked_exact_as::<f32>(), Some(tiny));
    // Too small for `f32`: rounds to zero.
    expect_eq!(f64::MIN_POSITIVE.checked_exact_as::<f32>(), None);
    // Too large for `f32`: rounds to infinity.
    expect_eq!(1e300f64.checked_exact_as::<f32>(), None);
    expect_eq!(1e300f64.lossy_as::<f32>(), f32::INFINITY);
    // `f32` has infinities and NaN too, so they convert. (NaN never equals
    // itself, so it's checked with `is_nan`.)
    expect_eq!(f64::INFINITY.exact_as::<f32>(), f32::INFINITY);
    expect_eq!(f64::NEG_INFINITY.exact_as::<f32>(), f32::NEG_INFINITY);
    expect_true!(f64::NAN.exact_as::<f32>().is_nan());
    expect_true!(f64::NAN.lossy_as::<f32>().is_nan());

    // Widening and identity conversions are always exact.
    expect_eq!(0.1f32.exact_as::<f64>(), f64::from(0.1f32));
    expect_eq!(0.1f32.exact_as::<f32>(), 0.1);
    expect_eq!(0.1f64.exact_as::<f64>(), 0.1);
}

#[gtest(RustSafeConversionsTest, FloatToIntNearSmallTypeLimits)]
fn test_float_to_int_near_small_type_limits() {
    let inputs = [
        -33_000..=-32_500, // Around `i16::MIN`.
        -300..=300,        // Around zero, and the limits of `i8` and `u8`.
        32_500..=33_000,   // Around `i16::MAX`.
        65_000..=66_000,   // Around `u16::MAX`.
    ];
    for whole in inputs.into_iter().flatten() {
        // These numbers are far below 2^24, so both float types hold them, and
        // them plus 0.5, exactly.
        #[allow(clippy::cast_precision_loss)]
        let (whole_f64, whole_f32) = (f64::from(whole), whole as f32);
        let (not_whole_f64, not_whole_f32) = (whole_f64 + 0.5, whole_f32 + 0.5);
        macro_rules! check_every_target {
            ($($int:ty),*) => {$(
                let expected = <$int>::try_from(whole).ok();
                expect_eq!(whole_f64.checked_exact_as::<$int>(), expected, "{whole_f64}");
                expect_eq!(whole_f32.checked_exact_as::<$int>(), expected, "{whole_f32}");
                expect_eq!(not_whole_f64.checked_exact_as::<$int>(), None, "{not_whole_f64}");
                expect_eq!(not_whole_f32.checked_exact_as::<$int>(), None, "{not_whole_f32}");
            )*};
        }
        check_every_target!(u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize);
    }
}

// Hand-picked float -> integer cases.
#[gtest(RustSafeConversionsTest, FloatToIntExamples)]
fn test_float_to_int_examples() {
    expect_eq!(2.0f64.exact_as::<i32>(), 2);
    expect_eq!((-128.0f32).exact_as::<i8>(), -128);
    expect_eq!(255.0f32.exact_as::<u8>(), 255);
    // -0.0 is zero, so it converts even to unsigned types.
    expect_eq!((-0.0f64).exact_as::<u8>(), 0);
    // Fractions never convert.
    expect_eq!(2.5f64.checked_exact_as::<i32>(), None);
    expect_eq!((-0.5f32).checked_exact_as::<i32>(), None);
    // The smallest positive `f32`, which isn't a whole number.
    expect_eq!(f32::from_bits(1).checked_exact_as::<u8>(), None);

    // Round explicitly to convert values that aren't whole.
    expect_eq!(2.7f64.round().exact_as::<i32>(), 3);
    expect_eq!(2.7f64.floor().exact_as::<i32>(), 2);

    // NaN and infinities never convert, even to the widest types.
    for value in [f64::NAN, f64::INFINITY, f64::NEG_INFINITY] {
        expect_eq!(value.checked_exact_as::<u128>(), None, "{value}");
        expect_eq!(value.checked_exact_as::<i128>(), None, "{value}");
        expect_eq!(value.checked_exact_as::<u8>(), None, "{value}");
    }
    for value in [f32::NAN, f32::INFINITY, f32::NEG_INFINITY] {
        expect_eq!(value.checked_exact_as::<u128>(), None, "{value}");
        expect_eq!(value.checked_exact_as::<i128>(), None, "{value}");
        expect_eq!(value.checked_exact_as::<u8>(), None, "{value}");
    }

    // The ends of the wider types' ranges. The whole numbers that fit in a type
    // are those from MIN up to, but not including, MAX + 1, so MIN must convert
    // and MAX + 1 must not.
    // `i32`: MIN is -2^31, and MAX + 1 is 2^31.
    expect_eq!((-(2f32.powi(31))).checked_exact_as::<i32>(), Some(i32::MIN));
    expect_eq!(2f32.powi(31).checked_exact_as::<i32>(), None);
    // `u32`: MAX + 1 is 2^32.
    expect_eq!(2f32.powi(32).checked_exact_as::<u32>(), None);
    // `i64`: MIN is -2^63, and MAX + 1 is 2^63, which does fit in `u64`.
    expect_eq!((-(2f64.powi(63))).checked_exact_as::<i64>(), Some(i64::MIN));
    expect_eq!(2f64.powi(63).checked_exact_as::<i64>(), None);
    expect_eq!(2f64.powi(63).checked_exact_as::<u64>(), Some(1 << 63));
    // `u64`: MAX + 1 is 2^64. The largest `f64` below that is 2^64 - 2^11,
    // which is 53 one bits, then 11 zeros.
    expect_eq!(2f64.powi(64).checked_exact_as::<u64>(), None);
    expect_eq!((2f64.powi(64) - 2f64.powi(11)).checked_exact_as::<u64>(), Some(u64::MAX << 11));
    // `i128`: MIN is -2^127, and MAX + 1 is 2^127, which does fit in `u128`.
    expect_eq!((-(2f64.powi(127))).checked_exact_as::<i128>(), Some(i128::MIN));
    expect_eq!(2f64.powi(127).checked_exact_as::<i128>(), None);
    expect_eq!(2f64.powi(127).checked_exact_as::<u128>(), Some(1 << 127));
    // `u128`: MAX + 1 is 2^128.
    expect_eq!(2f64.powi(128).checked_exact_as::<u128>(), None);
    // `f32::MAX` is 24 one bits, then 104 zeros, i.e. (2^24 - 1) * 2^104. That
    // fits in `u128` but not `i128`.
    expect_eq!(f32::MAX.checked_exact_as::<u128>(), Some(u128::MAX << 104));
    expect_eq!(f32::MAX.checked_exact_as::<i128>(), None);
    expect_eq!(f32::MIN.checked_exact_as::<i128>(), None);
    // Far too large for any integer type.
    expect_eq!(f64::MAX.checked_exact_as::<u128>(), None);
}
