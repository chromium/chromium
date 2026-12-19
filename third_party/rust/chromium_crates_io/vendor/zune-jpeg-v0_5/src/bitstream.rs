/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

#![allow(
    clippy::if_not_else,
    clippy::similar_names,
    clippy::inline_always,
    clippy::doc_markdown,
    clippy::cast_sign_loss,
    clippy::cast_possible_truncation
)]

//! This file exposes a single struct that can decode a huffman encoded
//! Bitstream in a JPEG file
//!
//! This code is optimized for speed.
//! It's meant to be super duper super fast, because everyone else depends on this being fast.
//! It's (annoyingly) serial hence we cant use parallel bitstreams(it's variable length coding.)
//!
//! Furthermore, on the case of refills, we have to do bytewise processing because the standard decided
//! that we want to support markers in the middle of streams(seriously few people use RST markers).
//!
//! So we pull in all optimization steps:
//! - use `inline[always]`? ✅ ,
//! - pre-execute most common cases ✅,
//! - add random comments ✅
//! -  fast paths ✅.
//!
//! Speed-wise: It is probably the fastest JPEG BitStream decoder to ever sail the seven seas because of
//! a couple of optimization tricks.
//! 1. Fast refills from libjpeg-turbo
//! 2. As few as possible branches in decoder fast paths.
//! 3. Accelerated AC table decoding borrowed from stb_image.h written by Fabian Gissen (@ rygorous),
//!    improved by me to handle more cases.
//! 4. Safe and extensible routines(e.g. cool ways to eliminate bounds check)
//! 5. No unsafe here
//!
//! Readability comes as a second priority(I tried with variable names this time, and we are wayy better than libjpeg).
//!
//! Anyway if you are reading this it means your cool and I hope you get whatever part of the code you are looking for
//! (or learn something cool)
//!
//! Knock yourself out.
use alloc::format;
use alloc::string::ToString;
use alloc::sync::Arc;

use zune_core::bytestream::{ZByteIoError, ZByteReaderTrait, ZReader};
use zune_core::log::warn;

use crate::decoder::EntropyTables;
use crate::errors::DecodeErrors;
use crate::huffman::{HuffmanTable, HUFF_LOOKAHEAD};
use crate::marker::Marker;
use crate::mcu::DCT_BLOCK;
use crate::misc::UN_ZIGZAG;

macro_rules! decode_huff {
    ($stream:tt,$symbol:tt,$table:tt) => {
        let mut code_length = $symbol >> HUFF_LOOKAHEAD;

        ($symbol) &= (1 << HUFF_LOOKAHEAD) - 1;

        if code_length > i32::from(HUFF_LOOKAHEAD)
        {
            // if the symbol cannot be resolved in the first HUFF_LOOKAHEAD bits,
            // we know it lies somewhere between HUFF_LOOKAHEAD and 16 bits since jpeg imposes 16 bit
            // limit, we can therefore look 16 bits ahead and try to resolve the symbol
            // starting from 1+HUFF_LOOKAHEAD bits.
            $symbol = ($stream).peek_bits::<16>() as i32;
            // (Credits to Sean T. Barrett stb library for this optimization)
            // maxcode is pre-shifted 16 bytes long so that it has (16-code_length)
            // zeroes at the end hence we do not need to shift in the inner loop.
            while code_length < 17{
                if $symbol < $table.maxcode[code_length as usize]  {
                    break;
                }
                code_length += 1;
            }

            if code_length == 17{
                $stream.corrupt_data = true;
                if $stream.strict || !$stream.baseline {
                    return Err(DecodeErrors::FormatStatic("Bad Huffman Code Corrupt JPEG"));
                }
                // A failed canonical search consumes 17 bits and substitutes
                // zero: a DC difference of zero, or an AC end-of-block.
                if $stream.bits_left < 17 && ($stream.marker.is_some() || $stream.seen_eoi) {
                    $stream.fill_marker_zeros();
                }
                if !$stream.warned_bad_code {
                    warn!("Invalid Huffman code recovered as a zero symbol");
                    $stream.warned_bad_code = true;
                }
                $symbol = 0;
            } else {
                $symbol >>= (16-code_length);
                ($symbol) = i32::from(
                    ($table).values
                        [(($symbol + ($table).offset[code_length as usize]) & 0xFF) as usize],
                );
            }
        }
        if code_length> i32::from(($stream).bits_left){
            return Err(DecodeErrors::Format(format!("Code length {code_length}  more than bits left {}",($stream).bits_left)))
        }
        // drop bits read
        ($stream).drop_bits(code_length as u8);
    };
}

/// Opaque snapshot of Huffman bitstream state at an MCU boundary.
///
/// Mirrors libjpeg-turbo's `bitread_perm_state` — the minimum state needed to
/// resume decoding from a previously-completed MCU without re-reading earlier
/// entropy data.
#[derive(Clone, Copy)]
#[allow(clippy::struct_excessive_bools)]
pub(crate) struct HuffmanBitstreamState {
    pub(crate) buffer:                  u64,
    pub(crate) aligned_buffer:          u64,
    pub(crate) bits_left:               u8,
    pub(crate) marker:                  Option<Marker>,
    pub(crate) marker_bits:             Option<u8>,
    pub(crate) marker_padding_consumed: bool,
    pub(crate) overread_by:             usize,
    pub(crate) zeros_past_end:          usize,
    pub(crate) exhausted:               bool,
    pub(crate) stuffed_past_end:        bool,
    pub(crate) seen_eoi:                bool,
    pub(crate) eob_run:                 i32,
    pub(crate) insufficient_data:       bool,
    pub(crate) skip_mcu:                bool,
    pub(crate) corrupt_data:            bool
}

/// Type-erased bitstream state snapshot stored in `ScanCheckpoint`.
///
/// This allows the checkpoint struct to remain non-generic while supporting
/// both Huffman and Arithmetic bitstream types.
#[derive(Clone, Copy)]
pub(crate) enum BitstreamStateSnapshot {
    Huffman(HuffmanBitstreamState),
    #[cfg(feature = "arith")]
    Arithmetic(crate::bitstream_arith::ArithBitstreamState),
    /// No bitstream state (checkpoint at scan start / RST boundary where
    /// the bitstream is freshly reset).
    None
}

/// A common `BitStream` interface abstracting both Huffman and Arithmetic bitstream decoding
pub(crate) trait BitStream {
    /// Snapshot type for per-MCU checkpoint/restore.
    type State: Copy;
    type DCEntropyTable;
    type ACEntropyTable;

    fn new() -> Self;

    fn begin_mcu(&mut self) {}

    fn remaining_mcus_are_neutral(&self) -> bool {
        false
    }

    fn has_corrupt_data(&self) -> bool {
        false
    }

    fn clear_huffman_code_warning(&mut self) {}

    /// Create a new Bitstream for progressive decoding
    fn new_progressive(al: u8, spec_start: u8, spec_end: u8) -> Self;

    /// Strict mode: reject malformed entropy data that lenient decoding recovers from.
    fn set_strict(&mut self, _strict: bool) {}

    fn get_dc_table(
        tables: &mut EntropyTables, dc_pos: usize
    ) -> Result<&mut Self::DCEntropyTable, DecodeErrors>;
    fn get_ac_table(
        tables: &mut EntropyTables, ac_pos: usize
    ) -> Result<&mut Self::ACEntropyTable, DecodeErrors>;
    fn get_dc_ac_tables(
        tables: &mut EntropyTables, dc_pos: usize, ac_pos: usize
    ) -> Result<(&mut Self::DCEntropyTable, &mut Self::ACEntropyTable), DecodeErrors>;

    fn reset_arith_tables(tables: &mut EntropyTables);

    fn refill<T>(&mut self, reader: &mut ZReader<T>) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait;

