/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

//! Routines for IDCT
//!
//! Essentially we provide 2 routines for IDCT, a scalar implementation and a not super optimized
//! AVX2 one, i'll talk about them here.
//!
//! There are 2 reasons why we have the avx one
//! 1. No one compiles with -C target-features=avx2 hence binaries won't probably take advantage(even
//!    if it exists).
//! 2. AVX employs zero short circuit in a way the scalar code cannot employ it.
//!     - AVX does this by checking for MCU's whose 63 AC coefficients are zero and if true, it writes
//!       values directly, if false, it goes the long way of calculating.
//!     - Although this can be trivially implemented in the scalar version, it  generates code
//!       I'm not happy width(scalar version that basically loops and that is too many branches for me)
//!       The avx one does a better job of using bitwise or's with (`_mm256_or_si256`) which is magnitudes of faster
//!       than anything I could come up with
//!
//! The AVX code also has some cool transpose_u16 instructions which look so complicated to be cool
//! (spoiler alert, i barely understand how it works, that's why I credited the owner).
//!
#![allow(
    clippy::excessive_precision,
    clippy::unreadable_literal,
    clippy::module_name_repetitions,
    unused_parens,
    clippy::wildcard_imports
)]

use zune_core::log::debug;
use zune_core::options::DecoderOptions;

use crate::decoder::IDCTPtr;
use crate::idct::scalar::{idct_int, idct_int_1x1};

// Match libjpeg's JDCT_ISLOW: 13-bit constants and two fractional bits
// between passes. Round once per pass; the final bias also level-shifts by 128.
const CONST_BITS: i32 = 13;
const PASS1_SHIFT: i32 = CONST_BITS - 2;
const PASS1_ROUND: i32 = 1 << (PASS1_SHIFT - 1);
const OUTPUT_SHIFT: i32 = CONST_BITS + 2 + 3;
const SCALE_BITS: i32 = (1 << (OUTPUT_SHIFT - 1)) + (128 << OUTPUT_SHIFT);

#[cfg(feature = "x86")]
pub mod avx2;
#[cfg(feature = "neon")]
pub mod neon;

pub mod scalar;
mod scaled_basis;

/// Choose an appropriate IDCT function
#[allow(unused_variables)]
pub fn choose_idct_func(options: &DecoderOptions) -> IDCTPtr {
    #[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
    #[cfg(feature = "x86")]
    {
        if options.use_avx2() {
            debug!("Using vector integer IDCT");
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_avx2()` only returns true if avx2 is supported.
                unsafe { avx2::idct_avx2(a,b,c) }
            };
        }
    }
    #[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
    #[cfg(feature = "neon")]
    {
        if options.use_neon() {
            debug!("Using vector integer IDCT");
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_neon()` only returns true if neon is supported.
                unsafe { neon::idct_neon(a,b,c) }
            };
        }
    }
    debug!("Using scalar integer IDCT");
    // use generic one
    return idct_int;
}

/// Choose a function to implement 4x4 IDCT.
///
/// These functions get the same input but have an extra contract: Only the first 4x4 block of
/// coefficients are non-zero. All other entries are zeroed.
///
/// **The callee must uphold that contract on return**
#[allow(unused_variables)]
pub fn choose_idct_4x4_func(options: &DecoderOptions) -> IDCTPtr {
    #[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
    #[cfg(feature = "x86")]
    {
        if options.use_avx2() {
            debug!("Using vector integer IDCT");
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_avx2()` only returns true if avx2 is supported.
                unsafe { avx2::idct_avx2_4x4(a,b,c) }
            };
        }
    }
    #[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
    #[cfg(feature = "neon")]
    {
        if options.use_neon() {
            debug!("Using vector integer 4x4 IDCT");
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_neon()` only returns true if neon is supported.
                unsafe { neon::idct_neon_4x4(a, b, c) }
            };
        }
    }

    scalar::idct4x4
}

