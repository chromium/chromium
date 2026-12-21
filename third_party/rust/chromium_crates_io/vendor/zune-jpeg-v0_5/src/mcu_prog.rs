/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

//!Routines for progressive decoding

use alloc::format;
use alloc::string::ToString;
use alloc::vec::Vec;
use core::cmp::min;

use zune_core::bytestream::{ZByteReaderTrait, ZReader};
use zune_core::colorspace::ColorSpace;
use zune_core::log::{error, trace, warn};

use crate::alloc_util::try_resize_preserving;
use crate::bitstream::BitStream;
use crate::components::SampleRatios;
use crate::decoder::{JpegDecoder, McuDecodeOutput, ProgressiveFineCheckpoint, MAX_COMPONENTS};
use crate::errors::DecodeErrors;
use crate::headers::parse_sos;
use crate::marker::Marker;
use crate::mcu::DCT_BLOCK;
use crate::misc::{calculate_padded_width, setup_component_params};

const PROGRESSIVE_CHECKPOINT_ROW_INTERVAL: usize = 8;
const SMOOTHING_COEFFICIENTS: [usize; 10] = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24];

fn progressive_input_available<B: BitStream>(stream: &B) -> bool {
    // Refill appends zero bytes for lookahead once reads pass physical EOF.
    // Real bits still buffered ahead of those synthetic bytes belong to this scan.
    usize::from(stream.bits_left()) >= stream.overread_by().saturating_mul(8)
}

fn progressive_input_is_coded<B: BitStream>(stream: &B) -> bool {
    // Sample before restart handling clears padding/corruption flags. Callers
    // keep the publication prefix closed after the first invalid MCU.
    !stream.consumed_past_end() && !stream.consumed_marker_padding() && !stream.has_corrupt_data()
}

/// Libjpeg's progressive block smoothing, applied only to the IDCT workspace.
/// Estimated coefficients must never enter the scan buffers used by refinement
/// or retry. Precision is in zigzag order; quantization is in natural order.
struct ProgressiveSmoothing<'a> {
    blocks:          &'a [i16],
    stride:          usize,
    width:           usize,
    height:          usize,
    vertical_sample: usize,
    imcu_rows:       usize,
    bits:            &'a [i8],
    quantization:    &'a [i32; 64]
}

impl ProgressiveSmoothing<'_> {
    fn apply(&self, x: usize, y: usize, output: &mut [i32; 64]) {
        if x >= self.width || y >= self.height {
            return;
        }
        let change_dc = self.bits[1..10].iter().all(|&bits| bits == -1);
        if !change_dc && self.bits[1..6].iter().all(|&bits| bits == 0) {
            return;
        }

        // Match jdcoefct.c's edge extension, including encoded dummy rows
        // below the final complete iMCU row.
        let imcu_row = y / self.vertical_sample;
        let block_rows = min(
            self.vertical_sample,
            self.height - imcu_row * self.vertical_sample
        );
        let image_row = imcu_row * block_rows + y % self.vertical_sample;
        let image_rows = block_rows * self.imcu_rows;
        let previous = if image_row > 0 { y - 1 } else { y };
        let previous_previous = if image_row > 1 { y - 2 } else { previous };
        let next = if image_row + 1 < image_rows { y + 1 } else { y };
        let next_next = if image_row + 2 < image_rows { y + 2 } else { next };
        let rows = [previous_previous, previous, y, next, next_next];
        let columns = [
            x.saturating_sub(2),
            x.saturating_sub(1),
            x,
            min(x + 1, self.width - 1),
            min(x + 2, self.width - 1)
        ];
        let mut dc = [0; 25];
        for (row_index, row) in rows.into_iter().enumerate() {
            for (column_index, column) in columns.into_iter().enumerate() {
                dc[row_index * 5 + column_index] = i32::from(
                    self.blocks
                        .get((row * self.stride + column) * 64)
                        .copied()
                        .unwrap_or(0)
                );
            }
        }
        let [dc01, dc02, dc03, dc04, dc05, dc06, dc07, dc08, dc09, dc10, dc11, dc12, dc13, dc14, dc15, dc16, dc17, dc18, dc19, dc20, dc21, dc22, dc23, dc24, dc25] =
            dc;

        // The 5x5 estimation kernels are the same as libjpeg's
        // decompress_smooth_data. DC-only scans also interpolate DC and
        // estimate four additional AC coefficients.
        let estimates = if change_dc {
            [
                -2 * dc01 - 6 * dc02 - 8 * dc03 - 6 * dc04 - 2 * dc05 - 6 * dc06
                    + 6 * dc07
                    + 42 * dc08
                    + 6 * dc09
                    - 6 * dc10
                    - 8 * dc11
                    + 42 * dc12
                    + 152 * dc13
                    + 42 * dc14
                    - 8 * dc15
                    - 6 * dc16
                    + 6 * dc17
                    + 42 * dc18
                    + 6 * dc19
                    - 6 * dc20
                    - 2 * dc21
                    - 6 * dc22
                    - 8 * dc23
                    - 6 * dc24
                    - 2 * dc25,
                -dc01 - dc02 + dc04 + dc05 - 3 * dc06 + 13 * dc07 - 13 * dc09 + 3 * dc10 - 3 * dc11
                    + 38 * dc12
                    - 38 * dc14
                    + 3 * dc15
                    - 3 * dc16
                    + 13 * dc17
                    - 13 * dc19
                    + 3 * dc20
                    - dc21
                    - dc22
                    + dc24
                    + dc25,
                -dc01 - 3 * dc02 - 3 * dc03 - 3 * dc04 - dc05 - dc06
                    + 13 * dc07
                    + 38 * dc08
                    + 13 * dc09
                    - dc10
                    + dc16
                    - 13 * dc17
                    - 38 * dc18
                    - 13 * dc19
                    + dc20
                    + dc21
                    + 3 * dc22
                    + 3 * dc23
                    + 3 * dc24
                    + dc25,
                dc03 + 2 * dc07 + 7 * dc08 + 2 * dc09 - 5 * dc12 - 14 * dc13 - 5 * dc14
                    + 2 * dc17
                    + 7 * dc18
                    + 2 * dc19
                    + dc23,
                -dc01 + dc05 + 9 * dc07 - 9 * dc09 - 9 * dc17 + 9 * dc19 + dc21 - dc25,
                2 * dc07 - 5 * dc08 + 2 * dc09 + dc11 + 7 * dc12 - 14 * dc13
                    + 7 * dc14
                    + dc15
                    + 2 * dc17
                    - 5 * dc18
                    + 2 * dc19,
                dc07 - dc09 + 2 * dc12 - 2 * dc14 + dc17 - dc19,
                dc07 - 3 * dc08 + dc09 - dc17 + 3 * dc18 - dc19,
                dc07 - dc09 - 3 * dc12 + 3 * dc14 + dc17 - dc19,
                dc07 + 2 * dc08 + dc09 - dc17 - 2 * dc18 - dc19
            ]
        } else {
            [
                0,
                -7 * dc11 + 50 * dc12 - 50 * dc14 + 7 * dc15,
                -7 * dc03 + 50 * dc08 - 50 * dc18 + 7 * dc23,
                -dc03 + 13 * dc08 - 24 * dc13 + 13 * dc18 - dc23,
                dc10 + dc16 - 10 * dc17 + 10 * dc19 - dc02 - dc20 + dc22 - dc24 + dc04 - dc06
                    + 10 * dc07
                    - 10 * dc09,
                -dc11 + 13 * dc12 - 24 * dc13 + 13 * dc14 - dc15,
                0,
                0,
                0,
                0
            ]
        };
        for (index, &position) in SMOOTHING_COEFFICIENTS.iter().enumerate() {
            if index == 0 {
                if !change_dc {
                    continue;
                }
            } else if self.bits[index] == 0 || output[position] != 0 || (!change_dc && index > 5) {
                continue;
            }
            let quantization = i64::from(self.quantization[position]);
            let numerator = i64::from(self.quantization[0]) * i64::from(estimates[index]);
            let mut prediction = (numerator.abs() + (quantization << 7)) / (quantization << 8);
            if index != 0 && self.bits[index] > 0 {
                prediction = prediction.min((1_i64 << self.bits[index]) - 1);
            }
            if numerator < 0 {
                prediction = -prediction;
            }
            output[position] = i32::from(prediction as i16) * self.quantization[position];
        }
    }
}

