/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */
#![allow(clippy::cast_sign_loss,clippy::cast_possible_wrap,clippy::cast_possible_truncation)]
use alloc::format;
use core::convert::TryInto;
use core::cmp::min;

use zune_core::colorspace::ColorSpace;

use crate::alloc_util::{try_resize_preserving, try_vec_filled};
use crate::color_convert::{ycbcr_to_grayscale, ColorConvertRowPtr};
use crate::components::{Components, SampleRatios};
use crate::decoder::{ColorConvert16Ptr, MAX_COMPONENTS};
use crate::errors::DecodeErrors;

/// fast 0..255 * 0..255 => 0..255 rounded multiplication
///
/// Borrowed from stb
#[allow(clippy::cast_sign_loss, clippy::cast_possible_truncation)]
#[inline]
fn blinn_8x8(in_val: u8, y: u8) -> u8 {
    let t = i32::from(in_val) * i32::from(y) + 128;
    return ((t + (t >> 8)) >> 8) as u8;
}

#[allow(
    clippy::cast_sign_loss,
    clippy::cast_possible_truncation,
    clippy::too_many_arguments
)]
pub(crate) fn color_convert(
    unprocessed: &[&[i16]; MAX_COMPONENTS], color_convert_16: ColorConvert16Ptr,
    color_convert_row: Option<ColorConvertRowPtr>, input_colorspace: ColorSpace,
    output_colorspace: ColorSpace, output: &mut [u8], width: usize, padded_width: usize
) -> Result<(), DecodeErrors> {
    if input_colorspace.num_components() == 3 && input_colorspace == output_colorspace {
        // sort things like RGB to RGB conversion
        copy_removing_padding(unprocessed, width, padded_width, output);
        return Ok(());
    }
    if input_colorspace.num_components() == 4 && input_colorspace == output_colorspace {
        copy_removing_padding_4x(unprocessed, width, padded_width, output);
        return Ok(());
    }
    // color convert
    match (input_colorspace, output_colorspace) {
        (ColorSpace::YCbCr | ColorSpace::Luma, ColorSpace::Luma) => {
            ycbcr_to_grayscale(unprocessed[0], width, padded_width, output);
        }
        (
            ColorSpace::YCbCr,
            ColorSpace::RGB | ColorSpace::RGBA | ColorSpace::BGR | ColorSpace::BGRA
        ) => {
            color_convert_ycbcr(
                unprocessed,
                width,
                padded_width,
                output_colorspace,
                color_convert_16,
                color_convert_row,
                output
            );
        }
        (ColorSpace::YCCK, ColorSpace::RGB) => {
            color_convert_ycck_to_rgb::<3>(
                unprocessed,
                width,
                padded_width,
                output_colorspace,
                color_convert_16,
                color_convert_row,
                output
            );
        }

        (ColorSpace::YCCK, ColorSpace::RGBA) => {
            color_convert_ycck_to_rgb::<4>(
                unprocessed,
                width,
                padded_width,
                output_colorspace,
                color_convert_16,
                color_convert_row,
                output
            );
        }
        (ColorSpace::YCCK, ColorSpace::CMYK) => {
            color_convert_ycck_to_cmyk(
                unprocessed,
                width,
                padded_width,
                color_convert_16,
                color_convert_row,
                output
            )?;
        }
        (ColorSpace::CMYK, ColorSpace::RGB) => {
            color_convert_cymk_to_rgb::<3>(unprocessed, width, padded_width, output);
        }
        (ColorSpace::CMYK, ColorSpace::RGBA) => {
            color_convert_cymk_to_rgb::<4>(unprocessed, width, padded_width, output);
        }
        (ColorSpace::MultiBand(n), output_cs)
            if n.get() == 2 && output_cs.num_components() == 2 =>
        {
            copy_removing_padding_generic(
                unprocessed,
                width,
                padded_width,
                output,
                n.get() as usize
            );
        }
        (ColorSpace::MultiBand(n), _) if n.get() != 2 => {
            return Err(DecodeErrors::Format(format!(
                "Unknown multiband sample ({n}), please share sample"
            )));
        }
        (ColorSpace::Luma, ColorSpace::RGB) => {
            // duplicate the luma channel  three times to form RGB
            // Note, this may assume the direct conversion
            // from luma to RGB is by duplicating
            //
            // There may be a bit more complex ways
            // of doing it but won't get onto it
            convert_luma_to_rgb(unprocessed, width, padded_width, output);
        }
        (ColorSpace::Luma, ColorSpace::RGBA) => {
            // duplicate the luma channel  three times to form RGB
            // add 255 as alpha
            // Note, this may assume the direct conversion
            // from luma to RGB is by duplicating
            //
            // There may be a bit more complex ways
            // of doing it but won't get onto it
            convert_luma_to_rgba(unprocessed, width, padded_width, output);
        }

        // For the other components we do nothing(currently)
        _ => {
            let msg = format!(
                "Unimplemented colorspace mapping from {input_colorspace:?} to {output_colorspace:?}");

            return Err(DecodeErrors::Format(msg));
        }
    }
    Ok(())
}