    #[allow(clippy::too_many_arguments)]
    fn decode_mcu_block<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Self::DCEntropyTable,
        ac_table: &mut Self::ACEntropyTable, qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64],
        dc_prediction: &mut i32, last_dc_diff: &mut i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait;

    /// Fast register-return MCU block decode.
    ///
    /// Returns `>= 0` (the decoded ZigZag length) on fast-path completion, `-1` to
    /// fall back to `decode_mcu_block`, or `<= -2` to resume AC decoding via
    /// `decode_mcu_block_resume_ac`.
    #[allow(clippy::too_many_arguments)]
    #[inline(always)]
    fn decode_mcu_block_fast<T>(
        &mut self, _reader: &mut ZReader<T>, _dc_table: &mut Self::DCEntropyTable,
        _ac_table: &mut Self::ACEntropyTable, _qt_table: &[i32; DCT_BLOCK],
        _block: &mut [i32; 64], _dc_prediction: &mut i32, _last_dc_diff: &mut i32
    ) -> i32
    where
        T: ZByteReaderTrait
    {
        -1
    }

    #[cold]
    #[inline(never)]
    fn decode_mcu_block_resume_ac<T>(
        &mut self, _reader: &mut ZReader<T>, _ac_table: &mut Self::ACEntropyTable,
        _qt_table: &[i32; DCT_BLOCK], _block: &mut [i32; 64], _code: i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        unreachable!("decode_mcu_block_resume_ac called when decode_mcu_block_fast returned -1")
    }

    fn discard_mcu_block<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Self::DCEntropyTable,
        ac_table: &mut Self::ACEntropyTable, last_dc_diff: &mut i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait;

    fn decode_prog_dc_first<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Self::DCEntropyTable, block: &mut i16,
        dc_prediction: &mut i32, last_dc_diff: &mut i32, suspend_at_eof: bool
    ) -> Result<(), DecodeErrors>
    where
        T: ZByteReaderTrait;

    fn decode_prog_dc_refine<T>(
        &mut self, reader: &mut ZReader<T>, block: &mut i16
    ) -> Result<(), DecodeErrors>
    where
        T: ZByteReaderTrait;

    fn decode_mcu_ac_first<T>(
        &mut self, reader: &mut ZReader<T>, ac_table: &mut Self::ACEntropyTable,
        block: &mut [i16; 64]
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait;

    fn decode_mcu_ac_refine<T>(
        &mut self, reader: &mut ZReader<T>, table: &mut Self::ACEntropyTable, block: &mut [i16; 64]
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait;

    fn update_progressive_params(&mut self, _ah: u8, al: u8, spec_start: u8, spec_end: u8);

    fn reset(&mut self);

    fn overread_by(&self) -> usize;

    /// Whether the decoder has consumed bits that were not part of the entropy-coded data.
    ///
    /// `overread_by()` turns positive when the reader's lookahead reaches the end of the data,
    /// which it does while the bits of the last MCUs are still in the buffer, unconsumed. This
    /// is true only once those buffered bits have been consumed past the end: until then every
    /// bit the decoder took was in the data, and a scan whose data holds all of its MCUs is
    /// decoded whole, with or without the `EOI` after it.
    fn consumed_past_end(&self) -> bool {
        self.overread_by() > 0
    }

    /// Huffman lookahead past a marker is not entropy data. Arithmetic
    /// decoding instead permits its specified zero extension after markers.
    fn consumed_marker_padding(&self) -> bool {
        false
    }

    /// True if we have seen end of image marker.
    /// Don't read anything after that.
    fn seen_eoi(&mut self) -> &mut bool;

    /// Did we find a marker(RST/EOF) during decoding?
    fn marker(&mut self) -> &mut Option<Marker>;

    /// Latch a marker discovered outside `refill` (e.g. via `get_marker`),
    /// recording the currently buffered bits as the real-data frontier before
    /// subsequent zero-padding.
    fn latch_marker(&mut self, marker: Marker) {
        *self.marker() = Some(marker);
    }

    /// Drop buffered entropy bits read ahead past a restart boundary whose
    /// marker is not an RST marker.
    fn discard_buffered_bits(&mut self) {}

    fn eob_run(&mut self) -> &mut i32;

    /// Tell us the bits left the two buffer
    fn bits_left(&self) -> u8;

    /// True when a latched marker plus `bits_left() == 0` means the entropy-coded
    /// data is used up. Huffman data ends at the marker; the arithmetic decoder
    /// keeps reading zero bytes after a marker until the scan is complete, and its
    /// `bits_left()` is a byte shift counter that is 0 between any two bytes.
    fn marker_ends_data() -> bool;

    /// Whether this bitstream type supports per-MCU checkpoint/restore.
    /// Huffman coding supports it; arithmetic coding does not (the A/C/CT
    /// registers are coupled to statistical context tables).
    fn supports_mcu_checkpoint() -> bool;

    /// Capture the bitstream state at an MCU boundary (libjpeg-turbo: BITREAD_SAVE_STATE).
    fn save_state(&self) -> Self::State;

    /// Restore a previously captured bitstream state (libjpeg-turbo: BITREAD_LOAD_STATE).
    fn restore_state(&mut self, state: Self::State);

    /// Capture and wrap the bitstream state into a type-erased snapshot for
    /// storage in `ScanCheckpoint`.
    fn snapshot_state(&self) -> BitstreamStateSnapshot;

    /// Restore from a type-erased snapshot. Panics if variant doesn't match.
    fn restore_snapshot(&mut self, snapshot: BitstreamStateSnapshot);
}

/// A `BitStream` struct, a bit by bit reader with super powers
///
#[rustfmt::skip]
pub(crate) struct BitStreamHuffman {
    /// A MSB type buffer that is used for some certain operations
    buffer:              u64,
    /// A TOP  aligned MSB type buffer that is used to accelerate some operations like
    /// peek_bits and get_bits.
    ///
    /// By top aligned, I mean the top bit (63) represents the top bit in the buffer.
    aligned_buffer:      u64,
    /// Tell us the bits left the two buffer
    bits_left:           u8,
    /// Did we find a marker(RST/EOF) during decoding?
    marker:              Option<Marker>,
    marker_bits:         Option<u8>,
    marker_padding_consumed: bool,
    /// An i16 with the bit corresponding to successive_low set to 1, others 0.
    successive_low_mask: i16,
    spec_start:          u8,
    spec_end:            u8,
    eob_run:             i32,/// Did we find a marker(RST/EOF) during decoding?
    overread_by:         usize,
    /// Zero bits appended to the buffer after the data ended, which a scan read past its data
    /// would consume, and which a scan whose data held all of its MCUs never consumes.
    zeros_past_end:      usize,
    /// Set once the decoder takes more bits than the buffer holds, which only a scan read past
    /// its data does.
    exhausted:           bool,
    /// Set once a stuffing resolution — the byte read after an entropy `0xFF` — consumed a
    /// byte past the end of the data. The resolution byte is not appended to the buffer, so
    /// it reaches no counter of appended zeros, but it was still consumed: whether that
    /// `0xFF` was data or the first half of a marker is exactly what the missing byte would
    /// have said, so a row that reached it is not publishable.
    stuffed_past_end:    bool,
    /// True if we have seen end of image marker.
    /// Don't read anything after that.
    seen_eoi:            bool,
    /// Strict mode, see [`BitStream::set_strict`].
    strict:              bool,
    baseline:            bool,
    insufficient_data:   bool,
    // Keep decoding the partial MCU; only the next MCU becomes neutral.
    skip_mcu:            bool,
    warned_bad_code:     bool,
    corrupt_data:        bool
}

impl BitStreamHuffman {
    /// The zig-zag position of an AC coefficient whose run ended at `pos`. A run past the
    /// last coefficient of the block (63) is malformed: strict mode rejects it, lenient mode
    /// puts the coefficient on that last position, as libjpeg-turbo does, instead of
    /// wrapping it onto the DC or a low-frequency coefficient. A run past the end of a
    /// progressive scan's band but within the block is left alone, as in libjpeg-turbo.
    #[inline(always)]
    fn ac_position(&self, pos: usize) -> Result<usize, DecodeErrors> {
        if pos <= 63 {
            return Ok(pos);
        }
        if self.strict {
            return Err(DecodeErrors::FormatStatic(
                "AC coefficient run past the end of the block"
            ));
        }
        Ok(63)
    }

    /// Get a single bit from the bitstream
    fn get_bit(&mut self) -> u8 {
        let k = (self.aligned_buffer >> 63) as u8;
        // discard a bit
        self.drop_bits(1);
        return k;
    }

    /// Peek `look_ahead` bits ahead without discarding them from the buffer
    #[inline(always)]
    #[allow(clippy::cast_possible_truncation)]
    const fn peek_bits<const LOOKAHEAD: u8>(&self) -> i32 {
        (self.aligned_buffer >> (64 - LOOKAHEAD)) as i32
    }

    /// Discard the next `N` bits without checking
    #[inline]
    fn drop_bits(&mut self, n: u8) {
        if self.baseline && self.bits_left < n && (self.marker.is_some() || self.seen_eoi) {
            self.fill_marker_zeros();
        }
        self.consume_marker_bits(n);
        // PS: Its a good check, but triggers fuzzer and a lot of false positives
        //debug_assert!(self.bits_left >= n);
        //self.bits_left -= n;
        self.bits_left = self.bits_left.saturating_sub(n);
        self.aligned_buffer <<= n;
    }

    /// Read `n_bits` from the buffer  and discard them
    #[inline(always)]
    #[allow(clippy::cast_possible_truncation)]
    fn get_bits(&mut self, n_bits: u8) -> i32 {
        if self.baseline && self.bits_left < n_bits && (self.marker.is_some() || self.seen_eoi) {
            self.fill_marker_zeros();
        }
        self.consume_marker_bits(n_bits);
        if n_bits == 0 {
            return 0;
        }
        let bits = (self.aligned_buffer >> (64 - n_bits)) as i32;
        self.aligned_buffer = if n_bits >= 64 {
            0
        } else {
            self.aligned_buffer << n_bits
        };
        let (left, exhausted) = self.bits_left.overflowing_sub(n_bits);
        self.bits_left = if exhausted { 0 } else { left };
        self.exhausted |= exhausted;
        bits
    }

    #[inline]
    fn consume_marker_bits(&mut self, bits: u8) {
        if let Some(remaining) = &mut self.marker_bits {
            self.marker_padding_consumed |= bits > *remaining;
            self.insufficient_data |= bits > *remaining;
            *remaining = remaining.saturating_sub(bits);
        }
    }

    #[cold]
    #[inline(never)]
    fn refill_slow_from_fast<T: ZByteReaderTrait>(
        &mut self, reader: &mut ZReader<T>, rewind_bytes: usize
    ) -> Result<bool, DecodeErrors> {
        if rewind_bytes != 0 {
            reader.rewind(rewind_bytes)?;
        }
        for _ in 0..4 {
            if !self.refill_byte::<T, false>(reader)? {
                return Ok(false);
            }
        }
        self.aligned_buffer = if self.bits_left == 0 {
            0
        } else {
            self.buffer << (64 - self.bits_left)
        };
        Ok(self.marker.is_none()
            && !self.seen_eoi
            && self.overread_by == 0
            && self.marker_bits.is_none()
            && self.bits_left >= 32)
    }

    #[cold]
    #[inline(never)]
    #[allow(
        clippy::many_single_char_names,
        clippy::cast_possible_truncation,
        clippy::cast_sign_loss
    )]
    fn decode_mcu_block_slow<T: ZByteReaderTrait>(
        &mut self, reader: &mut ZReader<T>, dc_table: &HuffmanTable,
        ac_table: &HuffmanTable, qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64],
        dc_prediction: &mut i32
    ) -> Result<u16, DecodeErrors> {
        if self.skip_mcu {
            return Ok(0);
        }
        if self.strict && self.bits_left < 1 && self.marker.is_some() {
            return Err(DecodeErrors::FormatStatic("Premature marker in JPEG scan"));
        }
        self.decode_dc(reader, dc_table, dc_prediction)?;
        block[0] = dc_prediction.wrapping_mul(qt_table[0]);
        self.decode_mcu_block_slow_ac(reader, ac_table, qt_table, block, 1, false)
    }

    #[cold]
    #[inline(never)]
    #[allow(
        clippy::many_single_char_names,
        clippy::cast_possible_truncation,
        clippy::cast_sign_loss
    )]
    fn decode_mcu_block_slow_ac<T: ZByteReaderTrait>(
        &mut self, reader: &mut ZReader<T>, ac_table: &HuffmanTable,
        qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64], mut pos: usize,
        mut skip_first_refill: bool
    ) -> Result<u16, DecodeErrors> {
        let ac_lookup = ac_table.ac_lookup.as_ref().unwrap();
        let (mut symbol, mut r, mut fast_ac);
        let mut last_nz = pos;
        while pos < 64 {
            if skip_first_refill {
                skip_first_refill = false;
            } else if self.bits_left < 32 {
                self.refill(reader)?;
            }
            symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
            fast_ac = ac_lookup[symbol as usize];

            if fast_ac != 0 {
                pos += ((fast_ac >> 4) & 15) as usize;
                let t_pos = UN_ZIGZAG[self.ac_position(pos)?] & 63;

                block[t_pos] = i32::from(fast_ac >> 8).wrapping_mul(qt_table[t_pos]);
                self.drop_bits((fast_ac & 15) as u8);
                pos += 1;
                last_nz = pos;
            } else {
                symbol = ac_table.lookup[symbol as usize];
                decode_huff!(self, symbol, ac_table);

                r = symbol >> 4;
                symbol &= 15;

                if symbol != 0 {
                    pos += r as usize;
                    r = self.get_bits(symbol as u8);
                    symbol = huff_extend(r, symbol);
                    let t_pos = UN_ZIGZAG[self.ac_position(pos)?] & 63;

                    block[t_pos] = symbol.wrapping_mul(qt_table[t_pos]);

                    pos += 1;
                    last_nz = pos;
                } else if r != 15 {
                    return self.finish_block(last_nz as u16);
                } else {
                    pos += 16;
                }
            }
        }

        self.finish_block(last_nz.min(64) as u16)
    }

    fn fill_marker_zeros(&mut self) {
        debug_assert!(self.bits_left < 32);
        self.buffer <<= 32;
        self.bits_left += 32;
        if self.overread_by > 0 {
            self.zeros_past_end += 32;
        }
        self.aligned_buffer = self.buffer << (64 - self.bits_left);
    }

    #[inline(always)]
    fn finish_block(&self, position: u16) -> Result<u16, DecodeErrors> {
        if self.baseline && self.strict && self.insufficient_data {
            return Err(DecodeErrors::FormatStatic("Premature marker in JPEG scan"));
        }
        Ok(position)
    }
    /// Decode the DC coefficient in a MCU block.
    ///
    /// The decoded coefficient is written to `dc_prediction`
    ///
    #[allow(
        clippy::cast_possible_truncation,
        clippy::cast_sign_loss,
        clippy::unwrap_used
    )]
    #[inline(always)]
    fn decode_dc<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &HuffmanTable, dc_prediction: &mut i32
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        let (mut symbol, r);

        if self.bits_left < 32 {
            self.refill(reader)?;
        }
        // look a head HUFF_LOOKAHEAD bits into the bitstream
        symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
        symbol = dc_table.lookup[symbol as usize];

        decode_huff!(self, symbol, dc_table);

        if symbol != 0 {
            r = self.get_bits(symbol as u8);
            symbol = huff_extend(r, symbol);
        }
        // Update DC prediction
        *dc_prediction = dc_prediction.wrapping_add(symbol);

        return Ok(true);
    }

    /// Like `decode_dc` but we do not need the result of the component, we only want to remove it
    /// from the bitstream of the MCU.
    fn discard_dc<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &HuffmanTable
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        let mut symbol;

        if self.bits_left < 32 {
            self.refill(reader)?;
        }
        // look a head HUFF_LOOKAHEAD bits into the bitstream
        symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
        symbol = dc_table.lookup[symbol as usize];

        decode_huff!(self, symbol, dc_table);

        if symbol != 0 {
            let _ = self.get_bits(symbol as u8);
        }

        return Ok(true);
    }
}

