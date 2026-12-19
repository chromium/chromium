/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

//! AVX color conversion routines
//!
//! Okay these codes are cool
//!
//! Herein lies super optimized codes to do color conversions.
//!
//!
//! YCbCr to RGB uses native 16-bit fixed-point coefficients and rounding.
//! Splitting whole chroma contributions from the fractions keeps the
//! coefficients in signed 16-bit multiply-add lanes.
//!
//! Firstly, we use integers (fun fact:there is no part of this code base where were dealing with
//! floating points.., fun fact: the first fun fact wasn't even fun.)
//!
//! Secondly ,we have cool clamping code, especially for rgba , where we don't need clamping and we
//! spend our time cursing that Intel decided permute instructions to work like 2 128 bit vectors(the compiler opitmizes
//! it out to something cool).
//!
//! There isn't a lot here (not as fun as bitstream ) but I hope you find what you're looking for.
//!
//! O and ~~subscribe to my youtube channel~~

#![cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
#![cfg(feature = "x86")]
#![allow(
    clippy::wildcard_imports,
    clippy::cast_possible_truncation,
    clippy::too_many_arguments,
    clippy::inline_always,
    clippy::doc_markdown,
    dead_code
)]

#[cfg(all(target_arch = "x86", target_feature = "sse2"))]
use core::arch::x86::*;
#[cfg(all(target_arch = "x86_64", target_feature = "sse2"))]
use core::arch::x86_64::*;

pub union YmmRegister {
    // both are 32 when using std::mem::size_of
    mm256: __m256i,
    // for avx color conversion
    array: [i16; 16]
}

// Match native 16-bit fixed-point YCbCr -> RGB conversion bit-for-bit:
//   R = Y + (( 91881 * (Cr - 128) + 32768) >> 16)
//   G = Y + ((-46802 * (Cr - 128) - 22554 * (Cb - 128) + 32768) >> 16)
//   B = Y + ((116130 * (Cb - 128) + 32768) >> 16)
// For all Cb, Cr in 0..=255 (Cb - 128, Cr - 128 in -128..=127):
//   -46802 = 2 * -23401, -22554 = 2 * -11277, 32768 = 2 * 16384 -> exact (.. + 16384) >> 15
//   _mm256_mulhrs_epi16(2 * (Cr - 128), 22971) = (91884 * (Cr - 128) + 32768) >> 16 == exact R - Y
//   _mm256_mulhrs_epi16(2 * (Cb - 128), 29033) = (116132 * (Cb - 128) + 32768) >> 16 == exact B - Y
const C_G_CB: i16 = -11_277;
const C_G_CR: i16 = -23_401;
const C_R_CR: i16 = 22_971;
const C_B_CB: i16 = 29_033;
const G_COEF_PACKED: i32 = i32::from_ne_bytes([
    C_G_CB.to_ne_bytes()[0],
    C_G_CB.to_ne_bytes()[1],
    C_G_CR.to_ne_bytes()[0],
    C_G_CR.to_ne_bytes()[1]
]);

#[inline(always)]
unsafe fn ycbcr_to_rgb_16_vecs_avx2(
    y_c: __m256i, cb_c: __m256i, cr_c: __m256i, uv_bias: __m256i, r_cr_coeff: __m256i,
    b_cb_coeff: __m256i, g_coeff: __m256i, g_rnd: __m256i
) -> (__m256i, __m256i, __m256i) {
    let cb = _mm256_sub_epi16(cb_c, uv_bias);
    let cr = _mm256_sub_epi16(cr_c, uv_bias);

    let r_sub_y = _mm256_mulhrs_epi16(_mm256_slli_epi16::<1>(cr), r_cr_coeff);
    let b_sub_y = _mm256_mulhrs_epi16(_mm256_slli_epi16::<1>(cb), b_cb_coeff);

    let cb_cr_lo = _mm256_unpacklo_epi16(cb, cr);
    let cb_cr_hi = _mm256_unpackhi_epi16(cb, cr);
    let g_lo = _mm256_srai_epi32::<15>(_mm256_add_epi32(
        _mm256_madd_epi16(cb_cr_lo, g_coeff),
        g_rnd
    ));
    let g_hi = _mm256_srai_epi32::<15>(_mm256_add_epi32(
        _mm256_madd_epi16(cb_cr_hi, g_coeff),
        g_rnd
    ));
    let g_sub_y = _mm256_packs_epi32(g_lo, g_hi);

    let r = _mm256_add_epi16(y_c, r_sub_y);
    let g = _mm256_add_epi16(y_c, g_sub_y);
    let b = _mm256_add_epi16(y_c, b_sub_y);
    (r, g, b)
}