impl<T: ZByteReaderTrait> JpegDecoder<T> {
    /// Decode a progressive image
    ///
    /// This routine decodes a progressive image, stopping if it finds any error.
    ///
    /// Completed progressive scans are committed into the decoder-owned
    /// coefficient buffer. When incremental scan preservation is enabled, the
    /// current scan decodes into a scratch copy so EOF or cancellation can
    /// expose the last completed scan without reapplying partially decoded
    /// refinement data on retry.
    #[allow(
        clippy::needless_range_loop,
        clippy::cast_sign_loss,
        clippy::redundant_else,
        clippy::too_many_lines
    )]
    #[inline(never)]
    pub(crate) fn decode_mcu_ycbcr_progressive<B: BitStream>(
        &mut self, output: &mut McuDecodeOutput<'_, '_>
    ) -> Result<(), DecodeErrors> {
        // Move the coefficient buffers out so scan helpers can borrow `self`
        // while receiving the buffers separately.
        let mut block = core::mem::take(&mut self.progressive_mcus_buffer);
        let mut scan_block = core::mem::take(&mut self.progressive_scan_buffer);
        let mut upsampler_scratch = core::mem::take(&mut self.upsampler_scratch);
        let result = self.decode_mcu_ycbcr_progressive_inner::<B>(
            output,
            &mut block,
            &mut scan_block,
            &mut upsampler_scratch
        );
        if matches!(&result, Err(error) if error.is_recoverable_eof() || matches!(error, DecodeErrors::Cancelled))
        {
            self.progressive_scan_buffer = scan_block;
        }
        self.progressive_mcus_buffer = block;
        self.upsampler_scratch = upsampler_scratch;
        result
    }

    #[allow(
        clippy::needless_range_loop,
        clippy::cast_sign_loss,
        clippy::redundant_else,
        clippy::too_many_lines
    )]
    fn decode_mcu_ycbcr_progressive_inner<B: BitStream>(
        &mut self, output: &mut McuDecodeOutput<'_, '_>, block: &mut [Vec<i16>; MAX_COMPONENTS],
        scan_block: &mut [Vec<i16>; MAX_COMPONENTS], upsampler_scratch: &mut Vec<i16>
    ) -> Result<(), DecodeErrors> {
        setup_component_params(self)?;
        let mut mcu_height;
        let mut mcu_width;

        if self.input_colorspace == ColorSpace::Luma && self.is_interleaved {
            warn!("Grayscale image with down-sampled component, resetting component details");
            self.reset_params();
        }

        if self.is_interleaved {
            // this helps us catch component errors.
            self.set_upsampling()?;
        }
        if self.is_interleaved {
            mcu_width = self.mcu_x;
            mcu_height = self.mcu_y;
        } else {
            mcu_width = (self.info.width as usize).div_ceil(8);
            mcu_height = (self.info.height as usize).div_ceil(8);
        }
        if self.is_interleaved
            && self.input_colorspace.num_components() > 1
            && self.options.jpeg_get_out_colorspace().num_components() == 1
            && (self.info.sample_ratio == SampleRatios::V
                || self.info.sample_ratio == SampleRatios::HV)
        {
            // For a specific set of images, e.g interleaved,
            // when converting from YcbCr to grayscale, we need to
            // take into account mcu height since the MCU decoding needs to take
            // it into account for padding purposes and the post processor
            // parses two rows per mcu width.
            //
            // set coeff to be 2 to ensure that we increment two rows
            // for every mcu processed also
            mcu_height *= self.v_max;
            mcu_height /= self.h_max;
            self.coeff = 2;
        }

        mcu_width *= 64;

        if self.progressive_scan_checkpoint().is_none() {
            self.progressive_completed_scans = 0;
            self.progressive_eoi_seen = false;
            self.progressive_dc_complete.fill(false);
            self.progressive_last_good_row = 0;
            self.progressive_smoothing_first_scan = true;
            for component in &mut self.components {
                component.progressive_bits.fill(-1);
                component.progressive_previous_bits.fill(-1);
                component.progressive_dc_seen = false;
            }
        }
        for (i, comp) in self.components.iter().enumerate() {
            let len = mcu_width * comp.vertical_sample * comp.horizontal_sample * mcu_height;
            if block[i].len() != len {
                block[i].clear();
                block[i].resize(len, 0);
            } else if self.progressive_completed_scans == 0 {
                block[i].fill(0);
            }
        }

        let mut stream = B::new_progressive(self.succ_low, self.spec_start, self.spec_end);
        stream.set_strict(self.options.strict_mode());

        let preserve_progressive_scans = self.mcu_checkpoints_enabled;

        if !self.decode_progressive_scan(
            &mut stream,
            block,
            scan_block,
            output,
            preserve_progressive_scans,
            upsampler_scratch
        )? {
            return self.finish_progressive_decoding(block, output, upsampler_scratch);
        }
        if self.progressive_completed_scans > self.options.jpeg_get_max_scans() {
            return Err(DecodeErrors::Format(format!(
                "Too many scans, exceeded limit of {}",
                self.options.jpeg_get_max_scans()
            )));
        }

        let mut marker = match get_marker(&mut self.stream, &mut stream) {
            Ok(marker) => marker,
            Err(e) => {
                return self.handle_progressive_inter_scan_error(
                    e,
                    block,
                    output,
                    preserve_progressive_scans,
                    upsampler_scratch
                )
            }
        };

        // If marker is EOI, we are done; otherwise continue scanning.
        'eoi: while marker != Marker::EOI {
            match marker {
                Marker::SOS => {
                    self.check_cancelled()?;
                    let prev_spec_start = self.spec_start;
                    let prev_spec_end = self.spec_end;
                    if let Err(e) = parse_sos(self) {
                        return self.handle_progressive_inter_scan_error(
                            e,
                            block,
                            output,
                            preserve_progressive_scans,
                            upsampler_scratch
                        );
                    }
                    self.reassemble_extended_xmp();

                    stream.update_progressive_params(
                        self.succ_high,
                        self.succ_low,
                        self.spec_start,
                        self.spec_end
                    );
                    match self.decode_progressive_scan(
                        &mut stream,
                        block,
                        scan_block,
                        output,
                        preserve_progressive_scans,
                        upsampler_scratch
                    ) {
                        Ok(true) => {}
                        Ok(false) => break 'eoi,
                        Err(err) => {
                            if preserve_progressive_scans {
                                self.spec_start = prev_spec_start;
                                self.spec_end = prev_spec_end;
                            }
                            return Err(err);
                        }
                    }

                    if self.progressive_completed_scans > self.options.jpeg_get_max_scans() {
                        return Err(DecodeErrors::Format(format!(
                            "Too many scans, exceeded limit of {}",
                            self.options.jpeg_get_max_scans()
                        )));
                    }

                    match get_marker(&mut self.stream, &mut stream) {
                        Ok(marker_n) => {
                            marker = marker_n;
                            stream.reset();
                            B::reset_arith_tables(&mut self.entropy_tables);
                            continue 'eoi;
                        }
                        Err(e) => {
                            return self.handle_progressive_inter_scan_error(
                                e,
                                block,
                                output,
                                preserve_progressive_scans,
                                upsampler_scratch
                            )
                        }
                    }
                }
                Marker::RST(_n) => {
                    self.handle_rst(&mut stream)?;
                }
                _ => {
                    if let Err(e) = self.parse_marker_inner(marker) {
                        return self.handle_progressive_inter_scan_error(
                            e,
                            block,
                            output,
                            preserve_progressive_scans,
                            upsampler_scratch
                        );
                    }
                }
            }

            match get_marker(&mut self.stream, &mut stream) {
                Ok(marker_n) => {
                    marker = marker_n;
                }
                Err(e) => {
                    return self.handle_progressive_inter_scan_error(
                        e,
                        block,
                        output,
                        preserve_progressive_scans,
                        upsampler_scratch
                    )
                }
            }
        }

        self.progressive_eoi_seen |= marker == Marker::EOI;
        self.reassemble_extended_xmp();
        self.finish_progressive_decoding(block, output, upsampler_scratch)
    }

    fn decode_progressive_scan<B: BitStream>(
        &mut self, stream: &mut B, block: &mut [Vec<i16>; MAX_COMPONENTS],
        scan_block: &mut [Vec<i16>; MAX_COMPONENTS], output: &mut McuDecodeOutput<'_, '_>,
        use_scratch_coefficients: bool, upsampler_scratch: &mut Vec<i16>
    ) -> Result<bool, DecodeErrors> {
        self.latch_quantization_tables()?;
        self.progressive_scan_last_good_row = 0;
        let dc_seen_before = self.capture_progressive_dc_seen();
        let input_rows_before = self.progressive_input_rows;
        self.progressive_input_rows = 0;
        if !use_scratch_coefficients {
            // The default first decode attempt takes this path and updates the
            // existing progressive buffers directly without cloning them.
            let result = self.decode_progressive_scan_direct(stream, block, output.is_raw());
            if result.is_err() {
                self.restore_progressive_dc_seen(dc_seen_before);
            }
            return result;
        }

        // Incremental preservation was explicitly enabled for the first attempt,
        // or this decoder is being retried. Clone only the components touched by
        // the current scan so EOF or cancellation can discard partial updates.
        let fine_resume = self.progressive_fine_resume::<B>();
        if fine_resume.is_none() {
            self.checkpoint_progressive_scan(self.progressive_completed_scans)?;
        }
        let mut touched_components = [false; MAX_COMPONENTS];
        for scan_index in 0..usize::from(self.num_scans) {
            let component = self.z_order[scan_index];
            if component < MAX_COMPONENTS {
                touched_components[component] = true;
            }
        }

        for idx in 0..MAX_COMPONENTS {
            if !touched_components[idx] {
                scan_block[idx].clear();
                continue;
            }

            if fine_resume.is_none() {
                scan_block[idx].clear();
                scan_block[idx].extend_from_slice(&block[idx]);
            } else if scan_block[idx].len() != block[idx].len() {
                return Err(DecodeErrors::FormatStatic(
                    "Progressive resume scratch buffer has invalid length"
                ));
            }
        }

        let result = self.parse_entropy_coded_data(
            stream,
            scan_block,
            fine_resume.as_ref(),
            output.is_raw()
        );
        let accepted_dc_seen = self.capture_progressive_dc_seen();
        // DC presence commits and rolls back with the coefficient buffers.
        self.restore_progressive_dc_seen(dc_seen_before);

        if let Err(e) = result {
            if matches!(e, DecodeErrors::Cancelled) {
                self.progressive_input_rows = input_rows_before;
                return Err(e);
            }
            if e.is_recoverable_eof() && self.scan_eof_is_error() {
                self.progressive_input_rows = input_rows_before;
                if fine_resume.is_some() {
                    self.invalidate_progressive_fine_checkpoint();
                }
                self.finish_progressive_partial(block, output, upsampler_scratch)?;
                return Err(e);
            }
            if self.stream.eof()? && self.scan_eof_is_error() {
                self.progressive_input_rows = input_rows_before;
                if fine_resume.is_some() {
                    self.invalidate_progressive_fine_checkpoint();
                }
                self.finish_progressive_partial(block, output, upsampler_scratch)?;
                return Err(DecodeErrors::ExhaustedData);
            }
            if self.options.strict_mode() {
                self.progressive_input_rows = input_rows_before;
                return Err(e);
            }
            error!("{e}");
            // Match the direct path's best-effort non-strict output by keeping
            // partial coefficients, including lenient non-incremental EOF.
            for idx in 0..MAX_COMPONENTS {
                if touched_components[idx] {
                    core::mem::swap(&mut block[idx], &mut scan_block[idx]);
                }
            }
            if fine_resume.is_some() {
                self.invalidate_progressive_fine_checkpoint();
            }
            self.invalidate_progressive_scan_checkpoint();
            self.restore_progressive_dc_seen(accepted_dc_seen);
            self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
            self.accept_progressive_precision();
            return Ok(false);
        }
        if stream.overread_by() > 0 {
            if self.scan_eof_is_error() {
                self.progressive_input_rows = input_rows_before;
                if fine_resume.is_some() {
                    self.invalidate_progressive_fine_checkpoint();
                }
                self.finish_progressive_partial(block, output, upsampler_scratch)?;
                return Err(DecodeErrors::ExhaustedData);
            }
            error!("{}", DecodeErrors::ExhaustedData);
            for idx in 0..MAX_COMPONENTS {
                if touched_components[idx] {
                    core::mem::swap(&mut block[idx], &mut scan_block[idx]);
                }
            }
            if fine_resume.is_some() {
                self.invalidate_progressive_fine_checkpoint();
            }
            self.invalidate_progressive_scan_checkpoint();
            self.restore_progressive_dc_seen(accepted_dc_seen);
            self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
            self.accept_progressive_precision();
            return Ok(false);
        }

        for idx in 0..MAX_COMPONENTS {
            if touched_components[idx] {
                core::mem::swap(&mut block[idx], &mut scan_block[idx]);
            }
        }
        self.progressive_completed_scans += 1;
        self.restore_progressive_dc_seen(accepted_dc_seen);
        self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
        self.accept_progressive_precision();
        self.invalidate_progressive_scan_checkpoint();
        Ok(true)
    }

    fn decode_progressive_scan_direct<B: BitStream>(
        &mut self, stream: &mut B, block: &mut [Vec<i16>; MAX_COMPONENTS], require_real_dc: bool
    ) -> Result<bool, DecodeErrors> {
        let result = self.parse_entropy_coded_data(stream, block, None, require_real_dc);

        if let Err(e) = result {
            if matches!(e, DecodeErrors::Cancelled) {
                self.discard_progressive_partial();
                return Err(e);
            }
            if e.is_recoverable_eof() && self.scan_eof_is_error() {
                self.discard_progressive_partial();
                return Err(e);
            }
            if self.stream.eof()? && self.scan_eof_is_error() {
                self.discard_progressive_partial();
                return Err(DecodeErrors::ExhaustedData);
            }
            if self.options.strict_mode() {
                return Err(e);
            }
            error!("{e}");
            self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
            self.accept_progressive_precision();
            return Ok(false);
        }
        if stream.overread_by() > 0 {
            if self.scan_eof_is_error() {
                self.discard_progressive_partial();
                return Err(DecodeErrors::ExhaustedData);
            }
            error!("{}", DecodeErrors::ExhaustedData);
            self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
            self.accept_progressive_precision();
            return Ok(false);
        }

        self.progressive_completed_scans += 1;
        self.progressive_eoi_seen |= matches!(*stream.marker(), Some(Marker::EOI));
        self.accept_progressive_precision();
        Ok(true)
    }

    pub(crate) fn capture_progressive_dc_seen(&self) -> [bool; MAX_COMPONENTS] {
        core::array::from_fn(|index| {
            self.components
                .get(index)
                .is_some_and(|component| component.progressive_dc_seen)
        })
    }

    fn restore_progressive_dc_seen(&mut self, seen: [bool; MAX_COMPONENTS]) {
        for (component, seen) in self.components.iter_mut().zip(seen) {
            component.progressive_dc_seen = seen;
        }
    }

    fn accept_progressive_precision(&mut self) {
        self.progressive_last_good_row = self.progressive_scan_last_good_row;
        let first_scan = self
            .components
            .iter()
            .all(|component| component.progressive_bits.iter().all(|&bits| bits == -1));
        self.progressive_smoothing_first_scan = first_scan;
        for &index in &self.z_order[..usize::from(self.num_scans)] {
            if self.spec_start == 0 && self.succ_high == 0 {
                self.progressive_dc_complete[index] |= self.progressive_input_rows == self.mcu_y;
            }
            let component = &mut self.components[index];
            if first_scan {
                component.progressive_previous_bits.fill(0);
            } else {
                component
                    .progressive_previous_bits
                    .copy_from_slice(&component.progressive_bits[..10]);
            }
            if let Some(bits) = component
                .progressive_bits
                .get_mut(usize::from(self.spec_start)..=usize::from(self.spec_end))
            {
                bits.fill(self.succ_low as i8);
            }
        }
    }

    fn handle_progressive_inter_scan_error(
        &mut self, error: DecodeErrors, block: &[Vec<i16>; MAX_COMPONENTS],
        output: &mut McuDecodeOutput<'_, '_>, preserve_completed_scans: bool,
        upsampler_scratch: &mut Vec<i16>
    ) -> Result<(), DecodeErrors> {
        if matches!(error, DecodeErrors::Cancelled) {
            return Err(error);
        }
        if error.is_recoverable_eof() && self.scan_eof_is_error() {
            if preserve_completed_scans {
                self.finish_progressive_partial(block, output, upsampler_scratch)?;
            } else {
                self.discard_progressive_partial();
            }
            return Err(error);
        }
        if self.options.strict_mode() {
            return Err(error);
        }
        error!("{error}");
        self.reassemble_extended_xmp();
        self.finish_progressive_decoding(block, output, upsampler_scratch)
    }

    fn discard_progressive_partial(&mut self) {
        self.invalidate_progressive_scan_checkpoint();
        self.progressive_completed_scans = 0;
        self.progressive_displayed_scans = 0;
        self.progressive_render_incomplete = false;
        self.progressive_eoi_seen = false;
        self.progressive_input_rows = 0;
        self.progressive_dc_complete.fill(false);
        self.pixels_decoded = 0;
    }

    fn finish_progressive_partial(
        &mut self, block: &[Vec<i16>; MAX_COMPONENTS], output: &mut McuDecodeOutput<'_, '_>,
        upsampler_scratch: &mut Vec<i16>
    ) -> Result<(), DecodeErrors> {
        if self.progressive_completed_scans == 0 {
            self.pixels_decoded = 0;
            self.progressive_displayed_scans = 0;
            return Ok(());
        }

        if self.progressive_displayed_scans != self.progressive_completed_scans {
            self.finish_progressive_decoding(block, output, upsampler_scratch)?;
            self.progressive_displayed_scans = self.progressive_completed_scans;
        }
        self.pixels_decoded = 0;
        Ok(())
    }

    /// Reset progressive parameters
    fn reset_prog_params<B: BitStream>(&mut self, stream: &mut B) {
        stream.reset();
        B::reset_arith_tables(&mut self.entropy_tables);
        self.components.iter_mut().for_each(|x| {
            x.dc_pred = 0;
            x.dc_diff = 0;
        });

        // Also reset JPEG restart intervals
        self.todo = if self.restart_interval != 0 { self.restart_interval } else { usize::MAX };
    }

    #[inline]
    fn progressive_fine_checkpoints_enabled<B: BitStream>(&self) -> bool {
        self.mcu_checkpoints_enabled
            && B::supports_mcu_checkpoint()
            && self.spec_start == 0
            && self.spec_end == 0
            && self.succ_high == 0
    }

    fn progressive_fine_resume<B: BitStream>(&self) -> Option<ProgressiveFineCheckpoint> {
        if self.progressive_fine_checkpoints_enabled::<B>() {
            self.progressive_fine_checkpoint().cloned()
        } else {
            None
        }
    }

    fn checkpoint_progressive_dc_first_row<B: BitStream>(
        &mut self, stream: &B, next_mcu_row: usize
    ) -> Result<(), DecodeErrors> {
        if next_mcu_row % PROGRESSIVE_CHECKPOINT_ROW_INTERVAL == 0
            && self.progressive_fine_checkpoints_enabled::<B>()
            && stream.overread_by() == 0
            && !stream.consumed_marker_padding()
        {
            self.checkpoint_progressive_fine_scan(next_mcu_row, 0, stream.snapshot_state())?;
        }
        Ok(())
    }

    /// Parse a progressive scan's entropy-coded data into `buffer`.
    ///
    /// Unsafe progressive scans always start at MCU `(0, 0)`. First DC scans
    /// may resume from a saved MCU boundary because they assign coefficients
    /// once instead of read-modify-writing refinement data.
    #[allow(clippy::too_many_lines, clippy::cast_sign_loss)]
    fn parse_entropy_coded_data<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS],
        fine_resume: Option<&ProgressiveFineCheckpoint>, require_real_dc: bool
    ) -> Result<(), DecodeErrors> {
        self.reset_prog_params(stream);
        if let Some(checkpoint) = fine_resume {
            stream.restore_snapshot(checkpoint.bitstream_state);
            self.todo = checkpoint.todo;
            for (i, comp) in self.components.iter_mut().enumerate().take(MAX_COMPONENTS) {
                let (dc_pred, dc_diff) = checkpoint.dc_predictions[i];
                comp.dc_pred = dc_pred;
                comp.dc_diff = dc_diff;
                comp.progressive_dc_seen = checkpoint.dc_seen[i];
            }
        }

        if usize::from(self.num_scans) > self.input_colorspace.num_components() {
            return Err(DecodeErrors::Format(format!(
                "Number of scans {} cannot be greater than number of components, {}",
                self.num_scans,
                self.input_colorspace.num_components()
            )));
        }

        if self.num_scans == 1 {
            // Safety checks
            if self.spec_end != 0 && self.spec_start == 0 {
                return Err(DecodeErrors::FormatStatic(
                    "Can't merge DC and AC corrupt jpeg"
                ));
            }

            let k = self.z_order[0];
            if k >= self.components.len() {
                return Err(DecodeErrors::Format(format!(
                    "Cannot find component {k}, corrupt image"
                )));
            }

            // Dispatch depending on type
            if self.spec_start == 0 {
                if self.succ_high == 0 {
                    let resume_position =
                        fine_resume.map(|checkpoint| (checkpoint.mcu_row, checkpoint.mcu_col));
                    self.parse_dc_first_non_interleaved(
                        stream,
                        buffer,
                        k,
                        resume_position,
                        require_real_dc
                    )?;
                } else {
                    self.parse_dc_refine_non_interleaved(stream, buffer, k)?;
                }
            } else if self.succ_high == 0 {
                self.parse_ac_first_non_interleaved(stream, buffer, k)?;
            } else {
                self.parse_ac_refine_non_interleaved(stream, buffer, k)?;
            }
        } else {
            if self.spec_end != 0 {
                return Err(DecodeErrors::HuffmanDecode(
                    "Can't merge dc and AC corrupt jpeg".to_string()
                ));
            }

            // Verify components and tables for interleaved scans
            for k in 0..self.num_scans {
                let n = self.z_order[k as usize];
                if n >= self.components.len() {
                    return Err(DecodeErrors::Format(format!(
                        "Cannot find component {n}, corrupt image"
                    )));
                }
                let component = &mut self.components[n];
                let _ = B::get_dc_table(&mut self.entropy_tables, component.dc_huff_table)?;
            }

            if self.succ_high == 0 {
                let resume_position =
                    fine_resume.map(|checkpoint| (checkpoint.mcu_row, checkpoint.mcu_col));
                self.parse_dc_first_interleaved(stream, buffer, resume_position, require_real_dc)?;
            } else {
                self.parse_dc_refine_interleaved(stream, buffer)?;
            }
        }
        Ok(())
    }

    #[inline(always)]
    fn get_non_interleaved_dimensions(&self, k: usize) -> (usize, usize) {
        let component = &self.components[k];
        let mcu_width =
            (self.info.width as usize * component.horizontal_sample).div_ceil(self.h_max * 8);
        let mcu_height =
            (self.info.height as usize * component.vertical_sample).div_ceil(self.v_max * 8);
        (mcu_width, mcu_height)
    }

    fn set_progressive_input_row(&mut self, component: usize, row: usize, height: usize) {
        self.progressive_input_rows = if row == height {
            self.mcu_y
        } else {
            row / self.components[component].vertical_sample
        };
    }

    fn parse_dc_first_non_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS], k: usize,
        resume_position: Option<(usize, usize)>, require_real_dc: bool
    ) -> Result<(), DecodeErrors> {
        let (mcu_width, mcu_height) = self.get_non_interleaved_dimensions(k);
        // Only tables 0 to 3 exist. Strict mode looks the selector up as written, so a
        // higher one is an error; otherwise it wraps and the scan is still decoded.
        let dc_pos = if self.options.strict_mode() {
            self.components[k].dc_huff_table
        } else {
            self.components[k].dc_huff_table % MAX_COMPONENTS
        };
        let width_stride = self.components[k].width_stride / 8;
        let (resume_row, resume_col) = resume_position.unwrap_or((0, 0));
        let mut publication_valid = progressive_input_is_coded(stream);
        self.set_progressive_input_row(
            k,
            if publication_valid { resume_row } else { 0 },
            mcu_height
        );

        let mut cancel = self.cancel_debounced(mcu_width);
        for i in resume_row..mcu_height {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i / self.components[k].vertical_sample;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            let start_col = if i == resume_row { resume_col } else { 0 };
            for j in start_col..mcu_width {
                // Like libjpeg's insufficient_data path, leave subsequent DC
                // blocks untouched rather than decoding synthetic lookahead.
                if !progressive_input_available(stream) {
                    return Ok(());
                }
                let start = 64 * (j + i * width_stride);
                let dc_pred_opt: Option<&mut i16> = buffer[k].get_mut(start);

                if let Some(dc_pred) = dc_pred_opt {
                    self.decode_progressive_dc_first(stream, dc_pred, k, dc_pos, require_real_dc)?;

                    publication_valid &= progressive_input_is_coded(stream);
                    self.todo -= 1;
                    self.handle_rst_main(stream)?;
                }
            }
            if publication_valid {
                self.set_progressive_input_row(k, i + 1, mcu_height);
                self.checkpoint_progressive_dc_first_row::<B>(stream, i + 1)?;
            }
        }
        Ok(())
    }

    fn parse_dc_refine_non_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS], k: usize
    ) -> Result<(), DecodeErrors> {
        let (mcu_width, mcu_height) = self.get_non_interleaved_dimensions(k);
        let width_stride = self.components[k].width_stride / 8;
        let component_buffer = &mut buffer[k];
        let mut publication_valid = progressive_input_is_coded(stream);

        let mut cancel = self.cancel_debounced(mcu_width);
        for i in 0..mcu_height {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i / self.components[k].vertical_sample;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            for j in 0..mcu_width {
                let start = 64 * (j + i * width_stride);
                let dc_pred_id: Option<&mut i16> = component_buffer.get_mut(start);

                if let Some(dc_pred) = dc_pred_id {
                    stream.decode_prog_dc_refine(&mut self.stream, dc_pred)?;
                    publication_valid &= progressive_input_is_coded(stream);
                    self.todo -= 1;
                    self.handle_rst_main(stream)?;
                }
            }
            if publication_valid {
                self.set_progressive_input_row(k, i + 1, mcu_height);
            }
        }
        Ok(())
    }

    fn parse_ac_first_non_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS], k: usize
    ) -> Result<(), DecodeErrors> {
        let (mcu_width, mcu_height) = self.get_non_interleaved_dimensions(k);
        let ac_pos = self.components[k].ac_huff_table;
        let component_buffer_data = &mut buffer[k];
        let mut publication_valid = progressive_input_is_coded(stream);

        let mut cancel = self.cancel_debounced(mcu_width);
        for i in 0..mcu_height {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i / self.components[k].vertical_sample;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            for j in 0..mcu_width {
                if *stream.eob_run() > 0 {
                    // handle EOB runs here.
                    *stream.eob_run() -= 1;
                } else {
                    let start = 64 * (j + i * (self.components[k].width_stride / 8));

                    let data: &mut [i16; 64] = component_buffer_data
                        .get_mut(start..start + 64)
                        .ok_or(DecodeErrors::FormatStatic("Slice to Small"))?
                        .try_into()
                        .unwrap();

                    let ac_table = B::get_ac_table(&mut self.entropy_tables, ac_pos)?;
                    if !stream.decode_mcu_ac_first(&mut self.stream, ac_table, data)? {
                        // Arithmetic bad-code termination is scan-wide, matching
                        // libjpeg's no-op handling for the remaining MCUs.
                        return Ok(());
                    }
                }

                publication_valid &= progressive_input_is_coded(stream);
                self.todo -= 1;
                self.handle_rst_main(stream)?;
            }
            if publication_valid {
                self.set_progressive_input_row(k, i + 1, mcu_height);
            }
        }
        Ok(())
    }

    fn parse_ac_refine_non_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS], k: usize
    ) -> Result<(), DecodeErrors> {
        let (mcu_width, mcu_height) = self.get_non_interleaved_dimensions(k);
        let ac_pos = self.components[k].ac_huff_table;
        let component_buffer_data = &mut buffer[k];
        let width_stride = self.components[k].width_stride / 8;
        let mut publication_valid = progressive_input_is_coded(stream);

        let mut cancel = self.cancel_debounced(mcu_width);
        for i in 0..mcu_height {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i / self.components[k].vertical_sample;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            for j in 0..mcu_width {
                let start = 64 * (j + i * width_stride);
                let data: &mut [i16; 64] = component_buffer_data
                    .get_mut(start..start + 64)
                    .ok_or(DecodeErrors::FormatStatic("Slice to Small"))?
                    .try_into()
                    .unwrap();

                let ac_table = B::get_ac_table(&mut self.entropy_tables, ac_pos)?;
                stream.decode_mcu_ac_refine(&mut self.stream, ac_table, data)?;

                publication_valid &= progressive_input_is_coded(stream);
                self.todo -= 1;
                self.handle_rst_main(stream)?;
            }
            if publication_valid {
                self.set_progressive_input_row(k, i + 1, mcu_height);
            }
        }
        Ok(())
    }

    fn parse_dc_first_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS],
        resume_position: Option<(usize, usize)>, require_real_dc: bool
    ) -> Result<(), DecodeErrors> {
        let mut cancel = self.cancel_debounced(self.mcu_x);
        let (resume_row, resume_col) = resume_position.unwrap_or((0, 0));
        let mut publication_valid = progressive_input_is_coded(stream);
        self.progressive_input_rows = if publication_valid { resume_row } else { 0 };
        for i in resume_row..self.mcu_y {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            let start_col = if i == resume_row { resume_col } else { 0 };
            for j in start_col..self.mcu_x {
                for k in 0..self.num_scans {
                    let n = self.z_order[k as usize];
                    let component = &self.components[n];
                    let (horizontal, vertical, stride, dc_pos) = (
                        component.horizontal_sample,
                        component.vertical_sample,
                        component.width_stride,
                        component.dc_huff_table
                    );
                    for v_samp in 0..vertical {
                        for h_samp in 0..horizontal {
                            let x2 = j * horizontal + h_samp;
                            let y2 = i * vertical + v_samp;
                            let position = 64 * (x2 + y2 * stride / 8);

                            let Some(data) = buffer[n].get_mut(position) else {
                                return Err(DecodeErrors::FormatStatic("Invalid image"));
                            };

                            self.decode_progressive_dc_first(
                                stream,
                                data,
                                n,
                                dc_pos,
                                require_real_dc
                            )?;
                        }
                    }
                }
                publication_valid &= progressive_input_is_coded(stream);
                self.todo -= 1;
                self.handle_rst_main(stream)?;
            }
            if publication_valid {
                self.progressive_input_rows = i + 1;
                self.checkpoint_progressive_dc_first_row::<B>(stream, i + 1)?;
            }
        }
        Ok(())
    }

    fn decode_progressive_dc_first<B: BitStream>(
        &mut self, stream: &mut B, value: &mut i16, index: usize, dc_pos: usize,
        require_real_dc: bool
    ) -> Result<(), DecodeErrors> {
        let dc_table = B::get_dc_table(&mut self.entropy_tables, dc_pos)?;
        let component = &mut self.components[index];
        let (mut prediction, mut difference) = (component.dc_pred, component.dc_diff);
        let mut decoded = *value;
        stream.decode_prog_dc_first(
            &mut self.stream,
            dc_table,
            &mut decoded,
            &mut prediction,
            &mut difference,
            !require_real_dc
        )?;
        let seen = !stream.consumed_past_end() && !stream.consumed_marker_padding();
        if require_real_dc && !seen {
            return Err(DecodeErrors::ExhaustedData);
        }
        *value = decoded;
        component.dc_pred = prediction;
        component.dc_diff = difference;
        component.progressive_dc_seen |= seen;
        Ok(())
    }

    fn parse_dc_refine_interleaved<B: BitStream>(
        &mut self, stream: &mut B, buffer: &mut [Vec<i16>; MAX_COMPONENTS]
    ) -> Result<(), DecodeErrors> {
        let mut cancel = self.cancel_debounced(self.mcu_x);
        let mut publication_valid = progressive_input_is_coded(stream);
        for i in 0..self.mcu_y {
            if progressive_input_available(stream) {
                self.progressive_scan_last_good_row = i;
            }
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            for j in 0..self.mcu_x {
                for k in 0..self.num_scans {
                    let n = self.z_order[k as usize];
                    let component = &self.components[n];

                    for v_samp in 0..component.vertical_sample {
                        for h_samp in 0..component.horizontal_sample {
                            let x2 = j * component.horizontal_sample + h_samp;
                            let y2 = i * component.vertical_sample + v_samp;
                            let position = 64 * (x2 + y2 * component.width_stride / 8);

                            let Some(data) = buffer[n].get_mut(position) else {
                                return Err(DecodeErrors::FormatStatic("Invalid image"));
                            };

                            stream.decode_prog_dc_refine(&mut self.stream, data)?;
                        }
                    }
                }
                publication_valid &= progressive_input_is_coded(stream);
                self.todo -= 1;

                // Progressive does not record per-RST checkpoints —
                // refine scans do read-modify-write on `buffer` and
                // mid-scan resume would re-apply partial deltas. On
                // EOF the decoder falls back to scan-start replay.
                self.handle_rst_main(stream)?;
            }
            if publication_valid {
                self.progressive_input_rows = i + 1;
            }
        }
        Ok(())
    }

    /// Handle an RST marker mid-scan, if one is due. Used by the progressive
    /// scan decoder, which does not record per-RST checkpoints and therefore
    /// does not need to know whether a marker was actually consumed.
    ///
    /// The baseline decoder, which does checkpoint, calls
    /// [`Self::handle_rst_main_with_status`] instead.
    #[allow(clippy::used_underscore_binding)]
    pub(crate) fn handle_rst_main<B: BitStream>(
        &mut self, stream: &mut B
    ) -> Result<(), DecodeErrors> {
        self.handle_rst_main_inner(stream).map(|_| ())
    }

    fn handle_rst_main_inner<B: BitStream>(
        &mut self, stream: &mut B
    ) -> Result<bool, DecodeErrors> {
        if self.todo == 0 {
            stream.refill(&mut self.stream)?;
        }

        let mut handled_restart = false;

        if self.todo == 0
            && self.restart_interval != 0
            && stream.marker().is_none()
            && !*stream.seen_eoi()
        {
            // if no marker and we are to reset RST, look for the marker, this matches
            // libjpeg-turbo behaviour and allows us to decode images in
            // https://github.com/etemesi254/zune-image/issues/261
            let _start = self.stream.position()?;
            // skip bytes until we find marker
            let marker = get_marker(&mut self.stream, stream);

            // In some images, the RST marker on the last section may not be available
            // as it is maybe stopped by an EOI marker, see in the case of https://github.com/etemesi254/zune-image/issues/292
            // what happened was that we would go looking for the RST marker exhausting all the data
            // in the image and this would return an error, so for now
            // translate it to a warning, but return the image decoded up
            // until that point
            match marker {
                Ok(marker) => {
                    let _end = self.stream.position()?;
                    handled_restart = matches!(marker, Marker::RST(_));
                    stream.latch_marker(marker);
                    // NB some warnings may be false positives.
                    warn!(
                        "{} Extraneous bytes before marker {:?}",
                        _end - _start,
                        marker
                    );
                }
                Err(ref e) if e.is_recoverable_eof() => {
                    return Err(DecodeErrors::ExhaustedData);
                }
                Err(_) => {
                    warn!("RST marker was not found, where expected, image may be garbled");
                }
            }
        }
        if self.todo == 0 {
            // Lookahead skipped above (marker was already latched by the
            // bitstream refill); inspect the latched marker so the RST
            // status reflects what `handle_rst` is about to consume.
            handled_restart |= matches!(stream.marker(), Some(Marker::RST(_)));
            self.handle_rst(stream)?;
        }
        Ok(handled_restart)
    }

    /// Variant of [`Self::handle_rst_main`] used by the baseline scan decoder
    /// to detect whether the consumed marker was actually an RST. Returns
    /// `true` when `todo` had wrapped to 0 *and* a real RST marker was found
    /// at the entropy-segment boundary, signalling a safe place to take a
    /// resumability checkpoint. Returns `false` otherwise.
    ///
    /// Only baseline calls this; progressive uses the lighter
    /// [`Self::handle_rst_main`] above so its per-MCU codegen stays
    /// bit-identical to the pre-PR shape.
    ///
    /// Equivalent to the pre-refactor logic that inspected the latched
    /// marker slot *after* `handle_rst_main` returned: RST consumption
    /// empties that slot, so "slot is `None` or RST after" matches
    /// "latched marker was RST before" in every reachable state. The
    /// `restart_interval == 0` branch never sets `todo = 0` (the scan loop
    /// uses `0x7fff_ffff` as the sentinel), so the one corner case where
    /// the two formulations could disagree — `todo == 0`, no marker, no
    /// interval — is unreachable.
    pub(crate) fn handle_rst_main_with_status<B: BitStream>(
        &mut self, stream: &mut B
    ) -> Result<bool, DecodeErrors> {
        let was_due = self.todo == 0;
        let handled_restart = self.handle_rst_main_inner(stream)?;
        Ok(was_due && handled_restart)
    }
    pub(crate) fn progressive_smoothing_enabled(&self) -> bool {
        self.components.iter().all(|component| {
            component.progressive_bits[0] >= 0
                && SMOOTHING_COEFFICIENTS
                    .iter()
                    .all(|&index| component.quantization_table[index] != 0)
        }) && self.components.iter().any(|component| {
            component.progressive_bits[1..10]
                .iter()
                .any(|&bits| bits != 0)
        })
    }

    #[allow(clippy::too_many_lines)]
    #[allow(clippy::needless_range_loop, clippy::cast_sign_loss)]
    fn finish_progressive_decoding(
        &mut self, block: &[Vec<i16>; MAX_COMPONENTS], output: &mut McuDecodeOutput<'_, '_>,
        upsampler_scratch_space: &mut Vec<i16>
    ) -> Result<(), DecodeErrors> {
        // Raw output must not publish never-seen channels as neutral ones,
        // even at final EOF. Preserve the packed decoder's legacy best-effort
        // handling of malformed progressive scans.
        if output.is_raw()
            && self
                .components
                .iter()
                .any(|component| !component.progressive_dc_seen)
        {
            return Err(DecodeErrors::ExhaustedData);
        }
        // Rendering replaces the caller's output row by row. Until every row
        // succeeds, the buffer may contain a mix of preview generations and
        // must not be advertised as a displayable progressive frame.
        self.progressive_displayed_scans = 0;
        self.progressive_render_incomplete = true;
        // This function is complicated because we need to replicate
        // the function in mcu.rs
        //
        // The advantage is that we do very little allocation and very lot
        // channel reusing.
        // The trick is to notice that we repeat the same procedure per MCU
        // width.
        //
        // So we can set it up that we only allocate temporary storage large enough
        // to store a single mcu width, then reuse it per invocation.
        //
        // This is advantageous to us.
        //
        // Remember we need to have the whole MCU buffer so we store 3 unprocessed
        // channels in memory, and then we allocate the whole output buffer in memory, both of
        // which are huge.
        //
        //

        let mcu_height = if self.is_interleaved {
            self.mcu_y
        } else {
            // For non-interleaved images( (1*1) subsampling)
            // number of MCU's are the widths (+7 to account for paddings) divided by 8.
            self.info.height.div_ceil(8) as usize
        };

        // Size of our output image(width*height)
        let is_hv = usize::from(self.is_interleaved);
        let upsampler_scratch_size = is_hv
            .checked_mul(
                self.components
                    .iter()
                    .map(|x| x.width_stride)
                    .max()
                    .unwrap_or(0)
            )
            .and_then(|len| len.checked_mul(8))
            .ok_or(DecodeErrors::FormatStatic(
                "Upsampler scratch buffer size overflow"
            ))?;
        let width = usize::from(self.info.width);
        let padded_width = calculate_padded_width(width, self.info.sample_ratio);

        try_resize_preserving(
            upsampler_scratch_space,
            upsampler_scratch_size,
            0,
            "Could not allocate upsampler scratch buffer"
        )?;
        let mut tmp = [0_i32; DCT_BLOCK];

        let raw_mode = output.is_raw();
        let smoothing_enabled = self.progressive_smoothing_enabled();

        for (pos, comp) in self.components.iter_mut().enumerate() {
            // Allocate only needed components.
            //
            // For special colorspaces i.e YCCK and CMYK, just allocate all of the needed
            // components.
            //
            // Raw output needs every component regardless of output colorspace.
            if raw_mode
                || min(
                    self.options.jpeg_get_out_colorspace().num_components() - 1,
                    pos
                ) == pos
                || self.input_colorspace == ColorSpace::YCCK
                || self.input_colorspace == ColorSpace::CMYK
            {
                // allocate enough space to hold a whole MCU width
                // this means we should take into account sampling ratios
                // `*8` is because each MCU spans 8 widths.
                let len = comp
                    .width_stride
                    .checked_mul(comp.vertical_sample)
                    .and_then(|len| len.checked_mul(8))
                    .ok_or(DecodeErrors::FormatStatic(
                        "MCU raw coefficient buffer size overflow"
                    ))?;

                comp.needed = true;
                if comp.raw_coeff.len() != len {
                    try_resize_preserving(
                        &mut comp.raw_coeff,
                        len,
                        0,
                        "Could not allocate MCU raw coefficient buffer"
                    )?;
                }
            } else {
                comp.needed = false;
            }
        }

        let mut pixels_written = 0;
        let stripe_start = output.requested_output_stripe().unwrap_or(0);
        let stripe_end = if output.requested_output_stripe().is_some() {
            core::cmp::min(stripe_start + 1, mcu_height)
        } else {
            mcu_height
        };

        // dequantize, idct and color convert.
        let mut cancel = self.cancel_debounced(self.mcu_x);
        for i in stripe_start..stripe_end {
            if cancel.is_cancelled() {
                return Err(DecodeErrors::Cancelled);
            }
            'component: for (position, component) in &mut self.components.iter_mut().enumerate() {
                if !component.needed {
                    continue 'component;
                }
                let qt_table = &component.quantization_table;
                let smoothing = smoothing_enabled.then(|| ProgressiveSmoothing {
                    blocks:          &block[position],
                    stride:          component.width_stride / 8,
                    width:           (width * component.horizontal_sample).div_ceil(self.h_max * 8),
                    height:          (usize::from(self.info.height) * component.vertical_sample)
                        .div_ceil(self.v_max * 8),
                    vertical_sample: component.vertical_sample,
                    imcu_rows:       mcu_height,
                    bits:            if i > self.progressive_last_good_row {
                        if self.progressive_smoothing_first_scan {
                            &[-1; 10]
                        } else {
                            &component.progressive_previous_bits
                        }
                    } else {
                        &component.progressive_bits[..10]
                    },
                    quantization:    qt_table
                });

                // step is the number of pixels this iteration wil be handling
                // Given by the number of mcu's height and the length of the component block
                // Since the component block contains the whole channel as raw pixels
                // we this evenly divides the pixels into MCU blocks
                //
                // For interleaved images, this gives us the exact pixels comprising a whole MCU
                // block
                //
                // Not `block.len() / mcu_height`: for grayscale output of a vertically sampled
                // image (`self.coeff = 2`) the buffers are sized for twice as many MCU rows as
                // there are stripes, which would double the step and read the wrong rows.
                let step = component.width_stride * component.vertical_sample * 8;
                // where we will be reading our pixels from.
                let start = i * step;

                let slice = block[position]
                    .get(start..start + step)
                    .ok_or(DecodeErrors::FormatStatic("Component buffer too small"))?;

                let temp_channel = &mut component.raw_coeff;

                // The next logical step is to iterate width wise.
                // To figure out how many pixels we iterate by we use effective pixels
                // Given to us by component.x
                // iterate per effective pixels.
                let mcu_x = component.width_stride / 8;

                // iterate per every vertical sample.
                for k in 0..component.vertical_sample {
                    for j in 0..mcu_x {
                        // after writing a single stride, we need to skip 8 rows.
                        // This does the row calculation
                        let width_stride = k * 8 * component.width_stride;
                        let start = j * 64 + width_stride;

                        // See https://github.com/etemesi254/zune-image/issues/262 sample 3.
                        let Some(qt_slice) = slice.get(start..start + 64) else {
                            return Err(DecodeErrors::FormatStatic(
                                "Invalid slice , would panic, invalid image"
                            ));
                        };
                        // dequantize
                        for ((x, out), qt_val) in
                            qt_slice.iter().zip(tmp.iter_mut()).zip(qt_table.iter())
                        {
                            *out = i32::from(*x) * qt_val;
                        }
                        if let Some(smoothing) = &smoothing {
                            smoothing.apply(j, i * component.vertical_sample + k, &mut tmp);
                        }
                        if let McuDecodeOutput::Scaled(scaled) = output {
                            scaled.write_block(
                                position, j, i * component.vertical_sample + k, &tmp,
                            )?;
                            continue;
                        }
                        // determine where to write.
                        let sl = &mut temp_channel[component.idct_pos..];

                        component.idct_pos += 8;
                        // tmp now contains a dequantized block so idct it
                        (self.idct_func)(&mut tmp, sl, component.width_stride);
                    }
                    // after every write of 8, skip 7 since idct write stride wise 8 times.
                    //
                    // Remember each MCU is 8x8 block, so each idct will write 8 strides into
                    // sl
                    //
                    // and component.idct_pos is one stride long
                    component.idct_pos += 7 * component.width_stride;
                }
                component.idct_pos = 0;
            }

            // process that width up until it's impossible
            match output {
                McuDecodeOutput::Scaled(_) => {},
                McuDecodeOutput::Pixels(pixels) => self.post_process(
                    pixels,
                    width * self.options.jpeg_get_out_colorspace().num_components(),
                    i,
                    mcu_height,
                    width,
                    padded_width,
                    &mut pixels_written,
                    upsampler_scratch_space
                )?,
                McuDecodeOutput::RawPlanes(raw_planes) => {
                    self.copy_raw_planes_for_mcu_stripe(i, raw_planes)?;
                }
                McuDecodeOutput::Scanlines(scanlines) => {
                    let mut stripe_written = 0;
                    self.post_process(
                        scanlines.pixels,
                        scanlines.stride,
                        i,
                        mcu_height,
                        width,
                        padded_width,
                        &mut stripe_written,
                        upsampler_scratch_space
                    )?;
                    scanlines.rows_written = stripe_written / scanlines.stride;
                }
            }
        }

        output.mark_source_complete();

        trace!("Finished decoding image");

        self.progressive_render_incomplete = false;

        return Ok(());
    }

    pub(crate) fn render_buffered_progressive_stripe(
        &mut self, output: &mut McuDecodeOutput<'_, '_>
    ) -> Result<(), DecodeErrors> {
        let block = core::mem::take(&mut self.progressive_mcus_buffer);
        let mut upsampler_scratch = core::mem::take(&mut self.upsampler_scratch);
        let result = self.finish_progressive_decoding(&block, output, &mut upsampler_scratch);
        self.progressive_mcus_buffer = block;
        self.upsampler_scratch = upsampler_scratch;
        result
    }

    pub(crate) fn reset_params(&mut self) {
        /*
        Apparently, grayscale images which can be down sampled exists, which is weird in the sense
        that it has one component Y, which is not usually down sampled.

        This means some calculations will be wrong, so for that we explicitly reset params
        for such occurrences, warn and reset the image info to appear as if it were
        a non-sampled image to ensure decoding works
        */
        self.h_max = 1;
        self.v_max = 1;
        self.mcu_width = 8;
        self.mcu_height = 8;
        self.info.sample_ratio = SampleRatios::None;
        self.is_interleaved = false;
        self.components[0].vertical_sample = 1;
        self.components[0].width_stride = (self.info.width as usize).div_ceil(8) * 8;
        self.components[0].horizontal_sample = 1;
    }
}