impl BitStreamHuffman {
    #[inline(always)]
    fn refill_byte<T: ZByteReaderTrait, const SUSPEND: bool>(
        &mut self, reader: &mut ZReader<T>
    ) -> Result<bool, DecodeErrors> {
        let read_byte = |reader: &mut ZReader<T>| -> Result<Option<u64>, DecodeErrors> {
            match reader.read_u8_err() {
                Ok(byte) => Ok(Some(u64::from(byte))),
                Err(ZByteIoError::NotEnoughBytes(_, _)) => {
                    if SUSPEND {
                        Err(DecodeErrors::ExhaustedData)
                    } else {
                        Ok(None)
                    }
                }
                Err(err) => Err(err.into())
            }
        };
        let byte = match read_byte(reader)? {
            Some(byte) => byte,
            None => {
                self.overread_by += 1;
                self.zeros_past_end += 8;
                0
            }
        };
        self.buffer = (self.buffer << 8) | byte;
        self.bits_left += 8;
        if byte == 0xff {
            let mut next_byte = match read_byte(reader)? {
                Some(byte) => byte,
                None => {
                    self.stuffed_past_end = true;
                    self.overread_by += 1;
                    0
                }
            };
            while next_byte == 0xff {
                next_byte = match read_byte(reader)? {
                    Some(byte) => byte,
                    None => {
                        self.stuffed_past_end = true;
                        self.overread_by += 1;
                        0
                    }
                };
            }
            if next_byte != 0 {
                self.buffer >>= 8;
                self.bits_left -= 8;
                if self.bits_left != 0 {
                    self.aligned_buffer = self.buffer << (64 - self.bits_left);
                } else {
                    self.aligned_buffer = 0;
                }
                let marker = Marker::from_u8(next_byte as u8);
                self.marker = marker;
                self.marker_bits = Some(self.bits_left);
                // Empty restart segments still need safe zero-symbol lookahead.
                if self.baseline && matches!(marker, Some(Marker::RST(_))) && self.bits_left < 32 {
                    self.fill_marker_zeros();
                }
                if let Some(Marker::UNKNOWN(_)) = marker {
                    return Err(DecodeErrors::Format(
                        "Unknown marker in bit stream".to_string()
                    ));
                }
                if matches!(marker, Some(Marker::EOI)) {
                    // Special handling for EOI (0xD9): pad 8 zero bits so short
                    // trailing codes can finish without underflowing; `marker_bits`
                    // above still tracks the real bits before EOI.
                    self.buffer <<= 8;
                    self.bits_left += 8;
                    self.aligned_buffer = self.buffer << (64 - self.bits_left);
                }
                return Ok(false);
            }
        }
        Ok(true)
    }

