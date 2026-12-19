/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

#![cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#![cfg(feature = "neon")]

use core::arch::aarch64::*;

use super::{CONST_BITS, OUTPUT_SHIFT, PASS1_ROUND, PASS1_SHIFT, SCALE_BITS};
use crate::unsafe_utils::{transpose, YmmRegister};

// Sparse 4x4 constants:
// SC0: [4433, -10704, 10703, 9633, 2260, -6436, -11363, 6437]
// SC1: [-11362, 2261, -2259, 11363, 0, 0, 0, 0]
// Factored 8x8 constants (12 odd muls instead of 16):
// FC0: [4433, -10704, 10703, 9633, -6436, 6437, -7373, -20995]
// FC1: [-4927, 4926, -4176, 4177, 0, 0, 0, 0]
#[repr(align(16))]
struct AlignedConsts([i16; 16]);

static SPARSE_CONSTS: AlignedConsts = AlignedConsts([
    4433, -10704, 10703, 9633, 2260, -6436, -11363, 6437,
    -11362, 2261, -2259, 11363, 0, 0, 0, 0
]);

static FULL_CONSTS: AlignedConsts = AlignedConsts([
    4433, -10704, 10703, 9633, -6436, 6437, -7373, -20995,
    -4927, 4926, -4176, 4177, 0, 0, 0, 0
]);

#[inline(always)]
unsafe fn load_sparse_consts() -> (int16x8_t, int16x8_t) {
    unsafe {
        let ptr = core::hint::black_box(SPARSE_CONSTS.0.as_ptr());
        (vld1q_s16(ptr), vld1q_s16(ptr.add(8)))
    }
}

#[inline(always)]
unsafe fn load_full_consts() -> (int16x8_t, int16x8_t) {
    unsafe {
        let ptr = core::hint::black_box(FULL_CONSTS.0.as_ptr());
        (vld1q_s16(ptr), vld1q_s16(ptr.add(8)))
    }
}

#[inline(always)]
fn check_output_bounds(out_len: usize, stride: usize) {
    assert!(
        stride >= 8
            && stride
                .checked_mul(7)
                .is_some_and(|n| n <= out_len.saturating_sub(8))
    );
}

/// Returns true when |r0| <= 4095 and |r1..r3| <= 1023, which guarantees both
/// the 4x4 inputs AND all Pass-1 outputs (<= 32,216) fit in i16.
#[inline(always)]
unsafe fn fits_fast_4x4(v0: int32x4_t, v1: int32x4_t, v2: int32x4_t, v3: int32x4_t) -> bool {
    unsafe {
        let ac_bias = vdupq_n_s32(1024);
        let ac_or = vorrq_s32(
            vorrq_s32(vaddq_s32(v1, ac_bias), vaddq_s32(v2, ac_bias)),
            vaddq_s32(v3, ac_bias)
        );
        let dc_shifted = vshrq_n_u32::<2>(vreinterpretq_u32_s32(vaddq_s32(v0, vdupq_n_s32(4096))));
        let combined = vorrq_u32(vreinterpretq_u32_s32(ac_or), dc_shifted);
        vmaxvq_u32(combined) < 2048
    }
}

/// Returns true when |DC| <= 4095 and all 63 AC coeffs satisfy |ac| <= 511.
/// This guarantees:
/// - All inputs fit in i16, and |r7+r3|, |r5+r1| <= 1022 in Pass 1
/// - All Pass-1 outputs fit in i16 (|col0| <= 29,610, |col1..7| <= 15,273 < 16,383)
/// - Factored odd sums |q7+q3|, |q5+q1| <= 30,546 < 32,767 in Pass 2
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn fits_fast_8x8(
    dc: i32,
    r0_ac_lo: int32x4_t, r0_hi: int32x4_t,
    r1: int32x4x2_t, r2: int32x4x2_t, r3: int32x4x2_t,
    r4: int32x4x2_t, r5: int32x4x2_t, r6: int32x4x2_t, r7: int32x4x2_t
) -> bool {
    if (dc.wrapping_add(4096) as u32) >= 8192 {
        return false;
    }
    unsafe {
        let ac_bias = vdupq_n_s32(512);
        let o0 = vorrq_s32(vaddq_s32(r0_ac_lo, ac_bias), vaddq_s32(r0_hi, ac_bias));
        let o1 = vorrq_s32(vaddq_s32(r1.0, ac_bias), vaddq_s32(r1.1, ac_bias));
        let o2 = vorrq_s32(vaddq_s32(r2.0, ac_bias), vaddq_s32(r2.1, ac_bias));
        let o3 = vorrq_s32(vaddq_s32(r3.0, ac_bias), vaddq_s32(r3.1, ac_bias));
        let o4 = vorrq_s32(vaddq_s32(r4.0, ac_bias), vaddq_s32(r4.1, ac_bias));
        let o5 = vorrq_s32(vaddq_s32(r5.0, ac_bias), vaddq_s32(r5.1, ac_bias));
        let o6 = vorrq_s32(vaddq_s32(r6.0, ac_bias), vaddq_s32(r6.1, ac_bias));
        let o7 = vorrq_s32(vaddq_s32(r7.0, ac_bias), vaddq_s32(r7.1, ac_bias));
        let ac_or = vorrq_s32(
            vorrq_s32(vorrq_s32(o0, o1), vorrq_s32(o2, o3)),
            vorrq_s32(vorrq_s32(o4, o5), vorrq_s32(o6, o7))
        );
        vmaxvq_u32(vreinterpretq_u32_s32(ac_or)) < 1024
    }
}