///Get a marker from the bit-stream.
///
/// This reads until it gets a marker or end of file is encountered
pub fn get_marker<T, B: BitStream>(
    reader: &mut ZReader<T>, stream: &mut B
) -> Result<Marker, DecodeErrors>
where
    T: ZByteReaderTrait
{
    get_marker_with_discarded(reader, stream).map(|(marker, _)| marker)
}

pub(crate) fn get_marker_with_discarded<T, B: BitStream>(
    reader: &mut ZReader<T>, stream: &mut B
) -> Result<(Marker, usize), DecodeErrors>
where
    T: ZByteReaderTrait
{
    if let Some(marker) = stream.marker().take() {
        return Ok((marker, 0));
    }

    let mut discarded = 0;
    while !reader.eof()? {
        let marker = reader.read_u8_err()?;

        if marker == 255 {
            let mut r = reader.read_u8_err()?;
            let mut prefix_bytes = 1;
            // 0xFF 0XFF(some images may be like that)
            while r == 0xFF {
                prefix_bytes += 1;
                r = reader.read_u8_err()?;
            }

            if r != 0 {
                return Marker::from_u8(r)
                    .map(|marker| (marker, discarded))
                    .ok_or_else(|| DecodeErrors::Format(format!("Unknown marker 0xFF{r:X}")));
            }
            discarded += prefix_bytes + 1;
        } else {
            discarded += 1;
        }
    }
    return Err(DecodeErrors::ExhaustedData);
}

