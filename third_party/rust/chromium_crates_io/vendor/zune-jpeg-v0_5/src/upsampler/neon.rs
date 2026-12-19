/*
 * Copyright (c) 2025.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
use core::arch::aarch64::{
    int16x8_t, vaddq_s16, vdupq_n_s16, vextq_s16, vld1q_s16, vrshrq_n_s16, vshlq_n_s16,
    vshrq_n_s16, vst1q_s16, vzip1q_s16, vzip2q_s16
};

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[target_feature(enable = "neon")]
pub unsafe fn upsample_horizontal_neon(
    input: &[i16], _in_near: &[i16], _in_far: &[i16], _scratch: &mut [i16], output: &mut [i16]
) {
    unsafe { upsample_horizontal_filtered::<2, 1, 2>(input, output) }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[inline(always)]
unsafe fn upsample_horizontal_8<const SHIFT: i32>(
    in_ptr: *const i16, out_ptr: *mut i16, v_even_bias: int16x8_t, v_odd_bias: int16x8_t
) {
    unsafe {
        let v_prev = vld1q_s16(in_ptr);
        let v_curr = vld1q_s16(in_ptr.add(1));
        let v_next = vld1q_s16(in_ptr.add(2));

        let v_common = vaddq_s16(v_curr, vshlq_n_s16::<1>(v_curr));
        let v_even =
            vshrq_n_s16::<SHIFT>(vaddq_s16(vaddq_s16(v_common, v_prev), v_even_bias));
        let v_odd = vshrq_n_s16::<SHIFT>(vaddq_s16(vaddq_s16(v_common, v_next), v_odd_bias));

        let v_res_1 = vzip1q_s16(v_even, v_odd);
        let v_res_2 = vzip2q_s16(v_even, v_odd);
        vst1q_s16(out_ptr, v_res_1);
        vst1q_s16(out_ptr.add(8), v_res_2);
    }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[target_feature(enable = "neon")]
unsafe fn upsample_horizontal_filtered<const SHIFT: i32, const EVEN: i16, const ODD: i16>(
    input: &[i16], output: &mut [i16]
) {
    assert_eq!(input.len() * 2, output.len());
    assert!(input.len() > 2);

    let len = input.len();

    if len < 10 {
        return super::scalar::upsample_horizontal_filtered::<SHIFT, EVEN, ODD>(input, output);
    }

    // First two pixels
    output[0] = (4 * input[0] + EVEN) >> SHIFT;
    output[1] = (input[0] * 3 + input[1] + ODD) >> SHIFT;

    let v_even_bias = vdupq_n_s16(EVEN);
    let v_odd_bias = vdupq_n_s16(ODD);

    let in_ptr = input.as_ptr();
    let out_ptr = output.as_mut_ptr();
    let inner_end = len - 2;
    let mut x = 0usize;

    unsafe {
        while x + 16 <= inner_end {
            upsample_horizontal_8::<SHIFT>(
                in_ptr.add(x),
                out_ptr.add(2 + x * 2),
                v_even_bias,
                v_odd_bias
            );
            upsample_horizontal_8::<SHIFT>(
                in_ptr.add(x + 8),
                out_ptr.add(2 + (x + 8) * 2),
                v_even_bias,
                v_odd_bias
            );
            x += 16;
        }
        while x + 8 <= inner_end {
            upsample_horizontal_8::<SHIFT>(
                in_ptr.add(x),
                out_ptr.add(2 + x * 2),
                v_even_bias,
                v_odd_bias
            );
            x += 8;
        }
        if x < inner_end {
            let last = inner_end - 8;
            upsample_horizontal_8::<SHIFT>(
                in_ptr.add(last),
                out_ptr.add(2 + last * 2),
                v_even_bias,
                v_odd_bias
            );
        }
    }

    // Last two pixels.
    output[output.len() - 2] = (3 * input[len - 1] + input[len - 2] + EVEN) >> SHIFT;
    output[output.len() - 1] = (4 * input[len - 1] + ODD) >> SHIFT;
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[target_feature(enable = "neon")]
pub unsafe fn upsample_vertical_neon(
    input: &[i16], in_near: &[i16], in_far: &[i16], _scratch: &mut [i16], output: &mut [i16]
) {
    unsafe { upsample_vertical_filtered::<true>(input, in_near, in_far, output) }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[inline(always)]
unsafe fn upsample_vertical_8<const ROUND: bool>(
    in_ptr: *const i16, near_ptr: *const i16, far_ptr: *const i16, top_ptr: *mut i16,
    bot_ptr: *mut i16, v_one: int16x8_t
) {
    unsafe {
        let v_in = vld1q_s16(in_ptr);
        let v_near = vld1q_s16(near_ptr);
        let v_far = vld1q_s16(far_ptr);

        let v_common = vaddq_s16(v_in, vshlq_n_s16::<1>(v_in));
        let top = vaddq_s16(v_common, v_near);
        let bottom = vaddq_s16(v_common, v_far);
        let v_out_top = if ROUND {
            vshrq_n_s16::<2>(vaddq_s16(top, v_one))
        } else {
            top
        };
        let v_out_bottom = if ROUND {
            vrshrq_n_s16::<2>(bottom)
        } else {
            bottom
        };

        vst1q_s16(top_ptr, v_out_top);
        vst1q_s16(bot_ptr, v_out_bottom);
    }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[target_feature(enable = "neon")]
unsafe fn upsample_vertical_filtered<const ROUND: bool>(
    input: &[i16], in_near: &[i16], in_far: &[i16], output: &mut [i16]
) {
    assert_eq!(input.len() * 2, output.len());
    assert_eq!(in_near.len(), input.len());
    assert_eq!(in_far.len(), input.len());

    let len = input.len();

    if len < 8 {
        return super::scalar::upsample_vertical_filtered::<ROUND>(input, in_near, in_far, output);
    }

    let v_one = vdupq_n_s16(1);
    let in_ptr = input.as_ptr();
    let near_ptr = in_near.as_ptr();
    let far_ptr = in_far.as_ptr();
    let top_ptr = output.as_mut_ptr();
    let bot_ptr = unsafe { top_ptr.add(len) };

    let mut x = 0usize;
    unsafe {
        while x + 16 <= len {
            upsample_vertical_8::<ROUND>(
                in_ptr.add(x),
                near_ptr.add(x),
                far_ptr.add(x),
                top_ptr.add(x),
                bot_ptr.add(x),
                v_one
            );
            upsample_vertical_8::<ROUND>(
                in_ptr.add(x + 8),
                near_ptr.add(x + 8),
                far_ptr.add(x + 8),
                top_ptr.add(x + 8),
                bot_ptr.add(x + 8),
                v_one
            );
            x += 16;
        }
        while x + 8 <= len {
            upsample_vertical_8::<ROUND>(
                in_ptr.add(x),
                near_ptr.add(x),
                far_ptr.add(x),
                top_ptr.add(x),
                bot_ptr.add(x),
                v_one
            );
            x += 8;
        }
        if x < len {
            let last = len - 8;
            upsample_vertical_8::<ROUND>(
                in_ptr.add(last),
                near_ptr.add(last),
                far_ptr.add(last),
                top_ptr.add(last),
                bot_ptr.add(last),
                v_one
            );
        }
    }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[inline(always)]
unsafe fn upsample_hv_8(
    in_ptr: *const i16, near_ptr: *const i16, far_ptr: *const i16,
    out_top_ptr: *mut i16, out_bot_ptr: *mut i16, v_even: int16x8_t, v_odd: int16x8_t
) {
    unsafe {
        // Vertical 3*in + near / far for 3 overlapping 8-wide windows (offsets 0, 1, 2)
        let in0 = vld1q_s16(in_ptr);
        let in1 = vld1q_s16(in_ptr.add(1));
        let in2 = vld1q_s16(in_ptr.add(2));

        let n0 = vld1q_s16(near_ptr);
        let n1 = vld1q_s16(near_ptr.add(1));
        let n2 = vld1q_s16(near_ptr.add(2));

        let f0 = vld1q_s16(far_ptr);
        let f1 = vld1q_s16(far_ptr.add(1));
        let f2 = vld1q_s16(far_ptr.add(2));

        let c0 = vaddq_s16(in0, vshlq_n_s16::<1>(in0));
        let c1 = vaddq_s16(in1, vshlq_n_s16::<1>(in1));
        let c2 = vaddq_s16(in2, vshlq_n_s16::<1>(in2));

        // Top row horizontal filter
        let t_prev = vaddq_s16(c0, n0);
        let t_curr = vaddq_s16(c1, n1);
        let t_next = vaddq_s16(c2, n2);
        let t_common = vaddq_s16(t_curr, vshlq_n_s16::<1>(t_curr));
        let t_even = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(t_common, t_prev), v_even));
        let t_odd = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(t_common, t_next), v_odd));
        vst1q_s16(out_top_ptr, vzip1q_s16(t_even, t_odd));
        vst1q_s16(out_top_ptr.add(8), vzip2q_s16(t_even, t_odd));

        // Bottom row horizontal filter
        let b_prev = vaddq_s16(c0, f0);
        let b_curr = vaddq_s16(c1, f1);
        let b_next = vaddq_s16(c2, f2);
        let b_common = vaddq_s16(b_curr, vshlq_n_s16::<1>(b_curr));
        let b_even = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(b_common, b_prev), v_even));
        let b_odd = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(b_common, b_next), v_odd));
        vst1q_s16(out_bot_ptr, vzip1q_s16(b_even, b_odd));
        vst1q_s16(out_bot_ptr.add(8), vzip2q_s16(b_even, b_odd));
    }
}

#[cfg(all(target_arch = "aarch64", target_feature = "neon"))]
#[target_feature(enable = "neon")]
pub unsafe fn upsample_hv_neon(
    input: &[i16], in_near: &[i16], in_far: &[i16], scratch_space: &mut [i16], output: &mut [i16]
) {
    assert_eq!(input.len() * 4, output.len());
    assert_eq!(in_near.len(), input.len());
    assert_eq!(in_far.len(), input.len());

    let len = input.len();
    if len < 10 {
        assert!(len * 2 <= scratch_space.len());
        let scratch_space = &mut scratch_space[..len * 2];
        unsafe {
            upsample_vertical_filtered::<false>(input, in_near, in_far, scratch_space);
            let (scratch_top, scratch_bottom) = scratch_space.split_at_mut(len);
            let (out_top, out_bottom) = output.split_at_mut(len * 2);
            upsample_horizontal_filtered::<4, 8, 7>(scratch_top, out_top);
            upsample_horizontal_filtered::<4, 8, 7>(scratch_bottom, out_bottom);
        }
        return;
    }

    let out_row_len = len * 2;
    let (out_top, out_bot) = output.split_at_mut(out_row_len);

    // First two pixels of top and bottom rows
    let t0 = 3 * input[0] + in_near[0];
    let t1 = 3 * input[1] + in_near[1];
    out_top[0] = (4 * t0 + 8) >> 4;
    out_top[1] = (3 * t0 + t1 + 7) >> 4;

    let b0 = 3 * input[0] + in_far[0];
    let b1 = 3 * input[1] + in_far[1];
    out_bot[0] = (4 * b0 + 8) >> 4;
    out_bot[1] = (3 * b0 + b1 + 7) >> 4;

    let v_even = vdupq_n_s16(8);
    let v_odd = vdupq_n_s16(7);
    let in_ptr = input.as_ptr();
    let near_ptr = in_near.as_ptr();
    let far_ptr = in_far.as_ptr();
    let top_ptr = out_top.as_mut_ptr();
    let bot_ptr = out_bot.as_mut_ptr();

    let inner_end = len - 2;
    let mut x = 0usize;
    unsafe {
        if inner_end >= 8 {
            // Sliding-window HV filter: computes vertical 3*in + near/far once per
            // 8-element block (3 loads instead of 9) and shifts via vextq_s16.
            let mut in_cur = vld1q_s16(in_ptr);
            let mut near_cur = vld1q_s16(near_ptr);
            let mut far_cur = vld1q_s16(far_ptr);
            let mut c_cur = vaddq_s16(in_cur, vshlq_n_s16::<1>(in_cur));
            let mut t_cur = vaddq_s16(c_cur, near_cur);
            let mut b_cur = vaddq_s16(c_cur, far_cur);

            while x + 16 <= len {
                let in_next = vld1q_s16(in_ptr.add(x + 8));
                let near_next = vld1q_s16(near_ptr.add(x + 8));
                let far_next = vld1q_s16(far_ptr.add(x + 8));
                let c_next = vaddq_s16(in_next, vshlq_n_s16::<1>(in_next));
                let t_next_blk = vaddq_s16(c_next, near_next);
                let b_next_blk = vaddq_s16(c_next, far_next);

                let t_prev = t_cur;
                let t_mid = vextq_s16::<1>(t_cur, t_next_blk);
                let t_nxt = vextq_s16::<2>(t_cur, t_next_blk);
                let t_common = vaddq_s16(t_mid, vshlq_n_s16::<1>(t_mid));
                let t_even = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(t_common, t_prev), v_even));
                let t_odd = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(t_common, t_nxt), v_odd));
                vst1q_s16(top_ptr.add(2 + x * 2), vzip1q_s16(t_even, t_odd));
                vst1q_s16(top_ptr.add(2 + x * 2 + 8), vzip2q_s16(t_even, t_odd));

                let b_prev = b_cur;
                let b_mid = vextq_s16::<1>(b_cur, b_next_blk);
                let b_nxt = vextq_s16::<2>(b_cur, b_next_blk);
                let b_common = vaddq_s16(b_mid, vshlq_n_s16::<1>(b_mid));
                let b_even = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(b_common, b_prev), v_even));
                let b_odd = vshrq_n_s16::<4>(vaddq_s16(vaddq_s16(b_common, b_nxt), v_odd));
                vst1q_s16(bot_ptr.add(2 + x * 2), vzip1q_s16(b_even, b_odd));
                vst1q_s16(bot_ptr.add(2 + x * 2 + 8), vzip2q_s16(b_even, b_odd));

                in_cur = in_next;
                near_cur = near_next;
                far_cur = far_next;
                c_cur = c_next;
                t_cur = t_next_blk;
                b_cur = b_next_blk;
                let _ = (in_cur, near_cur, far_cur, c_cur);
                x += 8;
            }
        }
        while x + 8 <= inner_end {
            upsample_hv_8(
                in_ptr.add(x),
                near_ptr.add(x),
                far_ptr.add(x),
                top_ptr.add(2 + x * 2),
                bot_ptr.add(2 + x * 2),
                v_even,
                v_odd
            );
            x += 8;
        }
        if x < inner_end {
            let last = inner_end - 8;
            upsample_hv_8(
                in_ptr.add(last),
                near_ptr.add(last),
                far_ptr.add(last),
                top_ptr.add(2 + last * 2),
                bot_ptr.add(2 + last * 2),
                v_even,
                v_odd
            );
        }
    }

    // Last two pixels of top and bottom rows
    let tn1 = 3 * input[len - 1] + in_near[len - 1];
    let tn2 = 3 * input[len - 2] + in_near[len - 2];
    out_top[out_row_len - 2] = (3 * tn1 + tn2 + 8) >> 4;
    out_top[out_row_len - 1] = (4 * tn1 + 7) >> 4;

    let bn1 = 3 * input[len - 1] + in_far[len - 1];
    let bn2 = 3 * input[len - 2] + in_far[len - 2];
    out_bot[out_row_len - 2] = (3 * bn1 + bn2 + 8) >> 4;
    out_bot[out_row_len - 1] = (4 * bn1 + 7) >> 4;
}
