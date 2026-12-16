// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Minimal C++ wrapper for jxl-rs decoder.

chromium::import! {
    "//base:safe_conversions";
}

mod gain_map;

use jxl::api::ExtraChannel;
use jxl::api::{
    check_signature, AlphaMode, Endianness, Event, JxlAuxBoxType, JxlBasicInfo, JxlColorEncoding,
    JxlColorProfile, JxlColorType, JxlDataFormat, JxlDecoder, JxlDecoderOptions, JxlOutputBuffer,
    JxlParallelRunner, JxlParallelRunnerFun, JxlPixelFormat, JxlSignature, VisibleFrameInfo,
};
use safe_conversions::IntCast;
use std::sync::Mutex;

#[cxx::bridge(namespace = "blink::jxl_rs")]
mod ffi {
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum JxlRsStatus {
        Success = 0,
        Error = 1,
        NeedMoreInput = 2,
    }

    #[derive(Debug, Clone, Copy)]
    enum JxlRsPixelFormat {
        Rgba8 = 0,
        Rgba16 = 1,
        RgbaF16 = 2,
        RgbaF32 = 3,
        Bgra8 = 4,
    }

    #[derive(Debug, Clone)]
    struct JxlRsBasicInfo {
        width: u32,
        height: u32,
        bits_per_sample: u32,
        num_extra_channels: u32,
        has_black_channel: bool,
        has_alpha: bool,
        alpha_premultiplied: bool,
        have_animation: bool,
        animation_loop_count: u32,
        animation_tps_numerator: u32,
        animation_tps_denominator: u32,
        uses_original_profile: bool,
        orientation: u32,
        is_grayscale: bool,
        intensity_target: f32,
    }

    /// Result of a process call.
    #[derive(Debug, Clone)]
    struct JxlRsProcessResult {
        status: JxlRsStatus,
        bytes_consumed: usize,
    }

    /// Information about a single visible frame discovered by the scanner.
    #[derive(Debug, Clone, Default)]
    struct JxlRsVisibleFrameInfo {
        /// Duration in milliseconds.
        duration_ms: f64,
        /// Whether this frame can be decoded independently (no dependencies).
        is_keyframe: bool,
        /// Whether this is the last frame in the codestream.
        is_last: bool,
    }

    /// The contents of a `jhgm` HDR gain map box.
    #[derive(Debug, Clone, Default)]
    struct JxlRsGainMap {
        /// ISO 21496-1 gain map metadata.
        metadata: Vec<u8>,
        /// The gain map image, itself a JPEG XL codestream.
        gain_map: Vec<u8>,
        /// ICC profile of the alternate image, empty when the gain map math
        /// uses the base image's color profile.
        alternate_icc: Vec<u8>,
    }