#[cfg(test)]
mod tests {
    #[cfg(feature = "std")]
    use alloc::rc::Rc;
    #[cfg(feature = "std")]
    use alloc::sync::Arc;
    #[cfg(feature = "std")]
    use core::cell::{Cell, RefCell};
    #[cfg(feature = "std")]
    use core::sync::atomic::{AtomicUsize, Ordering};
    #[cfg(feature = "std")]
    use std::io::{self, BufRead, Read, Seek, SeekFrom};

    use zune_core::bytestream::ZCursor;
    use zune_core::options::DecoderOptions;

    use super::ProgressiveSmoothing;
    use crate::JpegDecoder;

    const DC_ONLY_SMOOTHING_HASH: u64 = 0xa007_fba6_4972_7faa;

    #[cfg(feature = "std")]
    struct GrowingInput {
        data:           Vec<u8>,
        visible:        Rc<Cell<usize>>,
        position:       usize,
        read_position:  Arc<AtomicUsize>,
        absolute_seeks: Rc<RefCell<Vec<usize>>>
    }

    #[cfg(feature = "std")]
    impl GrowingInput {
        fn new(data: Vec<u8>, visible: Rc<Cell<usize>>) -> Self {
            Self {
                data,
                visible,
                position: 0,
                read_position: Arc::new(AtomicUsize::new(0)),
                absolute_seeks: Rc::new(RefCell::new(Vec::new()))
            }
        }
    }

    #[cfg(feature = "std")]
    impl Read for GrowingInput {
        fn read(&mut self, destination: &mut [u8]) -> io::Result<usize> {
            let source = self.fill_buf()?;
            let len = source.len().min(destination.len());
            destination[..len].copy_from_slice(&source[..len]);
            self.consume(len);
            Ok(len)
        }
    }

    #[cfg(feature = "std")]
    impl BufRead for GrowingInput {
        fn fill_buf(&mut self) -> io::Result<&[u8]> {
            let end = self.visible.get().min(self.data.len());
            Ok(&self.data[self.position.min(end)..end])
        }

        fn consume(&mut self, count: usize) {
            self.position += count;
            self.read_position.store(self.position, Ordering::Relaxed);
        }
    }

    #[cfg(feature = "std")]
    impl Seek for GrowingInput {
        fn seek(&mut self, from: SeekFrom) -> io::Result<u64> {
            let (base, offset) = match from {
                SeekFrom::Start(position) => (
                    i64::try_from(position)
                        .map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?,
                    0
                ),
                SeekFrom::End(offset) => (
                    i64::try_from(self.visible.get())
                        .map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?,
                    offset
                ),
                SeekFrom::Current(offset) => (
                    i64::try_from(self.position)
                        .map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?,
                    offset
                )
            };
            let position = base
                .checked_add(offset)
                .ok_or_else(|| io::Error::from(io::ErrorKind::InvalidInput))?;
            self.position = usize::try_from(position)
                .map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?;
            self.read_position.store(self.position, Ordering::Relaxed);
            if matches!(from, SeekFrom::Start(_)) {
                self.absolute_seeks.borrow_mut().push(self.position);
            }
            Ok(self.position as u64)
        }
    }

