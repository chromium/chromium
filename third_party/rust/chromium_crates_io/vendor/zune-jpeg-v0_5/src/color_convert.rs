/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

#![allow(
    clippy::many_single_char_names,
    clippy::similar_names,
    clippy::cast_possible_truncation,
    clippy::cast_sign_loss,
    clippy::cast_possible_wrap,
    clippy::too_many_arguments,
    clippy::doc_markdown
)]

//! Color space conversion routines
//!
//! This files exposes functions to convert one colorspace to another in a jpeg
//! image
//!
//! Currently supported conversions are
//!
//! - `YCbCr` to `RGB,RGBA,GRAYSCALE,RGBX`.
//!
//! Packed RGB/RGBA/BGR/BGRA conversion preserves native 16-bit coefficient
//! precision and half-up rounding on scalar and SIMD paths.
//!
//!
//! Hey there, if your reading this it means you probably need something, so let me help you.
//!
//! There are 3 supported cpu extensions here.
//! 1. Scalar
//! 2. SSE
//! 3. AVX
//!
//! There are two types of the color convert functions
//!
//! 1. Acts on 16 pixels.
//! 2. Acts on 8 pixels.
//!
//! The reason for this is because when implementing the AVX part it occurred to me that we can actually
//! do better and process 2 MCU's if we change IDCT return type to be `i16's`, since a lot of
//! CPU's these days support AVX extensions, it becomes nice if we optimize for that path ,
//! therefore AVX routines can process 16 pixels directly and SSE and Scalar just compensate.
//!
//! By compensating, I mean I wrote the 16 pixels version operating on the 8 pixel version twice.
//!
//! Therefore if your looking to optimize some routines, probably start there.

pub use scalar::ycbcr_to_grayscale;
use zune_core::colorspace::ColorSpace;
use zune_core::options::DecoderOptions;

#[cfg(any(target_arch = "x86", target_arch = "x86_64"))]
#[cfg(feature = "x86")]
pub use crate::color_convert::avx::{
    ycbcr_to_bgr_avx2, ycbcr_to_bgra_avx2, ycbcr_to_rgb_avx2, ycbcr_to_rgb_row_avx2,
    ycbcr_to_rgba_avx2, ycbcr_to_rgba_row_avx2
};
use crate::decoder::ColorConvert16Ptr;

mod avx;
#[cfg(all(feature = "neon", target_arch = "aarch64"))]
pub(crate) mod neon64;
#[cfg(not(all(feature = "neon", target_arch = "aarch64")))]
mod neon64;
mod scalar;

pub(crate) type ColorConvertRowPtr = unsafe fn(&[i16], &[i16], &[i16], &mut [u8], usize);

#[derive(Clone, Copy)]
pub(crate) struct ColorConvert16 {
    pub(crate) block: ColorConvert16Ptr,
    // Selected under the same CPU/options policy as block, never inferred from its address.
    pub(crate) row:   Option<ColorConvertRowPtr>
}

impl ColorConvert16 {
    pub(crate) fn block_only(block: ColorConvert16Ptr) -> Self {
        Self { block, row: None }
    }
}