#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn transpose_8x8_s16(
    r0: int16x8_t, r1: int16x8_t, r2: int16x8_t, r3: int16x8_t,
    r4: int16x8_t, r5: int16x8_t, r6: int16x8_t, r7: int16x8_t
) -> [int16x8_t; 8] {
    unsafe {
        let a0 = vtrn1q_s16(r0, r1);
        let a1 = vtrn2q_s16(r0, r1);
        let a2 = vtrn1q_s16(r2, r3);
        let a3 = vtrn2q_s16(r2, r3);
        let a4 = vtrn1q_s16(r4, r5);
        let a5 = vtrn2q_s16(r4, r5);
        let a6 = vtrn1q_s16(r6, r7);
        let a7 = vtrn2q_s16(r6, r7);

        let b0 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(a0), vreinterpretq_s32_s16(a2)));
        let b1 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(a1), vreinterpretq_s32_s16(a3)));
        let b2 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(a0), vreinterpretq_s32_s16(a2)));
        let b3 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(a1), vreinterpretq_s32_s16(a3)));
        let b4 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(a4), vreinterpretq_s32_s16(a6)));
        let b5 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(a5), vreinterpretq_s32_s16(a7)));
        let b6 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(a4), vreinterpretq_s32_s16(a6)));
        let b7 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(a5), vreinterpretq_s32_s16(a7)));

        let c0 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s16(b0), vreinterpretq_s64_s16(b4)));
        let c1 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s16(b1), vreinterpretq_s64_s16(b5)));
        let c2 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s16(b2), vreinterpretq_s64_s16(b6)));
        let c3 = vreinterpretq_s16_s64(vtrn1q_s64(vreinterpretq_s64_s16(b3), vreinterpretq_s64_s16(b7)));
        let c4 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s16(b0), vreinterpretq_s64_s16(b4)));
        let c5 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s16(b1), vreinterpretq_s64_s16(b5)));
        let c6 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s16(b2), vreinterpretq_s64_s16(b6)));
        let c7 = vreinterpretq_s16_s64(vtrn2q_s64(vreinterpretq_s64_s16(b3), vreinterpretq_s64_s16(b7)));

        [c0, c1, c2, c3, c4, c5, c6, c7]
    }
}

/// Factored 12-mul 1D IDCT Pass 1 on 4 columns (rows 0..7 in i16), narrowing directly
/// via vrshrn_n_s32::<11> to 8 int16x4_t outputs.
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn idct_pass1_4_factored(
    r0: int16x4_t, r1: int16x4_t, r2: int16x4_t, r3: int16x4_t,
    r4: int16x4_t, r5: int16x4_t, r6: int16x4_t, r7: int16x4_t,
    c0: int16x8_t, c1: int16x8_t
) -> [int16x4_t; 8] {
    unsafe {
        let even_t2 = vmlal_laneq_s16::<1>(vmull_laneq_s16::<0>(r2, c0), r6, c0);
        let even_t3 = vmlal_laneq_s16::<0>(vmull_laneq_s16::<2>(r2, c0), r6, c0);

        let t0_r = vshlq_n_s32::<CONST_BITS>(vaddl_s16(r0, r4));
        let t1_r = vshlq_n_s32::<CONST_BITS>(vsubl_s16(r0, r4));

        let x0 = vaddq_s32(t0_r, even_t3);
        let x3 = vsubq_s32(t0_r, even_t3);
        let x1 = vaddq_s32(t1_r, even_t2);
        let x2 = vsubq_s32(t1_r, even_t2);

        let z3 = vadd_s16(r7, r3);
        let z4 = vadd_s16(r5, r1);
        let z3_32 = vmlal_laneq_s16::<3>(vmull_laneq_s16::<4>(z3, c0), z4, c0);
        let z4_32 = vmlal_laneq_s16::<5>(vmull_laneq_s16::<3>(z3, c0), z4, c0);

        let t0 = vmlal_laneq_s16::<6>(vmlal_laneq_s16::<0>(z3_32, r7, c1), r1, c0);
        let t3 = vmlal_laneq_s16::<1>(vmlal_laneq_s16::<6>(z4_32, r7, c0), r1, c1);
        let t1 = vmlal_laneq_s16::<7>(vmlal_laneq_s16::<2>(z4_32, r5, c1), r3, c0);
        let t2 = vmlal_laneq_s16::<3>(vmlal_laneq_s16::<7>(z3_32, r5, c0), r3, c1);

        [
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x0, t3)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x1, t2)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x2, t1)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x3, t0)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x3, t0)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x2, t1)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x1, t2)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x0, t3))
        ]
    }
}