    fn smoothing_jpeg(complete_ac: bool) -> Vec<u8> {
        let mut data = vec![0xFF, 0xD8, 0xFF, 0xDB, 0, 67, 0];
        data.extend_from_slice(&[1; 64]);
        data.extend_from_slice(&[
            0xFF, 0xC2, 0, 11, 8, 0, 19, 0, 22, 1, 1, 0x11, 0, 0xFF, 0xC4, 0, 30, 0
        ]);
        data.extend_from_slice(&[0, 0, 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
        data.extend(0..11);
        data.extend_from_slice(&[
            0xFF, 0xDA, 0, 8, 1, 1, 0, 0, 0, 0,
            // DC coefficients: -512, -256, 0, -256, 0, 256, 0, 256, 512.
            167, 254, 96, 19, 0, 151, 252, 192, 38, 1, 47, 249, 128, 76, 3
        ]);
        if complete_ac {
            data.extend_from_slice(&[0xFF, 0xC4, 0, 20, 0x10]);
            data.extend_from_slice(&[1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
            data.extend_from_slice(&[0xFF, 0xDA, 0, 8, 1, 1, 0, 1, 63, 0, 0, 0x7F, 0xFF, 0xD9]);
        }
        data
    }

    fn noninterleaved_dc_jpeg(channels: u8, truncated_scan: bool, eoi: bool) -> Vec<u8> {
        let mut data = vec![0xFF, 0xD8, 0xFF, 0xDB, 0, 67, 0];
        data.extend_from_slice(&[1; 64]);
        data.extend_from_slice(&[
            0xFF, 0xC2, 0, 17, 8, 0, 8, 0, 8, 3, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0, 0xFF, 0xC4, 0,
            20, 0
        ]);
        data.extend_from_slice(&[1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8]);
        for component in 1..=channels {
            data.extend_from_slice(&[0xFF, 0xDA, 0, 8, 1, component, 0, 0, 0, 0, 0x40]);
            if component != channels || !truncated_scan {
                data.push(0x7F);
            }
        }
        if eoi {
            data.extend_from_slice(&[0xFF, 0xD9]);
        }
        data
    }

    #[test]
    fn progressive_raw_rejects_empty_or_incomplete_component_dc() {
        for bytes in 0..=1 {
            for eoi in [false, true] {
                let mut data = noninterleaved_dc_jpeg(3, false, false);
                let last_sos = data
                    .windows(2)
                    .rposition(|marker| marker == [0xFF, 0xDA])
                    .unwrap();
                data.truncate(last_sos + 10 + bytes); // Single-component SOS, then entropy.
                if eoi {
                    data.extend_from_slice(&[0xFF, 0xD9]);
                }
                for api in 0..3 {
                    for retry in [false, true] {
                        let options = DecoderOptions::default().set_strict_mode(false);
                        let mut decoder =
                            JpegDecoder::new_with_options(ZCursor::new(&data), options);
                        decoder.decode_headers().unwrap();
                        let mut raw = decoder.raw_output();
                        let mut planes = [[0xA5; 64]; 3];
                        if retry {
                            let [y, u, v] = &mut planes;
                            let suspended = match api {
                                0 => raw.decode_next_imcu_row(&mut [y, u, v], &[8; 3]).map(
                                    |status| {
                                        matches!(status, crate::RawImcuRowStatus::NeedMoreInput)
                                    }
                                ),
                                1 => raw.decode_into_planes(&mut [y, u, v]).map(|_| false),
                                _ => raw
                                    .decode_into_planes_strided(&mut [y, u, v], &[8; 3])
                                    .map(|_| false)
                            };
                            assert!(
                                matches!(suspended, Ok(true))
                                    || matches!(suspended, Err(ref error) if error.is_recoverable_eof())
                            );
                            assert_eq!(planes, [[0xA5; 64]; 3]);
                        }
                        raw.set_input_complete();
                        let [y, u, v] = &mut planes;
                        let result = match api {
                            0 => raw
                                .decode_next_imcu_row(&mut [y, u, v], &[8; 3])
                                .map(|_| ()),
                            1 => raw.decode_into_planes(&mut [y, u, v]),
                            _ => raw.decode_into_planes_strided(&mut [y, u, v], &[8; 3])
                        };
                        assert!(
                            result.unwrap_err().is_recoverable_eof(),
                            "bytes={bytes}, eoi={eoi}, api={api}, retry={retry}"
                        );
                        assert_eq!(planes, [[0xA5; 64]; 3]);
                    }
                }
            }
        }
    }

    fn assert_final_raw_replay(strided: bool) {
        let data = smoothing_jpeg(false);
        let options = DecoderOptions::default().set_strict_mode(false);
        let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
        decoder.decode_headers().unwrap();
        let mut raw = decoder.raw_output();
        let layout = raw.layout().unwrap();
        let count = raw.num_components().unwrap();
        let strides: Vec<_> = layout[..count].iter().map(|plane| plane.stride).collect();
        let mut buffers: Vec<_> = layout[..count]
            .iter()
            .map(|plane| vec![0xA5; plane.byte_size])
            .collect();
        raw.set_input_complete();
        {
            let mut planes: Vec<_> = buffers.iter_mut().map(Vec::as_mut_slice).collect();
            if strided {
                raw.decode_into_planes_strided(&mut planes, &strides)
                    .unwrap();
            } else {
                raw.decode_into_planes(&mut planes).unwrap();
            }
        }
        let expected = buffers.clone();
        raw.set_input_complete();
        let mut short = [0xA5; 1];
        assert!(if strided {
            raw.decode_into_planes_strided(&mut [&mut short], &strides)
        } else {
            raw.decode_into_planes(&mut [&mut short])
        }
        .is_err());
        assert_eq!(short, [0xA5; 1]);

        for reassert in [false, true] {
            buffers.iter_mut().for_each(|plane| plane.fill(0xA5));
            if reassert {
                raw.set_input_complete();
            }
            let result = {
                let mut planes: Vec<_> = buffers.iter_mut().map(Vec::as_mut_slice).collect();
                if strided {
                    raw.decode_into_planes_strided(&mut planes, &strides)
                } else {
                    raw.decode_into_planes(&mut planes)
                }
            };
            assert!(
                result.is_ok(),
                "same-session final replay failed: {result:?}"
            );
            assert_eq!(buffers, expected);
        }
        drop(raw);
        buffers.iter_mut().for_each(|plane| plane.fill(0xA5));
        let mut raw = decoder.raw_output();
        let mut planes: Vec<_> = buffers.iter_mut().map(Vec::as_mut_slice).collect();
        assert!(raw
            .decode_into_planes(&mut planes)
            .unwrap_err()
            .is_recoverable_eof());
        assert!(buffers
            .iter()
            .all(|plane| plane.iter().all(|&sample| sample == 0xA5)));
    }

    #[test]
    fn final_raw_input_survives_plain_replay() {
        assert_final_raw_replay(false);
    }

    #[test]
    fn final_raw_input_survives_strided_replay() {
        assert_final_raw_replay(true);
    }

    #[test]
    fn progressive_raw_rejects_partial_interleaved_dc() {
        use crate::RawImcuRowStatus;

        for bytes in 0..=4 {
            for eoi in [false, true] {
                let mut data = noninterleaved_dc_jpeg(3, false, false);
                let sos = data.windows(2).position(|m| m == [0xFF, 0xDA]).unwrap();
                data.truncate(sos);
                data.extend_from_slice(&[0xFF, 0xDA, 0, 12, 3, 1, 0, 2, 0, 3, 0, 0, 0, 0]);
                data.extend_from_slice(&[0x40, 0x20, 0x10, 0x1F][..bytes]);
                if eoi {
                    data.extend_from_slice(&[0xFF, 0xD9]);
                }
                let mut decoder = JpegDecoder::new_with_options(
                    ZCursor::new(&data),
                    DecoderOptions::default().set_strict_mode(false)
                );
                decoder.decode_headers().unwrap();
                let mut raw = decoder.raw_output();
                raw.set_input_complete();
                let mut planes = [[0xA5; 64]; 3];
                let [y, u, v] = &mut planes;
                let result = raw.decode_next_imcu_row(&mut [y, u, v], &[8; 3]);
                if bytes == 4 {
                    assert!(matches!(result, Ok(RawImcuRowStatus::RowReady { .. })));
                    assert_eq!(planes, [[144; 64]; 3]);
                } else {
                    assert!(
                        result.unwrap_err().is_recoverable_eof(),
                        "bytes={bytes}, eoi={eoi}"
                    );
                    assert_eq!(planes, [[0xA5; 64]; 3]);
                }
            }
        }
    }

    #[test]
    fn progressive_raw_accepts_real_zero_dc() {
        for eoi in [false, true] {
            let mut data = noninterleaved_dc_jpeg(3, false, false);
            let dht = data.windows(2).position(|m| m == [0xFF, 0xC4]).unwrap();
            data[dht + 21] = 0; // DC symbol follows the table selector and sixteen counts.
            let sos = data.windows(2).position(|m| m == [0xFF, 0xDA]).unwrap();
            data.truncate(sos);
            for component in 1..=3 {
                data.extend_from_slice(&[0xFF, 0xDA, 0, 8, 1, component, 0, 0, 0, 0, 0x7F]);
            }
            if eoi {
                data.extend_from_slice(&[0xFF, 0xD9]);
            }
            let mut decoder = JpegDecoder::new_with_options(
                ZCursor::new(&data),
                DecoderOptions::default().set_strict_mode(false)
            );
            decoder.decode_headers().unwrap();
            let mut raw = decoder.raw_output();
            raw.set_input_complete();
            let mut planes = [[0xA5; 64]; 3];
            let [y, u, v] = &mut planes;
            raw.decode_into_planes(&mut [y, u, v]).unwrap();
            assert_eq!(planes, [[128; 64]; 3]);
        }
    }

    #[test]
    fn final_raw_partial_dc_keeps_only_real_coefficients() {
        let mut data = noninterleaved_dc_jpeg(3, false, false);
        let sof = data.windows(2).position(|m| m == [0xFF, 0xC2]).unwrap();
        data[sof + 8] = 16; // SOF width low byte: two blocks per row.
        let sos = data.windows(2).position(|m| m == [0xFF, 0xDA]).unwrap();
        data.truncate(sos);
        for component in 1..=3 {
            data.extend_from_slice(&[0xFF, 0xDA, 0, 8, 1, component, 0, 0, 0, 0]);
            let bytes = if component == 3 { 2 } else { 3 };
            data.extend_from_slice(&[0x40, 0x20, 0x3F][..bytes]);
        }
        let mut decoder = JpegDecoder::new_with_options(
            ZCursor::new(&data),
            DecoderOptions::default().set_strict_mode(false)
        );
        decoder.decode_headers().unwrap();
        let mut planes = [[0xA5; 21 * 8]; 3];
        {
            let mut raw = decoder.raw_output();
            raw.set_input_complete();
            let [y, u, v] = &mut planes;
            raw.decode_into_planes_strided(&mut [y, u, v], &[21; 3])
                .unwrap();
        }
        // libjpeg-turbo afad69da, JDCT_ISLOW + block smoothing, using a
        // complete DC-only control with coefficients [128,256], [128,256], [128,0].
        for (plane, expected) in planes.iter().zip([
            0x1c5b_fa61_a2d4_7385,
            0x1c5b_fa61_a2d4_7385,
            0x0715_bc2b_821e_5d7d
        ]) {
            assert_eq!(logical_plane_hash(plane, 21, 16), expected);
            assert!(plane.chunks_exact(21).all(|row| row[16..] == [0xA5; 5]));
        }
        assert!(decoder
            .components
            .iter()
            .all(|component| component.progressive_dc_seen));
        assert_eq!(decoder.progressive_mcus_buffer[2][0], 128);
        assert_eq!(decoder.progressive_mcus_buffer[2][64], 0);
    }

    #[test]
    fn progressive_raw_dc_presence_rolls_back_at_recoverable_eof() {
        let data = smoothing_jpeg(false);
        let mut decoder = JpegDecoder::new_with_options(
            ZCursor::new(&data),
            DecoderOptions::default().set_strict_mode(false)
        );
        decoder.decode_headers().unwrap();
        let layout = decoder.raw_output().layout().unwrap();
        let mut plane = vec![0xA5; layout[0].byte_size];
        {
            let mut raw = decoder.raw_output();
            assert!(raw
                .decode_into_planes(&mut [&mut plane])
                .unwrap_err()
                .is_recoverable_eof());
        }
        assert!(!decoder.components[0].progressive_dc_seen);
        assert!(plane.iter().all(|&sample| sample == 0xA5));
        {
            let mut raw = decoder.raw_output();
            raw.set_input_complete();
            raw.decode_into_planes(&mut [&mut plane]).unwrap();
        }
        assert!(decoder.components[0].progressive_dc_seen);
        let logical_end = layout[0].stride * layout[0].height;
        assert_eq!(
            plane_hash(&plane[..logical_end], layout[0].stride),
            DC_ONLY_SMOOTHING_HASH
        );
        assert!(plane[..logical_end]
            .chunks_exact(layout[0].stride)
            .all(|row| row[22..].iter().all(|&sample| sample == 0xA5)));
        assert!(plane[logical_end..].iter().all(|&sample| sample == 0xA5));
    }

    #[test]
    #[cfg(feature = "std")]
    fn progressive_raw_dc_presence_rolls_back_on_cancellation() {
        use crate::errors::DecodeErrors;
        use crate::NeverCancel;

        let data = smoothing_jpeg(false);
        let sos = data.windows(2).position(|m| m == [0xFF, 0xDA]).unwrap();
        // Three four-bit DC codes plus 10, 9, 9 residual bits form the first row.
        let first_row_end = sos + 10 + (3_usize * 4 + 10 + 9 + 9).div_ceil(8);
        let visible = Rc::new(Cell::new(data.len()));
        let input = GrowingInput::new(data, visible);
        let read_position = Arc::clone(&input.read_position);
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.decode_headers().unwrap();
        decoder.set_cancel(move || read_position.load(Ordering::Relaxed) >= first_row_end);
        decoder.set_cancel_interval(1);
        let layout = decoder.raw_output().layout().unwrap();
        let mut plane = vec![0xA5; layout[0].byte_size];
        let result = {
            let mut raw = decoder.raw_output();
            raw.set_input_complete();
            raw.decode_into_planes(&mut [&mut plane])
        };
        assert!(matches!(result, Err(DecodeErrors::Cancelled)));
        assert!(!decoder.progressive_render_incomplete);
        assert!(decoder.progressive_mcus_buffer[0]
            .iter()
            .chain(&decoder.progressive_scan_buffer[0])
            .any(|&value| value != 0));
        assert!(!decoder.components[0].progressive_dc_seen);
        assert!(plane.iter().all(|&sample| sample == 0xA5));
        decoder.set_cancel(NeverCancel);
        let mut raw = decoder.raw_output();
        raw.set_input_complete();
        raw.decode_into_planes(&mut [&mut plane]).unwrap();
        let logical_end = layout[0].stride * layout[0].height;
        assert_eq!(
            plane_hash(&plane[..logical_end], layout[0].stride),
            DC_ONLY_SMOOTHING_HASH
        );
        assert!(plane[..logical_end]
            .chunks_exact(layout[0].stride)
            .all(|row| row[22..].iter().all(|&sample| sample == 0xA5)));
        assert!(plane[logical_end..].iter().all(|&sample| sample == 0xA5));
    }

    #[test]
    #[cfg(feature = "std")]
    fn progressive_dc_presence_restores_before_raw_checkpoint_decode() {
        use crate::bitstream::{BitStream, BitStreamHuffman};
        use crate::errors::DecodeErrors;

        let data =
            include_bytes!("../../../test-images/jpeg/down_sampled_grayscale_prog.jpg").to_vec();
        let scans: Vec<_> = data
            .windows(2)
            .enumerate()
            .filter_map(|(offset, marker)| (marker == [0xFF, 0xDA]).then_some(offset))
            .collect();
        let dc_start = scans[0] + 10;
        let visible = Rc::new(Cell::new(dc_start + (scans[1] - dc_start) / 2));
        let input = GrowingInput::new(data, visible);
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.set_incremental_mode(true);
        decoder.decode_headers().unwrap();
        let mut output = vec![0xA5; decoder.output_buffer_size().unwrap()];
        assert!(decoder
            .decode_into(&mut output)
            .unwrap_err()
            .is_recoverable_eof());
        assert!(output.iter().all(|&sample| sample == 0xA5));
        let mut checkpoint = decoder.progressive_fine_checkpoint().unwrap().clone();
        assert!(checkpoint.mcu_row >= super::PROGRESSIVE_CHECKPOINT_ROW_INTERVAL);
        assert!(checkpoint.dc_seen[0]);
        assert!(!decoder.components[0].progressive_dc_seen);
        let mut coefficients = core::mem::take(&mut decoder.progressive_scan_buffer);
        let expected = coefficients.clone();
        decoder.set_cancel(|| true);
        // No new DC is decoded: acceptance must be restored from the checkpoint.
        for seen in [false, true] {
            checkpoint.dc_seen[0] = seen;
            decoder.components[0].progressive_dc_seen = !seen;
            let mut stream = BitStreamHuffman::new_progressive(
                decoder.succ_low,
                decoder.spec_start,
                decoder.spec_end
            );
            assert!(matches!(
                decoder.parse_entropy_coded_data(
                    &mut stream,
                    &mut coefficients,
                    Some(&checkpoint),
                    true,
                ),
                Err(DecodeErrors::Cancelled)
            ));
            assert_eq!(decoder.components[0].progressive_dc_seen, seen);
            assert_eq!(coefficients, expected);
        }
    }

    #[test]
    #[cfg(feature = "std")]
    fn progressive_raw_replay_crosses_fine_checkpoint_row_boundary() {
        let data =
            include_bytes!("../../../test-images/jpeg/down_sampled_grayscale_prog.jpg").to_vec();
        let scans: Vec<_> = data
            .windows(2)
            .enumerate()
            .filter_map(|(offset, marker)| (marker == [0xFF, 0xDA]).then_some(offset))
            .collect();
        let dc_start = scans[0] + 10;
        let len = data.len();
        let visible = Rc::new(Cell::new(dc_start + (scans[1] - dc_start) / 2));
        let input = GrowingInput::new(data, Rc::clone(&visible));
        let seeks = Rc::clone(&input.absolute_seeks);
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.decode_headers().unwrap();
        let layout = decoder.raw_output().layout().unwrap()[0];
        assert!(layout.height > super::PROGRESSIVE_CHECKPOINT_ROW_INTERVAL * 8);
        let stride = layout.width + 5;
        let mut plane = vec![0xA5; stride * layout.height];
        {
            let mut raw = decoder.raw_output();
            assert!(raw
                .decode_into_planes_strided(&mut [&mut plane], &[stride])
                .unwrap_err()
                .is_recoverable_eof());
        }
        assert!(plane.iter().all(|&sample| sample == 0xA5));
        assert!(
            decoder.progressive_scan_last_good_row >= super::PROGRESSIVE_CHECKPOINT_ROW_INTERVAL
        );
        assert!(decoder.progressive_fine_checkpoint().is_none());
        seeks.borrow_mut().clear();
        visible.set(len);
        decoder
            .raw_output()
            .decode_into_planes_strided(&mut [&mut plane], &[stride])
            .unwrap();
        assert!(seeks
            .borrow()
            .first()
            .is_some_and(|&position| position <= dc_start));
        // libjpeg-turbo afad69da JDCT_ISLOW full grayscale output.
        assert_eq!(
            logical_plane_hash(&plane, stride, layout.width),
            0x633d_0d94_ada7_20ca
        );
        assert!(plane
            .chunks_exact(stride)
            .all(|row| row[layout.width..] == [0xA5; 5]));
    }

    #[test]
    fn progressive_raw_output_requires_every_dc_component() {
        use crate::RawImcuRowStatus;

        // A final source can end mid first DC scan, or after a complete Y-only
        // scan. Neither may publish absent Cb/Cr planes through raw output.
        for (truncated_scan, eoi) in [(true, false), (false, false), (false, true)] {
            let data = noninterleaved_dc_jpeg(1, truncated_scan, eoi);
            let options = DecoderOptions::default().set_strict_mode(false);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            decoder.decode_headers().unwrap();
            let mut raw = decoder.raw_output();
            let mut planes = [[0xA5; 64]; 3];
            let [y, u, v] = &mut planes;
            assert_eq!(
                raw.decode_next_imcu_row(&mut [y, u, v], &[8; 3]).unwrap(),
                RawImcuRowStatus::NeedMoreInput,
            );
            raw.set_input_complete();
            let [y, u, v] = &mut planes;
            assert!(raw
                .decode_next_imcu_row(&mut [y, u, v], &[8; 3])
                .unwrap_err()
                .is_recoverable_eof());
            assert_eq!(planes, [[0xA5; 64]; 3]);
        }

        for (truncated_scan, eoi) in [(false, true), (false, false)] {
            let data = noninterleaved_dc_jpeg(3, truncated_scan, eoi);
            let mut decoder = JpegDecoder::new_with_options(
                ZCursor::new(&data),
                DecoderOptions::default().set_strict_mode(false)
            );
            decoder.decode_headers().unwrap();
            let mut raw = decoder.raw_output();
            raw.set_input_complete();
            let mut planes = [[0xA5; 64]; 3];
            let [y, u, v] = &mut planes;
            assert!(matches!(
                raw.decode_next_imcu_row(&mut [y, u, v], &[8; 3]).unwrap(),
                RawImcuRowStatus::RowReady {
                    rows_written: [8, 8, 8, 0]
                },
            ));
            assert_eq!(planes, [[144; 64]; 3]);
            assert_eq!(
                raw.decode_next_imcu_row(&mut [&mut [], &mut [], &mut []], &[8; 3])
                    .unwrap(),
                RawImcuRowStatus::Complete,
            );
        }
    }

    #[test]
    fn packed_progressive_dc_eof_preserves_suspension_frontier() {
        use zune_core::colorspace::ColorSpace;

        for (truncated, eoi) in [(false, true), (false, false), (true, false)] {
            let data = noninterleaved_dc_jpeg(3, truncated, eoi);
            let options = DecoderOptions::default()
                .set_strict_mode(false)
                .jpeg_set_out_colorspace(ColorSpace::RGB);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            let pixels = decoder.decode().unwrap();
            assert_eq!(
                decoder.buffered_output_rows(),
                Some(if eoi { 8 } else { 0 })
            );
            assert_eq!(decoder.progressive_mcus_buffer[0][0], 128);
            assert_eq!(decoder.progressive_mcus_buffer[1][0], 128);
            assert_eq!(
                decoder.progressive_mcus_buffer[2][0],
                if eoi { 128 } else { 0 }
            );
            let expected = if eoi { [166, 127, 172] } else { [144, 138, 172] };
            assert!(pixels.chunks_exact(3).all(|pixel| pixel == expected));
        }
    }

    #[test]
    fn buffered_progressive_publication_requires_every_dc_component() {
        for (truncated, eoi) in [(false, true), (false, false), (true, false)] {
            let data = noninterleaved_dc_jpeg(1, truncated, eoi);
            let options = DecoderOptions::default().set_strict_mode(false);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            assert_eq!(decoder.decode().unwrap().len(), 8 * 8 * 3);
            assert_eq!(decoder.buffered_output_rows(), Some(0));
        }
    }

    fn publication_scan_jpeg(
        components: u8, spectral_start: u8, refine: bool, entropy: &[u8], eoi: bool
    ) -> Vec<u8> {
        fn scan(data: &mut Vec<u8>, components: u8, start: u8, refine: bool, entropy: &[u8]) {
            data.extend_from_slice(&[0xff, 0xda, 0, 6 + 2 * components, components]);
            for component in 1..=components {
                data.extend_from_slice(&[component, 0]);
            }
            data.extend_from_slice(&[
                start,
                if start == 0 { 0 } else { 63 },
                if refine { 0x10 } else { 1 }
            ]);
            for &byte in entropy {
                data.push(byte);
                if byte == 0xff {
                    data.push(0);
                }
            }
        }

        let mut data = vec![0xff, 0xd8, 0xff, 0xdb, 0, 67, 0];
        data.extend_from_slice(&[8; 64]);
        data.extend_from_slice(&[0xff, 0xc2, 0, 8 + 3 * components, 8, 1, 0, 0, 8, components]);
        for component in 1..=components {
            data.extend_from_slice(&[component, 0x11, 0]);
        }
        data.extend_from_slice(&[0xff, 0xc4, 0, 38]);
        for table in [0, 0x10] {
            data.extend_from_slice(&[table, 1]);
            data.extend_from_slice(&[0; 16]);
        }
        scan(
            &mut data,
            components,
            0,
            false,
            &vec![0; 4 * usize::from(components)]
        );
        if spectral_start != 0 && refine {
            scan(&mut data, 1, spectral_start, false, &[0; 4]);
        }
        scan(
            &mut data,
            if spectral_start == 0 { components } else { 1 },
            spectral_start,
            refine,
            entropy
        );
        if eoi {
            data.extend_from_slice(&[0xff, 0xd9]);
        }
        data
    }

    #[test]
    fn progressive_publication_preserves_completed_dc_after_truncated_ac() {
        for entropy in [&[][..], &[0][..], &[0; 2][..]] {
            let mut data = publication_scan_jpeg(3, 1, false, entropy, false);
            let sos = data
                .windows(2)
                .rposition(|marker| marker == [0xff, 0xda])
                .unwrap();
            let mut dht = vec![0xff, 0xc4, 0, 20, 0x10, 1];
            dht.extend_from_slice(&[0; 16]);
            data.splice(sos..sos, dht);
            let options = DecoderOptions::default().set_strict_mode(false);
            for incremental in [false, true] {
                let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
                decoder.set_incremental_mode(incremental);
                decoder.decode_headers().unwrap();
                let size = decoder.output_buffer_size().unwrap();
                let mut output = vec![0xa5; size + 7];
                let result = decoder.decode_into(&mut output);
                if incremental {
                    assert!(matches!(
                        result,
                        Err(crate::errors::DecodeErrors::ExhaustedData)
                    ));
                    assert_eq!(decoder.decoded_preview_scanlines(), Some(256));
                    assert_eq!(decoder.decoded_scanlines(), Some(0));
                } else {
                    result.unwrap();
                    assert_eq!(decoder.decoded_scanlines(), Some(256));
                }
                assert!(output[..size].iter().all(|&pixel| pixel == 128));
                assert_eq!(&output[size..], &[0xa5; 7]);
                assert_eq!(decoder.buffered_output_rows(), Some(256));
                if incremental {
                    // Finish the same suspended scan leniently through scratch storage.
                    decoder.set_incremental_mode(false);
                    decoder.decode_into(&mut output).unwrap();
                    assert_eq!(decoder.buffered_output_rows(), Some(256));
                    assert!(output[..size].iter().all(|&pixel| pixel == 128));
                    assert_eq!(&output[size..], &[0xa5; 7]);
                }
            }
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            assert!(decoder.decode().unwrap().iter().all(|&pixel| pixel == 128));
            assert_eq!(decoder.buffered_output_rows(), Some(256));
        }
    }

    #[test]
    fn progressive_publication_does_not_promote_padded_or_corrupt_dc() {
        for entropy in [&[0][..], &[0xff, 0][..]] {
            let mut data = publication_scan_jpeg(3, 1, false, &[], false);
            let first_sos = data
                .windows(2)
                .position(|marker| marker == [0xff, 0xda])
                .unwrap();
            let second_sos = data
                .windows(2)
                .rposition(|marker| marker == [0xff, 0xda])
                .unwrap();
            let length = usize::from(u16::from_be_bytes([
                data[first_sos + 2],
                data[first_sos + 3]
            ]));
            data.splice(first_sos + 2 + length..second_sos, entropy.iter().copied());
            let options = DecoderOptions::default().set_strict_mode(false);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            decoder.decode().unwrap();
            assert_eq!(decoder.buffered_output_rows(), Some(0));
        }
    }

    #[test]
    fn progressive_eoi_not_latched_on_cancelled_or_rolled_back_scan() {
        use core::sync::atomic::{AtomicUsize, Ordering};

        use crate::CancelCheck;

        struct CancelAfter {
            checks: AtomicUsize,
            limit:  usize
        }

        impl CancelCheck for CancelAfter {
            fn is_cancelled(&self) -> bool {
                self.checks.fetch_add(1, Ordering::Relaxed) + 1 >= self.limit
            }
        }

        // Build a 3-component 8x256 progressive image whose first DC scan has only 1 byte
        // of entropy (padded before Scan 2, so progressive_dc_complete stays false while
        // progressive_bits[0] >= 0), followed by an AC scan with EOB bytes + EOI.
        let mut with_eoi = publication_scan_jpeg(3, 1, false, &[0; 4], true);
        let first_sos = with_eoi
            .windows(2)
            .position(|marker| marker == [0xff, 0xda])
            .unwrap();
        let second_sos = with_eoi
            .windows(2)
            .rposition(|marker| marker == [0xff, 0xda])
            .unwrap();
        let sos_len = usize::from(u16::from_be_bytes([
            with_eoi[first_sos + 2],
            with_eoi[first_sos + 3]
        ]));
        with_eoi.splice(first_sos + 2 + sos_len..second_sos, [0_u8]);

        // Cancel during Scan 2 after EOI was prefetched: must not latch progressive_eoi_seen.
        let options = DecoderOptions::default().set_strict_mode(false);
        let mut hit_cancel_in_scan2 = false;
        for limit in 1..64 {
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&with_eoi), options);
            decoder.set_incremental_mode(true);
            decoder.decode_headers().unwrap();
            decoder.set_cancel(CancelAfter {
                checks: AtomicUsize::new(0),
                limit
            });
            let mut output = vec![0; decoder.output_buffer_size().unwrap()];
            match decoder.decode_into(&mut output) {
                Err(crate::errors::DecodeErrors::Cancelled) => {
                    if decoder.progressive_completed_scans < 2 {
                        assert!(!decoder.progressive_eoi_seen, "limit={limit}");
                        assert_eq!(decoder.buffered_output_rows(), Some(0), "limit={limit}");
                    }
                    if decoder.progressive_completed_scans == 1 {
                        // Scan 1 committed 2 coded rows from its single entropy byte;
                        // cancelling Scan 2 must restore that count and not latch EOI.
                        assert_eq!(decoder.progressive_input_rows, 2, "limit={limit}");
                        hit_cancel_in_scan2 = true;
                    }
                }
                Ok(()) => break,
                Err(other) => panic!("unexpected error at limit={limit}: {other:?}")
            }
        }
        assert!(hit_cancel_in_scan2, "expected to cancel during Scan 2");

        // Incremental rollback on Scan 2 (no EOI, truncated AC) must restore
        // Scan 1's committed progressive_input_rows rather than clobbering it.
        let mut truncated_ac = publication_scan_jpeg(3, 1, false, &[0; 2], false);
        let first_sos = truncated_ac
            .windows(2)
            .position(|marker| marker == [0xff, 0xda])
            .unwrap();
        let second_sos = truncated_ac
            .windows(2)
            .rposition(|marker| marker == [0xff, 0xda])
            .unwrap();
        let sos_len = usize::from(u16::from_be_bytes([
            truncated_ac[first_sos + 2],
            truncated_ac[first_sos + 3]
        ]));
        truncated_ac.splice(first_sos + 2 + sos_len..second_sos, [0_u8]);

        let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&truncated_ac), options);
        decoder.set_incremental_mode(true);
        decoder.decode_headers().unwrap();
        let mut output = vec![0; decoder.output_buffer_size().unwrap()];
        let err = decoder.decode_into(&mut output).unwrap_err();
        assert!(err.is_recoverable_eof(), "{err:?}");
        assert!(!decoder.progressive_eoi_seen);
        assert_eq!(decoder.progressive_input_rows, 2);
        assert_eq!(decoder.buffered_output_rows(), Some(0));
    }

