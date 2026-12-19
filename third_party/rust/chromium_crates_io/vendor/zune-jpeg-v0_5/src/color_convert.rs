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

#[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
#[cfg(feature = "x86")]
pub use crate::color_convert::avx::{
    ycbcr_to_bgr_avx2, ycbcr_to_bgra_avx2, ycbcr_to_rgb_avx2, ycbcr_to_rgba_avx2
};
use crate::decoder::ColorConvert16Ptr;

#[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
pub(crate) mod avx;
#[cfg(not(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))))]
mod avx;
#[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
pub(crate) mod neon64;
#[cfg(not(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon"))))]
mod neon64;
mod scalar;

pub(crate) type ColorConvertRowPtr = fn(&[i16], &[i16], &[i16], &mut [u8], usize);

#[allow(unused_variables)]
pub(crate) fn choose_ycbcr_to_rgb_row_func(
    type_need: ColorSpace, options: &DecoderOptions
) -> Option<ColorConvertRowPtr> {
    #[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
    if options.use_avx2() {
        use crate::color_convert::avx::{ycbcr_to_rgb_row_avx2, ycbcr_to_rgba_row_avx2};
        return match type_need {
            ColorSpace::RGB => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgb_row_avx2::<false>(y, cb, cr, out, w);
            }),
            ColorSpace::RGBA => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgba_row_avx2::<false>(y, cb, cr, out, w);
            }),
            ColorSpace::BGR => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgb_row_avx2::<true>(y, cb, cr, out, w);
            }),
            ColorSpace::BGRA => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgba_row_avx2::<true>(y, cb, cr, out, w);
            }),
            _ => None
        };
    }
    #[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
    if options.use_neon() {
        use crate::color_convert::neon64::{ycbcr_to_rgb_row_neon, ycbcr_to_rgba_row_neon};
        return match type_need {
            ColorSpace::RGB => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgb_row_neon::<false>(y, cb, cr, out, w);
            }),
            ColorSpace::RGBA => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgba_row_neon::<false>(y, cb, cr, out, w);
            }),
            ColorSpace::BGR => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgb_row_neon::<true>(y, cb, cr, out, w);
            }),
            ColorSpace::BGRA => Some(|y, cb, cr, out, w| unsafe {
                ycbcr_to_rgba_row_neon::<true>(y, cb, cr, out, w);
            }),
            _ => None
        };
    }
    match type_need {
        ColorSpace::RGB => Some(scalar::ycbcr_to_rgb_row_scalar::<3, false>),
        ColorSpace::RGBA => Some(scalar::ycbcr_to_rgb_row_scalar::<4, false>),
        ColorSpace::BGR => Some(scalar::ycbcr_to_rgb_row_scalar::<3, true>),
        ColorSpace::BGRA => Some(scalar::ycbcr_to_rgb_row_scalar::<4, true>),
        _ => None
    }
}