    fn refill_progressive_dc<T: ZByteReaderTrait>(
        &mut self, reader: &mut ZReader<T>
    ) -> Result<(), DecodeErrors> {
        if self.marker.is_some() || self.seen_eoi {
            self.refill(reader)?;
            return Ok(());
        }
        // Match libjpeg-turbo's native word-sized refill frontier, not the
        // width of our accumulator. At physical EOF a partial refill can
        // leave this local bitstream changed; the caller drops it and retries
        // from the decoder's scan checkpoint.
        let minimum_bits = (usize::BITS - 7) as u8;
        while self.bits_left < minimum_bits {
            if !self.refill_byte::<T, true>(reader)? {
                break;
            }
        }
        if self.bits_left < 8 {
            self.refill(reader)?;
        }
        self.aligned_buffer = self.buffer << (64 - self.bits_left);
        Ok(())
    }

    fn decode_progressive_dc<T: ZByteReaderTrait>(
        &mut self, reader: &mut ZReader<T>, table: &HuffmanTable
    ) -> Result<i32, DecodeErrors> {
        // A suspending source cannot commit a partial refill. Use the native
        // eight-bit lookup and word-sized prefetch before publishing a DC.
        if self.bits_left < 8 {
            self.refill_progressive_dc(reader)?;
        }
        let mut entry = table.lookup[self.peek_bits::<HUFF_LOOKAHEAD>() as usize];
        let mut length = entry >> HUFF_LOOKAHEAD;
        if length > 8 && self.bits_left < HUFF_LOOKAHEAD {
            self.refill_progressive_dc(reader)?;
            entry = table.lookup[self.peek_bits::<HUFF_LOOKAHEAD>() as usize];
            length = entry >> HUFF_LOOKAHEAD;
        }
        let mut symbol = entry & ((1 << HUFF_LOOKAHEAD) - 1);
        if length > i32::from(HUFF_LOOKAHEAD) {
            while length < 17 {
                if i32::from(self.bits_left) < length {
                    self.refill_progressive_dc(reader)?;
                }
                let code = self.peek_bits::<16>() as i32;
                if code < table.maxcode[length as usize] {
                    symbol = i32::from(
                        table.values[(((code >> (16 - length)) + table.offset[length as usize])
                            & 0xff) as usize]
                    );
                    break;
                }
                length += 1;
            }
            if length == 17 {
                self.corrupt_data = true;
                if self.strict {
                    return Err(DecodeErrors::FormatStatic("Bad Huffman Code Corrupt JPEG"));
                }
                warn!("Bad Huffman code in progressive JPEG entropy");
                symbol = 0;
            }
        }
        if i32::from(self.bits_left) < length {
            self.refill_progressive_dc(reader)?;
        }
        self.drop_bits(length as u8);
        if symbol == 0 {
            return Ok(0);
        }
        if self.bits_left < symbol as u8 {
            self.refill_progressive_dc(reader)?;
        }
        Ok(huff_extend(self.get_bits(symbol as u8), symbol))
    }
}

impl BitStream for BitStreamHuffman {
    type State = HuffmanBitstreamState;
    type DCEntropyTable = Arc<HuffmanTable>;
    type ACEntropyTable = Arc<HuffmanTable>;

    #[inline(always)]
    fn get_dc_table(
        tables: &mut EntropyTables, dc_pos: usize
    ) -> Result<&mut Self::DCEntropyTable, DecodeErrors> {
        let dc_table = tables
            .dc_huffman
            .get_mut(dc_pos)
            .ok_or_else(|| {
                DecodeErrors::Format(format!("No huffman table for DC component: {dc_pos}"))
            })?
            .as_mut()
            .ok_or_else(|| {
                DecodeErrors::Format(format!(
                    "DC Huffman table at index {dc_pos} not initialized"
                ))
            })?;

        Ok(dc_table)
    }

    #[inline(always)]
    fn get_ac_table(
        tables: &mut EntropyTables, ac_pos: usize
    ) -> Result<&mut Self::ACEntropyTable, DecodeErrors> {
        let ac_table = tables
            .ac_huffman
            .get_mut(ac_pos)
            .ok_or_else(|| {
                DecodeErrors::Format(format!("No huffman table for AC component: {ac_pos}"))
            })?
            .as_mut()
            .ok_or_else(|| {
                DecodeErrors::Format(format!(
                    "AC Huffman table at index {ac_pos} not initialized"
                ))
            })?;

        Ok(ac_table)
    }
    #[inline(always)]
    fn get_dc_ac_tables(
        tables: &mut EntropyTables, dc_pos: usize, ac_pos: usize
    ) -> Result<(&mut Self::DCEntropyTable, &mut Self::ACEntropyTable), DecodeErrors> {
        let dc_table = tables
            .dc_huffman
            .get_mut(dc_pos)
            .ok_or_else(|| {
                DecodeErrors::Format(format!("No huffman table for DC component: {dc_pos}"))
            })?
            .as_mut()
            .ok_or_else(|| {
                DecodeErrors::Format(format!(
                    "DC Huffman table at index {dc_pos} not initialized"
                ))
            })?;

        let ac_table = tables
            .ac_huffman
            .get_mut(ac_pos)
            .ok_or_else(|| {
                DecodeErrors::Format(format!("No huffman table for AC component: {ac_pos}"))
            })?
            .as_mut()
            .ok_or_else(|| {
                DecodeErrors::Format(format!(
                    "AC Huffman table at index {ac_pos} not initialized"
                ))
            })?;

        Ok((dc_table, ac_table))
    }

    #[inline(always)]
    fn reset_arith_tables(_: &mut EntropyTables) {
        // do nothing
    }

    /// Create a new BitStream
    #[rustfmt::skip]
    #[inline(always)]
    fn new() -> BitStreamHuffman {
        BitStreamHuffman {
            buffer:              0,
            aligned_buffer:      0,
            bits_left:           0,
            marker:              None,
            marker_bits:         None,
            marker_padding_consumed: false,
            successive_low_mask: 1,
            spec_start:          0,
            spec_end:            0,
            eob_run:             0,
            overread_by:         0,
            zeros_past_end:      0,
            exhausted:           false,
            stuffed_past_end:    false,
            seen_eoi:            false,
            strict:              false,
            baseline:            true,
            insufficient_data:   false,
            skip_mcu:            false,
            warned_bad_code:     false,
            corrupt_data:        false
        }
    }

    /// Create a new Bitstream for progressive decoding
    #[allow(clippy::redundant_field_names)]
    #[rustfmt::skip]
    #[inline(always)]
    fn new_progressive(al: u8, spec_start: u8, spec_end: u8) -> BitStreamHuffman {
        BitStreamHuffman {
            buffer:              0,
            aligned_buffer:      0,
            bits_left:           0,
            marker:              None,
            marker_bits:         None,
            marker_padding_consumed: false,
            successive_low_mask: 1i16 << al,
            spec_start:          spec_start,
            spec_end:            spec_end,
            eob_run:             0,
            overread_by:         0,
            zeros_past_end:      0,
            exhausted:           false,
            stuffed_past_end:    false,
            seen_eoi:            false,
            strict:              false,
            baseline:            false,
            insufficient_data:   false,
            skip_mcu:            false,
            warned_bad_code:     false,
            corrupt_data:        false
        }
    }

    fn set_strict(&mut self, strict: bool) {
        self.strict = strict;
    }

    fn begin_mcu(&mut self) {
        self.skip_mcu = self.baseline && self.insufficient_data && !self.strict;
    }

    fn remaining_mcus_are_neutral(&self) -> bool {
        self.baseline
            && self.insufficient_data
            && !self.strict
            && (self.seen_eoi || matches!(self.marker, Some(Marker::EOI)))
    }

    fn has_corrupt_data(&self) -> bool {
        self.corrupt_data || self.marker_padding_consumed
    }

    fn clear_huffman_code_warning(&mut self) {
        self.corrupt_data = false;
    }

    #[inline(always)]
    fn overread_by(&self) -> usize {
        self.overread_by
    }
    #[inline(always)]
    fn consumed_past_end(&self) -> bool {
        self.overread_by > 0
            && (self.exhausted
                || self.zeros_past_end > usize::from(self.bits_left)
                || self.stuffed_past_end)
    }
    #[inline(always)]
    fn consumed_marker_padding(&self) -> bool {
        self.marker_padding_consumed
    }
    #[inline(always)]
    fn seen_eoi(&mut self) -> &mut bool {
        &mut self.seen_eoi
    }
    #[inline(always)]
    fn marker(&mut self) -> &mut Option<Marker> {
        &mut self.marker
    }
    #[inline(always)]
    fn latch_marker(&mut self, marker: Marker) {
        self.marker = Some(marker);
        if self.marker_bits.is_none() {
            self.marker_bits = Some(self.bits_left);
        }
    }
    #[inline(always)]
    fn discard_buffered_bits(&mut self) {
        self.bits_left = 0;
        self.buffer = 0;
        self.aligned_buffer = 0;
        self.zeros_past_end = 0;
        self.marker_bits = Some(0);
    }
    #[inline(always)]
    fn eob_run(&mut self) -> &mut i32 {
        &mut self.eob_run
    }
    #[inline(always)]
    fn bits_left(&self) -> u8 {
        self.bits_left
    }