    #[test]
    fn progressive_publication_bounds_truncated_first_dc_scans() {
        for components in [1, 3] {
            for entropy in [
                &[][..],
                &[0][..],
                &[0; 3][..],
                &[0; core::mem::size_of::<usize>()][..]
            ] {
                let mut data = publication_scan_jpeg(components, 0, false, entropy, false);
                let sof = data
                    .windows(2)
                    .position(|marker| marker == [0xff, 0xc2])
                    .unwrap();
                data[sof + 5..sof + 7].copy_from_slice(&1024_u16.to_be_bytes());
                let scans: Vec<_> = data
                    .windows(2)
                    .enumerate()
                    .filter_map(|(offset, marker)| (marker == [0xff, 0xda]).then_some(offset))
                    .collect();
                data.drain(scans[0]..scans[1]);
                let options = DecoderOptions::default().set_strict_mode(false);
                let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
                decoder.decode().unwrap();
                // First-DC suspension requires a complete word-sized refill,
                // then retains seven lookup bits when the next refill fails.
                let coded_rows = if entropy.len() == core::mem::size_of::<usize>() {
                    (usize::BITS as usize - 7) / usize::from(components)
                } else {
                    0
                };
                assert_eq!(
                    decoder.progressive_input_rows, coded_rows,
                    "components={components} entropy={entropy:?}"
                );
                assert_eq!(
                    decoder.buffered_output_rows(),
                    Some(coded_rows.saturating_sub(2) * 8)
                );
            }
        }
    }

    #[test]
    fn progressive_publication_bounds_noninterleaved_partial_dc() {
        for completed_components in 0..3 {
            for entropy in [&[][..], &[0][..], &[0; core::mem::size_of::<usize>()][..]] {
                let mut data = publication_scan_jpeg(3, 1, false, &[], false);
                let sof = data
                    .windows(2)
                    .position(|marker| marker == [0xff, 0xc2])
                    .unwrap();
                data[sof + 5..sof + 7].copy_from_slice(&1024_u16.to_be_bytes());
                let sos = data
                    .windows(2)
                    .position(|marker| marker == [0xff, 0xda])
                    .unwrap();
                data.truncate(sos);
                for component in 1..=completed_components + 1 {
                    data.extend_from_slice(&[0xff, 0xda, 0, 8, 1, component, 0, 0, 0, 0]);
                    data.extend_from_slice(if component <= completed_components {
                        &[0; 16]
                    } else {
                        entropy
                    });
                }
                for incremental in [false, true] {
                    let options = DecoderOptions::default().set_strict_mode(false);
                    let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
                    decoder.set_incremental_mode(incremental);
                    decoder.decode_headers().unwrap();
                    let mut output = vec![0xa5; decoder.output_buffer_size().unwrap()];
                    let result = decoder.decode_into(&mut output);
                    if incremental {
                        assert!(result.unwrap_err().is_recoverable_eof());
                    } else {
                        result.unwrap();
                    }
                    let rows = if !incremental
                        && completed_components == 2
                        && entropy.len() == core::mem::size_of::<usize>()
                    {
                        (usize::BITS as usize - 9) * 8
                    } else {
                        0
                    };
                    assert_eq!(
                        decoder.buffered_output_rows(), Some(rows),
                        "completed={completed_components} entropy={entropy:?} incremental={incremental} \
                         input_rows={} dc_bits={:?}",
                        decoder.progressive_input_rows,
                        decoder.components.iter().map(|component| component.progressive_bits[0]).collect::<Vec<_>>()
                    );
                }
            }
        }
    }

    #[test]
    fn progressive_publication_excludes_synthetic_eof_bits() {
        for components in [1, 3] {
            for (spectral_start, refine) in [(0, true), (1, false), (1, true)] {
                let scan_components = if spectral_start == 0 { components } else { 1 };
                let lengths: &[usize] =
                    if scan_components == 3 { &[0, 1, 3, 9, 12] } else { &[0, 1, 3, 4] };
                for &bytes in lengths {
                    let input_rows = bytes * 8 / usize::from(scan_components);
                    let entropy = vec![if spectral_start == 0 { 0xff } else { 0 }; bytes];
                    for eoi in [false, true] {
                        let data = publication_scan_jpeg(
                            components,
                            spectral_start,
                            refine,
                            &entropy,
                            eoi
                        );
                        let expected_rows = 256;
                        for use_simd in [false, true] {
                            let options = DecoderOptions::default()
                                .set_strict_mode(false)
                                .set_use_unsafe(use_simd);
                            let mut decoder =
                                JpegDecoder::new_with_options(ZCursor::new(&data), options);
                            decoder.decode_headers().unwrap();
                            let size = decoder.output_buffer_size().unwrap();
                            let mut output = vec![0xa5; size + 7];
                            decoder.decode_into(&mut output).unwrap();
                            assert_eq!(
                                decoder.buffered_output_rows(),
                                Some(expected_rows),
                                "components={components} start={spectral_start} refine={refine} \
                                 bytes={bytes} eoi={eoi} simd={use_simd}"
                            );
                            assert_eq!(decoder.progressive_input_rows, input_rows);
                            assert_eq!(&output[size..], &[0xa5; 7]);
                            for (component, coefficients) in decoder.progressive_mcus_buffer
                                [..usize::from(components)]
                                .iter()
                                .enumerate()
                            {
                                for (row, block) in coefficients.chunks_exact(64).enumerate() {
                                    let expected = i16::from(
                                        spectral_start == 0
                                            && row * usize::from(components) + component
                                                < bytes * 8
                                    );
                                    assert_eq!(block[0], expected);
                                    assert!(block[1..].iter().all(|&coefficient| coefficient == 0));
                                }
                            }
                            let mut scaled = JpegDecoder::new_with_options(
                                ZCursor::new(&data), options.jpeg_set_scale(crate::JpegScale::Half)
                            );
                            scaled.decode_headers().unwrap();
                            let mut reduced = vec![0; scaled.output_buffer_size().unwrap()];
                            scaled.decode_into(&mut reduced).unwrap();
                            assert_eq!(scaled.buffered_output_rows(), Some(expected_rows));
                        }
                    }
                }
            }
        }
    }

