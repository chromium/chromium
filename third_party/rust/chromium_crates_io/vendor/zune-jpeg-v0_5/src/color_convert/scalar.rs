/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

use core::convert::TryInto;

/// Limit values to 0 and 255
#[inline(always)]
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
fn clamp_i16(a: i16) -> u8 {
    a.clamp(0, 255) as u8
}

/// Convert 16 YCbCr pixels to RGB/BGR (`CHANNELS == 3`) or RGBA/BGRA (`CHANNELS == 4`).
///
/// Uses exact 16-bit fixed-point identities with positive `i16` coefficients so
/// LLVM emits 16-bit widening multiplies, narrowing shifts, and saturating clamps:
/// - `(91_881 * cr + 32_768) >> 16 == cr + ((26_345 * cr + 32_768) >> 16)`
/// - `(-46_802 * cr - 22_554 * cb + 32_768) >> 16 == -((23_401 * cr + 11_277 * cb + 16_383) >> 15)`
/// - `(116_130 * cb + 32_768) >> 16 == cb + ((25_297 * cb + 16_384) >> 15)`
#[inline(always)]
#[allow(clippy::cast_possible_truncation)]
fn ycbcr_to_rgb_block16<const CHANNELS: usize, const BGRA: bool>(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], opt: &mut [u8]
) {
    for ((&y, (&cb, &cr)), out) in y
        .iter()
        .zip(cb.iter().zip(cr.iter()))
        .zip(opt[..16 * CHANNELS].chunks_exact_mut(CHANNELS))
    {
        let cr = cr.wrapping_sub(128);
        let cb = cb.wrapping_sub(128);
        let cr32 = i32::from(cr);
        let cb32 = i32::from(cb);

        let r_off = ((26_345 * cr32 + 32_768) >> 16) as i16;
        let g_sub = ((23_401 * cr32 + 11_277 * cb32 + 16_383) >> 15) as i16;
        let b_off = ((25_297 * cb32 + 16_384) >> 15) as i16;

        let r = clamp_i16(y.saturating_add(cr).saturating_add(r_off));
        let g = clamp_i16(y.saturating_sub(g_sub));
        let b = clamp_i16(y.saturating_add(cb).saturating_add(b_off));

        if BGRA {
            out[0] = b;
            out[1] = g;
            out[2] = r;
        } else {
            out[0] = r;
            out[1] = g;
            out[2] = b;
        }
        if CHANNELS == 4 {
            out[3] = 255;
        }
    }
}

/// Convert a row of at least 16 YCbCr pixels to RGB/BGR (`CHANNELS == 3`) or
/// RGBA/BGRA (`CHANNELS == 4`), overlapping the final 16-pixel block for tails.
#[allow(clippy::unwrap_used)]
pub(crate) fn ycbcr_to_rgb_row_scalar<const CHANNELS: usize, const BGRA: bool>(
    y_row: &[i16], cb_row: &[i16], cr_row: &[i16], out_row: &mut [u8], width: usize
) {
    assert!(
        width >= 16
            && y_row.len() >= width
            && cb_row.len() >= width
            && cr_row.len() >= width
            && out_row.len() / CHANNELS >= width
    );
    let block_bytes = 16 * CHANNELS;
    let y_slice = &y_row[..width];
    let cb_slice = &cb_row[..width];
    let cr_slice = &cr_row[..width];
    let out_slice = &mut out_row[..width * CHANNELS];

    for (((y, cb), cr), out_c) in y_slice
        .chunks_exact(16)
        .zip(cb_slice.chunks_exact(16))
        .zip(cr_slice.chunks_exact(16))
        .zip(out_slice.chunks_exact_mut(block_bytes))
    {
        ycbcr_to_rgb_block16::<CHANNELS, BGRA>(
            y.try_into().unwrap(),
            cb.try_into().unwrap(),
            cr.try_into().unwrap(),
            out_c
        );
    }

    if width % 16 != 0 {
        let start = width - 16;
        ycbcr_to_rgb_block16::<CHANNELS, BGRA>(
            y_slice[start..width].try_into().unwrap(),
            cb_slice[start..width].try_into().unwrap(),
            cr_slice[start..width].try_into().unwrap(),
            &mut out_slice[start * CHANNELS..]
        );
    }
}

/// Convert YCbCr to RGBA/BGRA
///
/// Converts to RGBA if const BGRA is false
///
/// Converts to BGRA if const BGRA is true
pub fn ycbcr_to_rgba_inner_16_scalar<const BGRA: bool>(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], output: &mut [u8], pos: &mut usize
) {
    let (_, output_position) = output.split_at_mut(*pos);

    let opt = output_position
        .get_mut(0..64)
        .expect("Slice to small cannot write");
    ycbcr_to_rgb_block16::<4, BGRA>(y, cb, cr, opt);
    *pos += 64;
}

/// Convert YCbCr to RGB/BGR
///
/// Converts to RGB if const BGRA is false
///
/// Converts to BGR if const BGRA is true
pub fn ycbcr_to_rgb_inner_16_scalar<const BGRA: bool>(
    y: &[i16; 16], cb: &[i16; 16], cr: &[i16; 16], output: &mut [u8], pos: &mut usize
) {
    let (_, output_position) = output.split_at_mut(*pos);

    let opt = output_position
        .get_mut(0..48)
        .expect("Slice to small cannot write");
    ycbcr_to_rgb_block16::<3, BGRA>(y, cb, cr, opt);
    *pos += 48;
}

pub fn ycbcr_to_grayscale(y: &[i16], width: usize, padded_width: usize, output: &mut [u8]) {
    for (y_in, out) in y
        .chunks_exact(padded_width)
        .zip(output.chunks_exact_mut(width))
    {
        for (y, out) in y_in.iter().zip(out.iter_mut()) {
            *out = *y as u8;
        }
    }
}