/// Store 4 output rows (rows 0..3 or 4..7) from 8 column sums (x0±t3, x1±t2, x2±t1, x3±t0)
/// using libjpeg-turbo's exact vaddhn/vsubhn + vqrshrn_n_s16::<2> + 128 + 8-bit transpose.
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn descale_transpose_store_4rows(
    x0: int32x4_t, x1: int32x4_t, x2: int32x4_t, x3: int32x4_t,
    t0: int32x4_t, t1: int32x4_t, t2: int32x4_t, t3: int32x4_t,
    out_ptr: *mut i16, stride: usize
) {
    unsafe {
        let cols_02 = vcombine_s16(vaddhn_s32(x0, t3), vaddhn_s32(x2, t1));
        let cols_13 = vcombine_s16(vaddhn_s32(x1, t2), vaddhn_s32(x3, t0));
        let cols_46 = vcombine_s16(vsubhn_s32(x3, t0), vsubhn_s32(x1, t2));
        let cols_57 = vcombine_s16(vsubhn_s32(x2, t1), vsubhn_s32(x0, t3));

        let v_128 = vdup_n_u8(128);
        let u_02 = vadd_u8(vreinterpret_u8_s8(vqrshrn_n_s16::<2>(cols_02)), v_128);
        let u_13 = vadd_u8(vreinterpret_u8_s8(vqrshrn_n_s16::<2>(cols_13)), v_128);
        let u_46 = vadd_u8(vreinterpret_u8_s8(vqrshrn_n_s16::<2>(cols_46)), v_128);
        let u_57 = vadd_u8(vreinterpret_u8_s8(vqrshrn_n_s16::<2>(cols_57)), v_128);

        let z0 = vreinterpret_u16_u8(vzip1_u8(u_02, u_13));
        let z1 = vreinterpret_u16_u8(vzip2_u8(u_02, u_13));
        let z2 = vreinterpret_u16_u8(vzip1_u8(u_46, u_57));
        let z3 = vreinterpret_u16_u8(vzip2_u8(u_46, u_57));

        let w0 = vreinterpret_u32_u16(vzip1_u16(z0, z1));
        let w1 = vreinterpret_u32_u16(vzip2_u16(z0, z1));
        let w2 = vreinterpret_u32_u16(vzip1_u16(z2, z3));
        let w3 = vreinterpret_u32_u16(vzip2_u16(z2, z3));

        let row0 = vreinterpret_u8_u32(vzip1_u32(w0, w2));
        let row1 = vreinterpret_u8_u32(vzip2_u32(w0, w2));
        let row2 = vreinterpret_u8_u32(vzip1_u32(w1, w3));
        let row3 = vreinterpret_u8_u32(vzip2_u32(w1, w3));

        vst1q_u16(out_ptr.cast(), vmovl_u8(row0));
        vst1q_u16(out_ptr.add(stride).cast(), vmovl_u8(row1));
        vst1q_u16(out_ptr.add(2 * stride).cast(), vmovl_u8(row2));
        vst1q_u16(out_ptr.add(3 * stride).cast(), vmovl_u8(row3));
    }
}

/// Factored 12-mul 1D IDCT Pass 2 on 4 rows, writing directly to out_ptr[0..4*stride].
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn idct_pass2_4_factored_store(
    r0: int16x4_t, r1: int16x4_t, r2: int16x4_t, r3: int16x4_t,
    r4: int16x4_t, r5: int16x4_t, r6: int16x4_t, r7: int16x4_t,
    c0: int16x8_t, c1: int16x8_t, out_ptr: *mut i16, stride: usize
) {
    unsafe {
        let even_t2 = vmlal_laneq_s16::<1>(vmull_laneq_s16::<0>(r2, c0), r6, c0);
        let even_t3 = vmlal_laneq_s16::<0>(vmull_laneq_s16::<2>(r2, c0), r6, c0);

        let t0_r = vshlq_n_s32::<CONST_BITS>(vaddl_s16(r0, r4));
        let t1_r = vshlq_n_s32::<CONST_BITS>(vsubl_s16(r0, r4));

        let x0 = vaddq_s32(t0_r, even_t3);
        let x3 = vsubq_s32(t0_r, even_t3);
        let x1 = vaddq_s32(t1_r, even_t2);
        let x2 = vsubq_s32(t1_r, even_t2);

        let z3 = vadd_s16(r7, r3);
        let z4 = vadd_s16(r5, r1);
        let z3_32 = vmlal_laneq_s16::<3>(vmull_laneq_s16::<4>(z3, c0), z4, c0);
        let z4_32 = vmlal_laneq_s16::<5>(vmull_laneq_s16::<3>(z3, c0), z4, c0);

        let t0 = vmlal_laneq_s16::<6>(vmlal_laneq_s16::<0>(z3_32, r7, c1), r1, c0);
        let t3 = vmlal_laneq_s16::<1>(vmlal_laneq_s16::<6>(z4_32, r7, c0), r1, c1);
        let t1 = vmlal_laneq_s16::<7>(vmlal_laneq_s16::<2>(z4_32, r5, c1), r3, c0);
        let t2 = vmlal_laneq_s16::<3>(vmlal_laneq_s16::<7>(z3_32, r5, c0), r3, c1);

        descale_transpose_store_4rows(x0, x1, x2, x3, t0, t1, t2, t3, out_ptr, stride);
    }
}