fn convert_luma_to_rgb(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8]
) {
    for (pix_w, y_w) in output
        .chunks_exact_mut(width * 3)
        .zip(mcu_block[0].chunks_exact(padded_width))
    {
        for (pix, c) in pix_w.chunks_exact_mut(3).zip(y_w) {
            pix[0] = *c as u8;
            pix[1] = *c as u8;
            pix[2] = *c as u8;
        }
    }
}
fn convert_luma_to_rgba(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8]
) {
    for (pix_w, y_w) in output
        .chunks_exact_mut(width * 4)
        .zip(mcu_block[0].chunks_exact(padded_width))
    {
        for (pix, c) in pix_w.chunks_exact_mut(4).zip(y_w) {
            pix[0] = *c as u8;
            pix[1] = *c as u8;
            pix[2] = *c as u8;
            pix[3] = 255;
        }
    }
}
/// Copy a block to output removing padding bytes from input
/// if necessary
#[allow(clippy::cast_sign_loss, clippy::cast_possible_truncation)]
fn copy_removing_padding(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8]
) {
    for (((pix_w, c_w), m_w), y_w) in output
        .chunks_exact_mut(width * 3)
        .zip(mcu_block[0].chunks_exact(padded_width))
        .zip(mcu_block[1].chunks_exact(padded_width))
        .zip(mcu_block[2].chunks_exact(padded_width))
    {
        for (((pix, c), y), m) in pix_w.chunks_exact_mut(3).zip(c_w).zip(m_w).zip(y_w) {
            pix[0] = *c as u8;
            pix[1] = *y as u8;
            pix[2] = *m as u8;
        }
    }
}
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
fn copy_removing_padding_4x(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8]
) {
    for ((((pix_w, c_w), m_w), y_w), k_w) in output
        .chunks_exact_mut(width * 4)
        .zip(mcu_block[0].chunks_exact(padded_width))
        .zip(mcu_block[1].chunks_exact(padded_width))
        .zip(mcu_block[2].chunks_exact(padded_width))
        .zip(mcu_block[3].chunks_exact(padded_width))
    {
        for ((((pix, c), y), m), k) in pix_w
            .chunks_exact_mut(4)
            .zip(c_w)
            .zip(m_w)
            .zip(y_w)
            .zip(k_w)
        {
            pix[0] = *c as u8;
            pix[1] = *y as u8;
            pix[2] = *m as u8;
            pix[3] = *k as u8;
        }
    }
}
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
fn copy_removing_padding_generic(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8],
    channels: usize
) {
    match channels {
        // just do 2 for now
        2 => {
            for ((pix_w, y_w), k_w) in output
                .chunks_exact_mut(width * channels)
                .zip(mcu_block[0].chunks_exact(padded_width))
                .zip(mcu_block[1].chunks_exact(padded_width))
            {
                for ((pix, c), k) in pix_w.chunks_exact_mut(2).zip(y_w).zip(k_w) {
                    pix[0] = *c as u8;
                    pix[1] = *k as u8;
                }
            }
        }
        _ => unreachable!()
    }
}
/// Convert YCCK image to rgb
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
fn color_convert_ycck_to_rgb<const NUM_COMPONENTS: usize>(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize,
    output_colorspace: ColorSpace, color_convert_16: ColorConvert16Ptr,
    color_convert_row: Option<ColorConvertRowPtr>, output: &mut [u8]
) {
    color_convert_ycbcr(
        mcu_block,
        width,
        padded_width,
        output_colorspace,
        color_convert_16,
        color_convert_row,
        output
    );
    for (pix_w, m_w) in output
        .chunks_exact_mut(width * NUM_COMPONENTS)
        .zip(mcu_block[3].chunks_exact(padded_width))
    {
        for (pix, m) in pix_w.chunks_exact_mut(NUM_COMPONENTS).zip(m_w) {
            let m = (*m) as u8;
            pix[0] = blinn_8x8(255 - pix[0], m);
            pix[1] = blinn_8x8(255 - pix[1], m);
            pix[2] = blinn_8x8(255 - pix[2], m);
        }
    }
}