    extern "Rust" {
        /// Decoder type
        type JxlRsDecoder;

        /// Unlike `jxl_rs_decoder_create`, the decoder created by
        /// `jxl_rs_scan_decoder_create` cannot decode pixels. This
        /// makes the decoder significantly faster to use for
        /// scanning image metadata such as frame counts and timestamps.
        fn jxl_rs_scan_decoder_create(pixel_limit: u64) -> Box<JxlRsDecoder>;
        fn jxl_rs_decoder_create(pixel_limit: u64, premultiply_alpha: bool) -> Box<JxlRsDecoder>;
        fn jxl_rs_signature_check(data: &[u8]) -> bool;

        /// Set the output pixel format. Must be called after getting basic
        /// info.
        fn set_pixel_format(
            self: &mut JxlRsDecoder,
            format: JxlRsPixelFormat,
            num_extra_channels: u32,
        ) -> bool;

        // Advance the decoder's state.
        fn process(
            self: &mut JxlRsDecoder,
            data: &[u8],
            buffer: &mut [u8],
            width: u32,
            height: u32,
            row_stride: usize,
        ) -> JxlRsProcessResult;

        /// Flush whatever pixels have been decoded so far into the buffer.
        /// Used for progressive rendering.
        fn flush_pixels(
            self: &mut JxlRsDecoder,
            buffer: &mut [u8],
            width: u32,
            height: u32,
            row_stride: usize,
        ) -> JxlRsProcessResult;

        /// Whether basic info has been parsed.
        fn has_basic_info(self: &JxlRsDecoder) -> bool;

        /// Get basic info (valid after has_basic_info returns true).
        fn get_basic_info(self: &JxlRsDecoder) -> JxlRsBasicInfo;

        /// Get ICC profile data (valid after has_basic_info returns true).
        /// Returns an empty slice if no embedded ICC profile exists.
        /// `mut` because the ICC profile is cached between calls.
        fn get_icc_profile(self: &mut JxlRsDecoder) -> &[u8];

        /// Check if more frames are available.
        fn has_more_frames(self: &JxlRsDecoder) -> bool;

        /// Seek the decoder to a specific frame discovered by the scanner.
        /// Looks up the full seek target from the scanner's internal data
        /// and configures the decoder. Returns the file byte offset to start
        /// feeding input from, or `u64::MAX` if the seek failed.
        fn jxl_rs_seek_decoder_to_frame(
            scanner: &JxlRsDecoder,
            decoder: &mut JxlRsDecoder,
            index: usize,
        ) -> u64;

        /// Returns the file byte offset that `jxl_rs_seek_decoder_to_frame`
        /// would rewind to for `index`, without moving the decoding decoder.
        /// Rewinds the scanner's parser state; the scanner's frame list is
        /// preserved, but a partially scanned scanner must be replayed from
        /// the start before it can scan new data again. Returns `u64::MAX` on
        /// error.
        fn jxl_rs_probe_decode_start(scanner: &mut JxlRsDecoder, index: usize) -> u64;

        /// Number of visible frames discovered so far.
        fn frame_count(self: &JxlRsDecoder) -> usize;

        /// Get info for a specific frame index.
        fn get_frame_info(self: &JxlRsDecoder, index: usize) -> JxlRsVisibleFrameInfo;

        /// The gain map of the `jhgm` box of the container the scanning
        /// decoder has been parsing, with an empty `gain_map` if it holds
        /// none. `remaining_input` is the rest of the container, which ends
        /// the input of this decoder.
        fn gain_map(self: &mut JxlRsDecoder, remaining_input: &[u8]) -> JxlRsGainMap;

    }

    unsafe extern "C++" {
        include!("third_party/rust/jxl/v0_8/wrapper/parallel_runner.h");

        /// C++ `void` (aliased as `c_void` in parallel_runner.h), so that
        /// opaque context pointers can be spelled `void*` on the C++ side.
        /// cxx has no built-in `c_void` support (dtolnay/cxx#1049).
        type c_void;

        #[cxx_name = "ParallelThreadCount"]
        fn parallel_thread_count() -> usize;

        /// Runs `task(context, index)` for every `index` in
        /// `[0, num_tasks)`, potentially in parallel on the Chromium thread
        /// pool, and blocks until all tasks completed.
        #[cxx_name = "RunParallelTasks"]
        unsafe fn run_parallel_tasks(
            num_tasks: usize,
            context: *mut c_void,
            task: unsafe fn(*mut c_void, usize),
        );
    }
}

use ffi::*;

pub struct JxlRsDecoder {
    decoder: JxlDecoder,
    pixel_format: Option<JxlPixelFormat>,
    icc_profile: Vec<u8>,
    /// Mirrors the `has_more_frames` flag of the most recent
    /// `Event::FrameComplete` (or `Event::Complete`). Defaults to true so
    /// callers keep scanning until the decoder reports otherwise.
    has_more_frames: bool,
}

/// Shared state between `ChromiumParallelRunner` and the tasks it spawns on
/// the Chromium thread pool.
struct ParallelTaskContext<'a, 'b> {
    fun: &'a JxlParallelRunnerFun<'b>,
    error: Mutex<Option<jxl::error::Error>>,
}

fn run_parallel_task(context: *mut c_void, task_index: usize) {
    // SAFETY: `context` points to the `ParallelTaskContext` created in
    // `ChromiumParallelRunner::run_ordered`, which outlives the (synchronous)
    // `run_parallel_tasks` call that invokes this function.
    let context = unsafe { &*(context as *const ParallelTaskContext) };
    if context.error.lock().unwrap().is_some() {
        // A previous task failed; skip the remaining work.
        return;
    }
    if let Err(e) = (context.fun)(task_index) {
        let mut error = context.error.lock().unwrap();
        if error.is_none() {
            *error = Some(e);
        }
    }
}