#[inline(always)]
unsafe fn store_rgba_16_avx2<const BGRA: bool>(
    mut r: __m256i, g: __m256i, mut b: __m256i, alpha16: __m256i, dst: *mut u8
) {
    if BGRA {
        core::mem::swap(&mut r, &mut b);
    }
    let c = _mm256_packus_epi16(r, g);
    let d = _mm256_packus_epi16(b, alpha16);
    let e = _mm256_unpacklo_epi8(c, d);
    let f = _mm256_unpackhi_epi8(c, d);
    let g_p = _mm256_unpacklo_epi8(e, f);
    let h_p = _mm256_unpackhi_epi8(e, f);
    let out0 = _mm256_permute2x128_si256::<0x20>(g_p, h_p);
    let out1 = _mm256_permute2x128_si256::<0x31>(g_p, h_p);
    _mm256_storeu_si256(dst.cast(), out0);
    _mm256_storeu_si256(dst.add(32).cast(), out1);
}

#[inline(always)]
unsafe fn store_rgb_16_avx2<const BGR: bool>(
    mut r: __m256i, mut g: __m256i, mut b: __m256i, sh_r: __m256i, sh_g: __m256i, sh_b: __m256i,
    m0: __m256i, m1: __m256i, dst: *mut u8
) {
    let zero = _mm256_setzero_si256();
    r = _mm256_packus_epi16(r, zero);
    g = _mm256_packus_epi16(g, zero);
    b = _mm256_packus_epi16(b, zero);

    if BGR {
        core::mem::swap(&mut r, &mut b);
    }

    r = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(r);
    g = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(g);
    b = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(b);

    let r0 = _mm256_shuffle_epi8(r, sh_r);
    let g0 = _mm256_shuffle_epi8(g, sh_g);
    let b0 = _mm256_shuffle_epi8(b, sh_b);

    let p0 = _mm256_blendv_epi8(_mm256_blendv_epi8(r0, g0, m0), b0, m1);
    let p1 = _mm256_blendv_epi8(_mm256_blendv_epi8(g0, b0, m0), r0, m1);
    let p2 = _mm256_blendv_epi8(_mm256_blendv_epi8(b0, r0, m0), g0, m1);

    let rgb0 = _mm256_permute2x128_si256::<32>(p0, p1);
    let rgb1 = _mm256_permute2x128_si256::<48>(p2, p0);

    _mm256_storeu_si256(dst.cast(), rgb0);
    _mm_storeu_si128(dst.add(32).cast(), _mm256_castsi256_si128(rgb1));
}

#[inline(always)]
unsafe fn store_rgb_32_avx2<const BGR: bool>(
    mut r0: __m256i, g0: __m256i, mut b0: __m256i, mut r1: __m256i, g1: __m256i, mut b1: __m256i,
    sh_r: __m256i, sh_g: __m256i, sh_b: __m256i, m0: __m256i, m1: __m256i, dst: *mut u8
) {
    if BGR {
        core::mem::swap(&mut r0, &mut b0);
        core::mem::swap(&mut r1, &mut b1);
    }

    let r = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(_mm256_packus_epi16(r0, r1));
    let g = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(_mm256_packus_epi16(g0, g1));
    let b = _mm256_permute4x64_epi64::<{ shuffle(3, 1, 2, 0) }>(_mm256_packus_epi16(b0, b1));

    let rs = _mm256_shuffle_epi8(r, sh_r);
    let gs = _mm256_shuffle_epi8(g, sh_g);
    let bs = _mm256_shuffle_epi8(b, sh_b);

    let p0 = _mm256_blendv_epi8(_mm256_blendv_epi8(rs, gs, m0), bs, m1);
    let p1 = _mm256_blendv_epi8(_mm256_blendv_epi8(gs, bs, m0), rs, m1);
    let p2 = _mm256_blendv_epi8(_mm256_blendv_epi8(bs, rs, m0), gs, m1);

    let rgb0 = _mm256_permute2x128_si256::<0x20>(p0, p1);
    let rgb1 = _mm256_permute2x128_si256::<0x30>(p2, p0);
    let rgb2 = _mm256_permute2x128_si256::<0x31>(p1, p2);

    _mm256_storeu_si256(dst.cast(), rgb0);
    _mm256_storeu_si256(dst.add(32).cast(), rgb1);
    _mm256_storeu_si256(dst.add(64).cast(), rgb2);
}