/// Convert a YCCK image to CMYK.
///
/// Adobe writes YCCK by inverting CMY and running it through the YCbCr transform, leaving K
/// alone. Undoing that gives back CMYK: convert YCbCr to RGB, invert those three, and copy K.
///
/// Unlike the YCCK to RGB path this does not multiply by K. That step composites the image onto
/// white, which a caller asking for CMYK wants to do itself.
///
/// The YCbCr conversion runs into a three component scratch buffer because `color_convert_16`
/// only ever writes RGB-sized pixels; asking it for a four component stride would interleave
/// the channels wrongly.
#[allow(clippy::cast_possible_truncation, clippy::cast_sign_loss)]
fn color_convert_ycck_to_cmyk(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize,
    color_convert_16: ColorConvert16Ptr, color_convert_row: Option<ColorConvertRowPtr>,
    output: &mut [u8]
) -> Result<(), DecodeErrors> {
    let rows = width
        .checked_mul(4)
        .filter(|&row_bytes| row_bytes != 0)
        .map_or(0, |row_bytes| output.len() / row_bytes);
    let rgb_len = width
        .checked_mul(3)
        .and_then(|row_bytes| row_bytes.checked_mul(rows))
        .ok_or(DecodeErrors::FormatStatic(
            "YCCK to CMYK scratch buffer size overflow"
        ))?;
    let mut rgb = try_vec_filled(
        rgb_len,
        0_u8,
        "Could not allocate YCCK to CMYK scratch buffer"
    )?;
    color_convert_ycbcr(
        mcu_block,
        width,
        padded_width,
        ColorSpace::RGB,
        color_convert_16,
        color_convert_row,
        &mut rgb
    );
    for ((pix_w, rgb_w), k_w) in output
        .chunks_exact_mut(width * 4)
        .zip(rgb.chunks_exact(width * 3))
        .zip(mcu_block[3].chunks_exact(padded_width))
    {
        for ((pix, src), k) in pix_w.chunks_exact_mut(4).zip(rgb_w.chunks_exact(3)).zip(k_w) {
            pix[0] = 255 - src[0];
            pix[1] = 255 - src[1];
            pix[2] = 255 - src[2];
            pix[3] = (*k) as u8;
        }
    }
    Ok(())
}

#[allow(clippy::cast_sign_loss, clippy::cast_possible_truncation)]
fn color_convert_cymk_to_rgb<const NUM_COMPONENTS: usize>(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize, output: &mut [u8]
) {
    for ((((pix_w, c_w), m_w), y_w), k_w) in output
        .chunks_exact_mut(width * NUM_COMPONENTS)
        .zip(mcu_block[0].chunks_exact(padded_width))
        .zip(mcu_block[1].chunks_exact(padded_width))
        .zip(mcu_block[2].chunks_exact(padded_width))
        .zip(mcu_block[3].chunks_exact(padded_width))
    {
        for ((((pix, c), m), y), k) in pix_w
            .chunks_exact_mut(NUM_COMPONENTS)
            .zip(c_w)
            .zip(m_w)
            .zip(y_w)
            .zip(k_w)
        {
            let c = *c as u8;
            let m = *m as u8;
            let y = *y as u8;
            let k = *k as u8;

            pix[0] = blinn_8x8(c, k);
            pix[1] = blinn_8x8(m, k);
            pix[2] = blinn_8x8(y, k);
            if NUM_COMPONENTS == 4 {
                pix[3] = 255;
            }
        }
    }
}