/// `JxlParallelRunner` implementation backed by the Chromium thread pool
/// (`base::PostJob`, see parallel_runner.cc).
struct ChromiumParallelRunner;

impl JxlParallelRunner for ChromiumParallelRunner {
    fn run(&mut self, num: usize, fun: &JxlParallelRunnerFun<'_>) -> Result<(), jxl::error::Error> {
        self.run_ordered(num, None, fun)
    }

    fn num_threads(&self) -> usize {
        parallel_thread_count()
    }

    fn run_ordered(
        &mut self,
        num: usize,
        _max_threads: Option<usize>,
        fun: &JxlParallelRunnerFun<'_>,
    ) -> Result<(), jxl::error::Error> {
        let context = ParallelTaskContext { fun, error: Mutex::new(None) };
        // SAFETY: `run_parallel_tasks` invokes the callback synchronously, so
        // `context` remains valid for the duration of every callback.
        unsafe {
            run_parallel_tasks(
                num,
                &context as *const ParallelTaskContext as *mut c_void,
                run_parallel_task,
            );
        }
        match context.error.into_inner().unwrap() {
            Some(e) => Err(e),
            None => Ok(()),
        }
    }
}

fn jxl_rs_scan_decoder_create(sample_limit: u64) -> Box<JxlRsDecoder> {
    let mut opts = JxlDecoderOptions::default();
    opts.scan_frames_only = true;
    opts.request_aux_boxes = vec![JxlAuxBoxType::HDR_GAIN_MAP];
    opts.adjust_orientation = false;
    if sample_limit > 0 {
        // Saturate: a limit too large for `usize` just means "no smaller
        // limit", whereas truncating could make it arbitrarily small.
        opts.sample_limit = Some(sample_limit.saturating_as::<usize>());
    }

    Box::new(JxlRsDecoder {
        decoder: JxlDecoder::new(opts),
        pixel_format: None,
        icc_profile: Vec::new(),
        has_more_frames: true,
    })
}

fn jxl_rs_decoder_create(sample_limit: u64, premultiply_alpha: bool) -> Box<JxlRsDecoder> {
    let mut opts = JxlDecoderOptions::default();
    if premultiply_alpha {
        opts.alpha_mode = AlphaMode::Premultiplied;
    }
    opts.adjust_orientation = false;
    if sample_limit > 0 {
        // See `jxl_rs_scan_decoder_create()`.
        opts.sample_limit = Some(sample_limit.saturating_as::<usize>());
    }

    Box::new(JxlRsDecoder {
        decoder: JxlDecoder::new(opts),
        pixel_format: None,
        icc_profile: Vec::new(),
        has_more_frames: true,
    })
}

fn jxl_rs_signature_check(data: &[u8]) -> bool {
    data.len() >= 2
        && matches!(
            check_signature(&data[..data.len().min(12)]),
            JxlSignature::Codestream | JxlSignature::Container
        )
}