    #[test]
    fn progressive_publication_preserves_real_eob_runs_at_eof() {
        let mut data = publication_scan_jpeg(1, 1, false, &[3], false);
        let dht = data
            .windows(2)
            .position(|marker| marker == [0xff, 0xc4])
            .unwrap();
        let length = usize::from(u16::from_be_bytes([data[dht + 2], data[dht + 3]]));
        // The one-bit code plus five zero bits covers all 32 blocks.
        data[dht + 2 + length - 1] = 0x50;
        let mut decoder = JpegDecoder::new_with_options(
            ZCursor::new(&data),
            DecoderOptions::default().set_strict_mode(false)
        );
        assert!(decoder.decode().unwrap().iter().all(|&pixel| pixel == 128));
        assert_eq!(decoder.progressive_input_rows, 32);
        assert_eq!(decoder.buffered_output_rows(), Some(256));
    }

    #[test]
    fn progressive_publication_does_not_resume_after_padded_restart() {
        for padded_first_interval in [false, true] {
            let mut data = publication_scan_jpeg(1, 0, true, &[], false);
            let sof = data
                .windows(2)
                .position(|marker| marker == [0xff, 0xc2])
                .unwrap();
            data[sof + 5..sof + 7].copy_from_slice(&248_u16.to_be_bytes());
            let sos = data
                .windows(2)
                .rposition(|marker| marker == [0xff, 0xda])
                .unwrap();
            data.splice(sos..sos, [0xff, 0xdd, 0, 4, 0, 16]);
            data.extend_from_slice(&[0xff, 0]);
            if !padded_first_interval {
                data.extend_from_slice(&[0xff, 0]);
            }
            data.extend_from_slice(&[0xff, 0xd0, 0xff, 0, 0xff, 0]);
            let mut decoder = JpegDecoder::new_with_options(
                ZCursor::new(&data),
                DecoderOptions::default().set_strict_mode(false)
            );
            decoder.decode().unwrap();
            assert_eq!(
                decoder.progressive_input_rows,
                if padded_first_interval { 8 } else { 31 }
            );
            assert_eq!(
                decoder.buffered_output_rows(),
                Some(248)
            );
            for (row, block) in decoder.progressive_mcus_buffer[0]
                .chunks_exact(64)
                .take(31)
                .enumerate()
            {
                assert_eq!(
                    block[0],
                    i16::from(!(8..16).contains(&row) || !padded_first_interval),
                    "row={row} padded_first_interval={padded_first_interval}"
                );
            }
        }
    }

    #[test]
    #[cfg(feature = "arith")]
    fn progressive_publication_keeps_arithmetic_marker_zero_extension() {
        use crate::bitstream::BitStream;
        use crate::bitstream_arith::BitStreamArithmetic;

        let mut reader = zune_core::bytestream::ZReader::new(ZCursor::new([0xff, 0xd9]));
        let mut stream = BitStreamArithmetic::new_progressive(0, 0, 0);
        let mut coefficient = 0;
        for _ in 0..64 {
            stream
                .decode_prog_dc_refine(&mut reader, &mut coefficient)
                .unwrap();
            assert!(super::progressive_input_is_coded(&stream));
        }
        assert_eq!(*stream.marker(), Some(crate::marker::Marker::EOI));
    }

    #[test]
    #[cfg(feature = "std")]
    fn progressive_publication_retries_empty_refinement_without_losing_preview() {
        let data = publication_scan_jpeg(1, 0, true, &[0xff; 4], true);
        let len = data.len();
        let sos = data
            .windows(2)
            .rposition(|marker| marker == [0xff, 0xda])
            .unwrap();
        let visible = Rc::new(Cell::new(sos + 10));
        let input = GrowingInput::new(data, Rc::clone(&visible));
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.set_incremental_mode(true);
        decoder.decode_headers().unwrap();
        let size = decoder.output_buffer_size().unwrap();
        let mut output = vec![0xa5; size + 7];
        let error = decoder.decode_into(&mut output).unwrap_err();
        assert!(error.is_recoverable_eof(), "{error:?}");
        assert_eq!(decoder.buffered_output_rows(), Some(256));
        assert_eq!(decoder.decoded_scanlines(), Some(0));
        assert_eq!(decoder.decoded_preview_scanlines(), Some(256));
        assert!(output[..size].iter().all(|&pixel| pixel == 128));
        visible.set(len);
        decoder.decode_into(&mut output).unwrap();
        assert_eq!(decoder.buffered_output_rows(), Some(256));
        assert_eq!(decoder.decoded_scans(), Some(2));
        assert!(output[..size].iter().all(|&pixel| pixel == 129));
        assert_eq!(&output[size..], &[0xa5; 7]);
    }

    #[test]
    fn progressive_publication_preserves_best_effort_raw_pixels() {
        for (start, refine) in [(0, true), (1, false), (1, true)] {
            let data = publication_scan_jpeg(1, start, refine, &[], false);
            let mut decoder = JpegDecoder::new_with_options(
                ZCursor::new(&data),
                DecoderOptions::default().set_strict_mode(false)
            );
            decoder.decode_headers().unwrap();
            let mut plane = vec![0xa5; 13 * 256];
            {
                let mut raw = decoder.raw_output();
                raw.set_input_complete();
                raw.decode_into_planes_strided(&mut [&mut plane], &[13])
                    .unwrap();
            }
            assert_eq!(decoder.buffered_output_rows(), Some(256));
            for row in plane.chunks_exact(13) {
                assert_eq!(&row[..8], &[128; 8]);
                assert_eq!(&row[8..], &[0xa5; 5]);
            }
        }
    }

    #[test]
    fn progressive_output_rows_track_sampling_and_partial_bottom_mcus() {
        for eoi in [false, true] {
            let mut data = noninterleaved_dc_jpeg(0, false, false);
            let sof = data
                .windows(2)
                .position(|marker| marker == [0xff, 0xc2])
                .unwrap();
            data[sof + 5..sof + 7].copy_from_slice(&113_u16.to_be_bytes());
            data[sof + 11] = 0x12;
            for component in 1..=3 {
                data.extend_from_slice(&[0xff, 0xda, 0, 8, 1, component, 0, 0, 0, 0]);
                let blocks = if component == 1 { 15 } else { 8 };
                let mut bits = Vec::new();
                for _ in 0..blocks {
                    bits.extend_from_slice(&[0, 1, 0, 0, 0, 0, 0, 0, 0]);
                }
                while bits.len() % 8 != 0 {
                    bits.push(1);
                }
                for chunk in bits.chunks_exact(8) {
                    let byte = chunk.iter().fold(0, |value, bit| (value << 1) | bit);
                    data.push(byte);
                    if byte == 0xff {
                        data.push(0);
                    }
                }
            }
            if eoi {
                data.extend_from_slice(&[0xff, 0xd9]);
            }
            let options = DecoderOptions::default().set_strict_mode(false);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            assert_eq!(decoder.buffered_output_rows(), None);
            let pixels = decoder.decode().unwrap();
            assert_eq!(pixels.len(), 8 * 113 * 3);
            assert_eq!(decoder.progressive_input_rows, if eoi { 8 } else { 7 });
            assert_eq!(
                decoder.buffered_output_rows(),
                Some(if eoi { 113 } else { 80 })
            );

            let options = DecoderOptions::default().set_strict_mode(false);
            let mut scaled = JpegDecoder::new_with_options(
                ZCursor::new(&data), options.jpeg_set_scale(crate::JpegScale::Half)
            );
            scaled.decode_headers().unwrap();
            let mut reduced = vec![0; scaled.output_buffer_size().unwrap()];
            scaled.decode_into(&mut reduced).unwrap();
            assert_eq!(scaled.output_dimensions(), Some((4, 57)));
            assert_eq!(
                scaled.buffered_output_rows(),
                Some(if eoi { 113 } else { 80 })
            );
        }
    }