#[inline(always)]
unsafe fn rgb_pack_consts() -> (__m256i, __m256i, __m256i, __m256i, __m256i) {
    let sh_r = _mm256_setr_epi8(
        0, 11, 6, 1, 12, 7, 2, 13, 8, 3, 14, 9, 4, 15, 10, 5, 0, 11, 6, 1, 12, 7, 2, 13, 8, 3, 14,
        9, 4, 15, 10, 5
    );
    let sh_g = _mm256_setr_epi8(
        5, 0, 11, 6, 1, 12, 7, 2, 13, 8, 3, 14, 9, 4, 15, 10, 5, 0, 11, 6, 1, 12, 7, 2, 13, 8, 3,
        14, 9, 4, 15, 10
    );
    let sh_b = _mm256_setr_epi8(
        10, 5, 0, 11, 6, 1, 12, 7, 2, 13, 8, 3, 14, 9, 4, 15, 10, 5, 0, 11, 6, 1, 12, 7, 2, 13, 8,
        3, 14, 9, 4, 15
    );
    let m0 = _mm256_setr_epi8(
        0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1,
        0, 0, -1, 0, 0
    );
    let m1 = _mm256_setr_epi8(
        0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0,
        -1, 0, 0, -1, 0
    );
    (sh_r, sh_g, sh_b, m0, m1)
}

/// Convert a full row (`width >= 16`) of YCbCr samples to RGBA or BGRA using AVX2.
///
/// # Safety
/// Caller guarantees AVX2 availability and all input samples in `0..=255`.
#[target_feature(enable = "avx2")]
pub unsafe fn ycbcr_to_rgba_row_avx2<const BGRA: bool>(
    y: &[i16], cb: &[i16], cr: &[i16], out: &mut [u8], width: usize
) {
    assert!(
        width >= 16
            && y.len() >= width
            && cb.len() >= width
            && cr.len() >= width
            && out.len() / 4 >= width
    );
    let y_ptr = y.as_ptr();
    let cb_ptr = cb.as_ptr();
    let cr_ptr = cr.as_ptr();
    let out_ptr = out.as_mut_ptr();

    let uv_bias = _mm256_set1_epi16(128);
    let r_cr_coeff = _mm256_set1_epi16(C_R_CR);
    let b_cb_coeff = _mm256_set1_epi16(C_B_CB);
    let g_coeff = _mm256_set1_epi32(G_COEF_PACKED);
    let g_rnd = _mm256_set1_epi32(1 << 14);
    let alpha16 = _mm256_set1_epi16(255);

    let mut x = 0usize;
    while x + 16 <= width {
        let (r, g, b) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(x).cast()),
            _mm256_loadu_si256(cb_ptr.add(x).cast()),
            _mm256_loadu_si256(cr_ptr.add(x).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        store_rgba_16_avx2::<BGRA>(r, g, b, alpha16, out_ptr.add(x * 4));
        x += 16;
    }
    if x < width {
        let tail = width - 16;
        let (r, g, b) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(tail).cast()),
            _mm256_loadu_si256(cb_ptr.add(tail).cast()),
            _mm256_loadu_si256(cr_ptr.add(tail).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        store_rgba_16_avx2::<BGRA>(r, g, b, alpha16, out_ptr.add(tail * 4));
    }
}