#[allow(unused_variables)]
pub(crate) fn choose_ycbcr_to_rgb_convert_func(
    type_need: ColorSpace, options: &DecoderOptions
) -> Option<ColorConvert16> {
    #[cfg(any(target_arch = "x86", target_arch = "x86_64"))]
    #[cfg(feature = "x86")]
    {
        use zune_core::log::debug;
        if options.use_avx2() {
            debug!("Using AVX optimised color conversion functions");

            let (block, row): (ColorConvert16Ptr, ColorConvertRowPtr) = match type_need {
                ColorSpace::RGB => (ycbcr_to_rgb_avx2, ycbcr_to_rgb_row_avx2::<false>),
                ColorSpace::RGBA => (ycbcr_to_rgba_avx2, ycbcr_to_rgba_row_avx2::<false>),
                ColorSpace::BGR => (ycbcr_to_bgr_avx2, ycbcr_to_rgb_row_avx2::<true>),
                ColorSpace::BGRA => (ycbcr_to_bgra_avx2, ycbcr_to_rgba_row_avx2::<true>),
                _ => return None
            };
            return Some(ColorConvert16 { block, row: Some(row) });
        }
    }
    #[cfg(all(feature = "neon", target_arch = "aarch64"))]
    {
        if options.use_neon() {
            use crate::color_convert::neon64::{
                ycbcr_to_bgr_neon, ycbcr_to_bgra_neon, ycbcr_to_rgb_neon, ycbcr_to_rgb_row_neon,
                ycbcr_to_rgba_neon, ycbcr_to_rgba_row_neon
            };
            let (block, row): (ColorConvert16Ptr, ColorConvertRowPtr) = match type_need {
                ColorSpace::RGB => (ycbcr_to_rgb_neon, ycbcr_to_rgb_row_neon::<false>),
                ColorSpace::RGBA => (ycbcr_to_rgba_neon, ycbcr_to_rgba_row_neon::<false>),
                ColorSpace::BGR => (ycbcr_to_bgr_neon, ycbcr_to_rgb_row_neon::<true>),
                ColorSpace::BGRA => (ycbcr_to_bgra_neon, ycbcr_to_rgba_row_neon::<true>),
                _ => return None
            };
            return Some(ColorConvert16 { block, row: Some(row) });
        }
    }
    // when there is no x86 or we haven't returned by here, resort to scalar
    return match type_need {
        ColorSpace::RGB => Some(ColorConvert16::block_only(scalar::ycbcr_to_rgb_inner_16_scalar::<false>)),
        ColorSpace::RGBA => Some(ColorConvert16::block_only(scalar::ycbcr_to_rgba_inner_16_scalar::<false>)),
        ColorSpace::BGRA => Some(ColorConvert16::block_only(scalar::ycbcr_to_rgba_inner_16_scalar::<true>)),
        ColorSpace::BGR => Some(ColorConvert16::block_only(scalar::ycbcr_to_rgb_inner_16_scalar::<true>)),
        _ => None
    };
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::color_convert::scalar::{
        ycbcr_to_rgb_inner_16_scalar, ycbcr_to_rgba_inner_16_scalar
    };

    #[test]
    fn precise_recovery_color_vectors() {
        let vectors = [
            (114, 107, 52),
            (0, 0, 0),
            (255, 255, 255),
            (128, 128, 128),
            (0, 255, 0),
            (255, 0, 255),
            (1, 127, 129),
            (254, 129, 127),
            (16, 16, 240),
            (235, 240, 16)
        ];
        for format in [
            ColorSpace::RGB,
            ColorSpace::RGBA,
            ColorSpace::BGR,
            ColorSpace::BGRA
        ] {
            let scalar: ColorConvert16Ptr = match format {
                ColorSpace::RGB => ycbcr_to_rgb_inner_16_scalar::<false>,
                ColorSpace::RGBA => ycbcr_to_rgba_inner_16_scalar::<false>,
                ColorSpace::BGR => ycbcr_to_rgb_inner_16_scalar::<true>,
                ColorSpace::BGRA => ycbcr_to_rgba_inner_16_scalar::<true>,
                _ => unreachable!()
            };
            let dispatched =
                choose_ycbcr_to_rgb_convert_func(format, &DecoderOptions::default()).unwrap();
            let channels = format.num_components();
            for (y, cb, cr) in vectors {
                let u = i32::from(cb) - 128;
                let v = i32::from(cr) - 128;
                let red = (i32::from(y) + ((91_881 * v + 32_768) >> 16)).clamp(0, 255) as u8;
                let green = (i32::from(y) + ((-46_802 * v - 22_554 * u + 32_768) >> 16))
                    .clamp(0, 255) as u8;
                let blue = (i32::from(y) + ((116_130 * u + 32_768) >> 16)).clamp(0, 255) as u8;
                if (y, cb, cr) == (114, 107, 52) {
                    assert_eq!((red, green, blue), (7, 176, 77));
                }
                let expected = if matches!(format, ColorSpace::BGR | ColorSpace::BGRA) {
                    [blue, green, red, 255]
                } else {
                    [red, green, blue, 255]
                };
                for convert in [scalar, dispatched.block] {
                    let mut output = [0xa5; 80];
                    let mut offset = 7;
                    convert(&[y; 16], &[cb; 16], &[cr; 16], &mut output, &mut offset);
                    assert_eq!(offset, 7 + 16 * channels);
                    assert!(output[..7]
                        .iter()
                        .chain(&output[offset..])
                        .all(|&b| b == 0xa5));
                    for pixel in output[7..offset].chunks_exact(channels) {
                        assert_eq!(pixel, &expected[..channels], "{format:?}, {y}/{cb}/{cr}");
                    }
                }
            }
        }
    }

    #[test]
    fn native_color_coefficient_precision() {
        let formats = [
            ColorSpace::RGB,
            ColorSpace::RGBA,
            ColorSpace::BGR,
            ColorSpace::BGRA
        ];
        let options = DecoderOptions::default();
        let y: [i16; 16] = core::array::from_fn(|index| (index * 17) as i16);
        for format in formats {
            let scalar: ColorConvert16Ptr = match format {
                ColorSpace::RGB => ycbcr_to_rgb_inner_16_scalar::<false>,
                ColorSpace::RGBA => ycbcr_to_rgba_inner_16_scalar::<false>,
                ColorSpace::BGR => ycbcr_to_rgb_inner_16_scalar::<true>,
                ColorSpace::BGRA => ycbcr_to_rgba_inner_16_scalar::<true>,
                _ => unreachable!()
            };
            let channels = format.num_components();
            let dispatched = choose_ycbcr_to_rgb_convert_func(format, &options).unwrap().block;
            for convert in [scalar, dispatched] {
                assert_converter_matches_scalar(convert, scalar, channels * 16, channels == 4);
                for cb in 0_i16..=255 {
                    for cr in 0_i16..=255 {
                        let cb_samples = [cb; 16];
                        let cr_samples = [cr; 16];
                        let mut output = [0xa5; 82];
                        let mut offset = 7;
                        convert(&y, &cb_samples, &cr_samples, &mut output, &mut offset);
                        assert_eq!(offset, 7 + channels * 16);
                        assert_eq!(&output[..7], &[0xa5; 7]);
                        assert!(output[offset..].iter().all(|&byte| byte == 0xa5));
                        for (index, pixel) in output[7..offset].chunks_exact(channels).enumerate() {
                            let cb = i32::from(cb) - 128;
                            let cr = i32::from(cr) - 128;
                            let y = i32::from(y[index]);
                            let red = (y + ((91_881 * cr + 32_768) >> 16)).clamp(0, 255) as u8;
                            let green = (y + ((-46_802 * cr - 22_554 * cb + 32_768) >> 16))
                                .clamp(0, 255) as u8;
                            let blue = (y + ((116_130 * cb + 32_768) >> 16)).clamp(0, 255) as u8;
                            let expected = if matches!(format, ColorSpace::BGR | ColorSpace::BGRA) {
                                [blue, green, red, 255]
                            } else {
                                [red, green, blue, 255]
                            };
                            assert_eq!(pixel, &expected[..channels]);
                        }
                    }
                }
            }
        }
    }

    fn input_vectors() -> Vec<([i16; 16], [i16; 16], [i16; 16])> {
        let mut vectors = vec![
            ([0; 16], [0; 16], [0; 16]),
            ([255; 16], [255; 16], [255; 16]),
            ([128; 16], [128; 16], [128; 16]),
            (
                core::array::from_fn(|index| (index * 17) as i16),
                core::array::from_fn(|index| (255 - index * 13) as i16),
                core::array::from_fn(|index| (index * 11) as i16)
            ),
        ];
        let mut state = 0xC0FF_EE12_u32;
        for _ in 0..256 {
            let mut next = || {
                state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
                (state >> 24) as i16
            };
            vectors.push((
                core::array::from_fn(|_| next()),
                core::array::from_fn(|_| next()),
                core::array::from_fn(|_| next())
            ));
        }
        vectors
    }

    fn assert_converter_matches_scalar(
        vector: ColorConvert16Ptr, scalar: ColorConvert16Ptr, output_size: usize, has_alpha: bool
    ) {
        const OFFSET: usize = 7;
        const GUARD: usize = 11;
        const SENTINEL: u8 = 0xCD;

        for (y, cb, cr) in input_vectors() {
            let mut expected = vec![SENTINEL; OFFSET + output_size + GUARD];
            let mut actual = expected.clone();
            let mut expected_offset = OFFSET;
            let mut actual_offset = OFFSET;
            scalar(&y, &cb, &cr, &mut expected, &mut expected_offset);
            vector(&y, &cb, &cr, &mut actual, &mut actual_offset);
            assert_eq!(actual_offset, OFFSET + output_size);
            assert_eq!(actual, expected);
            assert!(actual[..OFFSET].iter().all(|byte| *byte == SENTINEL));
            assert!(actual[OFFSET + output_size..]
                .iter()
                .all(|byte| *byte == SENTINEL));
            if has_alpha {
                assert!(actual[OFFSET + 3..OFFSET + output_size]
                    .iter()
                    .step_by(4)
                    .all(|alpha| *alpha == 255));
            }
        }

        let y = [128; 16];
        let cb = [128; 16];
        let cr = [128; 16];
        let mut exact = vec![0; output_size];
        let mut offset = 0;
        vector(&y, &cb, &cr, &mut exact, &mut offset);
        assert_eq!(offset, output_size);

        let mut short = vec![SENTINEL; output_size - 1];
        let mut short_offset = 0;
        let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
            vector(&y, &cb, &cr, &mut short, &mut short_offset);
        }));
        assert!(result.is_err());
        assert_eq!(short_offset, 0);
        assert!(short.iter().all(|byte| *byte == SENTINEL));
    }

    #[test]
    #[cfg(all(feature = "x86", any(target_arch = "x86", target_arch = "x86_64")))]
    fn avx2_bgr_and_bgra_match_scalar() {
        if !std::is_x86_feature_detected!("avx2") {
            return;
        }
        assert_converter_matches_scalar(
            ycbcr_to_bgr_avx2,
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            ycbcr_to_bgra_avx2,
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );

        let options = DecoderOptions::default();
        assert!(options.use_avx2());
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGR, &options).unwrap().block,
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options).unwrap().block,
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );
    }

    #[test]
    #[cfg(all(feature = "neon", target_arch = "aarch64"))]
    fn neon_bgr_and_bgra_match_scalar() {
        use crate::color_convert::neon64::{ycbcr_to_bgr_neon, ycbcr_to_bgra_neon};

        assert_converter_matches_scalar(
            ycbcr_to_bgr_neon,
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            ycbcr_to_bgra_neon,
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );

        let options = DecoderOptions::default();
        assert!(options.use_neon());
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGR, &options).unwrap().block,
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options).unwrap().block,
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );
    }

    #[test]
    #[cfg(all(feature = "neon", target_arch = "aarch64"))]
    fn neon_row_and_fused_converters_match_scalar() {
        use crate::color_convert::neon64::{ycbcr_h1v2_pair_neon, ycbcr_h2v2_pair_neon};
        use crate::upsampler::{choose_hv_samp_function, choose_v_samp_function};

        let scalar_opts = DecoderOptions::default().set_use_unsafe(false);
        let upsample_vertical_scalar = choose_v_samp_function(&scalar_opts);
        let upsample_hv_scalar = choose_hv_samp_function(&scalar_opts);

        let options = DecoderOptions::default();
        assert!(options.use_neon());

        for width in [16usize, 17, 31, 32, 33, 48, 63, 64] {
            let y: Vec<i16> = (0..width).map(|i| ((i * 17 + 5) % 256) as i16).collect();
            let cb: Vec<i16> = (0..width).map(|i| ((i * 29 + 11) % 256) as i16).collect();
            let cr: Vec<i16> = (0..width).map(|i| ((i * 43 + 19) % 256) as i16).collect();

            for (cs, comps, bgr) in [
                (ColorSpace::RGB, 3usize, false),
                (ColorSpace::BGR, 3, true),
                (ColorSpace::RGBA, 4, false),
                (ColorSpace::BGRA, 4, true)
            ] {
                let row_fn = choose_ycbcr_to_rgb_convert_func(cs, &options)
                    .unwrap()
                    .row
                    .unwrap();
                let mut got = vec![0x5Au8; width * comps];
                unsafe {
                    row_fn(&y, &cb, &cr, &mut got, width);
                }

                let mut expected = vec![0u8; width * comps];
                for x in 0..width {
                    let mut y16 = [0i16; 16];
                    let mut cb16 = [0i16; 16];
                    let mut cr16 = [0i16; 16];
                    let mut out16 = [0u8; 64];
                    y16[0] = y[x];
                    cb16[0] = cb[x];
                    cr16[0] = cr[x];
                    let mut offset = 0;
                    match (comps, bgr) {
                        (3, false) => {
                            ycbcr_to_rgb_inner_16_scalar::<false>(
                                &y16, &cb16, &cr16, &mut out16, &mut offset
                            );
                        }
                        (3, true) => {
                            ycbcr_to_rgb_inner_16_scalar::<true>(
                                &y16, &cb16, &cr16, &mut out16, &mut offset
                            );
                        }
                        (4, false) => {
                            ycbcr_to_rgba_inner_16_scalar::<false>(
                                &y16, &cb16, &cr16, &mut out16, &mut offset
                            );
                        }
                        (4, true) => {
                            ycbcr_to_rgba_inner_16_scalar::<true>(
                                &y16, &cb16, &cr16, &mut out16, &mut offset
                            );
                        }
                        _ => unreachable!()
                    }
                    expected[x * comps..(x + 1) * comps].copy_from_slice(&out16[..comps]);
                }
                assert_eq!(got, expected, "row neon mismatch for {cs:?} width={width}");
            }
        }

        // Verify fused h1v2 (4:4:0) and h2v2 (4:2:0) kernels against scalar upsample + convert.
        for width in [32usize, 48, 64] {
            let yt: Vec<i16> = (0..width).map(|i| ((i * 13 + 3) % 256) as i16).collect();
            let yb: Vec<i16> = (0..width).map(|i| ((i * 19 + 7) % 256) as i16).collect();
            let cbi: Vec<i16> = (0..width).map(|i| ((i * 23 + 17) % 256) as i16).collect();
            let cbn: Vec<i16> = (0..width).map(|i| ((i * 31 + 29) % 256) as i16).collect();
            let cbf: Vec<i16> = (0..width).map(|i| ((i * 37 + 41) % 256) as i16).collect();
            let cri: Vec<i16> = (0..width).map(|i| ((i * 47 + 53) % 256) as i16).collect();
            let crn: Vec<i16> = (0..width).map(|i| ((i * 59 + 61) % 256) as i16).collect();
            let crf: Vec<i16> = (0..width).map(|i| ((i * 67 + 71) % 256) as i16).collect();

            let mut cb_v = vec![0i16; width * 2];
            let mut cr_v = vec![0i16; width * 2];
            upsample_vertical_scalar(&cbi, &cbn, &cbf, &mut [], &mut cb_v);
            upsample_vertical_scalar(&cri, &crn, &crf, &mut [], &mut cr_v);

            let row_bgra = choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options)
                .unwrap()
                .row
                .unwrap();
            let mut exp0 = vec![0u8; width * 4];
            let mut exp1 = vec![0u8; width * 4];
            unsafe {
                row_bgra(&yt, &cb_v[..width], &cr_v[..width], &mut exp0, width);
                row_bgra(&yb, &cb_v[width..], &cr_v[width..], &mut exp1, width);
            }

            let mut got0 = vec![0u8; width * 4];
            let mut got1 = vec![0u8; width * 4];
            unsafe {
                ycbcr_h1v2_pair_neon::<4, true>(
                    &yt, &yb, &cbi, &cbn, &cbf, &cri, &crn, &crf, &mut got0, Some(&mut got1), width
                );
            }
            assert_eq!(got0, exp0, "h1v2 top row mismatch width={width}");
            assert_eq!(got1, exp1, "h1v2 bottom row mismatch width={width}");

            let cw = width / 2;
            let mut cb_hv = vec![0i16; width * 2];
            let mut cr_hv = vec![0i16; width * 2];
            let mut scratch = vec![0i16; width];
            upsample_hv_scalar(&cbi[..cw], &cbn[..cw], &cbf[..cw], &mut scratch, &mut cb_hv);
            upsample_hv_scalar(&cri[..cw], &crn[..cw], &crf[..cw], &mut scratch, &mut cr_hv);
            row_bgra(&yt, &cb_hv[..width], &cr_hv[..width], &mut exp0, width);
            row_bgra(&yb, &cb_hv[width..], &cr_hv[width..], &mut exp1, width);

            unsafe {
                ycbcr_h2v2_pair_neon::<4, true>(
                    &yt, &yb, &cbi[..cw], &cbn[..cw], &cbf[..cw],
                    &cri[..cw], &crn[..cw], &crf[..cw], &mut got0, Some(&mut got1), width
                );
            }
            assert_eq!(got0, exp0, "h2v2 top row mismatch width={width}");
            assert_eq!(got1, exp1, "h2v2 bottom row mismatch width={width}");
        }
    }

    #[test]
    #[cfg(not(any(
        all(feature = "x86", any(target_arch = "x86", target_arch = "x86_64")),
        all(feature = "neon", target_arch = "aarch64")
    )))]
    fn no_simd_build_dispatches_bgr_and_bgra_to_scalar() {
        let options = DecoderOptions::default();
        for format in [ColorSpace::BGR, ColorSpace::BGRA] {
            assert!(choose_ycbcr_to_rgb_convert_func(format, &options)
                .unwrap()
                .row
                .is_none());
        }
    }

    #[test]
    fn row_selection_respects_simd_options() {
        for format in [
            ColorSpace::RGB,
            ColorSpace::RGBA,
            ColorSpace::BGR,
            ColorSpace::BGRA
        ] {
            let disabled = DecoderOptions::default().set_use_unsafe(false);
            assert!(choose_ycbcr_to_rgb_convert_func(format, &disabled)
                .unwrap()
                .row
                .is_none());
            let enabled = DecoderOptions::default();
            #[cfg(not(all(feature = "x86", any(target_arch = "x86", target_arch = "x86_64"))))]
            let expected = false;
            #[cfg(all(feature = "x86", any(target_arch = "x86", target_arch = "x86_64")))]
            let expected = enabled.use_avx2();
            assert_eq!(
                choose_ycbcr_to_rgb_convert_func(format, &enabled)
                    .unwrap()
                    .row
                    .is_some(),
                expected
            );
        }
    }
}