/// Sparse 1D IDCT Pass 1 on 4 columns where r4..r7 == 0, with fused vrshrn_n_s32::<11>.
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn idct_pass1_4_sparse_s16(
    r0: int16x4_t, r1: int16x4_t, r2: int16x4_t, r3: int16x4_t,
    c0: int16x8_t, c1: int16x8_t
) -> [int16x4_t; 8] {
    unsafe {
        let even_t2 = vmull_laneq_s16::<0>(r2, c0);
        let even_t3 = vmull_laneq_s16::<2>(r2, c0);
        let t0_r = vshll_n_s16::<CONST_BITS>(r0);

        let x0 = vaddq_s32(t0_r, even_t3);
        let x3 = vsubq_s32(t0_r, even_t3);
        let x1 = vaddq_s32(t0_r, even_t2);
        let x2 = vsubq_s32(t0_r, even_t2);

        let t0 = vmlal_laneq_s16::<5>(vmull_laneq_s16::<4>(r1, c0), r3, c0);
        let t1 = vmlal_laneq_s16::<0>(vmull_laneq_s16::<7>(r1, c0), r3, c1);
        let t2 = vmlal_laneq_s16::<2>(vmull_laneq_s16::<3>(r1, c0), r3, c1);
        let t3 = vmlal_laneq_s16::<3>(vmull_laneq_s16::<3>(r1, c1), r3, c0);

        [
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x0, t3)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x1, t2)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x2, t1)),
            vrshrn_n_s32::<PASS1_SHIFT>(vaddq_s32(x3, t0)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x3, t0)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x2, t1)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x1, t2)),
            vrshrn_n_s32::<PASS1_SHIFT>(vsubq_s32(x0, t3))
        ]
    }
}

/// Sparse 1D IDCT Pass 2 on 4 rows where r4..r7 == 0, writing directly to out_ptr[0..4*stride].
#[inline(always)]
#[allow(clippy::too_many_arguments)]
unsafe fn idct_pass2_4_sparse_store(
    r0: int16x4_t, r1: int16x4_t, r2: int16x4_t, r3: int16x4_t,
    c0: int16x8_t, c1: int16x8_t, out_ptr: *mut i16, stride: usize
) {
    unsafe {
        let even_t2 = vmull_laneq_s16::<0>(r2, c0);
        let even_t3 = vmull_laneq_s16::<2>(r2, c0);
        let t0_r = vshll_n_s16::<CONST_BITS>(r0);

        let x0 = vaddq_s32(t0_r, even_t3);
        let x3 = vsubq_s32(t0_r, even_t3);
        let x1 = vaddq_s32(t0_r, even_t2);
        let x2 = vsubq_s32(t0_r, even_t2);

        let t0 = vmlal_laneq_s16::<5>(vmull_laneq_s16::<4>(r1, c0), r3, c0);
        let t1 = vmlal_laneq_s16::<0>(vmull_laneq_s16::<7>(r1, c0), r3, c1);
        let t2 = vmlal_laneq_s16::<2>(vmull_laneq_s16::<3>(r1, c0), r3, c1);
        let t3 = vmlal_laneq_s16::<3>(vmull_laneq_s16::<3>(r1, c1), r3, c0);

        descale_transpose_store_4rows(x0, x1, x2, x3, t0, t1, t2, t3, out_ptr, stride);
    }
}