/// Convert a full row (`width >= 16`) of YCbCr samples to RGB or BGR using AVX2.
///
/// # Safety
/// Caller guarantees AVX2 availability and all input samples in `0..=255`.
#[target_feature(enable = "avx2")]
pub unsafe fn ycbcr_to_rgb_row_avx2<const BGR: bool>(
    y: &[i16], cb: &[i16], cr: &[i16], out: &mut [u8], width: usize
) {
    assert!(
        width >= 16
            && y.len() >= width
            && cb.len() >= width
            && cr.len() >= width
            && out.len() / 3 >= width
    );
    let y_ptr = y.as_ptr();
    let cb_ptr = cb.as_ptr();
    let cr_ptr = cr.as_ptr();
    let out_ptr = out.as_mut_ptr();

    let uv_bias = _mm256_set1_epi16(128);
    let r_cr_coeff = _mm256_set1_epi16(C_R_CR);
    let b_cb_coeff = _mm256_set1_epi16(C_B_CB);
    let g_coeff = _mm256_set1_epi32(G_COEF_PACKED);
    let g_rnd = _mm256_set1_epi32(1 << 14);
    let (sh_r, sh_g, sh_b, m0, m1) = rgb_pack_consts();

    let mut x = 0usize;
    while x + 32 <= width {
        let (r0, g0, b0) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(x).cast()),
            _mm256_loadu_si256(cb_ptr.add(x).cast()),
            _mm256_loadu_si256(cr_ptr.add(x).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        let (r1, g1, b1) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(x + 16).cast()),
            _mm256_loadu_si256(cb_ptr.add(x + 16).cast()),
            _mm256_loadu_si256(cr_ptr.add(x + 16).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        store_rgb_32_avx2::<BGR>(
            r0,
            g0,
            b0,
            r1,
            g1,
            b1,
            sh_r,
            sh_g,
            sh_b,
            m0,
            m1,
            out_ptr.add(x * 3)
        );
        x += 32;
    }
    if x + 16 <= width {
        let (r, g, b) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(x).cast()),
            _mm256_loadu_si256(cb_ptr.add(x).cast()),
            _mm256_loadu_si256(cr_ptr.add(x).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        store_rgb_16_avx2::<BGR>(r, g, b, sh_r, sh_g, sh_b, m0, m1, out_ptr.add(x * 3));
        x += 16;
    }
    if x < width {
        let tail = width - 16;
        let (r, g, b) = ycbcr_to_rgb_16_vecs_avx2(
            _mm256_loadu_si256(y_ptr.add(tail).cast()),
            _mm256_loadu_si256(cb_ptr.add(tail).cast()),
            _mm256_loadu_si256(cr_ptr.add(tail).cast()),
            uv_bias,
            r_cr_coeff,
            b_cb_coeff,
            g_coeff,
            g_rnd
        );
        store_rgb_16_avx2::<BGR>(r, g, b, sh_r, sh_g, sh_b, m0, m1, out_ptr.add(tail * 3));
    }
}