    #[inline(always)]
    fn marker_ends_data() -> bool {
        true
    }

    #[inline(always)]
    fn supports_mcu_checkpoint() -> bool {
        true
    }

    #[inline(always)]
    fn save_state(&self) -> HuffmanBitstreamState {
        HuffmanBitstreamState {
            buffer:                  self.buffer,
            aligned_buffer:          self.aligned_buffer,
            bits_left:               self.bits_left,
            marker:                  self.marker,
            marker_bits:             self.marker_bits,
            marker_padding_consumed: self.marker_padding_consumed,
            overread_by:             self.overread_by,
            zeros_past_end:          self.zeros_past_end,
            exhausted:               self.exhausted,
            stuffed_past_end:        self.stuffed_past_end,
            seen_eoi:                self.seen_eoi,
            eob_run:                 self.eob_run,
            insufficient_data:       self.insufficient_data,
            skip_mcu:                self.skip_mcu,
            corrupt_data:            self.corrupt_data
        }
    }

    #[inline(always)]
    fn restore_state(&mut self, state: HuffmanBitstreamState) {
        self.buffer = state.buffer;
        self.aligned_buffer = state.aligned_buffer;
        self.bits_left = state.bits_left;
        self.marker = state.marker;
        self.marker_bits = state.marker_bits;
        self.marker_padding_consumed = state.marker_padding_consumed;
        self.overread_by = state.overread_by;
        self.zeros_past_end = state.zeros_past_end;
        self.exhausted = state.exhausted;
        self.stuffed_past_end = state.stuffed_past_end;
        self.seen_eoi = state.seen_eoi;
        self.eob_run = state.eob_run;
        self.insufficient_data = state.insufficient_data;
        self.skip_mcu = state.skip_mcu;
        self.corrupt_data = state.corrupt_data;
    }

    #[inline(always)]
    fn snapshot_state(&self) -> BitstreamStateSnapshot {
        BitstreamStateSnapshot::Huffman(self.save_state())
    }

    #[inline(always)]
    fn restore_snapshot(&mut self, snapshot: BitstreamStateSnapshot) {
        match snapshot {
            BitstreamStateSnapshot::Huffman(s) => self.restore_state(s),
            BitstreamStateSnapshot::None => {}
            #[cfg(feature = "arith")]
            _ => unreachable!("Huffman stream given arithmetic snapshot")
        }
    }