#[inline(always)]
unsafe fn finish_right_zero_pass2(
    p_lo: [int16x4_t; 8], sc0: int16x8_t, sc1: int16x8_t, out_ptr: *mut i16, stride: usize
) {
    unsafe {
        let a0 = vcombine_s16(p_lo[0], p_lo[4]);
        let a1 = vcombine_s16(p_lo[1], p_lo[5]);
        let a2 = vcombine_s16(p_lo[2], p_lo[6]);
        let a3 = vcombine_s16(p_lo[3], p_lo[7]);

        let t0 = vtrn1q_s16(a0, a1);
        let t1 = vtrn2q_s16(a0, a1);
        let t2 = vtrn1q_s16(a2, a3);
        let t3 = vtrn2q_s16(a2, a3);

        let q0 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(t0), vreinterpretq_s32_s16(t2)));
        let q1 = vreinterpretq_s16_s32(vtrn1q_s32(vreinterpretq_s32_s16(t1), vreinterpretq_s32_s16(t3)));
        let q2 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(t0), vreinterpretq_s32_s16(t2)));
        let q3 = vreinterpretq_s16_s32(vtrn2q_s32(vreinterpretq_s32_s16(t1), vreinterpretq_s32_s16(t3)));

        idct_pass2_4_sparse_store(
            vget_low_s16(q0),
            vget_low_s16(q1),
            vget_low_s16(q2),
            vget_low_s16(q3),
            sc0,
            sc1,
            out_ptr,
            stride
        );
        idct_pass2_4_sparse_store(
            vget_high_s16(q0),
            vget_high_s16(q1),
            vget_high_s16(q2),
            vget_high_s16(q3),
            sc0,
            sc1,
            out_ptr.add(4 * stride),
            stride
        );
    }
}

#[target_feature(enable = "neon")]
pub unsafe fn idct_neon_1x1(in_vector: &mut [i32; 64], out_vector: &mut [i16], stride: usize) {
    check_output_bounds(out_vector.len(), stride);
    let coeff = ((in_vector[0].wrapping_add(1028)) >> 3).clamp(0, 255) as i16;
    let out_ptr = out_vector.as_mut_ptr();
    unsafe {
        let idct_value = vdupq_n_s16(coeff);
        vst1q_s16(out_ptr, idct_value);
        vst1q_s16(out_ptr.add(stride), idct_value);
        vst1q_s16(out_ptr.add(2 * stride), idct_value);
        vst1q_s16(out_ptr.add(3 * stride), idct_value);
        vst1q_s16(out_ptr.add(4 * stride), idct_value);
        vst1q_s16(out_ptr.add(5 * stride), idct_value);
        vst1q_s16(out_ptr.add(6 * stride), idct_value);
        vst1q_s16(out_ptr.add(7 * stride), idct_value);
    }
}

#[target_feature(enable = "neon")]
pub unsafe fn idct_neon_4x4(in_vector: &mut [i32; 64], out_vector: &mut [i16], stride: usize) {
    check_output_bounds(out_vector.len(), stride);
    let out_ptr = out_vector.as_mut_ptr();
    unsafe {
        let v0 = vld1q_s32(in_vector.as_ptr());
        let v1 = vld1q_s32(in_vector.as_ptr().add(8));
        let v2 = vld1q_s32(in_vector.as_ptr().add(16));
        let v3 = vld1q_s32(in_vector.as_ptr().add(24));

        if !fits_fast_4x4(v0, v1, v2, v3) {
            return idct_neon_i32(in_vector, out_ptr, stride);
        }

        let (sc0, sc1) = load_sparse_consts();
        let p = idct_pass1_4_sparse_s16(
            vmovn_s32(v0),
            vmovn_s32(v1),
            vmovn_s32(v2),
            vmovn_s32(v3),
            sc0,
            sc1
        );
        finish_right_zero_pass2(p, sc0, sc1, out_ptr, stride);
    }
}