    #[test]
    fn packed_progressive_best_effort_preserves_supported_malformed_scans() {
        use zune_core::colorspace::ColorSpace;

        use crate::{ScanlineReadStatus, ScanlineStatus};

        // Advertise a malformed merged DC/AC first scan (Ss=0, Se=63).
        // Packed decoding intentionally supports a best-effort result even
        // though native decoding rejects it and other DC channels are unseen.
        let mut data = noninterleaved_dc_jpeg(3, false, true);
        let sos = data
            .windows(2)
            .position(|marker| marker == [0xFF, 0xDA])
            .unwrap();
        let spectral_end = sos + 6 + usize::from(data[sos + 4]) * 2;
        data[spectral_end] = 63;

        for incremental in [false, true] {
            let options = DecoderOptions::default()
                .set_strict_mode(false)
                .jpeg_set_out_colorspace(ColorSpace::RGB);
            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            decoder.set_incremental_mode(incremental);
            decoder.decode_headers().unwrap();
            assert_eq!(decoder.dimensions(), Some((8, 8)));
            let mut packed = vec![0xA5; decoder.output_buffer_size().unwrap()];
            decoder
                .decode_into(&mut packed)
                .unwrap_or_else(|error| panic!("incremental={incremental}: {error:?}"));
            assert_eq!(decoder.buffered_output_rows(), None);

            let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data), options);
            decoder.set_incremental_mode(incremental);
            let mut scanlines = decoder.scanline_output();
            assert_eq!(scanlines.start().unwrap(), ScanlineStatus::Ready);
            let stride = scanlines.output_row_bytes().unwrap();
            let mut converted = vec![0xA5; packed.len()];
            let mut rows = 0;
            while rows < 8 {
                let end = (rows + 3).min(8);
                let status = scanlines
                    .read_scanlines(&mut converted[rows * stride..end * stride], stride)
                    .unwrap_or_else(|error| panic!("incremental={incremental}: {error:?}"));
                let ScanlineReadStatus::RowsProcessed { rows: count } = status else {
                    panic!("incremental={incremental}: {status:?}");
                };
                assert!(count > 0);
                rows += count;
            }
            assert_eq!(scanlines.finish().unwrap(), ScanlineStatus::Complete);
            assert_eq!(converted, packed, "incremental={incremental}");
        }
    }

    fn plane_hash(plane: &[u8], stride: usize) -> u64 {
        logical_plane_hash(plane, stride, 22)
    }

    fn logical_plane_hash(plane: &[u8], stride: usize, width: usize) -> u64 {
        plane
            .chunks_exact(stride)
            .flat_map(|row| row[..width].iter())
            .fold(0xcbf2_9ce4_8422_2325, |hash, byte| {
                (hash ^ u64::from(*byte)).wrapping_mul(0x100_0000_01b3)
            })
    }

    #[test]
    fn progressive_raw_smoothing_matches_libjpeg() {
        // JDCT_ISLOW + do_block_smoothing, including a partial edge block in
        // both dimensions. The two hashes are native libjpeg raw-plane goldens.
        for (complete_ac, expected) in [
            (false, DC_ONLY_SMOOTHING_HASH),
            (true, 0xd39b_63bf_88b1_b6ed)
        ] {
            let data = smoothing_jpeg(complete_ac);
            for options in [DecoderOptions::new_safe(), DecoderOptions::new_fast()] {
                let mut decoder = JpegDecoder::new_with_options(
                    ZCursor::new(&data),
                    options.set_strict_mode(false)
                );
                decoder.decode_headers().unwrap();
                for _ in 0..2 {
                    let mut raw = decoder.raw_output();
                    raw.set_input_complete();
                    let mut plane = [0xA5; 27 * 19];
                    raw.decode_into_planes_strided(&mut [&mut plane], &[27])
                        .unwrap();
                    assert_eq!(plane_hash(&plane, 27), expected);
                    for row in plane.chunks_exact(27) {
                        assert_eq!(&row[22..], &[0xA5; 5]);
                    }
                }
                for coefficients in decoder.progressive_mcus_buffer[0].chunks_exact(64) {
                    assert!(coefficients[1..].iter().all(|&value| value == 0));
                }
                assert_eq!(decoder.components[0].progressive_bits[0], 0);
                assert!(decoder.components[0].progressive_bits[1..]
                    .iter()
                    .all(|&bits| bits == if complete_ac { 0 } else { -1 }));
            }
        }
    }

    #[test]
    fn progressive_packed_smoothing_matches_libjpeg() {
        for (complete_ac, expected) in [
            (false, 0xa007_fba6_4972_7faa),
            (true, 0xd39b_63bf_88b1_b6ed)
        ] {
            let data = smoothing_jpeg(complete_ac);
            for options in [DecoderOptions::new_safe(), DecoderOptions::new_fast()] {
                let mut decoder = JpegDecoder::new_with_options(
                    ZCursor::new(&data),
                    options
                        .set_strict_mode(false)
                        .jpeg_set_out_colorspace(zune_core::colorspace::ColorSpace::Luma)
                );
                let pixels = decoder.decode().unwrap();
                assert_eq!(pixels.len(), 22 * 19);
                assert_eq!(plane_hash(&pixels, 22), expected);
                assert!(decoder.progressive_mcus_buffer[0]
                    .chunks_exact(64)
                    .all(|block| block[1..].iter().all(|&value| value == 0)));
            }
        }
    }

    #[test]
    fn reduced_progressive_dc_only_smoothing_matches_libjpeg() {
        use crate::JpegScale;

        let mut data = smoothing_jpeg(false);
        // Isolate smoothing from the missing-EOI refill policy.
        data.extend_from_slice(&[0xFF, 0xD9]);
        let options = DecoderOptions::new_safe()
            .set_strict_mode(false)
            .jpeg_set_out_colorspace(zune_core::colorspace::ColorSpace::Luma);
        // libjpeg-turbo afad69da, djpeg -dct int -scale 1/{2,4,8}.
        for (scale, width, height, hash) in [
            (JpegScale::Half, 11, 10, 0xe573_aa2a_fec2_1de8),
            (JpegScale::Quarter, 6, 5, 0x059f_0191_f054_b098),
            (JpegScale::Eighth, 3, 3, 0xba4d_ad14_3831_6b98)
        ] {
            let mut decoder =
                JpegDecoder::new_with_options(ZCursor::new(&data), options.jpeg_set_scale(scale));
            let pixels = decoder.decode().unwrap();
            assert_eq!(decoder.output_dimensions(), Some((width, height)));
            assert_eq!(pixels.len(), width * height);
            assert_eq!(logical_plane_hash(&pixels, width, width), hash, "{scale:?}");
            assert!(decoder.progressive_mcus_buffer[0]
                .chunks_exact(64)
                .all(|block| block[1..].iter().all(|&value| value == 0)));
        }
    }

    #[test]
    fn smoothing_preserves_known_coefficients_and_precision_bounds() {
        let mut blocks = [0; 9 * 64];
        for (block, dc) in [-512, -256, 0, -256, 0, 256, 0, 256, 512]
            .into_iter()
            .enumerate()
        {
            blocks[block * 64] = dc;
        }
        let original = blocks;
        let quantization = [1; 64];
        for (bits, expected) in [(0, 0), (2, -3), (-1, -86)] {
            let mut precision = [2; 10];
            precision[0] = 0;
            precision[2] = bits;
            let smoothing = ProgressiveSmoothing {
                blocks:          &blocks,
                stride:          3,
                width:           3,
                height:          3,
                vertical_sample: 1,
                imcu_rows:       3,
                bits:            &precision,
                quantization:    &quantization
            };
            let mut output = [0; 64];
            output[1] = 7;
            smoothing.apply(1, 1, &mut output);
            assert_eq!(output[1], 7);
            assert_eq!(output[8], expected);
            assert_eq!(output[0], 0);
            assert_eq!(&output[24..], &[0; 40]);
        }
        assert_eq!(blocks, original);
    }

    #[test]
    #[cfg(feature = "std")]
    fn progressive_smoothing_retry_does_not_commit_estimates_or_precision() {
        let data = smoothing_jpeg(true);
        let len = data.len();
        // Leave the AC scan one byte short, so its zero coefficients appear
        // complete after lookahead but its precision must still be rolled back.
        let visible = Rc::new(Cell::new(len - 3));
        let input = GrowingInput::new(data, Rc::clone(&visible));
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.decode_headers().unwrap();
        let mut plane = [0xA5; 27 * 19];
        {
            let mut raw = decoder.raw_output();
            assert!(raw
                .decode_into_planes_strided(&mut [&mut plane], &[27])
                .unwrap_err()
                .is_recoverable_eof());
        }
        assert!(plane.iter().all(|&sample| sample == 0xA5));
        assert_eq!(decoder.components[0].progressive_bits[0], 0);
        assert!(decoder.components[0].progressive_bits[1..]
            .iter()
            .all(|&bits| bits == -1));
        visible.set(len);
        decoder
            .raw_output()
            .decode_into_planes_strided(&mut [&mut plane], &[27])
            .unwrap();
        assert_eq!(plane_hash(&plane, 27), 0xd39b_63bf_88b1_b6ed);
        assert_eq!(decoder.components[0].progressive_bits, [0; 64]);
        for coefficients in decoder.progressive_mcus_buffer[0].chunks_exact(64) {
            assert!(coefficients[1..].iter().all(|&value| value == 0));
        }

        // Non-interleaved color DC scans must remain suspended until every
        // channel is available, then resume normally without a final-EOF hint.
        let data = noninterleaved_dc_jpeg(3, false, true);
        let len = data.len();
        let scans: Vec<_> = data
            .windows(2)
            .enumerate()
            .filter_map(|(offset, bytes)| (bytes == [0xFF, 0xDA]).then_some(offset))
            .collect();
        let visible = Rc::new(Cell::new(scans[0] + 11));
        let input = GrowingInput::new(data, Rc::clone(&visible));
        let mut decoder =
            JpegDecoder::new_with_options(input, DecoderOptions::default().set_strict_mode(false));
        decoder.decode_headers().unwrap();
        let mut planes = [[0xA5; 64]; 3];
        for end in [scans[0] + 11, scans[2]] {
            visible.set(end);
            let [y, u, v] = &mut planes;
            assert_eq!(
                decoder
                    .raw_output()
                    .decode_next_imcu_row(&mut [y, u, v], &[8; 3])
                    .unwrap(),
                crate::RawImcuRowStatus::NeedMoreInput,
            );
            assert_eq!(planes, [[0xA5; 64]; 3]);
            assert_eq!(decoder.components[2].progressive_bits[0], -1);
        }
        visible.set(len);
        let [y, u, v] = &mut planes;
        let mut raw = decoder.raw_output();
        assert!(matches!(
            raw.decode_next_imcu_row(&mut [y, u, v], &[8; 3]).unwrap(),
            crate::RawImcuRowStatus::RowReady {
                rows_written: [8, 8, 8, 0]
            },
        ));
        assert_eq!(planes, [[144; 64]; 3]);
        assert_eq!(
            raw.decode_next_imcu_row(&mut [&mut [], &mut [], &mut []], &[8; 3])
                .unwrap(),
            crate::RawImcuRowStatus::Complete,
        );
    }

    #[cfg(feature = "arith")]
    fn coefficient_hash(coefficients: &[i16]) -> u64 {
        coefficients
            .iter()
            .flat_map(|coefficient| coefficient.to_le_bytes())
            .fold(0xcbf2_9ce4_8422_2325, |hash, byte| {
                (hash ^ u64::from(byte)).wrapping_mul(0x100_0000_01b3)
            })
    }

    #[test]
    #[cfg(feature = "arith")]
    #[allow(clippy::too_many_lines)]
    fn progressive_arithmetic_coefficients_match_libjpeg() {
        use crate::misc::UN_ZIGZAG;

        // CC0 JPEGs from robert-ancell/jpegsuite revision
        // 8382e7831896cd1adf1cc61a1c9e565c4030aa43. The coefficient hash and
        // spot values were generated with libjpeg-turbo 3.1.0 built with
        // WITH_ARITH_DEC=1 using jpeg_read_coefficients().
        const LIBJPEG_COEFFICIENT_HASH: u64 = 0xa2c3_e911_1129_f380;
        for (name, data, reverse) in [
            (
                "ascending",
                include_bytes!(
                    "../../../test-images/jpeg/arith/progressive_parity/arith_spectral_all.jpg"
                )
                .as_slice(),
                false
            ),
            (
                "descending",
                include_bytes!(
                    "../../../test-images/jpeg/arith/progressive_parity/arith_spectral_all_reverse.jpg"
                )
                .as_slice(),
                true
            )
        ] {
            let sos_offsets: Vec<_> = data
                .windows(2)
                .enumerate()
                .filter_map(|(offset, bytes)| (bytes == [0xFF, 0xDA]).then_some(offset))
                .collect();
            assert_eq!(sos_offsets.len(), 64);
            for (scan_index, &sos) in sos_offsets.iter().enumerate() {
                let component_count = usize::from(data[sos + 4]);
                let params = sos + 5 + component_count * 2;
                let expected_band = if scan_index == 0 {
                    0
                } else if reverse {
                    64 - scan_index
                } else {
                    scan_index
                };
                assert_eq!(component_count, 1, "{name}: scan {scan_index}");
                assert_eq!(usize::from(data[params]), expected_band, "{name}");
                assert_eq!(usize::from(data[params + 1]), expected_band, "{name}");
                assert_eq!(data[params + 2], 0, "{name}: Ah/Al must be zero");
            }
            for strict in [false, true] {
                let options = DecoderOptions::default().set_strict_mode(strict);
                let mut direct = JpegDecoder::new_with_options(ZCursor::new(data), options);
                direct.decode().unwrap();
                let reference = direct.progressive_mcus_buffer[0].clone();
                assert_eq!(reference.len(), 16 * 64, "{name}");
                assert_eq!(coefficient_hash(&reference), LIBJPEG_COEFFICIENT_HASH, "{name}");
                for (block, natural_index, expected) in [
                    (0, 0, 775),
                    (0, 1, 224),
                    (0, 8, 224),
                    (0, 16, -18),
                    (0, 61, 30),
                    (0, 63, 24),
                    (15, 63, 24)
                ] {
                    assert_eq!(reference[block * 64 + natural_index], expected, "{name}");
                }

                for (scan_index, next_sos) in sos_offsets
                    .iter()
                    .skip(1)
                    .map(Some)
                    .chain(core::iter::once(None))
                    .enumerate()
                {
                    let scan_count = scan_index + 1;
                    let visible = next_sos.map_or(data.len(), |offset| offset + 2);
                    let options = DecoderOptions::default().set_strict_mode(strict);
                    let mut decoder =
                        JpegDecoder::new_with_options(ZCursor::new(&data[..visible]), options);
                    decoder.set_incremental_mode(true);
                    let result = decoder.decode();
                    if scan_count == 64 {
                        result.unwrap();
                    } else {
                        assert!(result.unwrap_err().is_recoverable_eof());
                    }
                    assert_eq!(decoder.decoded_scans(), Some(scan_count));
                    let actual = &decoder.progressive_mcus_buffer[0];
                    assert_eq!(actual.len(), reference.len());

                    let mut known = [false; 64];
                    known[0] = true;
                    for offset in 1..scan_count {
                        let zigzag = if reverse { 64 - offset } else { offset };
                        known[UN_ZIGZAG[zigzag] & 63] = true;
                    }

                    for (flat_index, (&actual, &expected)) in
                        actual.iter().zip(reference.iter()).enumerate()
                    {
                        let natural_index = flat_index % 64;
                        let expected = if known[natural_index] { expected } else { 0 };
                        assert_eq!(
                            actual,
                            expected,
                            "{name}: strict={strict}, scan={scan_count}, band={}, block={}, natural_index={natural_index}",
                            if scan_count == 1 {
                                0
                            } else if reverse {
                                65 - scan_count
                            } else {
                                scan_count - 1
                            },
                            flat_index / 64
                        );
                    }
                }

            }
        }
    }

    #[test]
    fn test_progressive_dri_420_color() {
        // 16x16 progressive 4:2:0 JPEG with DRI (restart markers)
        // Original: R=x*16, G=y*16, B=128
        // Bug: all three conditions (progressive + DRI + 4:2:0) produced grayscale
        const JPEG: &[u8] = &[
            0xff, 0xd8, 0xff, 0xdb, 0x00, 0xc5, 0x00, 0x03, 0x04, 0x04, 0x06, 0x04, 0x06, 0x06,
            0x06, 0x06, 0x06, 0x07, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
            0x08, 0x07, 0x08, 0x07, 0x08, 0x07, 0x08, 0x08, 0x09, 0x08, 0x09, 0x09, 0x08, 0x09,
            0x08, 0x09, 0x08, 0x0a, 0x0a, 0x0a, 0x08, 0x09, 0x09, 0x0a, 0x0a, 0x0a, 0x0a, 0x09,
            0x0a, 0x0c, 0x0c, 0x0c, 0x0a, 0x0c, 0x0b, 0x0b, 0x0c, 0x0d, 0x0c, 0x0d, 0x0b, 0x0b,
            0x09, 0x01, 0x02, 0x04, 0x04, 0x07, 0x06, 0x07, 0x08, 0x07, 0x07, 0x08, 0x07, 0x08,
            0x08, 0x08, 0x07, 0x0a, 0x0b, 0x0d, 0x0d, 0x0b, 0x0a, 0x0d, 0x0b, 0x0b, 0x0c, 0x0b,
            0x0b, 0x0d, 0x15, 0x18, 0x13, 0x0c, 0x0c, 0x13, 0x18, 0x15, 0x10, 0x49, 0x12, 0x0d,
            0x12, 0x49, 0x10, 0x12, 0x15, 0x0b, 0x0b, 0x15, 0x12, 0x1d, 0x0b, 0x15, 0x0b, 0x1d,
            0x2a, 0x20, 0x20, 0x2a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x50, 0x02, 0x03, 0x03, 0x03,
            0x05, 0x04, 0x05, 0x05, 0x05, 0x05, 0x05, 0x06, 0x04, 0x05, 0x04, 0x06, 0x05, 0x05,
            0x05, 0x05, 0x05, 0x05, 0x06, 0x05, 0x05, 0x04, 0x05, 0x05, 0x06, 0x07, 0x06, 0x05,
            0x06, 0x06, 0x05, 0x06, 0x07, 0x06, 0x06, 0x06, 0x04, 0x06, 0x06, 0x06, 0x06, 0x06,
            0x07, 0x07, 0x06, 0x06, 0x07, 0x05, 0x06, 0x05, 0x07, 0x07, 0x07, 0x07, 0x07, 0x0a,
            0x0b, 0x0a, 0x0a, 0x0a, 0x52, 0xff, 0xc2, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10,
            0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x02, 0xff, 0xc4, 0x00, 0x17,
            0x00, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x07, 0x02, 0x05, 0x08, 0xff, 0xdd, 0x00, 0x04, 0x00, 0x04, 0xff,
            0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0xca, 0xac, 0xcc, 0x4c, 0xdf,
            0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0xb0, 0xff, 0xda, 0x00,
            0x08, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x8f, 0xff, 0xc4, 0x00, 0x1f, 0x10, 0x00,
            0x01, 0x04, 0x02, 0x02, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x05, 0x06, 0x21, 0x31, 0x07, 0xf1, 0x20, 0x61, 0xa1, 0xc1, 0xe1, 0xff,
            0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x02, 0x00, 0x49, 0x6a, 0x24, 0xb5, 0x12,
            0x5a, 0x89, 0x2d, 0x4f, 0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x00, 0x01, 0x02, 0x00,
            0x59, 0x78, 0x7f, 0xff, 0xda, 0x00, 0x08, 0x01, 0x03, 0x00, 0x01, 0x02, 0x00, 0xc3,
            0xd9, 0x47, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x03, 0x3f, 0x02, 0xe1, 0xff,
            0xda, 0x00, 0x08, 0x01, 0x02, 0x00, 0x03, 0x3f, 0x02, 0x3f, 0xff, 0xda, 0x00, 0x08,
            0x01, 0x03, 0x00, 0x03, 0x3f, 0x02, 0xa9, 0x3f, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01,
            0x00, 0x03, 0x3f, 0x21, 0xa8, 0x3a, 0x2a, 0x0a, 0x83, 0xff, 0xda, 0x00, 0x08, 0x01,
            0x02, 0x00, 0x03, 0x3f, 0x21, 0xec, 0xff, 0xda, 0x00, 0x08, 0x01, 0x03, 0x00, 0x03,
            0x3f, 0x21, 0xf1, 0x1f, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x03, 0x3f, 0x10,
            0xd2, 0x57, 0xa9, 0xa4, 0xd2, 0x7f, 0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x00, 0x03,
            0x3f, 0x10, 0xb3, 0xff, 0xda, 0x00, 0x08, 0x01, 0x03, 0x00, 0x03, 0x3f, 0x10, 0xfa,
            0x8f, 0xff, 0xd9
        ];

        let mut decoder = JpegDecoder::new(ZCursor::new(JPEG));
        let pixels = decoder.decode().unwrap();
        let (w, h) = decoder.dimensions().unwrap();
        assert_eq!((w, h), (16, 16));

        // The image has color — R varies 0-240, G varies 0-240, B≈128
        // If the decoder produces R==G==B for every pixel, it's outputting grayscale
        let all_gray = pixels.chunks(3).all(|p| p[0] == p[1] && p[1] == p[2]);
        assert!(
            !all_gray,
            "Output is grayscale (R==G==B for all pixels). \
             Expected color output for progressive 4:2:0 JPEG with DRI."
        );

        // Verify first pixel is close to expected (R≈0, G≈0, B≈128)
        assert!(
            pixels[2] > 100,
            "Blue channel should be around 128, got {}",
            pixels[2]
        );
    }

    #[test]
    fn unknown_entropy_marker_returns_partial_output() {
        let data = ZCursor::new([
            255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 0, 2, 0, 28, 0, 28, 0, 0, 255, 219, 0,
            67, 0, 40, 28, 30, 20, 30, 25, 40, 35, 33, 35, 45, 43, 40, 48, 60, 100, 65, 60, 55, 55,
            60, 123, 88, 93, 65, 100, 145, 128, 153, 150, 143, 128, 140, 138, 160, 180, 230, 195,
            160, 170, 218, 173, 138, 140, 200, 255, 203, 218, 255, 238, 245, 255, 101, 0, 62, 8,
            255, 255, 250, 255, 230, 253, 255, 17, 255, 219, 0, 67, 1, 43, 45, 45, 42, 60, 48, 60,
            118, 65, 65, 118, 248, 165, 140, 165, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            241, 255, 255, 255, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            248, 248, 248, 248, 248, 248, 255, 192, 0, 17, 8, 0, 32, 0, 32, 3, 2, 17, 0, 1, 34, 1,
            3, 17, 1, 255, 196, 0, 24, 0, 1, 1, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 3, 0,
            1, 4, 255, 196, 0, 37, 16, 0, 2, 2, 1, 4, 1, 3, 5, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 17,
            0, 4, 18, 33, 48, 34, 65, 81, 113, 19, 20, 51, 97, 161, 255, 196, 0, 22, 1, 1, 1, 1, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 255, 196, 0, 26, 17, 1, 0, 2, 3, 1, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 17, 18, 38, 65, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3,
            17, 0, 63, 0, 175, 119, 49, 197, 184, 2, 0, 0, 0, 16, 13, 129, 103, 161, 102, 178, 115,
            125, 202, 68, 236, 173, 25, 42, 164, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0,
            38, 0, 0, 0, 0, 250, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 67, 1, 43, 45, 45, 60, 48, 60,
            118, 65, 65, 118, 248, 165, 140, 165, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            241, 255, 255, 255, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            248, 248, 248, 248, 248, 248, 255, 192, 0, 17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 248, 248,
            248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248, 248,
            248, 248, 248, 248, 248, 248, 248, 255, 192, 0, 17, 8, 0, 32, 0, 32, 3, 1, 34, 0, 2,
            17, 1, 3, 17, 1, 255, 196, 0, 24, 0, 1, 1, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            2, 0, 126, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 198
        ]);
        let mut decoder = JpegDecoder::new(data);
        decoder.decode().unwrap();
    }
}