    /// Refill the bit buffer by (a maximum of) 32 bits
    ///
    /// # Arguments
    ///  - `reader`:`&mut BufReader<R>`: A mutable reference to an underlying
    ///    File/Memory buffer containing a valid JPEG stream
    ///
    /// This function will only refill if `self.count` is less than 32
    #[inline(always)] // to many call sites? ( perf improvement by 4%)
    fn refill<T>(&mut self, reader: &mut ZReader<T>) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        // 32 bits is enough for a decode(16 bits) and receive_extend(max 16 bits)
        if self.bits_left < 32 {
            if self.marker.is_some() || self.seen_eoi {
                // found a marker, or we are in EOI
                // also we are in over-reading mode, where we fill it with zeroes

                // fill with zeroes
                self.fill_marker_zeros();
                return Ok(true);
            }

            if self.overread_by > 0 {
                if self.bits_left == 0 {
                    return Err(DecodeErrors::ExhaustedData);
                }
                // We already hit EOF while refilling. Continue consuming the buffered bits
                // but don't synthesize additional bytes from zero-fill.
                return Ok(true);
            }

            // we optimize for the case where we don't have 255 in the stream and have 4 bytes left
            // as it is the common case
            //
            // so we always read 4 bytes, if read_fixed_bytes errors out, the cursor is
            // guaranteed not to advance in case of failure (is this true), so
            // we revert the read later on (if we have 255), if this fails, we use the normal
            // byte at a time read

            if let Ok(bytes) = reader.read_fixed_bytes_or_error::<4>() {
                // we have 4 bytes to spare, read the 4 bytes into a temporary buffer
                // create buffer
                let msb_buf = u32::from_be_bytes(bytes);
                // check if we have 0xff
                if !has_byte(msb_buf, 255) {
                    self.bits_left += 32;
                    self.buffer <<= 32;
                    self.buffer |= u64::from(msb_buf);
                    self.aligned_buffer = self.buffer << (64 - self.bits_left);
                    return Ok(true);
                }

                reader.rewind(4)?;
            }
            // 4 refills, if all succeed the stream should contain enough bits to decode a
            // value
            for _ in 0..4 {
                if !self.refill_byte::<T, false>(reader)? {
                    return Ok(false);
                }
            }
            // Construct an MSB buffer whose top bits are the bitstream we are currently holding.
            self.aligned_buffer = if self.bits_left == 0 {
                0
            } else {
                self.buffer << (64 - self.bits_left)
            };
        }
        return Ok(true);
    }

    #[allow(
        clippy::many_single_char_names,
        clippy::cast_possible_truncation,
        clippy::cast_sign_loss
    )]
    #[inline(never)]
    fn decode_mcu_block_fast<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Arc<HuffmanTable>,
        ac_table: &mut Arc<HuffmanTable>, qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64],
        dc_prediction: &mut i32, _last_dc_diff: &mut i32
    ) -> i32
    where
        T: ZByteReaderTrait
    {
        if self.skip_mcu
            || self.marker.is_some()
            || self.seen_eoi
            || self.overread_by > 0
            || self.marker_bits.is_some()
        {
            return -1;
        }

        let Some(ac_lookup) = ac_table.ac_lookup.as_ref() else {
            return -1;
        };
        let strict = self.strict;

        let mut aligned_buffer = self.aligned_buffer;
        let mut bits_left = self.bits_left;

        macro_rules! sync_to_self {
            () => {
                self.aligned_buffer = aligned_buffer;
                self.bits_left = bits_left;
                self.buffer = if bits_left == 0 {
                    0
                } else {
                    aligned_buffer >> (64 - bits_left)
                };
            };
        }

        macro_rules! refill_32_dc {
            () => {
                if let Ok(bytes) = reader.read_fixed_bytes_or_error::<4>() {
                    let msb_buf = u32::from_be_bytes(bytes);
                    if !has_byte(msb_buf, 255) {
                        aligned_buffer |= u64::from(msb_buf) << (32 - bits_left);
                        bits_left += 32;
                    } else {
                        let _ = reader.rewind(4);
                        sync_to_self!();
                        return -1;
                    }
                } else {
                    sync_to_self!();
                    return -1;
                }
            };
        }

        macro_rules! refill_48_dc {
            () => {
                if let Ok(bytes) = reader.read_fixed_bytes_or_error::<6>() {
                    let v = u64::from_be_bytes([
                        0, 0, bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]
                    ]);
                    let x = v ^ 0x0000_FFFF_FFFF_FFFF;
                    if ((x.wrapping_sub(0x0000_0101_0101_0101)) & !x & 0x0000_8080_8080_8080) == 0 {
                        aligned_buffer |= v << (16 - bits_left);
                        bits_left += 48;
                    } else {
                        let _ = reader.rewind(6);
                        sync_to_self!();
                        return -1;
                    }
                } else {
                    refill_32_dc!();
                }
            };
        }

        macro_rules! refill_32 {
            ($pos:expr) => {
                if let Ok(bytes) = reader.read_fixed_bytes_or_error::<4>() {
                    let msb_buf = u32::from_be_bytes(bytes);
                    if !has_byte(msb_buf, 255) {
                        aligned_buffer |= u64::from(msb_buf) << (32 - bits_left);
                        bits_left += 32;
                    } else {
                        sync_to_self!();
                        match self.refill_slow_from_fast(reader, 4) {
                            Ok(true) => {
                                aligned_buffer = self.aligned_buffer;
                                bits_left = self.bits_left;
                            }
                            Ok(false) => return -(($pos as i32) + 2),
                            Err(_) => return -101,
                        }
                    }
                } else {
                    sync_to_self!();
                    return -(($pos as i32) + 200);
                }
            };
        }

        // Refill 6 bytes (48 bits) whenever bits_left < 16 (cuts refills by 33%).
        macro_rules! refill_48 {
            ($pos:expr) => {
                if let Ok(bytes) = reader.read_fixed_bytes_or_error::<6>() {
                    let v = u64::from_be_bytes([
                        0, 0, bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]
                    ]);
                    let x = v ^ 0x0000_FFFF_FFFF_FFFF;
                    if ((x.wrapping_sub(0x0000_0101_0101_0101)) & !x & 0x0000_8080_8080_8080) == 0 {
                        aligned_buffer |= v << (16 - bits_left);
                        bits_left += 48;
                    } else {
                        sync_to_self!();
                        match self.refill_slow_from_fast(reader, 6) {
                            Ok(true) => {
                                aligned_buffer = self.aligned_buffer;
                                bits_left = self.bits_left;
                            }
                            Ok(false) => return -(($pos as i32) + 2),
                            Err(_) => return -101,
                        }
                    }
                } else {
                    refill_32!($pos);
                }
            };
        }

        // Decode DC (needs up to 16 + 15 = 31 bits).
        if bits_left < 16 {
            refill_48_dc!();
        } else if bits_left < 32 {
            refill_32_dc!();
        }

        let dc_idx = (aligned_buffer >> (64 - HUFF_LOOKAHEAD)) as usize;
        let dc_entry = dc_table.lookup[dc_idx];
        let mut dc_len = dc_entry >> HUFF_LOOKAHEAD;
        let mut dc_sym = dc_entry & ((1 << HUFF_LOOKAHEAD) - 1);
        if dc_len > i32::from(HUFF_LOOKAHEAD) {
            let peek16 = (aligned_buffer >> 48) as i32;
            while dc_len < 17 {
                if peek16 < dc_table.maxcode[dc_len as usize] {
                    break;
                }
                dc_len += 1;
            }
            if dc_len == 17 {
                sync_to_self!();
                return -1;
            }
            dc_sym = i32::from(
                dc_table.values
                    [(((peek16 >> (16 - dc_len)) + dc_table.offset[dc_len as usize]) & 0xFF) as usize]
            );
        }
        if dc_sym > 15 {
            sync_to_self!();
            return -1;
        }
        aligned_buffer <<= dc_len as u8;
        bits_left -= dc_len as u8;

        if dc_sym != 0 {
            let s = dc_sym as u8;
            let val = (aligned_buffer >> (64 - s)) as i32;
            let sign_mask = (aligned_buffer as i64) >> 63;
            aligned_buffer <<= s;
            bits_left -= s;
            dc_sym = val + ((!sign_mask) as i32 & ((-1_i32 << s) + 1));
        }
        let saved_dc_pred = *dc_prediction;
        *dc_prediction = saved_dc_pred.wrapping_add(dc_sym);
        block[0] = dc_prediction.wrapping_mul(qt_table[0]);

        // Decode AC coefficients.
        // Fast-AC needs at most HUFF_LOOKAHEAD (10) bits, so only refill when bits_left < 16.
        let mut pos: usize = 1;
        let mut last_nz: usize = 1;
        while pos < 64 {
            if bits_left < 16 {
                refill_48!(pos);
            }

            let idx = (aligned_buffer >> (64 - HUFF_LOOKAHEAD)) as usize;
            let fast_ac = ac_lookup[idx];

            if fast_ac != 0 {
                let drop_n = (fast_ac & 15) as u8;
                aligned_buffer <<= drop_n;
                bits_left -= drop_n;
                pos += ((fast_ac >> 4) & 15) as usize;
                if strict && pos > 63 {
                    sync_to_self!();
                    return -100;
                }
                let t_pos = UN_ZIGZAG[pos] & 63;
                block[t_pos] = i32::from(fast_ac >> 8).wrapping_mul(qt_table[t_pos]);
                pos += 1;
                last_nz = pos;
            } else {
                if bits_left < 32 {
                    refill_32!(pos);
                }
                let idx = (aligned_buffer >> (64 - HUFF_LOOKAHEAD)) as usize;
                let entry = ac_table.lookup[idx];
                let mut code_length = entry >> HUFF_LOOKAHEAD;
                let mut symbol = entry & ((1 << HUFF_LOOKAHEAD) - 1);
                if code_length > i32::from(HUFF_LOOKAHEAD) {
                    let peek16 = (aligned_buffer >> 48) as i32;
                    while code_length < 17 {
                        if peek16 < ac_table.maxcode[code_length as usize] {
                            break;
                        }
                        code_length += 1;
                    }
                    if code_length == 17 {
                        sync_to_self!();
                        return -((pos as i32) + 200);
                    }
                    symbol = i32::from(
                        ac_table.values[(((peek16 >> (16 - code_length))
                            + ac_table.offset[code_length as usize])
                            & 0xFF) as usize]
                    );
                }
                aligned_buffer <<= code_length as u8;
                bits_left -= code_length as u8;

                let r = symbol >> 4;
                let s = symbol & 15;

                if s != 0 {
                    let s_u8 = s as u8;
                    let val = (aligned_buffer >> (64 - s_u8)) as i32;
                    let sign_mask = (aligned_buffer as i64) >> 63;
                    aligned_buffer <<= s_u8;
                    bits_left -= s_u8;
                    pos += r as usize;
                    if strict && pos > 63 {
                        sync_to_self!();
                        return -100;
                    }
                    let coeff = val + ((!sign_mask) as i32 & ((-1_i32 << s_u8) + 1));
                    let t_pos = UN_ZIGZAG[pos] & 63;
                    block[t_pos] = coeff.wrapping_mul(qt_table[t_pos]);
                    pos += 1;
                    last_nz = pos;
                } else if r != 15 {
                    sync_to_self!();
                    return last_nz as i32;
                } else {
                    pos += 16;
                }
            }
        }

        sync_to_self!();
        last_nz.min(64) as i32
    }

    #[cold]
    #[inline(never)]
    fn decode_mcu_block_resume_ac<T>(
        &mut self, reader: &mut ZReader<T>, ac_table: &mut Arc<HuffmanTable>,
        qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64], code: i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        if code == -100 {
            return Err(DecodeErrors::FormatStatic(
                "AC coefficient run past the end of the block"
            ));
        }
        if code == -101 {
            return Err(DecodeErrors::Format(
                "Unknown marker in bit stream".to_string()
            ));
        }
        if code <= -200 {
            let resume_pos = ((-code) - 200) as usize;
            return self.decode_mcu_block_slow_ac(reader, ac_table, qt_table, block, resume_pos, false);
        }
        let resume_pos = ((-code) - 2) as usize;
        self.decode_mcu_block_slow_ac(reader, ac_table, qt_table, block, resume_pos, true)
    }

    /// Decode a Minimum Code Unit(MCU) as quickly as possible
    ///
    /// # Arguments
    /// - reader: The bitstream from where we read more bits.
    /// - dc_table: The Huffman table used to decode the DC coefficient
    /// - ac_table: The Huffman table used to decode AC values
    /// - block: A memory region where we will write out the decoded values
    /// - DC prediction: Last DC value for this component
    ///
    #[allow(
        clippy::many_single_char_names,
        clippy::cast_possible_truncation,
        clippy::cast_sign_loss
    )]
    #[cold]
    #[inline(never)]
    fn decode_mcu_block<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Arc<HuffmanTable>,
        ac_table: &mut Arc<HuffmanTable>, qt_table: &[i32; DCT_BLOCK], block: &mut [i32; 64],
        dc_prediction: &mut i32, last_dc_diff: &mut i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        if self.skip_mcu {
            return Ok(0);
        }
        let fast = self.decode_mcu_block_fast(
            reader,
            dc_table,
            ac_table,
            qt_table,
            block,
            dc_prediction,
            last_dc_diff
        );
        if fast >= 0 {
            return Ok(fast as u16);
        }
        if fast <= -2 {
            return self.decode_mcu_block_resume_ac(reader, ac_table, qt_table, block, fast);
        }
        self.decode_mcu_block_slow(reader, dc_table, ac_table, qt_table, block, dc_prediction)
    }

    /// Advance the bitstream over a block but ignore the data contained.
    ///
    /// This updates DC prediction but we never dequantize and we never do any Zig-Zag translation
    /// either. Still returns the index of the last component read.
    fn discard_mcu_block<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Arc<HuffmanTable>,
        ac_table: &mut Arc<HuffmanTable>, _last_dc_diff: &mut i32
    ) -> Result<u16, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        // Get fast AC table as a reference before we enter the hot path
        let ac_lookup = ac_table.ac_lookup.as_ref().unwrap();

        let (mut symbol, mut r, mut fast_ac);
        // Decode AC coefficients
        let mut pos: usize = 1;
        if self.skip_mcu {
            return Ok(0);
        }
        if self.strict && self.bits_left < 1 && self.marker.is_some() {
            return Err(DecodeErrors::FormatStatic("Premature marker in JPEG scan"));
        }

        // decode DC, dc prediction will contain the value
        self.discard_dc(reader, dc_table)?;

        while pos < 64 {
            self.refill(reader)?;
            symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
            fast_ac = ac_lookup[symbol as usize];
            symbol = ac_table.lookup[symbol as usize];

            if fast_ac != 0 {
                //  FAST AC path
                pos += ((fast_ac >> 4) & 15) as usize; // run
                                                       // nothing is written, but strict mode must reject the same streams
                self.ac_position(pos)?;
                self.drop_bits((fast_ac & 15) as u8);
                pos += 1;
            } else {
                decode_huff!(self, symbol, ac_table);

                r = symbol >> 4;
                symbol &= 15;

                if symbol != 0 {
                    pos += r as usize;
                    self.ac_position(pos)?;
                    // Advance over bits but ignore.
                    let _ = self.get_bits(symbol as u8);

                    pos += 1;
                } else if r != 15 {
                    return self.finish_block(pos as u16);
                } else {
                    pos += 16;
                }
            }
        }

        return self.finish_block(64);
    }

    /// Decode a DC block
    #[allow(clippy::cast_possible_truncation)]
    #[inline]
    fn decode_prog_dc_first<T>(
        &mut self, reader: &mut ZReader<T>, dc_table: &mut Arc<HuffmanTable>, block: &mut i16,
        dc_prediction: &mut i32, _last_dc_diff: &mut i32, suspend_at_eof: bool
    ) -> Result<(), DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        if suspend_at_eof {
            *dc_prediction =
                dc_prediction.wrapping_add(self.decode_progressive_dc(reader, dc_table)?);
        } else {
            self.decode_dc(reader, dc_table, dc_prediction)?;
        }
        *block = (*dc_prediction as i16).wrapping_mul(self.successive_low_mask);
        return Ok(());
    }
    #[inline]
    fn decode_prog_dc_refine<T>(
        &mut self, reader: &mut ZReader<T>, block: &mut i16
    ) -> Result<(), DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        // refinement scan
        if self.bits_left < 1 {
            self.refill(reader)?;
            // if we find a marker, it may happens we don't refill.
            // So let's confirm again that refill worked
            if self.bits_left < 1 {
                return Err(DecodeErrors::Format(
                    "Marker found where not expected in refine bit".to_string()
                ));
            }
        }

        if self.get_bit() == 1 {
            *block = block.wrapping_add(self.successive_low_mask);
        }

        Ok(())
    }

    fn decode_mcu_ac_first<T>(
        &mut self, reader: &mut ZReader<T>, ac_table: &mut Arc<HuffmanTable>, block: &mut [i16; 64]
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        let fast_ac = ac_table.ac_lookup.as_ref().unwrap();
        let bit = self.successive_low_mask;

        let mut k = self.spec_start as usize;
        let (mut symbol, mut r, mut fac);

        // EOB runs are handled in mcu_prog.rs
        'block: loop {
            self.refill(reader)?;
            // Check for marker in the stream

            symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
            fac = fast_ac[symbol as usize];
            symbol = ac_table.lookup[symbol as usize];

            if fac != 0 {
                // fast ac path
                k += ((fac >> 4) & 15) as usize; // run
                block[UN_ZIGZAG[self.ac_position(k)?] & 63] = (fac >> 8).wrapping_mul(bit); // value
                self.drop_bits((fac & 15) as u8);
                k += 1;
            } else {
                decode_huff!(self, symbol, ac_table);

                r = symbol >> 4;
                symbol &= 15;

                if symbol != 0 {
                    k += r as usize;
                    r = self.get_bits(symbol as u8);
                    symbol = huff_extend(r, symbol);
                    block[UN_ZIGZAG[self.ac_position(k)?] & 63] = (symbol as i16).wrapping_mul(bit);
                    k += 1;
                } else {
                    if r != 15 {
                        self.eob_run = 1 << r;
                        self.eob_run += self.get_bits(r as u8);
                        self.eob_run -= 1;
                        break;
                    }

                    k += 16;
                }
            }

            if k > self.spec_end as usize {
                break 'block;
            }
        }
        return Ok(true);
    }
    #[allow(clippy::too_many_lines)]
    fn decode_mcu_ac_refine<T>(
        &mut self, reader: &mut ZReader<T>, table: &mut Arc<HuffmanTable>, block: &mut [i16; 64]
    ) -> Result<bool, DecodeErrors>
    where
        T: ZByteReaderTrait
    {
        let bit = self.successive_low_mask;

        let mut k = self.spec_start;
        let (mut symbol, mut r);

        if self.eob_run == 0 {
            'no_eob: loop {
                // Decode a coefficient from the bit stream
                self.refill(reader)?;

                symbol = self.peek_bits::<HUFF_LOOKAHEAD>();
                symbol = table.lookup[symbol as usize];

                decode_huff!(self, symbol, table);

                r = symbol >> 4;
                symbol &= 15;

                if symbol == 0 {
                    if r != 15 {
                        // EOB run is 2^r + bits
                        self.eob_run = 1 << r;
                        self.eob_run += self.get_bits(r as u8);
                        // EOB runs are handled by the eob logic
                        break 'no_eob;
                    }
                } else {
                    // libjpeg-turbo also doesn't return an error here, so let's also warn.
                    if symbol != 1 {
                        warn!("Bad Huffman code, corrupt JPEG?");
                    }
                    // get sign bit
                    // We assume we have enough bits, which should be correct for sane images
                    // since we refill by 32 above
                    if self.get_bit() == 1 {
                        symbol = i32::from(bit);
                    } else {
                        symbol = i32::from(-bit);
                    }
                }

                // Advance over already nonzero coefficients  appending
                // correction bits to the non-zeroes.
                // A correction bit is 1 if the absolute value of the coefficient must be increased

                if k <= self.spec_end {
                    'advance_nonzero: loop {
                        let coefficient = &mut block[UN_ZIGZAG[k as usize & 63] & 63];

                        if *coefficient != 0 {
                            if self.bits_left < 1 {
                                self.refill(reader)?;
                                if self.bits_left < 1 && self.marker.is_some() {
                                    return Err(DecodeErrors::Format(
                                        "Marker found where not expected in refine bit".to_string()
                                    ));
                                }
                            }
                            if self.get_bit() == 1 && (*coefficient & bit) == 0 {
                                if *coefficient > 0 {
                                    *coefficient = coefficient.wrapping_add(bit);
                                } else {
                                    *coefficient = coefficient.wrapping_sub(bit);
                                }
                            }
                        } else {
                            r -= 1;

                            if r < 0 {
                                // reached target zero coefficient.
                                break 'advance_nonzero;
                            }
                        }

                        if k == self.spec_end {
                            break 'advance_nonzero;
                        }

                        k += 1;
                    }
                }

                if symbol != 0 {
                    let pos = UN_ZIGZAG[k as usize & 63];
                    // output new non-zero coefficient.
                    block[pos & 63] = symbol as i16;
                }

                k += 1;

                if k > self.spec_end {
                    break 'no_eob;
                }
            }
        }
        if self.eob_run > 0 {
            // only run if block does not consists of purely zeroes
            //
            // Zero the DC term and OR all 64 coefficients together: a whole-block fold
            // vectorizes cleanly, unlike `&block[1..] != &[0; 63]` (a 126-byte memcmp call)
            // or a 63-element fold.
            let dc_term = block[0];
            block[0] = 0;
            let any_nonzero = block
                .iter()
                .fold(0, |acc, &coefficient| acc | coefficient)
                != 0;
            block[0] = dc_term;
            if any_nonzero {
                self.refill(reader)?;

                while k <= self.spec_end {
                    let coefficient = &mut block[UN_ZIGZAG[k as usize & 63] & 63];

                    if *coefficient != 0 {
                        // Zero coefficients consume no correction bit, so do not refill for them.
                        if self.bits_left < 1 {
                            self.refill(reader)?;
                        }
                        if self.get_bit() == 1 {
                            // check if we already modified it, if so do nothing, otherwise
                            // append the correction bit.
                            if (*coefficient & bit) == 0 {
                                if *coefficient >= 0 {
                                    *coefficient = coefficient.wrapping_add(bit);
                                } else {
                                    *coefficient = coefficient.wrapping_sub(bit);
                                }
                            }
                        }
                    }
                    k += 1;
                }
            }
            // count a block completed in EOB run
            self.eob_run -= 1;
        }

        return Ok(true);
    }

    fn update_progressive_params(&mut self, _ah: u8, al: u8, spec_start: u8, spec_end: u8) {
        self.successive_low_mask = 1i16 << al;
        self.spec_start = spec_start;
        self.spec_end = spec_end;
    }

    /// Reset the stream if we have a restart marker
    ///
    /// Restart markers indicate drop those bits in the stream and zero out
    /// everything
    #[cold]
    fn reset(&mut self) {
        self.insufficient_data = false;
        self.skip_mcu = false;
        self.bits_left = 0;
        self.marker = None;
        self.marker_bits = None;
        self.marker_padding_consumed = false;
        self.buffer = 0;
        self.aligned_buffer = 0;
        self.eob_run = 0;
        // the zeros went with the buffer
        self.zeros_past_end = 0;
        self.corrupt_data = false;
    }
}