#[inline]
#[target_feature(enable = "neon")]
unsafe fn idct_neon_impl<const CHECK_DC: bool>(
    in_vector: &[i32; 64], out_ptr: *mut i16, stride: usize
) {
    unsafe {
        let ptr = in_vector.as_ptr();
        let r0 = vld1q_s32_x2(ptr);
        let r1 = vld1q_s32_x2(ptr.add(8));
        let r2 = vld1q_s32_x2(ptr.add(16));
        let r3 = vld1q_s32_x2(ptr.add(24));
        let r4 = vld1q_s32_x2(ptr.add(32));
        let r5 = vld1q_s32_x2(ptr.add(40));
        let r6 = vld1q_s32_x2(ptr.add(48));
        let r7 = vld1q_s32_x2(ptr.add(56));

        let r0_ac_lo = vsetq_lane_s32::<0>(0, r0.0);
        let bot_or = vorrq_s32(
            vorrq_s32(vorrq_s32(r4.0, r4.1), vorrq_s32(r5.0, r5.1)),
            vorrq_s32(vorrq_s32(r6.0, r6.1), vorrq_s32(r7.0, r7.1))
        );
        if CHECK_DC {
            let top_ac_or = vorrq_s32(
                vorrq_s32(vorrq_s32(r0_ac_lo, r0.1), vorrq_s32(r1.0, r1.1)),
                vorrq_s32(vorrq_s32(r2.0, r2.1), vorrq_s32(r3.0, r3.1))
            );
            if vmaxvq_u32(vreinterpretq_u32_s32(vorrq_s32(bot_or, top_ac_or))) == 0 {
                let coeff = ((in_vector[0].wrapping_add(1028)) >> 3).clamp(0, 255) as i16;
                let idct_value = vdupq_n_s16(coeff);
                vst1q_s16(out_ptr, idct_value);
                vst1q_s16(out_ptr.add(stride), idct_value);
                vst1q_s16(out_ptr.add(2 * stride), idct_value);
                vst1q_s16(out_ptr.add(3 * stride), idct_value);
                vst1q_s16(out_ptr.add(4 * stride), idct_value);
                vst1q_s16(out_ptr.add(5 * stride), idct_value);
                vst1q_s16(out_ptr.add(6 * stride), idct_value);
                vst1q_s16(out_ptr.add(7 * stride), idct_value);
                return;
            }
        }

        if !fits_fast_8x8(in_vector[0], r0_ac_lo, r0.1, r1, r2, r3, r4, r5, r6, r7) {
            return idct_neon_i32(in_vector, out_ptr, stride);
        }

        // Narrow immediately to 8 int16x8_t registers (8 Q-regs instead of 16)
        let m0 = vmovn_high_s32(vmovn_s32(r0.0), r0.1);
        let m1 = vmovn_high_s32(vmovn_s32(r1.0), r1.1);
        let m2 = vmovn_high_s32(vmovn_s32(r2.0), r2.1);
        let m3 = vmovn_high_s32(vmovn_s32(r3.0), r3.1);
        let m4 = vmovn_high_s32(vmovn_s32(r4.0), r4.1);
        let m5 = vmovn_high_s32(vmovn_s32(r5.0), r5.1);
        let m6 = vmovn_high_s32(vmovn_s32(r6.0), r6.1);
        let m7 = vmovn_high_s32(vmovn_s32(r7.0), r7.1);

        let bot_or_16 = vorrq_s16(vorrq_s16(m4, m5), vorrq_s16(m6, m7));
        let top_ac_16 = vorrq_s16(vorrq_s16(m1, m2), m3);
        let all_ac_16 = vorrq_s16(bot_or_16, top_ac_16);

        let bot_lo_zero = vget_lane_u64::<0>(vreinterpret_u64_s16(vget_low_s16(bot_or_16))) == 0;
        let left_ac_zero = vget_lane_u64::<0>(vreinterpret_u64_s16(vget_low_s16(all_ac_16))) == 0;
        let right_ac_zero = vget_lane_u64::<0>(vreinterpret_u64_s16(vget_high_s16(all_ac_16))) == 0;
        let right_zero = right_ac_zero
            && vget_lane_u64::<0>(vreinterpret_u64_s16(vget_high_s16(m0))) == 0;

        let (fc0, fc1) = load_full_consts();

        let p_lo = if left_ac_zero {
            let dc = vshl_n_s16::<2>(vget_low_s16(m0));
            [dc, dc, dc, dc, dc, dc, dc, dc]
        } else if bot_lo_zero {
            let (sc0, sc1) = load_sparse_consts();
            idct_pass1_4_sparse_s16(
                vget_low_s16(m0),
                vget_low_s16(m1),
                vget_low_s16(m2),
                vget_low_s16(m3),
                sc0,
                sc1
            )
        } else {
            idct_pass1_4_factored(
                vget_low_s16(m0),
                vget_low_s16(m1),
                vget_low_s16(m2),
                vget_low_s16(m3),
                vget_low_s16(m4),
                vget_low_s16(m5),
                vget_low_s16(m6),
                vget_low_s16(m7),
                fc0,
                fc1
            )
        };

        if right_zero {
            let (sc0, sc1) = load_sparse_consts();
            finish_right_zero_pass2(p_lo, sc0, sc1, out_ptr, stride);
            return;
        }

        let bot_hi_zero = vget_lane_u64::<0>(vreinterpret_u64_s16(vget_high_s16(bot_or_16))) == 0;
        let p_hi = if right_ac_zero {
            let dc = vshl_n_s16::<2>(vget_high_s16(m0));
            [dc, dc, dc, dc, dc, dc, dc, dc]
        } else if bot_hi_zero {
            let (sc0, sc1) = load_sparse_consts();
            idct_pass1_4_sparse_s16(
                vget_high_s16(m0),
                vget_high_s16(m1),
                vget_high_s16(m2),
                vget_high_s16(m3),
                sc0,
                sc1
            )
        } else {
            idct_pass1_4_factored(
                vget_high_s16(m0),
                vget_high_s16(m1),
                vget_high_s16(m2),
                vget_high_s16(m3),
                vget_high_s16(m4),
                vget_high_s16(m5),
                vget_high_s16(m6),
                vget_high_s16(m7),
                fc0,
                fc1
            )
        };

        let q = transpose_8x8_s16(
            vcombine_s16(p_lo[0], p_hi[0]),
            vcombine_s16(p_lo[1], p_hi[1]),
            vcombine_s16(p_lo[2], p_hi[2]),
            vcombine_s16(p_lo[3], p_hi[3]),
            vcombine_s16(p_lo[4], p_hi[4]),
            vcombine_s16(p_lo[5], p_hi[5]),
            vcombine_s16(p_lo[6], p_hi[6]),
            vcombine_s16(p_lo[7], p_hi[7])
        );

        idct_pass2_4_factored_store(
            vget_low_s16(q[0]),
            vget_low_s16(q[1]),
            vget_low_s16(q[2]),
            vget_low_s16(q[3]),
            vget_low_s16(q[4]),
            vget_low_s16(q[5]),
            vget_low_s16(q[6]),
            vget_low_s16(q[7]),
            fc0,
            fc1,
            out_ptr,
            stride
        );
        idct_pass2_4_factored_store(
            vget_high_s16(q[0]),
            vget_high_s16(q[1]),
            vget_high_s16(q[2]),
            vget_high_s16(q[3]),
            vget_high_s16(q[4]),
            vget_high_s16(q[5]),
            vget_high_s16(q[6]),
            vget_high_s16(q[7]),
            fc0,
            fc1,
            out_ptr.add(4 * stride),
            stride
        );
    }
}