impl JxlRsDecoder {
    fn set_pixel_format(&mut self, format: JxlRsPixelFormat, num_extra_channels: u32) -> bool {
        let has_black_channel = self.decoder.basic_info().is_some_and(|info| {
            info.extra_channels.iter().any(|ec| matches!(ec.ec_type, ExtraChannel::Black))
        });
        let mut pixel_format = match format {
            JxlRsPixelFormat::Rgba8 => JxlPixelFormat {
                color_type: JxlColorType::Rgba,
                color_data_format: Some(JxlDataFormat::U8 { bit_depth: 8 }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
            JxlRsPixelFormat::Rgba16 => JxlPixelFormat {
                color_type: JxlColorType::Rgba,
                color_data_format: Some(JxlDataFormat::U16 {
                    endianness: Endianness::native(),
                    bit_depth: 16,
                }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
            JxlRsPixelFormat::RgbaF16 => JxlPixelFormat {
                color_type: JxlColorType::Rgba,
                color_data_format: Some(JxlDataFormat::F16 { endianness: Endianness::native() }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
            JxlRsPixelFormat::RgbaF32 => JxlPixelFormat {
                color_type: JxlColorType::Rgba,
                color_data_format: Some(JxlDataFormat::F32 { endianness: Endianness::native() }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
            JxlRsPixelFormat::Bgra8 => JxlPixelFormat {
                color_type: JxlColorType::Bgra,
                color_data_format: Some(JxlDataFormat::U8 { bit_depth: 8 }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
            _ => JxlPixelFormat {
                color_type: JxlColorType::Rgba,
                color_data_format: Some(JxlDataFormat::U8 { bit_depth: 8 }),
                extra_channel_format: vec![None; num_extra_channels as usize],
            },
        };
        if has_black_channel {
            pixel_format.color_type = JxlColorType::Cmyk;
        }
        if self.decoder.set_pixel_format(pixel_format.clone()).is_err() {
            return false;
        }
        self.pixel_format = Some(pixel_format);
        true
    }

    /// Build a JxlOutputBuffer for the given buffer dimensions.
    /// Panics if the buffer is too small (programming error).
    fn make_output_buffer<'a>(
        &self,
        buffer: &'a mut [u8],
        width: u32,
        height: u32,
        row_stride: usize,
    ) -> JxlOutputBuffer<'a> {
        let bytes_per_pixel = self
            .pixel_format
            .as_ref()
            .and_then(|f| f.color_data_format.as_ref())
            .map(|d| d.bytes_per_sample() * 4)
            .unwrap_or(4);
        let bytes_per_row = width as usize * bytes_per_pixel;

        JxlOutputBuffer::new_with_stride(buffer, height as usize, bytes_per_row, row_stride)
    }

    fn process(
        &mut self,
        data: &[u8],
        buffer: &mut [u8],
        width: u32,
        height: u32,
        row_stride: usize,
    ) -> JxlRsProcessResult {
        let mut input = data;
        let len_before = input.len();

        let mut output = if buffer.is_empty() {
            None
        } else {
            Some(self.make_output_buffer(buffer, width, height, row_stride))
        };

        let output = output.as_mut().map(std::slice::from_mut);

        let mut runner = ChromiumParallelRunner;
        match self.decoder.process(&mut input, output, Some(&mut runner)) {
            Ok(Event::NeedMoreInput { .. }) => JxlRsProcessResult {
                status: JxlRsStatus::NeedMoreInput,
                bytes_consumed: len_before - input.len(),
            },
            Ok(Event::FrameComplete { has_more_frames }) => {
                self.has_more_frames = has_more_frames;
                JxlRsProcessResult {
                    status: JxlRsStatus::Success,
                    bytes_consumed: len_before - input.len(),
                }
            }
            Ok(Event::Complete) => {
                self.has_more_frames = false;
                JxlRsProcessResult {
                    status: JxlRsStatus::Success,
                    bytes_consumed: len_before - input.len(),
                }
            }
            Ok(Event::BasicInfo | Event::FrameHeader) => JxlRsProcessResult {
                status: JxlRsStatus::Success,
                bytes_consumed: len_before - input.len(),
            },
            Err(_) => JxlRsProcessResult { status: JxlRsStatus::Error, bytes_consumed: 0 },
        }
    }

    fn flush_pixels(
        &mut self,
        buffer: &mut [u8],
        width: u32,
        height: u32,
        row_stride: usize,
    ) -> JxlRsProcessResult {
        let output = self.make_output_buffer(buffer, width, height, row_stride);

        let mut runner = ChromiumParallelRunner;
        match self.decoder.flush_pixels(&mut [output], Some(&mut runner)) {
            Ok(true) => JxlRsProcessResult { status: JxlRsStatus::Success, bytes_consumed: 0 },
            Ok(false) => {
                JxlRsProcessResult { status: JxlRsStatus::NeedMoreInput, bytes_consumed: 0 }
            }
            Err(_) => JxlRsProcessResult { status: JxlRsStatus::Error, bytes_consumed: 0 },
        }
    }

    fn has_basic_info(&self) -> bool {
        self.decoder.basic_info().is_some()
    }

    fn get_basic_info(&self) -> JxlRsBasicInfo {
        let mut info = self.decoder.basic_info().map(JxlRsBasicInfo::from).unwrap();

        // Check if the image is grayscale based on the embedded color profile.
        if let Some(profile) = self.decoder.embedded_color_profile() {
            info.is_grayscale = matches!(
                profile,
                JxlColorProfile::Simple(JxlColorEncoding::GrayscaleColorSpace { .. })
            );
        }

        info
    }

    fn get_icc_profile(&mut self) -> &[u8] {
        if self.icc_profile.is_empty() {
            self.icc_profile = self
                .decoder
                .output_color_profile()
                .unwrap()
                .try_as_icc()
                .unwrap_or_default()
                .into_owned();
        }
        &self.icc_profile
    }

    fn has_more_frames(&self) -> bool {
        self.has_more_frames
    }

    fn frame_count(&self) -> usize {
        self.decoder.scanned_frames().len()
    }

    fn get_frame_info(&self, index: usize) -> JxlRsVisibleFrameInfo {
        let frames = self.decoder.scanned_frames();
        frames.get(index).map(JxlRsVisibleFrameInfo::from).unwrap_or_default()
    }

    fn gain_map(&mut self, remaining_input: &[u8]) -> JxlRsGainMap {
        gain_map::collect(&mut self.decoder, remaining_input).unwrap_or_default()
    }
}

/// Seek the decoder to a specific frame discovered by the scanner.
/// The full seek target (including internal jxl-rs state) is looked up from
/// the scanner's data. Returns the file byte offset to start feeding input
/// from, or `u64::MAX` if the seek failed.
fn jxl_rs_seek_decoder_to_frame(
    scanner: &JxlRsDecoder,
    decoder: &mut JxlRsDecoder,
    index: usize,
) -> u64 {
    let frames = scanner.decoder.scanned_frames();
    let Some(frame) = frames.get(index) else {
        return u64::MAX;
    };
    decoder.decoder.start_new_frame(frame.seek_target).unwrap_or(u64::MAX)
}

/// Returns the file byte offset that a seek to `index` would rewind to,
/// without touching the decoding decoder. `start_new_frame` on the scanner
/// rewinds its parser state but preserves its scanned frame list; callers
/// that still need to scan new data must replay the scanner from the start.
fn jxl_rs_probe_decode_start(scanner: &mut JxlRsDecoder, index: usize) -> u64 {
    let frames = scanner.decoder.scanned_frames();
    let Some(frame) = frames.get(index) else {
        return u64::MAX;
    };
    scanner.decoder.start_new_frame(frame.seek_target).unwrap_or(u64::MAX)
}

impl From<&VisibleFrameInfo> for JxlRsVisibleFrameInfo {
    fn from(f: &VisibleFrameInfo) -> Self {
        Self { duration_ms: f.duration_ms, is_keyframe: f.is_keyframe, is_last: f.is_last }
    }
}

impl From<&JxlBasicInfo> for JxlRsBasicInfo {
    fn from(info: &JxlBasicInfo) -> Self {
        let has_alpha =
            info.extra_channels.iter().any(|ec| matches!(ec.ec_type, ExtraChannel::Alpha));
        let has_black_channel =
            info.extra_channels.iter().any(|ec| matches!(ec.ec_type, ExtraChannel::Black));
        let (loop_count, tps_num, tps_den) = info
            .animation
            .as_ref()
            .map(|a| (a.num_loops, a.tps_numerator, a.tps_denominator))
            .unwrap_or((0, 1, 1000));
        // jxl-rs parses the image size as `u32` (and caps the number of extra
        // channels at 4096), so these always fit and never actually saturate.
        Self {
            width: info.size.0.saturating_as::<u32>(),
            height: info.size.1.saturating_as::<u32>(),
            bits_per_sample: info.bit_depth.bits_per_sample(),
            num_extra_channels: info.extra_channels.len().saturating_as::<u32>(),
            has_black_channel,
            has_alpha,
            alpha_premultiplied: false,
            have_animation: info.animation.is_some(),
            animation_loop_count: loop_count,
            animation_tps_numerator: tps_num,
            animation_tps_denominator: tps_den,
            uses_original_profile: info.uses_original_profile,
            orientation: info.orientation as u32,
            // Note: is_grayscale is set by get_basic_info() after checking the
            // color profile, since JxlBasicInfo doesn't contain color info.
            is_grayscale: false,
            intensity_target: info.tone_mapping.intensity_target,
        }
    }
}
