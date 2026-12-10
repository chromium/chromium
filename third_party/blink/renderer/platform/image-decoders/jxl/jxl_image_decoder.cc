// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/image-decoders/jxl/jxl_image_decoder.h"

#include <limits>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "skia/ext/codec_utils.h"
#include "third_party/blink/renderer/platform/image-decoders/fast_shared_buffer_reader.h"
#include "third_party/blink/renderer/platform/image-decoders/image_frame.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/rust/jxl/v0_8/wrapper/lib.rs.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkTypes.h"
#include "third_party/skia/include/private/SkGainmapInfo.h"

namespace blink {

using jxl_rs::jxl_rs_decoder_create;
using jxl_rs::jxl_rs_probe_decode_start;
using jxl_rs::jxl_rs_scan_decoder_create;
using jxl_rs::jxl_rs_seek_decoder_to_frame;
using jxl_rs::jxl_rs_signature_check;
using jxl_rs::JxlRsBasicInfo;
using jxl_rs::JxlRsDecoder;
using jxl_rs::JxlRsGainMap;
using jxl_rs::JxlRsPixelFormat;
using jxl_rs::JxlRsProcessResult;
using jxl_rs::JxlRsStatus;
using jxl_rs::JxlRsVisibleFrameInfo;

namespace {
#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
// 16 million pixels in a RGBA image.
constexpr uint64_t kMaxDecodedSamples = 64ULL * 1024 * 1024;
#else
// The maximum number of decoded samples we allow. This helps prevent resource
// exhaustion from malicious files. The jxl-rs API counts pixels * channels,
// so an RGBA image counts 4 samples per pixel. JPEG XL codestream level 5
// limits specify ~268M pixels, so we allow ~1B samples to support that.
constexpr uint64_t kMaxDecodedSamples = 1024ULL * 1024 * 1024;
#endif

skcms_TFType TransferFunctionType(const skia::ColorProfile& profile) {
  skcms_TransferFunction trfn;
  profile.GetSkColorSpace()->transferFn(&trfn);
  return skcms_TransferFunction_getType(&trfn);
}

}  // namespace

JXLImageDecoder::JXLImageDecoder(AlphaOption alpha_option,
                                 HighBitDepthDecodingOption hbd_option,
                                 ColorBehavior color_behavior,
                                 cc::AuxImage aux_image,
                                 wtf_size_t max_decoded_bytes,
                                 AnimationOption animation_option)
    : ImageDecoder(alpha_option,
                   hbd_option,
                   color_behavior,
                   aux_image,
                   max_decoded_bytes) {}

JXLImageDecoder::~JXLImageDecoder() = default;

String JXLImageDecoder::FilenameExtension() const {
  return "jxl";
}

const AtomicString& JXLImageDecoder::MimeType() const {
  static const base::NoDestructor<AtomicString> jxl_mime_type(
      AtomicString::FromLiteral<"image/jxl">());
  return *jxl_mime_type;
}

bool JXLImageDecoder::ImageIsHighBitDepth() {
  return basic_info_.has_value() && basic_info_->bits_per_sample > 8;
}

bool JXLImageDecoder::MatchesJXLSignature(
    const FastSharedBufferReader& fast_reader) {
  uint8_t buffer[12];
  if (fast_reader.size() < sizeof(buffer)) {
    return false;
  }
  auto data = fast_reader.GetConsecutiveData(0, sizeof(buffer), buffer);
  return jxl_rs_signature_check(
      rust::Slice<const uint8_t>(data.data(), data.size()));
}

// ---------------------------------------------------------------------------
// Shared basic-info processing
// ---------------------------------------------------------------------------

bool JXLImageDecoder::HasBlackChannel() const {
  return basic_info_.has_value() && basic_info_->has_black_channel;
}

bool JXLImageDecoder::SetPixelFormat(JxlRsDecoder* decoder) {
  CHECK(basic_info_.has_value());
  bool decode_to_half_float =
      ImageIsHighBitDepth() &&
      high_bit_depth_decoding_option_ == kHighBitDepthToHalfFloat;
  // Set pixel format on decoder.
  // Use native 8-bit ordering for kN32, and RGBA F16 for half float.
#if SK_PMCOLOR_BYTE_ORDER(B, G, R, A)
  constexpr JxlRsPixelFormat kNativePixelFormat = JxlRsPixelFormat::Bgra8;
#elif SK_PMCOLOR_BYTE_ORDER(R, G, B, A)
  constexpr JxlRsPixelFormat kNativePixelFormat = JxlRsPixelFormat::Rgba8;
#else
#error "Unsupported Skia pixel order"
#endif
  JxlRsPixelFormat pixel_format =
      decode_to_half_float ? JxlRsPixelFormat::RgbaF16 : kNativePixelFormat;
  return decoder->set_pixel_format(pixel_format,
                                   basic_info_->num_extra_channels);
}

void JXLImageDecoder::ApplyColorTransform(ImageFrame& frame) {
  if (!HasBlackChannel()) {
    return;
  }

  CHECK(cmyk_color_profile_);
  SkPixmap pixmap;
  CHECK(frame.Bitmap().peekPixels(&pixmap));
  // skcms expects interleaved C,M,Y,K samples in RGBA channel order.
  const SkIRect rect = SkIRect::MakeWH(pixmap.width(), pixmap.height());
  if (frame.GetPixelFormat() == ImageFrame::PixelFormat::kRGBA_F16) {
    cmyk_color_profile_->TransformInPlace(pixmap, rect);
  } else {
    CHECK_EQ(frame.GetPixelFormat(), ImageFrame::PixelFormat::kN32);
    cmyk_color_profile_->TransformInPlace(pixmap, rect, kRGBA_8888_SkColorType);
  }
}

bool JXLImageDecoder::SetBasicInfo() {
  if (basic_info_.has_value()) {
    return true;
  }

  CHECK(scanner_.has_value());

  basic_info_ = (*scanner_)->get_basic_info();
  if (!SetSize(basic_info_->width, basic_info_->height)) {
    return false;
  }

  CHECK_GE(basic_info_->orientation,
           static_cast<uint32_t>(ImageOrientationEnum::kMinValue));
  CHECK_LE(basic_info_->orientation,
           static_cast<uint32_t>(ImageOrientationEnum::kMaxValue));
  orientation_ = static_cast<ImageOrientationEnum>(basic_info_->orientation);

  // The output ICC profile may depend on the pixel format. Thus, let's ensure
  // that we set the pixel format here.
  if (!SetPixelFormat(&**scanner_)) {
    SetFailed();
    return false;
  }

  // Extract ICC color profile.
  rust::Slice<const uint8_t> icc_data = (*scanner_)->get_icc_profile();
  sk_sp<skia::ColorProfile> profile = skia::ColorProfile::Make(icc_data);
  if (HasBlackChannel()) {
    // A Black extra channel without a valid CMYK ICC profile is invalid.
    if (!profile || !profile->IsCMYK()) {
      SetFailed();
      return false;
    }
    cmyk_color_profile_ = profile;
  }
  // intensity_target is a JPEG XL codestream's only statement of its peak
  // luminance, which is what CLLI MaxCLL states in other formats. Content
  // light level metadata is only consumed when tone mapping PQ or HLG. 255 is
  // the codestream default when the field is absent, and 10000 cd/m2 is PQ's
  // own peak, which encoders write for PQ regardless of the content; neither
  // states the content's peak.
  const skcms_TFType tf_type =
      profile ? TransferFunctionType(*profile) : skcms_TFType_Invalid;
  if (tf_type == skcms_TFType_PQ || tf_type == skcms_TFType_HLG) {
    const float intensity_target = basic_info_->intensity_target;
    const bool states_no_content_peak =
        intensity_target == 255.0f ||
        (tf_type == skcms_TFType_PQ && intensity_target == 10000.0f);
    if (!states_no_content_peak) {
      hdr_metadata_.SetCLLI({.fMaxCLL = intensity_target});
    }
  }
  if (!IgnoresColorSpace() && profile) {
    SetEmbeddedColorProfile(std::move(profile));
  }

  // Record bpp information only for 8-bit, color, still images without
  // alpha.
  if (basic_info_->bits_per_sample == 8 && !basic_info_->is_grayscale &&
      !basic_info_->have_animation && !basic_info_->has_alpha) {
    static constexpr char kType[] = "Jxl";
    update_bpp_histogram_callback_ =
        CrossThreadBindOnce(&UpdateBppHistogram<kType>);
  }

  return true;
}

// ---------------------------------------------------------------------------
// Frame scanning (no pixel decoding)
// ---------------------------------------------------------------------------

void JXLImageDecoder::ScanFrames() {
  if (Failed()) {
    return;
  }
  if (scanner_done_) {
    CollectGainMapIfComplete();
    return;
  }

  if (scanner_needs_replay_) {
    scanner_needs_replay_ = false;
    scanner_.reset();
  }

  if (!scanner_.has_value()) {
    scanner_ = jxl_rs_scan_decoder_create(kMaxDecodedSamples);
  }

  FastSharedBufferReader reader(data_.get());
  const size_t data_size = reader.size();
  // If we did not receive any new data since the last call, we have nothing to
  // do.
  // Note that in some cases, the input buffer may shrink. This in particular
  // seems to happen when changing tabs during a partial decode of the image.
  if (scanner_input_offset_ >= data_size && !IsAllDataReceived()) {
    return;
  }

  while (!scanner_done_) {
    base::span<const uint8_t> data_span =
        scanner_input_offset_ < data_size
            ? reader.GetSomeData(scanner_input_offset_)
            : base::span<const uint8_t>();
    CHECK_LE(scanner_input_offset_ + data_span.size(), data_size);
    bool all_input = IsAllDataReceived() &&
                     (scanner_input_offset_ + data_span.size() == data_size);
    rust::Slice<const uint8_t> input_slice(data_span.data(), data_span.size());

    JxlRsProcessResult result =
        (*scanner_)->process(input_slice, rust::Slice<uint8_t>(), 0, 0, 0);

    if (result.status == JxlRsStatus::Error) {
      SetFailed();
      return;
    }

    scanner_input_offset_ += result.bytes_consumed;
    CHECK_LE(scanner_input_offset_, data_size);

    // Extract basic info from scanner as soon as it is available.
    if ((*scanner_)->has_basic_info()) {
      if (!SetBasicInfo()) {
        return;
      }
    }

    if (result.status == JxlRsStatus::NeedMoreInput) {
      // If more data is available in the buffer, continue feeding.
      if (result.bytes_consumed > 0 && scanner_input_offset_ < data_size) {
        continue;
      }
      if (!all_input) {
        // Record frames found so far.
        break;
      }

      // A truncated still image can contain enough data to render a partial
      // frame. Let the pixel decoder try to output that partial frame.
      if (!(*scanner_)->has_basic_info()) {
        SetFailed();
        return;
      }
      if (basic_info_->have_animation) {
        SetFailed();
        return;
      }
      scanner_done_ = true;
      break;
    }

    if (!(*scanner_)->has_more_frames()) {
      scanner_done_ = true;
    }
  }

  // Update frame_infos_ / frame_timings_ from the scanner's discovered frames.
  size_t scanned_count = (*scanner_)->frame_count();
  base::TimeDelta cumulative_time;

  if (!frame_timings_.empty()) {
    const auto& last = frame_timings_.back();
    cumulative_time = last.timestamp + last.duration;
  }

  for (size_t i = frame_infos_.size(); i < scanned_count; i++) {
    frame_infos_.push_back((*scanner_)->get_frame_info(i));
    frame_decode_start_offsets_.emplace_back(std::nullopt);

    FrameTiming timing;
    timing.duration = base::Milliseconds(frame_infos_.back().duration_ms);
    timing.timestamp = cumulative_time;
    base::TimeDelta next_cumulative_time = cumulative_time + timing.duration;
    // TimeDelta overflow clamps to Min/Max, and TimeDelta::is_inf() reports
    // those sentinel values as infinities.
    if (next_cumulative_time.is_inf() && !cumulative_time.is_inf() &&
        !timing.duration.is_inf()) {
      SetFailed();
      return;
    }
    cumulative_time = next_cumulative_time;
    frame_timings_.push_back(timing);
  }

  if (scanner_done_) {
    CollectGainMapIfComplete();
  }
}

void JXLImageDecoder::CollectGainMapIfComplete() {
  if (gain_map_.has_value() || !IsAllDataReceived()) {
    return;
  }

  size_t offset = scanner_input_offset_;
  FastSharedBufferReader reader(data_.get());
  const size_t data_size = reader.size();
  while (offset < data_size) {
    base::span<const uint8_t> data_span = reader.GetSomeData(offset);
    const JxlRsProcessResult result = (*scanner_)->process(
        rust::Slice<const uint8_t>(data_span.data(), data_span.size()),
        rust::Slice<uint8_t>(), 0, 0, 0);
    if (result.status == JxlRsStatus::Error || result.bytes_consumed == 0) {
      break;
    }
    offset += result.bytes_consumed;
  }

  // A box whose size extends to the end of the file is never consumed, so the
  // parser needs its tail to complete the box.
  Vector<uint8_t> buffer;
  base::span<const uint8_t> trailing_input;
  if (offset < data_size) {
    buffer.resize(base::checked_cast<wtf_size_t>(data_size - offset));
    trailing_input = reader.GetConsecutiveData(offset, buffer.size(), buffer);
  }
  gain_map_ = (*scanner_)->gain_map(base::SpanToRustSlice(trailing_input));
}

void JXLImageDecoder::DecodeSize() {
  if (!basic_info_.has_value()) {
    ScanFrames();
  }
}

wtf_size_t JXLImageDecoder::DecodeFrameCount() {
  ScanFrames();

  // A failed optional gain map has no image to expose. Reporting the
  // still-image fallback of one frame would let Blink build a zero-size
  // auxiliary decoder and hit a DCHECK while preparing lazy decoding.
  if (aux_image_ == cc::AuxImage::kGainmap && Failed()) {
    return 0;
  }

  if (!basic_info_.has_value() || !basic_info_->have_animation) {
    return 1;
  }

  // Resize the frame buffer cache to match discovered frames.
  if (frame_infos_.size() > frame_buffer_cache_.size()) {
    frame_buffer_cache_.resize(frame_infos_.size());
  }

  return frame_buffer_cache_.size();
}

void JXLImageDecoder::InitializeNewFrame(wtf_size_t index) {
  CHECK_LT(index, frame_buffer_cache_.size());
  auto& frame = frame_buffer_cache_[index];

  if (ImageIsHighBitDepth() &&
      high_bit_depth_decoding_option_ == kHighBitDepthToHalfFloat) {
    frame.SetPixelFormat(ImageFrame::PixelFormat::kRGBA_F16);
  }

  frame.SetPremultiplyAlpha(premultiply_alpha_);
  frame.SetHasAlpha(basic_info_.has_value() && basic_info_->has_alpha &&
                    !HasBlackChannel());
  frame.SetOriginalFrameRect(gfx::Rect(Size()));
  frame.SetRequiredPreviousFrameIndex(kNotFound);

  // Set duration/timestamp if the frame header has been parsed.
  // This is available before the frame is fully decoded.
  if (index < frame_timings_.size()) {
    const FrameTiming& timing = frame_timings_[index];
    frame.SetDuration(timing.duration);
    frame.SetTimestamp(timing.timestamp);
  }
}

void JXLImageDecoder::Decode(wtf_size_t index) {
  Decode(index, false);

  // A gain map is only usable once fully decoded, whereas the base image may
  // expose the partial frame of a truncated input.
  if (aux_image_ == cc::AuxImage::kGainmap &&
      index < frame_buffer_cache_.size()) {
    ImageFrame& frame = frame_buffer_cache_[index];
    if (Failed() || frame.GetStatus() != ImageFrame::kFrameComplete) {
      frame.ClearPixelData();
      SetFailed();
    }
  }
}

void JXLImageDecoder::Decode(wtf_size_t index, bool only_size) {
  // Ensure that the frame scanner has fully caught up with the file received so
  // far.
  ScanFrames();
  if (Failed()) {
    return;
  }

  // If we have basic image information, it has already been processed by the
  // frame scanner. Thus, we don't need to do anything else here.
  // Moreover, if we do *not* have basic info, there is nothing we can do.
  if (only_size || !basic_info_.has_value()) {
    return;
  }

  // Early return if the requested frame is already fully decoded and cached.
  if (index < frame_buffer_cache_.size()) {
    auto status = frame_buffer_cache_[index].GetStatus();
    if (status == ImageFrame::kFrameComplete) {
      return;
    }
  }

  // A new decoder must process the image header before it can seek.
  if (basic_info_->have_animation &&
      decoder_state_ >= DecoderState::kHaveBasicInfo &&
      index != next_frame_to_decode_ && !CanDecodeForwardTo(index)) {
    SeekToFrame(index);
  }

  FastSharedBufferReader reader(data_.get());
  const size_t data_size = reader.size();
  if (data_size < decoder_input_offset_) {
    // In some cases, the input buffer may shrink. This in particular seems to
    // happen when changing tabs during a partial decode of the image. If that
    // happens, we cannot possibly make progress, so wait to be called again
    // with a bigger buffer.
    return;
  }

  // Create decoder if needed. Pass premultiply_alpha_ so jxl-rs handles
  // premultiplication natively (faster and handles alpha_associated correctly).
  if (!decoder_.has_value()) {
    decoder_ = jxl_rs_decoder_create(kMaxDecodedSamples, premultiply_alpha_);
  }

  auto flush_partial_frame = [this](wtf_size_t frame_index) -> bool {
    if (basic_info_->have_animation) {
      return true;
    }

    // Since we never flush frames in animations, the frame index must be 0.
    CHECK_EQ(frame_index, 0U);

    CHECK_LT(frame_index, frame_buffer_cache_.size());
    ImageFrame& frame = frame_buffer_cache_[frame_index];

    const SkBitmap& bitmap = frame.Bitmap();
    uint8_t* frame_pixels = static_cast<uint8_t*>(bitmap.getPixels());
    const size_t row_stride = bitmap.rowBytes();
    if (!frame_pixels) {
      return false;
    }

    const size_t buffer_size = row_stride * basic_info_->height;
    rust::Slice<uint8_t> output_slice(frame_pixels, buffer_size);
    const base::ElapsedTimer flush_timer;
    JxlRsProcessResult flush_result = (*decoder_)->flush_pixels(
        output_slice, basic_info_->width, basic_info_->height, row_stride);
    current_frame_decode_time_ += flush_timer.Elapsed();
    if (flush_result.status == JxlRsStatus::Error) {
      return false;
    }
    if (flush_result.status == JxlRsStatus::Success &&
        frame.GetStatus() != ImageFrame::kFrameComplete) {
      frame.SetPixelsChanged(true);
      frame.SetStatus(ImageFrame::kFramePartial);
    }

    return true;
  };

  // Process until we get what we need. Uses GetSomeData() to read one
  // buffer segment at a time, avoiding copies across segment boundaries.
  while (decoder_state_ != DecoderState::kDone) {
    CHECK_LE(decoder_input_offset_, data_size);

    base::span<const uint8_t> data_span =
        decoder_input_offset_ < data_size
            ? reader.GetSomeData(decoder_input_offset_)
            : base::span<const uint8_t>();
    bool all_input = IsAllDataReceived() &&
                     (decoder_input_offset_ + data_span.size() == data_size);
    rust::Slice<const uint8_t> input_slice(data_span.data(), data_span.size());

    rust::Slice<uint8_t> output_slice;

    const uint32_t width = basic_info_->width;
    const uint32_t height = basic_info_->height;
    size_t row_stride = 0;

    // When decoding forward to the requested frame, the frames before it are
    // decoded without output: the decoder still updates its reference frames,
    // but no pixels are produced or stored for them.
    const bool skip_output = next_frame_to_decode_ < index;

    if (decoder_state_ >= DecoderState::kHaveBasicInfo && !skip_output) {
      if (frame_buffer_cache_.size() <= next_frame_to_decode_) {
        frame_buffer_cache_.resize(next_frame_to_decode_ + 1);
      }

      ImageFrame& frame = frame_buffer_cache_[next_frame_to_decode_];
      if (frame.GetStatus() == ImageFrame::kFrameEmpty) {
        // IMPORTANT: InitializeNewFrame() must run before InitFrameBuffer(),
        // so the base class allocates the correct backing store (e.g.
        // RGBA_F16 for high bit depth + half float).
        InitializeNewFrame(next_frame_to_decode_);
        if (!InitFrameBuffer(next_frame_to_decode_)) {
          SetFailed();
          return;
        }
      }

      // CMYK uses the fourth frame-buffer channel for K; the color transform
      // replaces it with opaque alpha.
      frame.SetHasAlpha(basic_info_->has_alpha && !HasBlackChannel());

      // Get direct access to the frame buffer's backing store.
      const SkBitmap& bitmap = frame.Bitmap();
      uint8_t* frame_pixels = static_cast<uint8_t*>(bitmap.getPixels());
      row_stride = bitmap.rowBytes();

      if (!frame_pixels) {
        SetFailed();
        return;
      }

      // Calculate buffer size for the decoder.
      size_t buffer_size = row_stride * height;
      output_slice = rust::Slice<uint8_t>(frame_pixels, buffer_size);
    }

    // Decode directly into the frame buffer.
    // Premultiplication is handled by jxl-rs based on premultiply_alpha_.
    const base::ElapsedTimer process_timer;
    JxlRsProcessResult result = (*decoder_)->process(input_slice, output_slice,
                                                     width, height, row_stride);
    current_frame_decode_time_ += process_timer.Elapsed();

    if (result.status == JxlRsStatus::Error) {
      SetFailed();
      return;
    }

    decoder_input_offset_ += result.bytes_consumed;
    CHECK_LE(decoder_input_offset_, data_size);

    if (result.status == JxlRsStatus::NeedMoreInput) {
      // If more data is available in the buffer, continue feeding.
      if (result.bytes_consumed > 0 && decoder_input_offset_ < data_size) {
        continue;
      }
      // We've exhausted all available data or made no progress.
      if (all_input) {
        // Truncated still images may have a useful partial frame, but only
        // once the decoder has reached the state where the output pixel
        // format is set. Flushing before that point is an API misuse that
        // the jxl-rs decoder cannot handle. See crbug.com/526010666.
        if (decoder_state_ >= DecoderState::kHaveBasicInfo) {
          if (!flush_partial_frame(next_frame_to_decode_)) {
            SetFailed();
          }
        }
        return;
      }
      // If we got here, the frame scanner has found basic info.
      // Hence, we should have enough data to reach the end of basic info
      // ourselves.
      CHECK_GE(decoder_state_, DecoderState::kHaveBasicInfo);

      // We may already be able to output some pixel data before we
      // reach the first visible frame.
      if (!flush_partial_frame(next_frame_to_decode_)) {
        SetFailed();
      }
      return;
    }

    switch (decoder_state_) {
      case DecoderState::kInitial: {
        if (!SetPixelFormat(&**decoder_)) {
          SetFailed();
          return;
        }
        decoder_state_ = DecoderState::kHaveBasicInfo;
        break;
      }
      case DecoderState::kHaveBasicInfo: {
        decoder_state_ = DecoderState::kHaveFrameHeader;
        break;
      }
      case DecoderState::kHaveFrameHeader: {
        if (skip_output) {
          current_frame_decode_time_ = base::TimeDelta();
          next_frame_to_decode_++;
          decoder_state_ = (*decoder_)->has_more_frames()
                               ? DecoderState::kHaveBasicInfo
                               : DecoderState::kDone;
          break;
        }
        ImageFrame& frame = frame_buffer_cache_[next_frame_to_decode_];
        ApplyColorTransform(frame);
        frame.SetPixelsChanged(true);
        frame.SetStatus(ImageFrame::kFrameComplete);

        if (current_frame_decode_time_.is_positive()) {
          const double megapixels = static_cast<double>(basic_info_->width) *
                                    basic_info_->height / 1e6;
          const int throughput = static_cast<int>(
              megapixels / current_frame_decode_time_.InSecondsF());
          base::UmaHistogramCustomCounts("Blink.Jxl.DecodeThroughput",
                                         throughput, 1, 10000, 100);
        }
        current_frame_decode_time_ = base::TimeDelta();

        CHECK_LT(next_frame_to_decode_, frame_timings_.size());
        const FrameTiming& timing = frame_timings_[next_frame_to_decode_];
        frame.SetDuration(timing.duration);
        frame.SetTimestamp(timing.timestamp);

        next_frame_to_decode_++;

        // Record bpp histogram for still images when fully decoded.
        if (IsAllDataReceived() && update_bpp_histogram_callback_) {
          std::move(update_bpp_histogram_callback_).Run(Size(), data_->size());
        }

        if ((*decoder_)->has_more_frames()) {
          // Go back to waiting for next frame header.
          decoder_state_ = DecoderState::kHaveBasicInfo;
        } else {
          decoder_state_ = DecoderState::kDone;
        }

        // Check if we've decoded the requested frame.
        if (next_frame_to_decode_ > index) {
          return;
        }
        break;
      }
      case DecoderState::kDone: {
        LOG(FATAL) << "DecoderState::kDone is unreachable";
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Seek setup (integrates with the main decode loop)
// ---------------------------------------------------------------------------

void JXLImageDecoder::SeekToFrame(wtf_size_t index) {
  CHECK_LT(index, frame_infos_.size());
  CHECK(scanner_.has_value());
  CHECK(decoder_.has_value());

  // Position the decoder at the start of the frame group containing
  // the target frame. The full seek target (including internal jxl-rs
  // state) is looked up from the scanner. Visible frame skipping (for
  // non-keyframes) is handled automatically by jxl-rs. The seek returns the
  // file offset to feed input from.
  const uint64_t feed_offset =
      jxl_rs_seek_decoder_to_frame(**scanner_, **decoder_, index);
  // u64::MAX signals a failed seek; cannot happen for a scanned frame index.
  CHECK_NE(feed_offset, std::numeric_limits<uint64_t>::max());
  decoder_input_offset_ = feed_offset;

  decoder_state_ = DecoderState::kHaveBasicInfo;
  next_frame_to_decode_ = index;
}

bool JXLImageDecoder::CanDecodeForwardTo(wtf_size_t index) {
  if (!decoder_.has_value() || decoder_state_ != DecoderState::kHaveBasicInfo ||
      index <= next_frame_to_decode_ || index >= frame_infos_.size()) {
    return false;
  }

  if (!frame_decode_start_offsets_[index].has_value()) {
    CHECK(scanner_.has_value());
    const uint64_t decode_start = jxl_rs_probe_decode_start(**scanner_, index);
    CHECK_NE(decode_start, std::numeric_limits<uint64_t>::max());
    frame_decode_start_offsets_[index] = decode_start;
    if (!scanner_done_) {
      // The probe rewound the scanner's parser state. Its frame list is
      // intact, but it must be replayed from the start before it can
      // process new data.
      scanner_needs_replay_ = true;
      scanner_input_offset_ = 0;
    }
  }

  // A seek restarts the decode at the target's decode start (the earliest frame
  // that the target's reference frames depend on) and decodes forward from
  // there. If that is at or before where the decoder is now, between two
  // frames, the decoder already has everything the target needs, and decoding
  // forward from here does less work. This is the usual case when an animation
  // falls behind and the frame it asks for is a few frames ahead. For
  // animations whose frames all use reference frames from the start of the
  // file (e.g. sprite sheets drawn with patches), every decode start is the
  // first frame, so a seek would decode the whole file up to the target, and
  // each late frame would make the next one later.
  return *frame_decode_start_offsets_[index] <= decoder_input_offset_;
}

bool JXLImageDecoder::CanReusePreviousFrameBuffer(
    wtf_size_t frame_index) const {
  CHECK(frame_index < frame_buffer_cache_.size());
  return true;
}

bool JXLImageDecoder::FrameIsReceivedAtIndex(wtf_size_t index) const {
  return IsAllDataReceived() ||
         (index < frame_buffer_cache_.size() &&
          frame_buffer_cache_[index].GetStatus() == ImageFrame::kFrameComplete);
}

std::optional<base::TimeDelta> JXLImageDecoder::FrameTimestampAtIndex(
    wtf_size_t index) const {
  // Use frame_timings_ which is populated at frame scanning time,
  // not frame_buffer_cache_ which is only set after decoding.
  if (index < frame_timings_.size()) {
    return frame_timings_[index].timestamp;
  }
  return std::nullopt;
}

base::TimeDelta JXLImageDecoder::FrameDurationAtIndex(wtf_size_t index) const {
  // Durations are available in frame_timings_ for all discovered frames.
  // Frame discovery happens in ScanFrames() which is called by
  // DecodeFrameCount() whenever new data arrives.
  if (index < frame_timings_.size()) {
    return frame_timings_[index].duration;
  }
  return base::TimeDelta();
}

int JXLImageDecoder::RepetitionCount() const {
  if (!basic_info_.has_value() || !basic_info_->have_animation) {
    return kAnimationNone;
  }

  if (basic_info_->animation_loop_count == 0) {
    return kAnimationLoopInfinite;
  }
  // RepetitionCount() is n + 1 plays; JXL's loop count is the actual count.
  return basic_info_->animation_loop_count - 1;
}

wtf_size_t JXLImageDecoder::ClearCacheExceptFrame(
    wtf_size_t clear_except_frame) {
  // With frame seeking support, we can clear cached frames and re-decode
  // them on demand by seeking to the appropriate offset.
  return ImageDecoder::ClearCacheExceptFrame(clear_except_frame);
}

void JXLImageDecoder::OnSetData(scoped_refptr<SegmentReader> data) {
  if (data) {
    // Ensure frame metadata is fully up to date.
    ScanFrames();
  }
}

bool JXLImageDecoder::GetGainmapInfoAndData(
    SkGainmapInfo& out_gainmap_info,
    scoped_refptr<SegmentReader>& out_gainmap_data) const {
  if (!IsDecodedSizeAvailable() || !gain_map_.has_value() ||
      gain_map_->gain_map.empty()) {
    return false;
  }

  const JxlRsGainMap& gain_map = *gain_map_;
  sk_sp<SkData> metadata =
      SkData::MakeWithCopy(gain_map.metadata.data(), gain_map.metadata.size());
  SkGainmapInfo gainmap_info;
  if (!skia::ParseGainmapInfo(metadata.get(), gainmap_info)) {
    return false;
  }

  if (gainmap_info.fGainmapMathColorSpace) {
    // Skia leaves a placeholder profile behind when the metadata selects the
    // alternate image's color space, which only the container provides.
    sk_sp<skia::ColorProfile> alternate_profile =
        skia::ColorProfile::Make(base::span(gain_map.alternate_icc));
    if (!alternate_profile || !alternate_profile->IsSkColorSpaceExact() ||
        !alternate_profile->GetSkColorSpace()) {
      return false;
    }
    gainmap_info.fGainmapMathColorSpace = alternate_profile->GetSkColorSpace();
  }

  out_gainmap_info = gainmap_info;
  out_gainmap_data = SegmentReader::CreateFromSkData(
      SkData::MakeWithCopy(gain_map.gain_map.data(), gain_map.gain_map.size()));
  return true;
}

}  // namespace blink