#[allow(unused_variables)]
pub fn choose_idct_1x1_func(options: &DecoderOptions) -> IDCTPtr {
    #[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
    #[cfg(feature = "x86")]
    {
        if options.use_avx2() {
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_avx2()` only returns true if avx2 is supported.
                unsafe { avx2::idct_avx2_1x1(a, b, c) }
            };
        }
    }
    #[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
    #[cfg(feature = "neon")]
    {
        if options.use_neon() {
            return |a: &mut [i32; 64], b: &mut [i16], c: usize| {
                // SAFETY: `options.use_neon()` only returns true if neon is supported.
                unsafe { neon::idct_neon_1x1(a, b, c) }
            };
        }
    }
    idct_int_1x1
}

#[cfg(test)]
#[allow(unreachable_code)]
#[allow(dead_code)]
mod tests {
    use super::*;

    fn check_scaled_idct(input: [i32; 64], half: [i16; 16], quarter: [i16; 4], eighth: i16) {
        const STRIDE: usize = 7;
        let cases: [(usize, IDCTPtr, &[i16]); 3] = [
            (4, scalar::idct_scaled_4x4, &half),
            (2, scalar::idct_scaled_2x2, &quarter),
            (1, scalar::idct_scaled_1x1, core::slice::from_ref(&eighth))
        ];
        for (side, transform, expected) in cases {
            let mut coefficients = input;
            let mut output = vec![-1; (side - 1) * STRIDE + side];
            transform(&mut coefficients, &mut output, STRIDE);
            assert_eq!(coefficients, input);
            for (index, sample) in output.into_iter().enumerate() {
                let row = index / STRIDE;
                let column = index % STRIDE;
                let value = if column < side { expected[row * side + column] } else { -1 };
                assert_eq!(sample, value, "scale 1/{}, position {index}", 8 / side);
            }
        }
    }

    #[test]
    fn scaled_idct_native_mixed_and_clipping() {
        // Golden samples were produced by libjpeg-turbo's reduced IDCTs with
        // unit quantization, not by resizing its full-size output.
        let mut input = [0; 64];
        for (coefficient, index) in input.iter_mut().zip(0_i32..) {
            *coefficient = ((index * 29) % 107) - 53;
        }
        check_scaled_idct(
            input,
            [
                122, 116, 112, 114, 115, 84, 157, 132, 115, 124, 126, 112, 122, 129, 123, 138
            ],
            [109, 129, 123, 125],
            121
        );
        input.fill(0);
        input[0] = 700;
        input[1] = 700;
        input[8] = -400;
        input[9] = 200;
        check_scaled_idct(
            input,
            [
                255, 215, 88, 0, 255, 242, 135, 60, 255, 255, 203, 147, 255, 255, 250, 208
            ],
            [255, 70, 255, 202],
            216
        );
    }

    #[test]
    fn scaled_idct_native_axis_and_rounding() {
        let mut input = [0; 64];
        input[0] = -5;
        check_scaled_idct(input, [127; 16], [127; 4], 127);
        input.fill(0);
        input[1] = 47;
        input[3] = -83;
        input[7] = 19;
        check_scaled_idct(
            input,
            [
                130, 142, 114, 126, 130, 142, 114, 126, 130, 142, 114, 126, 130, 142, 114, 126
            ],
            [136, 120, 136, 120],
            128
        );
        input.fill(0);
        input[8] = -101;
        input[24] = 35;
        input[56] = -49;
        check_scaled_idct(
            input,
            [
                115, 115, 115, 115, 117, 117, 117, 117, 139, 139, 139, 139, 141, 141, 141, 141
            ],
            [116, 116, 140, 140],
            128
        );
    }

    #[test]
    fn scaled_idct_discards_cancelled_frequencies() {
        let mut input = [0; 64];
        input[4] = 719;
        input[32] = -299;
        input[36] = 153;
        check_scaled_idct(input, [128; 16], [128; 4], 128);
    }

    fn check_idct(input: [i32; 64], expected: [i16; 64], reduced: bool) {
        const STRIDE: usize = 13;
        let mut functions: Vec<(&str, IDCTPtr)> = vec![
            ("scalar", idct_int),
            ("native", choose_idct_func(&DecoderOptions::new_fast())),
        ];
        if reduced {
            functions.push(("scalar 4x4", scalar::idct4x4));
            functions.push((
                "native 4x4",
                choose_idct_4x4_func(&DecoderOptions::new_fast())
            ));
        }
        if input[1..].iter().all(|&coefficient| coefficient == 0) {
            functions.push(("DC only", idct_int_1x1));
            functions.push((
                "native DC only",
                choose_idct_1x1_func(&DecoderOptions::new_fast())
            ));
        } else {
            #[cfg(all(feature = "x86", any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
            if DecoderOptions::new_fast().use_avx2() {
                functions.push(("AVX2 nonzero", |a, b, c| {
                    // SAFETY: AVX2 support was checked above.
                    unsafe { avx2::idct_avx2_nonzero(a, b, c) }
                }));
            }
        }
        for (name, function) in functions {
            let mut coefficients = input;
            let mut output = [-1; 8 * STRIDE];
            function(&mut coefficients, &mut output, STRIDE);
            for (row, expected) in output.chunks_exact(STRIDE).zip(expected.chunks_exact(8)) {
                assert_eq!(&row[..8], expected, "{name}");
                assert_eq!(&row[8..], &[-1; STRIDE - 8], "{name} overwrote padding");
            }
            if name.ends_with("4x4") {
                for (index, coefficient) in coefficients.iter().enumerate() {
                    if index / 8 >= 4 || index % 8 >= 4 {
                        assert_eq!(*coefficient, 0, "{name} violated the 4x4 contract");
                    }
                }
            }
        }
    }

    #[test]
    fn islow_rounding() {
        // Golden samples from libjpeg's jidctint.c, with unit quantization.
        let mut coefficients = [0; 64];
        coefficients[9] = -255;
        #[rustfmt::skip]
        let expected = [
            67, 76, 93, 116, 140, 163, 180, 189,
            76, 84, 99, 118, 138, 157, 172, 180,
            93, 99, 108, 121, 135, 148, 157, 163,
            116, 118, 121, 126, 130, 135, 138, 140,
            140, 138, 135, 130, 126, 121, 118, 116,
            163, 157, 148, 135, 121, 108, 99, 93,
            180, 172, 157, 138, 118, 99, 84, 76,
            189, 180, 163, 140, 116, 93, 76, 67,
        ];
        check_idct(coefficients, expected, true);

        coefficients[9] = 0;
        coefficients[0] = 255;
        coefficients[63] = -256;
        #[rustfmt::skip]
        let expected = [
            157, 167, 150, 172, 148, 170, 153, 162,
            167, 140, 189, 125, 195, 130, 180, 153,
            149, 189, 116, 212, 108, 204, 130, 170,
            172, 125, 212, 98, 221, 108, 195, 148,
            148, 195, 108, 221, 98, 212, 125, 172,
            170, 130, 204, 108, 212, 116, 189, 149,
            153, 180, 130, 195, 125, 189, 140, 167,
            162, 153, 170, 148, 172, 149, 167, 157,
        ];
        check_idct(coefficients, expected, false);
    }

    #[test]
    fn islow_4x4_rounding() {
        #[rustfmt::skip]
        let coefficients = [
            -254, -7, 0, 0, 0, 0, 0, 0,
            7, 0, -30, 32, 0, 0, 0, 0,
            7, 0, -30, 32, 0, 0, 0, 0,
            7, 0, -30, 32, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
        ];
        #[rustfmt::skip]
        let expected = [
            98, 86, 85, 106, 131, 130, 97, 64,
            96, 92, 92, 100, 109, 109, 97, 85,
            94, 98, 99, 93, 86, 87, 97, 107,
            94, 99, 100, 91, 80, 82, 97, 113,
            95, 97, 98, 94, 89, 90, 97, 104,
            95, 95, 95, 96, 97, 97, 97, 97,
            95, 96, 97, 95, 93, 94, 97, 101,
            94, 98, 99, 93, 85, 86, 97, 108,
        ];
        check_idct(coefficients, expected, true);
    }

    #[test]
    fn islow_final_rounding_and_clipping() {
        // An extra first-pass rounding bias in the final pass changes 227 to 228.
        let mut row = [0, 0, 29, 93, 163, 227, 255, 255];
        for coefficient in [-1013, 1013] {
            let mut coefficients = [0; 64];
            coefficients[1] = coefficient;
            let mut expected = [0; 64];
            for output_row in expected.chunks_exact_mut(8) {
                output_row.copy_from_slice(&row);
            }
            check_idct(coefficients, expected, true);
            row.reverse();
        }
    }

    #[test]
    fn dc_rounding_and_extremes() {
        for dc in [-2048, -1024, -1023, -4, -1, 0, 3, 4, 1015, 1016, 1023, 2047] {
            let mut coefficients = [0; 64];
            coefficients[0] = dc;
            let sample = (((dc + 4) >> 3) + 128).clamp(0, 255) as i16;
            check_idct(coefficients, [sample; 64], true);
        }
    }

    #[test]
    fn scalar_simd_consistency() {
        let mut state = 0x12345678_u32;
        for reduced in [false, true] {
            for _ in 0..256 {
                let mut coefficients = [0; 64];
                for (index, coefficient) in coefficients.iter_mut().enumerate() {
                    state = state.wrapping_mul(1664525).wrapping_add(1013904223);
                    if !reduced || (index / 8 < 4 && index % 8 < 4) {
                        *coefficient = (state >> 16) as i32 - 32768;
                    }
                }
                let mut expected = [0; 64];
                let mut reference_coefficients = coefficients;
                idct_int(&mut reference_coefficients, &mut expected, 8);
                check_idct(coefficients, expected, reduced);
            }
        }
    }

    #[test]
    fn wide_dc_zero_ac_matches_scalar() {
        for dc in [-76500_i32, -65536, -32769, 32768, 65535, 65536, 76500] {
            let mut coefficients = [0; 64];
            coefficients[0] = dc;
            let sample = (dc.wrapping_add(1028) >> 3).clamp(0, 255) as i16;
            check_idct(coefficients, [sample; 64], false);
        }
    }

    #[test]
    #[allow(clippy::cast_possible_wrap)]
    fn dequantized_i32_simd_consistency() {
        let mut state = 0x8765_4321_u32;
        for reduced in [false, true] {
            for mask in [255, 32767, 65535, i32::MAX as u32, u32::MAX] {
                for _ in 0..32 {
                    let mut coefficients = [0; 64];
                    for (index, coefficient) in coefficients.iter_mut().enumerate() {
                        state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
                        if !reduced || (index / 8 < 4 && index % 8 < 4) {
                            *coefficient = (state & mask) as i32;
                            if state & 1 != 0 {
                                *coefficient = coefficient.wrapping_neg();
                            }
                        }
                    }
                    let mut expected = [0; 64];
                    let mut reference_coefficients = coefficients;
                    idct_int(&mut reference_coefficients, &mut expected, 8);
                    check_idct(coefficients, expected, reduced);
                }
            }
        }
    }

    #[cfg(all(
        feature = "std",
        feature = "x86",
        any(target_arch = "x86", target_arch = "x86_64"),
        target_feature = "sse2"
    ))]
    #[test]
    fn avx2_output_bounds_are_checked_before_raw_stores() {
        if !DecoderOptions::new_fast().use_avx2() {
            return;
        }
        let functions: [IDCTPtr; 4] = [
            |a, b, c| unsafe { avx2::idct_avx2(a, b, c) },
            |a, b, c| unsafe { avx2::idct_avx2_nonzero(a, b, c) },
            |a, b, c| unsafe { avx2::idct_avx2_4x4(a, b, c) },
            |a, b, c| unsafe { avx2::idct_avx2_1x1(a, b, c) }
        ];
        for function in functions {
            for (length, stride) in [(63, 8), (64, 7), (64, usize::MAX / 7 + 1)] {
                assert!(std::panic::catch_unwind(|| {
                    function(&mut [0; 64], &mut [0; 64][..length], stride);
                })
                .is_err());
            }
            let mut output = [-1; 8 + 7 * 13];
            function(&mut [0; 64], &mut output, 13);
            for row in 0..8 {
                assert_eq!(&output[row * 13..row * 13 + 8], &[128; 8]);
            }
        }
    }

    #[test]
    fn idct_test0() {
        let stride = 8;
        let mut coeff = [10; 64];
        let mut coeff2 = [10; 64];
        let mut output_scalar = [0; 64];
        let mut output_vector = [0; 64];
        let idct_func = choose_idct_func(&DecoderOptions::new_fast());
        idct_func(&mut coeff, &mut output_vector, stride);
        idct_int(&mut coeff2, &mut output_scalar, stride);
        assert_eq!(output_scalar, output_vector, "IDCT and scalar do not match");
    }

    #[test]
    fn do_idct_test1() {
        let stride = 8;
        let mut coeff = [14; 64];
        let mut coeff2 = [14; 64];
        let mut output_scalar = [0; 64];
        let mut output_vector = [0; 64];
        let idct_func = choose_idct_func(&DecoderOptions::new_fast());
        idct_func(&mut coeff, &mut output_vector, stride);
        idct_int(&mut coeff2, &mut output_scalar, stride);
        assert_eq!(output_scalar, output_vector, "IDCT and scalar do not match");
    }

    #[test]
    fn do_idct_test2() {
        let stride = 8;
        let mut coeff = [0; 64];
        coeff[0] = 255;
        coeff[63] = -256;
        let mut coeff2 = coeff;
        let mut output_scalar = [0; 64];
        let mut output_vector = [0; 64];
        let idct_func = choose_idct_func(&DecoderOptions::new_fast());
        idct_func(&mut coeff, &mut output_vector, stride);
        idct_int(&mut coeff2, &mut output_scalar, stride);
        assert_eq!(output_scalar, output_vector, "IDCT and scalar do not match");
    }

    #[test]
    fn do_idct_zeros() {
        let stride = 8;
        let mut coeff = [0; 64];
        let mut coeff2 = [0; 64];
        let mut output_scalar = [0; 64];
        let mut output_vector = [0; 64];
        let idct_func = choose_idct_func(&DecoderOptions::new_fast());
        idct_func(&mut coeff, &mut output_vector, stride);
        idct_int(&mut coeff2, &mut output_scalar, stride);
        assert_eq!(output_scalar, output_vector, "IDCT and scalar do not match");
    }

    #[test]
    fn idct_4x4() {
        #[rustfmt::skip]
        const A: [i32; 32] = [
            -254, -7, 0, 0, 0, 0, 0, 0,
            7, 0, -30, 32,  0, 0, 0, 0,
            7, 0, -30, 32,  0, 0, 0, 0,
            7, 0, -30, 32,  0, 0, 0, 0,
        ];

        let v: Vec<IDCTPtr> = vec![
            choose_idct_func(&DecoderOptions::new_safe()),
            choose_idct_4x4_func(&DecoderOptions::new_safe()),
            choose_idct_func(&DecoderOptions::new_fast()),
            choose_idct_4x4_func(&DecoderOptions::new_fast()),
        ];
        let dct_names = vec![
            "safe idct",
            "safe idct 4x4",
            "fast idct",
            "fast idct 4x4",
        ];

        let mut color = vec![];

        for idct in v {
            let mut a = [0i32; 64];
            a[..32].copy_from_slice(&A);
            let mut b = [0i16; 64];

            idct(&mut a, &mut b, 8);

            color.push(b);
        }

        for (wnd, name) in color.windows(2).zip(&dct_names) {
            let [a, b] = wnd else { unreachable!() };
            assert_eq!(a, b, "{name}");
        }
    }

    #[test]
    #[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
    fn avx2_16bit_idct_8x8_4x4_1x1_and_fallback_match_scalar() {
        let options = DecoderOptions::default();
        if !options.use_avx2() {
            return;
        }

        let mut state = 0x9E37_79B9_u32;
        let mut next_range = |lo: i32, hi: i32| -> i32 {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            let span = (hi - lo + 1) as u32;
            lo + ((state >> 8) % span) as i32
        };

        // 1x1 DC-only parity across clamping boundaries and non-8 strides.
        for stride in [8, 13, 24] {
            for dc in [-2048, -1028, -1024, 0, 512, 1019, 1020, 4095, 8192] {
                let mut a_s = [0i32; 64];
                a_s[0] = dc;
                let mut a_v = a_s;
                let mut out_s = vec![-7i16; stride * 8 + 5];
                let mut out_v = out_s.clone();
                idct_int_1x1(&mut a_s, &mut out_s, stride);
                // SAFETY: options.use_avx2() verified AVX2 support above.
                unsafe {
                    avx2::idct_avx2_1x1(&mut a_v, &mut out_v, stride);
                }
                assert_eq!(out_v, out_s, "1x1 dc={dc} stride={stride}");
            }
        }

        // 8x8 fast 16-bit path + boundary + 32-bit fallback parity.
        let mut blocks_8x8 = Vec::new();
        for _ in 0..64 {
            let mut b = [0i32; 64];
            b[0] = next_range(-4095, 4095);
            for slot in &mut b[1..] {
                *slot = next_range(-511, 511);
            }
            blocks_8x8.push(b);
        }
        for &(dc, ac) in &[
            (4095, 511),
            (-4095, -511),
            (4096, 100),
            (-4096, -100),
            (100, 512),
            (-100, -512),
            (0, 0)
        ] {
            let mut b = [ac; 64];
            b[0] = dc;
            blocks_8x8.push(b);
        }
        for stride in [8, 13] {
            for b in &blocks_8x8 {
                let mut a_s = *b;
                let mut a_v = *b;
                let mut a_nz = *b;
                let mut out_s = vec![-9i16; stride * 8 + 3];
                let mut out_v = out_s.clone();
                let mut out_nz = out_s.clone();
                idct_int(&mut a_s, &mut out_s, stride);
                // SAFETY: options.use_avx2() verified AVX2 support above.
                unsafe {
                    avx2::idct_avx2(&mut a_v, &mut out_v, stride);
                    avx2::idct_avx2_nonzero(&mut a_nz, &mut out_nz, stride);
                }
                assert_eq!(out_v, out_s, "8x8 idct_avx2 stride={stride}");
                assert_eq!(out_nz, out_s, "8x8 idct_avx2_nonzero stride={stride}");
            }
        }

        // 4x4 fast 16-bit path + boundary + 32-bit fallback parity.
        let mut blocks_4x4 = Vec::new();
        for _ in 0..64 {
            let mut b = [0i32; 64];
            for r in 0..4 {
                for c in 0..4 {
                    b[r * 8 + c] = if r == 0 {
                        next_range(-4095, 4095)
                    } else {
                        next_range(-1023, 1023)
                    };
                }
            }
            blocks_4x4.push(b);
        }
        for &(r0_val, ac_val) in &[
            (4095, 1023),
            (-4095, -1023),
            (4096, 200),
            (-4096, -200),
            (200, 1024),
            (-200, -1024)
        ] {
            let mut b = [0i32; 64];
            for r in 0..4 {
                for c in 0..4 {
                    b[r * 8 + c] = if r == 0 { r0_val } else { ac_val };
                }
            }
            blocks_4x4.push(b);
        }
        for stride in [8, 13] {
            for b in &blocks_4x4 {
                let mut a_s = *b;
                let mut a_v = *b;
                let mut out_s = vec![-5i16; stride * 8 + 3];
                let mut out_v = out_s.clone();
                scalar::idct4x4(&mut a_s, &mut out_s, stride);
                // SAFETY: options.use_avx2() verified AVX2 support above.
                unsafe {
                    avx2::idct_avx2_4x4(&mut a_v, &mut out_v, stride);
                }
                assert_eq!(out_v, out_s, "4x4 idct_avx2_4x4 stride={stride}");
            }
        }
    }
}