/// Do the equivalent of JPEG HUFF_EXTEND
#[inline(always)]
fn huff_extend(x: i32, s: i32) -> i32 {
    // if x<s return x else return x+offset[s] where offset[s] = ( (-1<<s)+1)
    (x) + ((((x) - (1 << ((s) - 1))) >> 31) & (((-1) << (s)) + 1))
}

const fn has_zero(v: u32) -> bool {
    // Retrieved from Stanford bithacks
    // @ https://graphics.stanford.edu/~seander/bithacks.html#ZeroInWord
    return !((((v & 0x7F7F_7F7F) + 0x7F7F_7F7F) | v) | 0x7F7F_7F7F) != 0;
}

const fn has_byte(b: u32, val: u8) -> bool {
    // Retrieved from Stanford bithacks
    // @ https://graphics.stanford.edu/~seander/bithacks.html#ZeroInWord
    has_zero(b ^ ((!0_u32 / 255) * (val as u32)))
}

#[cfg(test)]
mod marker_padding_tests {
    use alloc::sync::Arc;
    use alloc::vec::Vec;

    use zune_core::bytestream::{ZByteIoError, ZByteReaderTrait, ZCursor, ZReader, ZSeekFrom};

    use super::{BitStream, BitStreamHuffman};
    use crate::errors::DecodeErrors;
    use crate::huffman::HuffmanTable;
    use crate::marker::Marker;