/// Do color-conversion for interleaved MCU
#[allow(
    clippy::similar_names,
    clippy::too_many_arguments,
    clippy::needless_pass_by_value,
    clippy::unwrap_used
)]
fn color_convert_ycbcr(
    mcu_block: &[&[i16]; MAX_COMPONENTS], width: usize, padded_width: usize,
    output_colorspace: ColorSpace, color_convert_16: ColorConvert16Ptr,
    color_convert_row: Option<ColorConvertRowPtr>, output: &mut [u8]
) {
    let num_components = output_colorspace.num_components();

    let stride = width * num_components;
    // Allocate temporary buffer for small widths less than  16.
    let mut temp = [0; 64];
    // We need to chunk per width to ensure we can discard extra values at the end of the width.
    // Since the encoder may pad bits to ensure the width is a multiple of 8.
    for (((y_width, cb_width), cr_width), out) in mcu_block[0]
        .chunks_exact(padded_width)
        .zip(mcu_block[1].chunks_exact(padded_width))
        .zip(mcu_block[2].chunks_exact(padded_width))
        .zip(output.chunks_exact_mut(stride))
    {
        if width < 16 {
            // allocate temporary buffers for the values received from idct
            let mut y_out = [0; 16];
            let mut cb_out = [0; 16];
            let mut cr_out = [0; 16];
            // copy those small widths to that buffer
            // Use a min with 16 to prevent some panics, see https://github.com/etemesi254/zune-image/issues/331
            y_out[0..min(y_width.len(), 16)].copy_from_slice(&y_width[0..min(y_width.len(), 16)]);
            cb_out[0..min(cb_width.len(), 16)]
                .copy_from_slice(&cb_width[0..min(cb_width.len(), 16)]);
            cr_out[0..min(cr_width.len(), 16)]
                .copy_from_slice(&cr_width[0..min(cr_width.len(), 16)]);
            // we handle widths less than 16 a bit differently, allocating a temporary
            // buffer and writing to that and then flushing to the out buffer
            // because of the optimizations applied below,
            (color_convert_16)(&y_out, &cb_out, &cr_out, &mut temp, &mut 0);
            // copy to stride
            out[0..width * num_components].copy_from_slice(&temp[0..width * num_components]);
            // next
            continue;
        }

        if let Some(convert_row) = color_convert_row {
            convert_row(y_width, cb_width, cr_width, out, width);
            continue;
        }

        // Chunk in outputs of 16 to pass to color_convert as an array of 16 i16's.
        for (((y, cb), cr), out_c) in y_width
            .chunks_exact(16)
            .zip(cb_width.chunks_exact(16))
            .zip(cr_width.chunks_exact(16))
            .zip(out.chunks_exact_mut(16 * num_components))
        {
            (color_convert_16)(
                y.try_into().unwrap(),
                cb.try_into().unwrap(),
                cr.try_into().unwrap(),
                out_c,
                &mut 0
            );
        }
        if width % 16 != 0 {
            //we have more pixels in the end that can't be handled by the main loop.
            //move pointer back a little bit to get last 16 bytes,
            //color convert, and overwrite
            //This means some values will be color converted twice.
            for ((y, cb), cr) in y_width[width - 16..]
                .chunks_exact(16)
                .zip(cb_width[width - 16..].chunks_exact(16))
                .zip(cr_width[width - 16..].chunks_exact(16))
                .take(1)
            {
                (color_convert_16)(
                    y.try_into().unwrap(),
                    cb.try_into().unwrap(),
                    cr.try_into().unwrap(),
                    &mut temp,
                    &mut 0
                );
            }

            let rem = out[(width - 16) * num_components..]
                .chunks_exact_mut(16 * num_components)
                .next()
                .unwrap();

            rem.copy_from_slice(&temp[0..rem.len()]);
        }
    }
}