#[allow(unused_variables)]
pub fn choose_ycbcr_to_rgb_convert_func(
    type_need: ColorSpace, options: &DecoderOptions
) -> Option<ColorConvert16Ptr> {
    #[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
    #[cfg(feature = "x86")]
    {
        use zune_core::log::debug;
        if options.use_avx2() {
            debug!("Using AVX optimised color conversion functions");

            // I believe avx2 means sse4 is also available
            // match colorspace
            match type_need {
                ColorSpace::RGB => return Some(ycbcr_to_rgb_avx2),
                ColorSpace::RGBA => return Some(ycbcr_to_rgba_avx2),
                ColorSpace::BGR => return Some(ycbcr_to_bgr_avx2),
                ColorSpace::BGRA => return Some(ycbcr_to_bgra_avx2),
                _ => () // fall through to scalar, which has more types
            };
        }
    }
    #[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
    {
        if options.use_neon() {
            use crate::color_convert::neon64::{
                ycbcr_to_bgr_neon, ycbcr_to_bgra_neon, ycbcr_to_rgb_neon, ycbcr_to_rgba_neon
            };
            match type_need {
                ColorSpace::RGB => return Some(ycbcr_to_rgb_neon),
                ColorSpace::RGBA => return Some(ycbcr_to_rgba_neon),
                ColorSpace::BGR => return Some(ycbcr_to_bgr_neon),
                ColorSpace::BGRA => return Some(ycbcr_to_bgra_neon),
                _ => () // fall through to scalar, which has more types
            }
        }
    }
    // when there is no x86 or we haven't returned by here, resort to scalar
    return match type_need {
        ColorSpace::RGB => Some(scalar::ycbcr_to_rgb_inner_16_scalar::<false>),
        ColorSpace::RGBA => Some(scalar::ycbcr_to_rgba_inner_16_scalar::<false>),
        ColorSpace::BGRA => Some(scalar::ycbcr_to_rgba_inner_16_scalar::<true>),
        ColorSpace::BGR => Some(scalar::ycbcr_to_rgb_inner_16_scalar::<true>),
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
                for convert in [scalar, dispatched] {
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
            let dispatched = choose_ycbcr_to_rgb_convert_func(format, &options).unwrap();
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
            )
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
        vector: ColorConvert16Ptr, scalar: ColorConvert16Ptr, output_size: usize,
        has_alpha: bool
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
    #[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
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
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGR, &options).unwrap(),
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options).unwrap(),
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );
    }

    #[test]
    #[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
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
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGR, &options).unwrap(),
            ycbcr_to_rgb_inner_16_scalar::<true>,
            48,
            false
        );
        assert_converter_matches_scalar(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options).unwrap(),
            ycbcr_to_rgba_inner_16_scalar::<true>,
            64,
            true
        );
    }

    #[test]
    #[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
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
                let row_fn = choose_ycbcr_to_rgb_row_func(cs, &options).unwrap();
                let mut got = vec![0x5Au8; width * comps];
                row_fn(&y, &cb, &cr, &mut got, width);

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

            let row_bgra = choose_ycbcr_to_rgb_row_func(ColorSpace::BGRA, &options).unwrap();
            let mut exp0 = vec![0u8; width * 4];
            let mut exp1 = vec![0u8; width * 4];
            row_bgra(&yt, &cb_v[..width], &cr_v[..width], &mut exp0, width);
            row_bgra(&yb, &cb_v[width..], &cr_v[width..], &mut exp1, width);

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
    #[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
    fn avx2_row_ycbcr_matches_scalar_across_widths_and_formats() {
        let options = DecoderOptions::default();
        if !options.use_avx2() {
            return;
        }
        let mut state = 0x51A7_9E33_u32;
        let mut next_sample = || -> i16 {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            (state >> 24) as i16
        };

        for format in [
            ColorSpace::RGB,
            ColorSpace::BGR,
            ColorSpace::RGBA,
            ColorSpace::BGRA
        ] {
            let channels = format.num_components();
            let row_fn = choose_ycbcr_to_rgb_row_func(format, &options).unwrap();
            let scalar_fn: ColorConvert16Ptr = match format {
                ColorSpace::RGB => ycbcr_to_rgb_inner_16_scalar::<false>,
                ColorSpace::BGR => ycbcr_to_rgb_inner_16_scalar::<true>,
                ColorSpace::RGBA => ycbcr_to_rgba_inner_16_scalar::<false>,
                ColorSpace::BGRA => ycbcr_to_rgba_inner_16_scalar::<true>,
                _ => unreachable!()
            };

            for width in [16, 17, 23, 31, 32, 33, 47, 48, 49, 64, 65] {
                let y: Vec<i16> = (0..width + 8).map(|_| next_sample()).collect();
                let cb: Vec<i16> = (0..width + 8).map(|_| next_sample()).collect();
                let cr: Vec<i16> = (0..width + 8).map(|_| next_sample()).collect();

                let mut expected = vec![0xA5u8; width * channels + 13];
                let mut actual = expected.clone();

                let mut x = 0;
                while x + 16 <= width {
                    let mut pos = x * channels;
                    scalar_fn(
                        y[x..x + 16].try_into().unwrap(),
                        cb[x..x + 16].try_into().unwrap(),
                        cr[x..x + 16].try_into().unwrap(),
                        &mut expected,
                        &mut pos
                    );
                    x += 16;
                }
                if x < width {
                    let tail = width - 16;
                    let mut pos = tail * channels;
                    scalar_fn(
                        y[tail..tail + 16].try_into().unwrap(),
                        cb[tail..tail + 16].try_into().unwrap(),
                        cr[tail..tail + 16].try_into().unwrap(),
                        &mut expected,
                        &mut pos
                    );
                }

                row_fn(&y, &cb, &cr, &mut actual[..width * channels], width);
                assert_eq!(actual, expected, "format={format:?} width={width}");
            }
        }
    }

    #[test]
    #[cfg(all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
    fn avx2_fused_h1v2_matches_scalar_across_widths_and_formats() {
        use crate::color_convert::avx::ycbcr_h1v2_pair_avx2;

        let options = DecoderOptions::default();
        if !options.use_avx2() {
            return;
        }
        let mut state = 0x1234_ABCD_u32;
        let mut next_sample = || -> i16 {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            (state >> 24) as i16
        };

        for width in [16, 17, 24, 31, 32, 33, 47, 48, 49, 64, 73] {
            let y_top: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let y_bot: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cb_in: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cb_near: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cb_far: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cr_in: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cr_near: Vec<i16> = (0..width).map(|_| next_sample()).collect();
            let cr_far: Vec<i16> = (0..width).map(|_| next_sample()).collect();

            let cb_top: Vec<i16> = (0..width)
                .map(|x| (3 * cb_in[x] + cb_near[x] + 1) >> 2)
                .collect();
            let cb_bot: Vec<i16> = (0..width)
                .map(|x| (3 * cb_in[x] + cb_far[x] + 2) >> 2)
                .collect();
            let cr_top: Vec<i16> = (0..width)
                .map(|x| (3 * cr_in[x] + cr_near[x] + 1) >> 2)
                .collect();
            let cr_bot: Vec<i16> = (0..width)
                .map(|x| (3 * cr_in[x] + cr_far[x] + 2) >> 2)
                .collect();

            for format in [
                ColorSpace::RGB,
                ColorSpace::BGR,
                ColorSpace::RGBA,
                ColorSpace::BGRA
            ] {
                let channels = format.num_components();
                let row_fn = choose_ycbcr_to_rgb_row_func(format, &options).unwrap();
                let mut exp_top = vec![0xA5u8; width * channels + 9];
                let mut exp_bot = vec![0xA5u8; width * channels + 9];
                row_fn(&y_top, &cb_top, &cr_top, &mut exp_top[..width * channels], width);
                row_fn(&y_bot, &cb_bot, &cr_bot, &mut exp_bot[..width * channels], width);

                for include_bot in [true, false] {
                    let mut act_top = vec![0xA5u8; width * channels + 9];
                    let mut act_bot = vec![0xA5u8; width * channels + 9];
                    let bot_arg = if include_bot {
                        Some(&mut act_bot[..width * channels])
                    } else {
                        None
                    };
                    // SAFETY: options.use_avx2() verified AVX2 support above.
                    unsafe {
                        match format {
                            ColorSpace::BGRA => ycbcr_h1v2_pair_avx2::<4, true>(
                                &y_top, &y_bot, &cb_in, &cb_near, &cb_far, &cr_in, &cr_near,
                                &cr_far, &mut act_top[..width * channels], bot_arg, width
                            ),
                            ColorSpace::RGBA => ycbcr_h1v2_pair_avx2::<4, false>(
                                &y_top, &y_bot, &cb_in, &cb_near, &cb_far, &cr_in, &cr_near,
                                &cr_far, &mut act_top[..width * channels], bot_arg, width
                            ),
                            ColorSpace::BGR => ycbcr_h1v2_pair_avx2::<3, true>(
                                &y_top, &y_bot, &cb_in, &cb_near, &cb_far, &cr_in, &cr_near,
                                &cr_far, &mut act_top[..width * channels], bot_arg, width
                            ),
                            ColorSpace::RGB => ycbcr_h1v2_pair_avx2::<3, false>(
                                &y_top, &y_bot, &cb_in, &cb_near, &cb_far, &cr_in, &cr_near,
                                &cr_far, &mut act_top[..width * channels], bot_arg, width
                            ),
                            _ => unreachable!()
                        }
                    }
                    assert_eq!(act_top, exp_top, "top format={format:?} width={width}");
                    if include_bot {
                        assert_eq!(act_bot, exp_bot, "bot format={format:?} width={width}");
                    } else {
                        assert!(act_bot.iter().all(|&b| b == 0xA5));
                    }
                }
            }
        }
    }

    #[test]
    fn scalar_row_converter_matches_block_converter() {
        let scalar_opts = DecoderOptions::default().set_use_unsafe(false);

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
                let row_fn = choose_ycbcr_to_rgb_row_func(cs, &scalar_opts).unwrap();
                let mut got = vec![0x5Au8; width * comps];
                row_fn(&y, &cb, &cr, &mut got, width);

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
                        (3, false) => ycbcr_to_rgb_inner_16_scalar::<false>(
                            &y16, &cb16, &cr16, &mut out16, &mut offset
                        ),
                        (3, true) => ycbcr_to_rgb_inner_16_scalar::<true>(
                            &y16, &cb16, &cr16, &mut out16, &mut offset
                        ),
                        (4, false) => ycbcr_to_rgba_inner_16_scalar::<false>(
                            &y16, &cb16, &cr16, &mut out16, &mut offset
                        ),
                        (4, true) => ycbcr_to_rgba_inner_16_scalar::<true>(
                            &y16, &cb16, &cr16, &mut out16, &mut offset
                        ),
                        _ => unreachable!()
                    }
                    expected[x * comps..(x + 1) * comps].copy_from_slice(&out16[..comps]);
                }
                assert_eq!(got, expected, "scalar row mismatch for {cs:?} width={width}");
            }
        }
    }

    #[test]
    #[cfg(not(any(
        all(feature = "x86", all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")),
        all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon"))
    )))]
    fn no_simd_build_dispatches_bgr_and_bgra_to_scalar() {
        let options = DecoderOptions::default();
        assert_eq!(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGR, &options).unwrap() as usize,
            ycbcr_to_rgb_inner_16_scalar::<true> as usize
        );
        assert_eq!(
            choose_ycbcr_to_rgb_convert_func(ColorSpace::BGRA, &options).unwrap() as usize,
            ycbcr_to_rgba_inner_16_scalar::<true> as usize
        );
    }

    #[test]
    fn row_selection_respects_simd_options() {
        for (format, scalar_row) in [
            (
                ColorSpace::RGB,
                scalar::ycbcr_to_rgb_row_scalar::<3, false> as ColorConvertRowPtr
            ),
            (
                ColorSpace::RGBA,
                scalar::ycbcr_to_rgb_row_scalar::<4, false>
            ),
            (ColorSpace::BGR, scalar::ycbcr_to_rgb_row_scalar::<3, true>),
            (ColorSpace::BGRA, scalar::ycbcr_to_rgb_row_scalar::<4, true>)
        ] {
            // Without SIMD, rows fall back to the scalar converter.
            let disabled = DecoderOptions::default().set_use_unsafe(false);
            assert_eq!(
                choose_ycbcr_to_rgb_row_func(format, &disabled).unwrap() as usize,
                scalar_row as usize
            );
            let enabled = DecoderOptions::default();
            #[cfg(all(
                feature = "x86",
                all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")
            ))]
            let expect_simd = enabled.use_avx2();
            #[cfg(all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon")))]
            let expect_simd = enabled.use_neon();
            #[cfg(not(any(
                all(
                    feature = "x86",
                    all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")
                ),
                all(feature = "neon", all(target_arch = "aarch64", target_feature = "neon"))
            )))]
            let expect_simd = false;
            assert_eq!(
                choose_ycbcr_to_rgb_row_func(format, &enabled).unwrap() as usize
                    != scalar_row as usize,
                expect_simd
            );
        }
    }
}