    struct NoEofPollReader<'a>(ZCursor<&'a [u8]>);

    impl ZByteReaderTrait for NoEofPollReader<'_> {
        fn read_byte_no_error(&mut self) -> u8 {
            self.0.read_byte_no_error()
        }
        fn read_exact_bytes(&mut self, buf: &mut [u8]) -> Result<(), ZByteIoError> {
            self.0.read_exact_bytes(buf)
        }
        fn read_bytes(&mut self, buf: &mut [u8]) -> Result<usize, ZByteIoError> {
            self.0.read_bytes(buf)
        }
        fn peek_bytes(&mut self, buf: &mut [u8]) -> Result<usize, ZByteIoError> {
            self.0.peek_bytes(buf)
        }
        fn peek_exact_bytes(&mut self, buf: &mut [u8]) -> Result<(), ZByteIoError> {
            self.0.peek_exact_bytes(buf)
        }
        fn z_seek(&mut self, from: ZSeekFrom) -> Result<u64, ZByteIoError> {
            self.0.z_seek(from)
        }
        fn is_eof(&mut self) -> Result<bool, ZByteIoError> {
            panic!("refill_byte must not call reader.eof()");
        }
        fn z_position(&mut self) -> Result<u64, ZByteIoError> {
            self.0.z_position()
        }
        fn read_remaining(&mut self, sink: &mut Vec<u8>) -> Result<usize, ZByteIoError> {
            self.0.read_remaining(sink)
        }
    }

    #[test]
    fn fast_ac_matches_slow_lookup_across_refill_threshold() {
        let mut dc_codes = [0; 17];
        dc_codes[1] = 1;
        let mut ac_codes = dc_codes;
        ac_codes[2] = 1;
        let mut ac_values = [0; 256];
        ac_values[0] = 0x01;
        // DC=0, AC=(run=0,size=1), then EOB. Exercise both receive signs.
        for prefix in [0b00110_u64, 0b00010_u64] {
            for bits_left in [5, 31, 32, 33, 63] {
                let mut results = Vec::new();
                for fast in [true, false] {
                    let mut dc =
                        Arc::new(HuffmanTable::new(&dc_codes, [0; 256], true, false).unwrap());
                    let mut ac_table =
                        HuffmanTable::new(&ac_codes, ac_values, false, false).unwrap();
                    if !fast {
                        ac_table.ac_lookup.as_mut().unwrap().fill(0);
                    }
                    let mut ac = Arc::new(ac_table);
                    let bytes = [0xFF, 0x00, 0xFF, 0xD9];
                    let mut reader = ZReader::new(ZCursor::new(&bytes));
                    let mut stream = BitStreamHuffman::new();
                    stream.bits_left = bits_left;
                    stream.buffer = (prefix << (bits_left - 5)) | ((1_u64 << (bits_left - 5)) - 1);
                    stream.aligned_buffer = stream.buffer << (64 - bits_left);
                    let mut block = [0; 64];
                    let length = stream
                        .decode_mcu_block(
                            &mut reader,
                            &mut dc,
                            &mut ac,
                            &[7; 64],
                            &mut block,
                            &mut 11,
                            &mut 0
                        )
                        .unwrap();
                    assert_eq!(length, 2);
                    assert_eq!(block[0], 77);
                    assert_eq!(block[1], if prefix == 0b00110 { 7 } else { -7 });
                    assert!(block[2..].iter().all(|&coefficient| coefficient == 0));
                    results.push((
                        block,
                        stream.bits_left,
                        stream.aligned_buffer >> (64 - stream.bits_left),
                        stream.marker,
                        stream.marker_bits,
                        stream.marker_padding_consumed,
                        stream.overread_by,
                        reader.position().unwrap()
                    ));
                }
                assert_eq!(results[0], results[1]);
            }
        }
    }

    #[test]
    fn marker_prefetch_and_consumption_survive_checkpoint_restore() {
        let bytes = [0x00, 0xFF, 0xD9];
        let mut reader = ZReader::new(ZCursor::new(&bytes));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        stream.refill(&mut reader).unwrap();
        assert!(!stream.consumed_marker_padding());
        let checkpoint = stream.save_state();
        stream.drop_bits(8);
        assert!(!stream.consumed_marker_padding());
        stream.get_bits(1);
        assert!(stream.consumed_marker_padding());
        assert!(stream.insufficient_data);
        stream.restore_state(checkpoint);
        assert!(!stream.consumed_marker_padding());
        assert!(!stream.insufficient_data);
        stream.get_bits(8);
        assert!(!stream.consumed_marker_padding());
        stream.get_bits(1);
        assert!(stream.consumed_marker_padding());
        stream.reset();
        assert!(!stream.consumed_marker_padding());
        assert!(!stream.insufficient_data);
    }

    #[test]
    fn refill_byte_avoids_eof_polling_across_stuffing_eoi_and_truncation() {
        // Stuffed 0xFF 0x00 followed by EOI (0xFF 0xD9).
        let with_eoi = [0xFF, 0x00, 0x42, 0xFF, 0xD9];
        let mut reader = ZReader::new(NoEofPollReader(ZCursor::new(&with_eoi)));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        stream.refill_progressive_dc(&mut reader).unwrap();
        assert_eq!(stream.marker, Some(Marker::EOI));
        assert_eq!(stream.marker_bits, Some(16));
        assert_eq!(stream.overread_by, 0);

        // Truncated entropy without EOI: SUSPEND returns ExhaustedData, non-suspend records overread.
        let truncated = [0x42, 0x10];
        let mut reader = ZReader::new(NoEofPollReader(ZCursor::new(&truncated)));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        assert!(matches!(
            stream.refill_progressive_dc(&mut reader),
            Err(DecodeErrors::ExhaustedData)
        ));

        let mut reader = ZReader::new(NoEofPollReader(ZCursor::new(&truncated)));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        stream.refill(&mut reader).unwrap();
        assert_eq!(stream.overread_by, 2);
        assert_eq!(stream.zeros_past_end, 16);
        assert!(!stream.consumed_past_end());
        stream.drop_bits(16);
        assert!(!stream.consumed_past_end());
        stream.drop_bits(1);
        assert!(stream.consumed_past_end());

        // Trailing 0xFF at EOF sets stuffed_past_end on non-suspend and ExhaustedData on suspend.
        let trailing_ff = [0xFF];
        let mut reader = ZReader::new(NoEofPollReader(ZCursor::new(&trailing_ff)));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        assert!(matches!(
            stream.refill_progressive_dc(&mut reader),
            Err(DecodeErrors::ExhaustedData)
        ));

        let mut reader = ZReader::new(NoEofPollReader(ZCursor::new(&trailing_ff)));
        let mut stream = BitStreamHuffman::new_progressive(0, 0, 0);
        stream.refill(&mut reader).unwrap();
        assert!(stream.stuffed_past_end);
        assert!(stream.overread_by > 0);
        assert!(stream.consumed_past_end());
    }
}

// mod tests {
//     use zune_core::bytestream::ZCursor;
//     use zune_core::colorspace::ColorSpace;
//     use zune_core::options::DecoderOptions;
//
//     use crate::JpegDecoder;
//
//     #[test]
//     fn test_image() {
//         let img = "/Users/etemesi/Downloads/test_IDX_45_RAND_168601280367171438891916_minimized_837.jpg";
//         let data = std::fs::read(img).unwrap();
//         let options = DecoderOptions::new_cmd().jpeg_set_out_colorspace(ColorSpace::RGB);
//         let mut decoder = JpegDecoder::new_with_options(ZCursor::new(&data[..]), options);
//
//         decoder.decode().unwrap();
//         println!("{:?}", decoder.options.jpeg_get_out_colorspace())
//     }
// }