#[target_feature(enable = "neon")]
pub unsafe fn idct_neon(in_vector: &mut [i32; 64], out_vector: &mut [i16], stride: usize) {
    check_output_bounds(out_vector.len(), stride);
    unsafe { idct_neon_impl::<true>(in_vector, out_vector.as_mut_ptr(), stride) }
}

#[target_feature(enable = "neon")]
pub unsafe fn idct_neon_nonzero(in_vector: &mut [i32; 64], out_vector: &mut [i16], stride: usize) {
    check_output_bounds(out_vector.len(), stride);
    unsafe { idct_neon_impl::<false>(in_vector, out_vector.as_mut_ptr(), stride) }
}

#[inline]
#[target_feature(enable = "neon")]
unsafe fn pack_16(a: int32x4x2_t) -> int16x8_t {
    vcombine_s16(vqmovn_s32(a.0), vqmovn_s32(a.1))
}

#[inline]
#[target_feature(enable = "neon")]
unsafe fn condense_bottom_16(a: int32x4x2_t, b: int32x4x2_t) -> int16x8x2_t {
    unsafe { int16x8x2_t(pack_16(a), pack_16(b)) }
}

/// Full-precision 32-bit fallback for coefficients or intermediates exceeding i16 range.
#[cold]
#[target_feature(enable = "neon")]
#[allow(
    clippy::too_many_lines,
    clippy::cast_possible_truncation,
    clippy::similar_names,
    clippy::op_ref,
    unused_assignments,
    clippy::zero_prefixed_literal
)]
unsafe fn idct_neon_i32(in_vector: &[i32; 64], out_ptr: *mut i16, stride: usize) {
    unsafe {
        let mut row0 = YmmRegister::load(in_vector[00..].as_ptr().cast());
        let mut row1 = YmmRegister::load(in_vector[08..].as_ptr().cast());
        let mut row2 = YmmRegister::load(in_vector[16..].as_ptr().cast());
        let mut row3 = YmmRegister::load(in_vector[24..].as_ptr().cast());
        let mut row4 = YmmRegister::load(in_vector[32..].as_ptr().cast());
        let mut row5 = YmmRegister::load(in_vector[40..].as_ptr().cast());
        let mut row6 = YmmRegister::load(in_vector[48..].as_ptr().cast());
        let mut row7 = YmmRegister::load(in_vector[56..].as_ptr().cast());

        macro_rules! dct_pass {
            ($SCALE_BITS:tt,$scale:tt) => {
                let p1 = (row2 + row6) * 4433;
                let mut t2 = p1 + row6 * -15137;
                let mut t3 = p1 + row2 * 6270;

                let mut t0 = (row0 + row4).const_shl::<CONST_BITS>();
                let mut t1 = (row0 - row4).const_shl::<CONST_BITS>();

                let x0 = t0 + t3 + $SCALE_BITS;
                let x3 = t0 - t3 + $SCALE_BITS;
                let x1 = t1 + t2 + $SCALE_BITS;
                let x2 = t1 - t2 + $SCALE_BITS;

                let p3 = row7 + row3;
                let p4 = row5 + row1;
                let p1 = row7 + row1;
                let p2 = row5 + row3;
                let p5 = (p3 + p4) * 9633;

                t0 = row7 * 2446;
                t1 = row5 * 16819;
                t2 = row3 * 25172;
                t3 = row1 * 12299;

                let p1 = p5 + p1 * -7373;
                let p2 = p5 + (p2 * -20995);
                let p3 = p3 * -16069;
                let p4 = p4 * -3196;

                t3 += p1 + p4;
                t2 += p2 + p3;
                t1 += p2 + p4;
                t0 += p1 + p3;

                row0 = (x0 + t3).const_shra::<$scale>();
                row1 = (x1 + t2).const_shra::<$scale>();
                row2 = (x2 + t1).const_shra::<$scale>();
                row3 = (x3 + t0).const_shra::<$scale>();

                row4 = (x3 - t0).const_shra::<$scale>();
                row5 = (x2 - t1).const_shra::<$scale>();
                row6 = (x1 - t2).const_shra::<$scale>();
                row7 = (x0 - t3).const_shra::<$scale>();
            };
        }

        dct_pass!(PASS1_ROUND, PASS1_SHIFT);
        transpose(
            &mut row0, &mut row1, &mut row2, &mut row3, &mut row4, &mut row5, &mut row6, &mut row7,
        );

        dct_pass!(SCALE_BITS, OUTPUT_SHIFT);
        transpose(
            &mut row0, &mut row1, &mut row2, &mut row3, &mut row4, &mut row5, &mut row6, &mut row7,
        );

        let mut pos = 0;
        macro_rules! permute_store {
            ($x:tt,$y:tt) => {
                let a = condense_bottom_16($x, $y);
                let b = clamp256_neon(a);
                vst1q_s16(out_ptr.add(pos), b.0);
                pos += stride;
                vst1q_s16(out_ptr.add(pos), b.1);
                pos += stride;
            };
        }
        permute_store!((row0.mm256), (row1.mm256));
        permute_store!((row2.mm256), (row3.mm256));
        permute_store!((row4.mm256), (row5.mm256));
        permute_store!((row6.mm256), (row7.mm256));
    }
}