/// Fused h1v2 (4:4:0) vertical chroma upsampling + YCbCr -> RGBA/BGRA/RGB/BGR
/// conversion for a pair of rows (`top` and `bot`), keeping upsampled Cb/Cr in
/// AVX2 registers without writing/rereading intermediate upsample buffers.
///
/// # Safety
/// Caller guarantees AVX2 availability and all input samples in `0..=255`.
#[target_feature(enable = "avx2")]
#[allow(clippy::too_many_lines)]
pub unsafe fn ycbcr_h1v2_pair_avx2<const CHANNELS: usize, const SWAP_RB: bool>(
    y_top: &[i16], y_bot: &[i16], cb_in: &[i16], cb_near: &[i16], cb_far: &[i16], cr_in: &[i16],
    cr_near: &[i16], cr_far: &[i16], out_top: &mut [u8], out_bot: Option<&mut [u8]>, width: usize
) {
    assert!(
        width >= 16
            && y_top.len() >= width
            && y_bot.len() >= width
            && cb_in.len() >= width
            && cb_near.len() >= width
            && cb_far.len() >= width
            && cr_in.len() >= width
            && cr_near.len() >= width
            && cr_far.len() >= width
            && out_top.len() / CHANNELS >= width
    );
    if let Some(ref bot) = out_bot {
        assert!(bot.len() / CHANNELS >= width);
    }

    let y_top_ptr = y_top.as_ptr();
    let y_bot_ptr = y_bot.as_ptr();
    let cb_in_ptr = cb_in.as_ptr();
    let cb_near_ptr = cb_near.as_ptr();
    let cb_far_ptr = cb_far.as_ptr();
    let cr_in_ptr = cr_in.as_ptr();
    let cr_near_ptr = cr_near.as_ptr();
    let cr_far_ptr = cr_far.as_ptr();
    let out_top_ptr = out_top.as_mut_ptr();
    let out_bot_ptr = out_bot.map(<[u8]>::as_mut_ptr);

    let uv_bias = _mm256_set1_epi16(128);
    let r_cr_coeff = _mm256_set1_epi16(C_R_CR);
    let b_cb_coeff = _mm256_set1_epi16(C_B_CB);
    let g_coeff = _mm256_set1_epi32(G_COEF_PACKED);
    let g_rnd = _mm256_set1_epi32(1 << 14);
    let alpha16 = _mm256_set1_epi16(255);
    let v_one = _mm256_set1_epi16(1);
    let v_two = _mm256_set1_epi16(2);
    let (sh_r, sh_g, sh_b, m0, m1) = rgb_pack_consts();

    macro_rules! upsample_v_16 {
        ($x:expr) => {{
            let x = $x;
            let cb_i = _mm256_loadu_si256(cb_in_ptr.add(x).cast());
            let cb_n = _mm256_loadu_si256(cb_near_ptr.add(x).cast());
            let cb_f = _mm256_loadu_si256(cb_far_ptr.add(x).cast());
            let cb3 = _mm256_add_epi16(cb_i, _mm256_slli_epi16::<1>(cb_i));
            let cb_t =
                _mm256_srai_epi16::<2>(_mm256_add_epi16(_mm256_add_epi16(cb3, cb_n), v_one));
            let cb_b =
                _mm256_srai_epi16::<2>(_mm256_add_epi16(_mm256_add_epi16(cb3, cb_f), v_two));

            let cr_i = _mm256_loadu_si256(cr_in_ptr.add(x).cast());
            let cr_n = _mm256_loadu_si256(cr_near_ptr.add(x).cast());
            let cr_f = _mm256_loadu_si256(cr_far_ptr.add(x).cast());
            let cr3 = _mm256_add_epi16(cr_i, _mm256_slli_epi16::<1>(cr_i));
            let cr_t =
                _mm256_srai_epi16::<2>(_mm256_add_epi16(_mm256_add_epi16(cr3, cr_n), v_one));
            let cr_b =
                _mm256_srai_epi16::<2>(_mm256_add_epi16(_mm256_add_epi16(cr3, cr_f), v_two));
            (cb_t, cb_b, cr_t, cr_b)
        }};
    }

    macro_rules! process_16 {
        ($x:expr, $bot_opt:expr) => {{
            let x = $x;
            let (cb_t, cb_b, cr_t, cr_b) = upsample_v_16!(x);
            let yt = _mm256_loadu_si256(y_top_ptr.add(x).cast());
            let (rt, gt, bt) = ycbcr_to_rgb_16_vecs_avx2(
                yt, cb_t, cr_t, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
            );
            if CHANNELS == 4 {
                store_rgba_16_avx2::<SWAP_RB>(rt, gt, bt, alpha16, out_top_ptr.add(x * 4));
            } else {
                store_rgb_16_avx2::<SWAP_RB>(
                    rt, gt, bt, sh_r, sh_g, sh_b, m0, m1, out_top_ptr.add(x * 3)
                );
            }
            if let Some(bot_ptr) = $bot_opt {
                let yb = _mm256_loadu_si256(y_bot_ptr.add(x).cast());
                let (rb, gb, bb) = ycbcr_to_rgb_16_vecs_avx2(
                    yb, cb_b, cr_b, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
                );
                if CHANNELS == 4 {
                    store_rgba_16_avx2::<SWAP_RB>(rb, gb, bb, alpha16, bot_ptr.add(x * 4));
                } else {
                    store_rgb_16_avx2::<SWAP_RB>(
                        rb, gb, bb, sh_r, sh_g, sh_b, m0, m1, bot_ptr.add(x * 3)
                    );
                }
            }
        }};
    }

    macro_rules! process_32_rgb {
        ($x:expr, $bot_opt:expr) => {{
            let x = $x;
            let (cb_t0, cb_b0, cr_t0, cr_b0) = upsample_v_16!(x);
            let (cb_t1, cb_b1, cr_t1, cr_b1) = upsample_v_16!(x + 16);
            let yt0 = _mm256_loadu_si256(y_top_ptr.add(x).cast());
            let yt1 = _mm256_loadu_si256(y_top_ptr.add(x + 16).cast());
            let (rt0, gt0, bt0) = ycbcr_to_rgb_16_vecs_avx2(
                yt0, cb_t0, cr_t0, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
            );
            let (rt1, gt1, bt1) = ycbcr_to_rgb_16_vecs_avx2(
                yt1, cb_t1, cr_t1, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
            );
            store_rgb_32_avx2::<SWAP_RB>(
                rt0, gt0, bt0, rt1, gt1, bt1, sh_r, sh_g, sh_b, m0, m1, out_top_ptr.add(x * 3)
            );
            if let Some(bot_ptr) = $bot_opt {
                let yb0 = _mm256_loadu_si256(y_bot_ptr.add(x).cast());
                let yb1 = _mm256_loadu_si256(y_bot_ptr.add(x + 16).cast());
                let (rb0, gb0, bb0) = ycbcr_to_rgb_16_vecs_avx2(
                    yb0, cb_b0, cr_b0, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
                );
                let (rb1, gb1, bb1) = ycbcr_to_rgb_16_vecs_avx2(
                    yb1, cb_b1, cr_b1, uv_bias, r_cr_coeff, b_cb_coeff, g_coeff, g_rnd
                );
                store_rgb_32_avx2::<SWAP_RB>(
                    rb0, gb0, bb0, rb1, gb1, bb1, sh_r, sh_g, sh_b, m0, m1, bot_ptr.add(x * 3)
                );
            }
        }};
    }

    let mut x = 0usize;
    if let Some(bot_ptr) = out_bot_ptr {
        if CHANNELS == 3 {
            while x + 32 <= width {
                process_32_rgb!(x, Some(bot_ptr));
                x += 32;
            }
        }
        while x + 16 <= width {
            process_16!(x, Some(bot_ptr));
            x += 16;
        }
        if x < width {
            process_16!(width - 16, Some(bot_ptr));
        }
    } else {
        if CHANNELS == 3 {
            while x + 32 <= width {
                process_32_rgb!(x, Option::<*mut u8>::None);
                x += 32;
            }
        }
        while x + 16 <= width {
            process_16!(x, Option::<*mut u8>::None);
            x += 16;
        }
        if x < width {
            process_16!(width - 16, Option::<*mut u8>::None);
        }
    }
}