pub(crate) fn upsample(
    component: &mut Components, mcu_height: usize, i: usize, upsampler_scratch_space: &mut [i16],
    has_vertical_sample: bool
) -> Result<(), DecodeErrors> {
    // Components the output colorspace does not use are not decoded (their raw_coeff stays
    // empty), so they have nothing to up-sample or carry over.
    if !component.needed {
        return Ok(());
    }
    match component.sample_ratio {
        SampleRatios::V | SampleRatios::HV => {
            /*
            When upsampling vertically sampled images, we have a certain problem
            which is that we do not have all MCU's decoded, this usually sucks at boundaries
            e.g we can't upsample the last mcu row, since the row_down currently doesn't exist

            To solve this we need to do two things

            1. Carry over coefficients when we lack enough data to upsample
            2. Upsample when we have enough data

            To achieve (1), we store a previous row, and the current row in components themselves
            which will later be used to make (2)

            To achieve (2), we take the stored previous row(second last MCU row),
            current row(last mcu row) and row down(first row of newly decoded MCU)

            and upsample that and store it in first_row_upsample_dest, this contains
            up-sampled coefficients for the last for the previous decoded mcu row.

            The caller is then expected to process first_row_upsample_dest before processing data
            in component.upsample_dest which stores the up-sampled components excluding the last row
            */

            let mut dest_start = 0;
            let stride_bytes_written = component.width_stride * component.sample_ratio.sample();

            if i > 0 {
                // Handle the last MCU of the previous row
                // This wasn't up-sampled as we didn't have the row_down
                // so we do it now

                let stride = component.width_stride;

                let dest = &mut component.first_row_upsample_dest[0..stride_bytes_written];

                // get current row
                let row = &component.row[..];
                let row_up = &component.row_up[..];
                let row_down = &component.raw_coeff[0..stride];
                (component.up_sampler)(row, row_up, row_down, upsampler_scratch_space, dest);
            }

            // we have the Y component width stride.
            // this may be higher than the actual width,(2x because vertical sampling)
            //
            // This will not upsample the last row

            // if false, do not upsample.
            // set to false on the last row of an mcu
            let mut upsample = true;

            let stride = component.width_stride * component.vertical_sample;
            let stop_offset = component.raw_coeff.len() / component.width_stride;

            if component.raw_coeff.len() != stop_offset * stride {
                // slice would panic below
                return Err(DecodeErrors::FormatStatic(
                    "Invalid component dimensions, would panic"
                ));
            }
            for (pos, curr_row) in component
                .raw_coeff
                .chunks_exact(component.width_stride)
                .enumerate()
            {
                let mut dest: &mut [i16] = &mut [];
                let mut row_up: &[i16] = &[];
                // row below current sample
                let mut row_down: &[i16] = &[];

                // Order of ifs matters

                if i == 0 && pos == 0 {
                    // first IMAGE row, row_up is the same as current row
                    // row_down is the row below.
                    row_up = &component.raw_coeff[pos * stride..(pos + 1) * stride];
                    row_down = &component.raw_coeff[(pos + 1) * stride..(pos + 2) * stride];
                } else if i > 0 && pos == 0 {
                    // first row of a new mcu, previous row was copied so use that
                    row_up = &component.row[..];
                    row_down = &component.raw_coeff[(pos + 1) * stride..(pos + 2) * stride];
                } else if i == mcu_height.saturating_sub(1) && pos == stop_offset - 1 {
                    // last IMAGE row, adjust pointer to use previous row and current row
                    row_up = &component.raw_coeff[(pos - 1) * stride..pos * stride];
                    row_down = &component.raw_coeff[pos * stride..(pos + 1) * stride];
                } else if pos > 0 && pos < stop_offset - 1 {
                    // other rows, get row up and row down relative to our current row
                    // ignore last row of each mcu
                    row_up = &component.raw_coeff[(pos - 1) * stride..pos * stride];
                    row_down = &component.raw_coeff[(pos + 1) * stride..(pos + 2) * stride];
                } else if pos == stop_offset - 1 {
                    // last MCU in a row
                    //
                    // we need a row at the next MCU but we haven't decoded that MCU yet
                    // so we should save this and when we have the next MCU,
                    // do the upsampling

                    // store the current row and previous row in a buffer
                    let prev_row = &component.raw_coeff[(pos - 1) * stride..pos * stride];

                    component.row_up.copy_from_slice(prev_row);
                    component.row.copy_from_slice(curr_row);
                    upsample = false;
                } else {
                    unreachable!("Uh oh!");
                }
                if upsample {
                    dest =
                        &mut component.upsample_dest[dest_start..dest_start + stride_bytes_written];
                    dest_start += stride_bytes_written;
                }

                if upsample {
                    // upsample
                    (component.up_sampler)(
                        curr_row,
                        row_up,
                        row_down,
                        upsampler_scratch_space,
                        dest
                    );
                }
            }
        }
        SampleRatios::H => {
            //assert_eq!(component.raw_coeff.len() * 2, component.upsample_dest.len());
            // Before it was an assert, but numerous and numerous and numerous
            // bug fixes and ad hoc solutions later, I have now just decided  to keep it as a resize
            let dest_len = component.raw_coeff.len().checked_mul(2).ok_or(
                DecodeErrors::FormatStatic("Upsampling destination buffer size overflow")
            )?;
            if component.upsample_dest.len() != dest_len {
                try_resize_preserving(
                    &mut component.upsample_dest,
                    dest_len,
                    0,
                    "Could not allocate upsampling destination buffer"
                )?;
            }

            let raw_coeff = &component.raw_coeff;
            let dest_coeff = &mut component.upsample_dest;

            if has_vertical_sample {
                /*
                There have been images that have the following configurations.

                Component ID:Y    HS:2 VS:2 QT:0
                Component ID:Cb   HS:1 VS:1 QT:1
                Component ID:Cr   HS:1 VS:2 QT:1

                This brings out a nasty case of misaligned sampling factors. Cr will need to save a row because
                of the way we process boundaries but Cb won't since Cr is horizontally sampled while Cb is
                HV sampled with respect to the image sampling factors.

                So during decoding of one MCU, we could only do 7 and not 8 rows, but the SampleRatio::H never had to
                save a single line, since it doesn't suffer from boundary issues.

                Now this takes care of that, saving the last MCU row in case it will be needed.
                We save the previous row before up-sampling this row because the boundary issue is in
                the last MCU row of the previous MCU.

                PS(cae): I can't add the image to the repo as it is nsfw, but can send if required
                */
                let length = component.first_row_upsample_dest.len();
                component
                    .first_row_upsample_dest
                    .copy_from_slice(dest_coeff.rchunks_exact(length).next().unwrap());
            }
            // up-sample each row
            for (single_row, output_stride) in raw_coeff
                .chunks_exact(component.width_stride)
                .zip(dest_coeff.chunks_exact_mut(component.width_stride * 2))
            {
                // upsample using the fn pointer, should only be H, so no need for
                // row up and row down
                (component.up_sampler)(single_row, &[], &[], &mut [], output_stride);
            }
        }
        SampleRatios::Generic(h, v) => {
            let raw_coeff = &component.raw_coeff;
            let dest_coeff = &mut component.upsample_dest;

            if has_vertical_sample {
                let length = component.first_row_upsample_dest.len();
                let start = dest_coeff
                    .len()
                    .checked_sub(length)
                    .ok_or(DecodeErrors::FormatStatic(
                        "Generic upsample destination is too small",
                    ))?;
                component
                    .first_row_upsample_dest
                    .copy_from_slice(&dest_coeff[start..]);
            }

            //let size =  component.width_stride.div_ceil(v);

            // for (single_row, output_stride) in raw_coeff
            //     .chunks_exact(size)
            //     .zip(dest_coeff.chunks_exact_mut(component.width_stride * h))
            // {
            //     (component.up_sampler)(single_row, &[], &[], &mut [], output_stride);
            //
            // }
            for (single_row, output_stride) in raw_coeff
                .chunks_exact(component.width_stride)
                .zip(dest_coeff.chunks_exact_mut(component.width_stride * h * v))
            {
                for row in output_stride.chunks_exact_mut(component.width_stride * h) {
                    (component.up_sampler)(single_row, &[], &[], &mut [], row);
                }
            }
        }
        SampleRatios::None => {}
    }
    Ok(())
}
#[cfg(test)]
mod color_row_tests {
    use alloc::vec;