#[inline]
#[target_feature(enable = "neon")]
unsafe fn clamp_neon(reg: int16x8_t) -> int16x8_t {
    let min_s = vdupq_n_s16(0);
    let max_s = vdupq_n_s16(255);

    let max_v = vmaxq_s16(reg, min_s); //max(a,0)
    vminq_s16(max_v, max_s) //min(max(a,0),255)
}

#[inline]
#[target_feature(enable = "neon")]
unsafe fn clamp256_neon(reg: int16x8x2_t) -> int16x8x2_t {
    unsafe { int16x8x2_t(clamp_neon(reg.0), clamp_neon(reg.1)) }
}

#[cfg(test)]
mod test {
    use super::*;

    #[test]
    fn test_neon_clamp_256() {
        unsafe {
            let vals: [i16; 16] = [-1, -2, -3, 4, 256, 257, 258, 240, -1, 290, 2, 3, 4, 5, 6, 7];
            let loaded = vld1q_s16_x2(vals.as_ptr().cast());
            let shuffled = clamp256_neon(loaded);

            let mut result: [i16; 16] = [0; 16];

            vst1q_s16_x2(result.as_mut_ptr().cast(), shuffled);

            assert_eq!(
                result,
                [0, 0, 0, 4, 255, 255, 255, 240, 0, 255, 2, 3, 4, 5, 6, 7]
            );
        }
    }

    #[test]
    fn test_neon_idct_4x4_1x1_and_fallback_match_scalar() {
        use crate::idct::idct_int_1x1;
        use crate::idct::scalar::{idct4x4, idct_int};

        // 1x1 DC-only across negative, mid, and saturated extremes.
        for dc in [-4096i32, -1029, -1028, -5, 0, 3, 512, 1020, 4096, 32767] {
            let mut in_s = [0i32; 64];
            let mut in_n = [0i32; 64];
            in_s[0] = dc;
            in_n[0] = dc;
            let mut out_s = [0i16; 64];
            let mut out_n = [0i16; 64];
            idct_int_1x1(&mut in_s, &mut out_s, 8);
            unsafe { idct_neon_1x1(&mut in_n, &mut out_n, 8) };
            assert_eq!(out_n, out_s, "idct_neon_1x1 mismatch for dc={dc}");
        }

        // 4x4 top-left block (in-range fast path and out-of-range fallback).
        for scale in [1i32, 37, 500] {
            let mut in_s = [0i32; 64];
            for r in 0..4 {
                for c in 0..4 {
                    in_s[r * 8 + c] = (((r * 7 + c * 11) as i32) - 20) * scale;
                }
            }
            let mut in_n = in_s;
            let mut out_s = [0i16; 64];
            let mut out_n = [0i16; 64];
            idct4x4(&mut in_s, &mut out_s, 8);
            unsafe { idct_neon_4x4(&mut in_n, &mut out_n, 8) };
            assert_eq!(out_n, out_s, "idct_neon_4x4 mismatch for scale={scale}");
        }

        // Full 8x8 block: normal fast path (|DC|<=4095, |AC|<=511) and fallback (|AC|>511).
        for scale in [1i32, 11, 200] {
            let mut in_s = [0i32; 64];
            for (idx, v) in in_s.iter_mut().enumerate() {
                *v = ((idx as i32 * 17) % 41 - 20) * scale;
            }
            let mut in_n = in_s;
            let mut out_s = [0i16; 64];
            let mut out_n = [0i16; 64];
            idct_int(&mut in_s, &mut out_s, 8);
            unsafe { idct_neon(&mut in_n, &mut out_n, 8) };
            assert_eq!(out_n, out_s, "idct_neon mismatch for scale={scale}");
        }
    }
}