//--------------------------------------------------------------------------------------------------
// AVX conversion routines
//--------------------------------------------------------------------------------------------------

///
/// Convert YCBCR to RGB using AVX instructions
///
///  # Note
///**IT IS THE RESPONSIBILITY OF THE CALLER TO CALL THIS IN CPUS SUPPORTING
/// AVX2 OTHERWISE THIS IS UB**
///
/// *Peace*
///
/// This library itself will ensure that it's never called in CPU's not
/// supporting AVX2
///
/// # Arguments
/// - `y`,`cb`,`cr`: A reference of 8 i32's
/// - `out`: The output  array where we store our converted items
/// - `offset`: The position from 0 where we write these RGB values
#[inline(always)]
pub fn ycbcr_to_rgb_avx2(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // call this in another function to tell RUST to vectorize this
    // storing
    // SAFETY: Runtime dispatch selects this converter only when AVX2 is available.
    // Direct test calls perform the same feature check.
    unsafe {
        ycbcr_to_rgb_avx2_1::<false>(y, cb, cr, out, offset);
    }
}

#[inline(always)]
pub fn ycbcr_to_bgr_avx2(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // SAFETY: Runtime dispatch selects this converter only when AVX2 is available.
    // Direct test calls perform the same feature check.
    unsafe {
        ycbcr_to_rgb_avx2_1::<true>(y, cb, cr, out, offset);
    }
}

#[inline]
#[target_feature(enable = "avx2")]
unsafe fn ycbcr_to_rgb_avx2_1<const BGR: bool>(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // check if we have enough space to write.
    let out: &mut [u8; 48] = out
        .get_mut(*offset..*offset + 48)
        .expect("Slice to small cannot write")
        .try_into()
        .unwrap();

    let (r, g, b) = ycbcr_to_rgb_baseline_no_clamp(y, cb, cr);
    let (sh_r, sh_g, sh_b, m0, m1) = rgb_pack_consts();
    store_rgb_16_avx2::<BGR>(r, g, b, sh_r, sh_g, sh_b, m0, m1, out.as_mut_ptr());

    *offset += 48;
}