    use zune_core::options::DecoderOptions;

    use super::*;
    use crate::color_convert::{choose_ycbcr_to_rgb_convert_func, choose_ycbcr_to_rgb_row_func};

    #[cfg(feature = "std")]
    #[test]
    fn configured_row_dispatch_executes_for_eligible_widths() {
        use core::cell::Cell;

        std::thread_local! {
            static SELECTED: Cell<Option<ColorConvertRowPtr>> = const { Cell::new(None) };
            static CALLS: Cell<usize> = const { Cell::new(0) };
        }
        fn observed(y: &[i16], cb: &[i16], cr: &[i16], out: &mut [u8], width: usize) {
            CALLS.with(|count| count.set(count.get() + 1));
            SELECTED.with(|selected| {
                selected.get().unwrap()(y, cb, cr, out, width);
            });
        }
        for width in [1, 15, 16, 17, 31, 32, 33, 64] {
            for format in [
                ColorSpace::RGB,
                ColorSpace::BGR,
                ColorSpace::RGBA,
                ColorSpace::BGRA
            ] {
                for use_simd in [false, true] {
                    let options = DecoderOptions::default().set_use_unsafe(use_simd);
                    let block = choose_ycbcr_to_rgb_convert_func(format, &options).unwrap();
                    // Every format here has a row converter, SIMD or scalar.
                    let row = choose_ycbcr_to_rgb_row_func(format, &options).unwrap();
                    SELECTED.with(|selected| selected.set(Some(row)));
                    CALLS.with(|count| count.set(0));
                    let padded = (width + 15) & !15;
                    let y = vec![171; padded * 3];
                    let cb = vec![31; padded * 3];
                    let cr = vec![225; padded * 3];
                    let planes = [&y[..], &cb[..], &cr[..], &[]];
                    let mut actual = vec![0xa5; width * format.num_components() * 3 + 11];
                    let mut expected = actual.clone();
                    color_convert_ycbcr(
                        &planes,
                        width,
                        padded,
                        format,
                        block,
                        Some(observed),
                        &mut actual
                    );
                    let reference_options = options.set_use_unsafe(false);
                    let reference_block =
                        choose_ycbcr_to_rgb_convert_func(format, &reference_options).unwrap();
                    color_convert_ycbcr(
                        &planes,
                        width,
                        padded,
                        format,
                        reference_block,
                        None,
                        &mut expected
                    );
                    CALLS.with(|count| {
                        assert_eq!(count.get(), if width >= 16 { 3 } else { 0 });
                    });
                    assert_eq!(actual, expected);
                    assert_eq!(&actual[actual.len() - 11..], &[0xa5; 11]);
                }
            }
        }
    }