// Enabled avx2 automatically enables avx.
#[inline]
#[target_feature(enable = "avx2")]
/// A baseline implementation of YCbCr to RGB conversion which does not carry
/// out clamping
///
/// This is used by the `ycbcr_to_rgba_avx` and `ycbcr_to_rgbx` conversion
/// routines
unsafe fn ycbcr_to_rgb_baseline_no_clamp(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16]
) -> (__m256i, __m256i, __m256i) {
    ycbcr_to_rgb_16_vecs_avx2(
        _mm256_loadu_si256(y.as_ptr().cast()),
        _mm256_loadu_si256(cb.as_ptr().cast()),
        _mm256_loadu_si256(cr.as_ptr().cast()),
        _mm256_set1_epi16(128),
        _mm256_set1_epi16(C_R_CR),
        _mm256_set1_epi16(C_B_CB),
        _mm256_set1_epi32(G_COEF_PACKED),
        _mm256_set1_epi32(1 << 14)
    )
}

#[inline(always)]
pub fn ycbcr_to_rgba_avx2(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // SAFETY: Runtime dispatch selects this converter only when AVX2 is available.
    // Direct test calls perform the same feature check.
    unsafe {
        ycbcr_to_rgba_unsafe::<false>(y, cb, cr, out, offset);
    }
}

#[inline(always)]
pub fn ycbcr_to_bgra_avx2(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // SAFETY: Runtime dispatch selects this converter only when AVX2 is available.
    // Direct test calls perform the same feature check.
    unsafe {
        ycbcr_to_rgba_unsafe::<true>(y, cb, cr, out, offset);
    }
}

#[inline]
#[target_feature(enable = "avx2")]
unsafe fn ycbcr_to_rgba_unsafe<const BGRA: bool>(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], out: &mut [u8], offset: &mut usize
) {
    // check if we have enough space to write.
    let tmp: &mut [u8; 64] = out
        .get_mut(*offset..*offset + 64)
        .expect("Slice to small cannot write")
        .try_into()
        .unwrap();

    let (r, g, b) = ycbcr_to_rgb_baseline_no_clamp(y, cb, cr);
    store_rgba_16_avx2::<BGRA>(r, g, b, _mm256_set1_epi16(255), tmp.as_mut_ptr());

    *offset += 64;
}

#[inline]
const fn shuffle(z: i32, y: i32, x: i32, w: i32) -> i32 {
    (z << 6) | (y << 4) | (x << 2) | w
}

#[cfg(all(test, feature = "std"))]
mod safety_tests {
    use super::*;

    /// The safe wrapper must reject an undersized destination before any SIMD store.
    #[test]
    #[should_panic]
    fn ycbcr_to_rgb_avx2_oob_write() {
        if !is_x86_feature_detected!("avx2") {
            panic!("AVX2 not available, skipping");
        }
        let y = [128i16; 16];
        let cb = [128i16; 16];
        let cr = [128i16; 16];
        // Output buffer of 32 bytes - smaller than the 48 bytes the function writes.
        // We use a Vec to ensure ASan can detect the overflow.
        let mut out: Vec<u8> = vec![0u8; 32];
        let mut offset = 0usize;
        ycbcr_to_rgb_avx2(&y, &cb, &cr, &mut out, &mut offset);
    }

    #[test]
    fn ycbcr_to_rgb_avx2_honors_offset() {
        if !is_x86_feature_detected!("avx2") {
            return;
        }
        let y = [128i16; 16];
        let cb = [128i16; 16];
        let cr = [128i16; 16];
        let mut out = vec![0xAAu8; 100];
        let mut offset = 50usize;
        ycbcr_to_rgb_avx2(&y, &cb, &cr, &mut out, &mut offset);
        assert_eq!(out[0], 0xAA, "function wrote at start of buffer (offset 0)");
        assert_ne!(
            out[50], 0xAA,
            "function did NOT write at offset=50 as the API implies"
        );
    }

}