    #[test]
    fn dispatched_rows_match_scalar_at_width_boundaries() {
        for width in 1..=129 {
            let padded_width = (width + 7) & !7;
            let y = vec![171; padded_width * 3];
            let cb = vec![31; padded_width * 3];
            let cr = vec![225; padded_width * 3];
            let planes = [&y[..], &cb[..], &cr[..], &[]];
            for format in [
                ColorSpace::RGB,
                ColorSpace::BGR,
                ColorSpace::RGBA,
                ColorSpace::BGRA
            ] {
                let mut actual = vec![0xa5; width * format.num_components() * 3 + 11];
                let mut expected = actual.clone();
                for (options, out) in [
                    (DecoderOptions::default(), &mut actual),
                    (
                        DecoderOptions::default().set_use_unsafe(false),
                        &mut expected
                    )
                ] {
                    color_convert_ycbcr(
                        &planes,
                        width,
                        padded_width,
                        format,
                        choose_ycbcr_to_rgb_convert_func(format, &options).unwrap(),
                        choose_ycbcr_to_rgb_row_func(format, &options),
                        out
                    );
                }
                assert_eq!(actual, expected, "width {width}, format {format:?}");
                assert_eq!(&actual[actual.len() - 11..], &[0xa5; 11]);
            }
        }
    }

    #[test]
    fn aligned_rows_do_not_reconvert_the_tail() {
        use core::sync::atomic::{AtomicUsize, Ordering};
        static CALLS: AtomicUsize = AtomicUsize::new(0);
        fn converter(
            _: &[i16; 16], _: &[i16; 16], _: &[i16; 16], out: &mut [u8], offset: &mut usize
        ) {
            CALLS.fetch_add(1, Ordering::Relaxed);
            out[*offset..*offset + 48].fill(42);
            *offset += 48;
        }
        for width in [1, 15, 16, 17, 31, 32, 33, 48, 64] {
            CALLS.store(0, Ordering::Relaxed);
            let padded_width = (width + 15) & !15;
            let samples = vec![128; padded_width];
            let planes = [&samples[..], &samples[..], &samples[..], &[]];
            let mut out = vec![0; width * 3];
            color_convert_ycbcr(
                &planes,
                width,
                padded_width,
                ColorSpace::RGB,
                converter,
                None,
                &mut out
            );
            assert_eq!(CALLS.load(Ordering::Relaxed), width.div_ceil(16));
            assert!(out.iter().all(|&byte| byte == 42));
        }
    }
}
