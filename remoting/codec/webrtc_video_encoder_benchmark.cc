// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/values.h"
#include "build/build_config.h"
#include "remoting/base/perfetto_trace_config.h"
#include "remoting/base/perfetto_tracing.h"
#include "remoting/codec/encoder_bitrate_filter.h"
#include "remoting/codec/utils.h"
#include "remoting/codec/webrtc_video_encoder_av1.h"
#include "remoting/codec/webrtc_video_encoder_vpx.h"
#include "remoting/test/benchmark_profiler.h"
#include "remoting/test/frame_generator/composite_workflow_frame_generator.h"
#include "remoting/test/frame_generator/differ_frame_generator.h"
#include "remoting/test/frame_generator/file_frame_generator.h"
#include "remoting/test/frame_generator/headless_frame_generator.h"
#include "remoting/test/video_benchmark_config.h"
#include "third_party/libyuv/include/libyuv/compare.h"
#include "third_party/webrtc/api/environment/environment_factory.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/video/encoded_image.h"
#include "third_party/webrtc/api/video/video_frame.h"
#include "third_party/webrtc/api/video/video_frame_buffer.h"
#include "third_party/webrtc/api/video_codecs/builtin_video_decoder_factory.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/api/video_codecs/video_decoder.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting {

namespace {

constexpr char kHelpSwitch[] = "help";
constexpr char kTraceDirKey[] = "trace_dir";

// Matches `kKeepAliveInterval` in `WebrtcVideoEncoderWrapper`: once quality
// top-off completes (`top_off_active_ == false`), zero-damage frames are
// dropped until `kKeepAliveInterval` of simulated stream time has elapsed.
constexpr base::TimeDelta kKeepAliveInterval = base::Seconds(2);

using Codec = VideoBenchmarkCodec;
using Profile = VideoBenchmarkProfile;
using ColorSpace = VideoBenchmarkColorSpace;
using EncoderConfig = VideoBenchmarkEncoderConfig;

struct BenchmarkConfig : public VideoBenchmarkConfig {
  base::FilePath trace_dir;
  base::FilePath trace_file_path;
  std::string trace_categories{test::kDefaultBenchmarkTraceCategories};
  // Non-owning file descriptors for `perf record --control`; `-1` indicates
  // unset/disabled. `perf_ctl_ack_fd` is only used when `perf_ctl_fd >= 0`.
  int perf_ctl_fd = -1;
  int perf_ctl_ack_fd = -1;
};

struct RuntimeParams {
  double fps = 0.0;
  webrtc::DesktopSize size;
  std::string scenario;
};

struct FrameMetric {
  size_t frame_index = 0;
  double encode_time_ms = 0.0;
  size_t size_bytes = 0;
  int quantizer = 0;
  bool key_frame = false;
  webrtc::scoped_refptr<webrtc::EncodedImageBuffer> encoded_data;
};

struct QualityStats {
  size_t frames_decoded = 0;
  size_t dirty_frames_decoded = 0;
  double mean_psnr_db = 0.0;
  double min_psnr_db = 0.0;
  double final_frame_psnr_db = 0.0;
  double dirty_region_mean_psnr_db = 0.0;
  double dirty_region_min_psnr_db = 0.0;
  double mean_ssim = 0.0;
  double min_ssim = 0.0;
  double final_frame_ssim = 0.0;
};

struct RunResults {
  base::TimeTicks start_time;
  base::TimeTicks end_time;
  size_t frames_captured = 0;
  size_t frames_dropped = 0;
  int64_t total_pixels = 0;
  int64_t updated_pixels = 0;
  std::vector<FrameMetric> frame_metrics;
  QualityStats quality_stats;
  base::FilePath trace_path;
  size_t trace_bytes = 0;
};

struct LatencyStats {
  size_t count = 0;
  double total_ms = 0.0;
  double mean_ms = 0.0;
  double p50_ms = 0.0;
  double p90_ms = 0.0;
  double p99_ms = 0.0;
  double max_ms = 0.0;
};

struct SizeStats {
  size_t count = 0;
  size_t total_bytes = 0;
  double avg_bytes = 0.0;
  size_t max_bytes = 0;
};

struct QuantizerStats {
  size_t count = 0;
  double avg_qp = 0.0;
  int min_qp = 0;
  int max_qp = 0;
};

// Returns the target bitrate (in kbps) for a benchmark run. If an explicit
// bitrate was configured (via the top-level or per-encoder JSON "bitrate_kbps"
// field), that value is used directly. Otherwise, delegates to
// EncoderBitrateFilter to compute the resolution-scaled minimum target bitrate
// (2500 kbps per megapixel with a 1000 kbps floor).
int GetTargetBitrateKbps(int configured_bitrate_kbps,
                         const webrtc::DesktopSize& size) {
  if (configured_bitrate_kbps > 0) {
    return configured_bitrate_kbps;
  }
  EncoderBitrateFilter bitrate_filter(
      EncoderBitrateFilter::kDefaultMinimumBitrateKbpsPerMegapixel);
  bitrate_filter.SetFrameSize(size.width(), size.height());
  return bitrate_filter.GetTargetBitrateKbps();
}

std::unique_ptr<WebrtcVideoEncoder> CreateEncoder(const EncoderConfig& config) {
  std::unique_ptr<WebrtcVideoEncoder> encoder;
  switch (config.codec) {
    case Codec::kAv1:
      encoder = std::make_unique<WebrtcVideoEncoderAV1>();
      break;
    case Codec::kVp8:
      encoder = WebrtcVideoEncoderVpx::CreateForVP8();
      break;
    case Codec::kVp9:
      encoder = WebrtcVideoEncoderVpx::CreateForVP9();
      break;
  }

  if (encoder) {
    encoder->SetLosslessColor(config.profile == Profile::k1);
    if (config.codec == Codec::kAv1) {
      encoder->SetUseActiveMap(config.use_active_map);
      encoder->SetEncoderSpeed(config.encoder_speed);
    } else if (config.codec == Codec::kVp9) {
      encoder->SetEncoderSpeed(config.encoder_speed);
    }
  }

  return encoder;
}

double ComputePercentileFromSorted(const std::vector<double>& sorted_values,
                                   double percentile) {
  if (sorted_values.empty()) {
    return 0.0;
  }
  double index = (percentile / 100.0) * (sorted_values.size() - 1);
  size_t lower = static_cast<size_t>(std::floor(index));
  size_t upper = static_cast<size_t>(std::ceil(index));
  double weight = index - lower;
  return sorted_values[lower] * (1.0 - weight) + sorted_values[upper] * weight;
}

LatencyStats ComputeLatencyStats(const std::vector<double>& times_ms) {
  LatencyStats stats;
  stats.count = times_ms.size();
  if (times_ms.empty()) {
    return stats;
  }
  std::vector<double> sorted_times = times_ms;
  std::ranges::sort(sorted_times);
  stats.total_ms =
      std::accumulate(sorted_times.begin(), sorted_times.end(), 0.0);
  stats.mean_ms = stats.total_ms / stats.count;
  stats.p50_ms = ComputePercentileFromSorted(sorted_times, 50.0);
  stats.p90_ms = ComputePercentileFromSorted(sorted_times, 90.0);
  stats.p99_ms = ComputePercentileFromSorted(sorted_times, 99.0);
  stats.max_ms = sorted_times.back();
  return stats;
}

SizeStats ComputeSizeStats(const std::vector<size_t>& sizes) {
  SizeStats stats;
  stats.count = sizes.size();
  if (sizes.empty()) {
    return stats;
  }
  stats.total_bytes =
      std::accumulate(sizes.begin(), sizes.end(), static_cast<size_t>(0));
  stats.avg_bytes = static_cast<double>(stats.total_bytes) / stats.count;
  stats.max_bytes = *std::ranges::max_element(sizes);
  return stats;
}

QuantizerStats ComputeQuantizerStats(const std::vector<int>& quantizers) {
  QuantizerStats stats;
  stats.count = quantizers.size();
  if (quantizers.empty()) {
    return stats;
  }
  int64_t sum =
      std::accumulate(quantizers.begin(), quantizers.end(), int64_t{0});
  stats.avg_qp = static_cast<double>(sum) / stats.count;
  auto [min_it, max_it] = std::ranges::minmax_element(quantizers);
  stats.min_qp = *min_it;
  stats.max_qp = *max_it;
  return stats;
}

std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> LoadFrames(
    const BenchmarkConfig& config,
    const std::string& scenario,
    const webrtc::DesktopSize& size) {
  std::unique_ptr<FrameGenerator> generator;
  if (!config.frame_dir.empty()) {
    generator = std::make_unique<FileFrameGenerator>(config.frame_dir, size);
  } else if (scenario == "desktop_workflow") {
    auto workflow = std::make_unique<CompositeWorkflowFrameGenerator>(
        config.frames, config.fps, size, config.chrome_path);
    if (!workflow->Initialize()) {
      LOG(ERROR)
          << "Failed to initialize composite desktop_workflow generator.";
      return {};
    }
    generator = std::move(workflow);
  } else {
    auto headless = std::make_unique<HeadlessFrameGenerator>(
        scenario, size, config.frames, config.fps);
    if (!config.chrome_path.empty()) {
      headless->SetChromePath(config.chrome_path);
    }
    if (!headless->Initialize()) {
      LOG(ERROR) << "Failed to initialize headless frame generator.";
      return {};
    }
    generator = std::move(headless);
  }

  // Wrap with differ to pre-calculate updated regions.
  generator = std::make_unique<DifferFrameGenerator>(std::move(generator));

  std::cout << "Pre-loading up to " << config.frames << " frames for scenario '"
            << scenario << "' at " << size.width() << "x" << size.height()
            << "..." << std::endl;

  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames;
  frames.reserve(config.frames);
  for (int i = 0; i < config.frames; ++i) {
    auto frame = generator->GenerateFrame();
    if (!frame) {
      break;
    }
    frames.push_back(webrtc::SharedDesktopFrame::Wrap(std::move(frame)));
  }

  return frames;
}

class BenchmarkVideoDecoder {
 public:
  static std::unique_ptr<BenchmarkVideoDecoder> Create(Codec codec) {
    std::unique_ptr<webrtc::VideoDecoderFactory> decoder_factory =
        webrtc::CreateBuiltinVideoDecoderFactory();
    std::string codec_name;
    webrtc::VideoCodecType codec_type = webrtc::kVideoCodecAV1;
    switch (codec) {
      case Codec::kAv1:
        codec_name = "AV1";
        codec_type = webrtc::kVideoCodecAV1;
        break;
      case Codec::kVp9:
        codec_name = "VP9";
        codec_type = webrtc::kVideoCodecVP9;
        break;
      case Codec::kVp8:
        codec_name = "VP8";
        codec_type = webrtc::kVideoCodecVP8;
        break;
    }
    std::unique_ptr<webrtc::VideoDecoder> decoder = decoder_factory->Create(
        webrtc::CreateEnvironment(), webrtc::SdpVideoFormat(codec_name));
    if (!decoder) {
      LOG(ERROR) << "Failed to create decoder for quality assessment.";
      return nullptr;
    }

    webrtc::VideoDecoder::Settings dec_settings;
    dec_settings.set_codec_type(codec_type);
    dec_settings.set_number_of_cores(4);
    if (!decoder->Configure(dec_settings)) {
      LOG(ERROR) << "Failed to configure decoder for quality assessment.";
      return nullptr;
    }

    return base::WrapUnique(new BenchmarkVideoDecoder(std::move(decoder)));
  }

  BenchmarkVideoDecoder(const BenchmarkVideoDecoder&) = delete;
  BenchmarkVideoDecoder& operator=(const BenchmarkVideoDecoder&) = delete;

  ~BenchmarkVideoDecoder() {
    if (decoder_) {
      decoder_->Release();
    }
  }

  std::optional<webrtc::VideoFrame> Decode(
      const webrtc::DesktopSize& size,
      size_t frame_index,
      bool key_frame,
      webrtc::scoped_refptr<webrtc::EncodedImageBuffer> encoded_data) {
    const uint32_t rtp_timestamp = static_cast<uint32_t>(frame_index * 3000);
    webrtc::EncodedImage encoded_image;
    encoded_image.SetEncodedData(std::move(encoded_data));
    encoded_image._encodedWidth = size.width();
    encoded_image._encodedHeight = size.height();
    encoded_image.set_frame_type(
        key_frame ? webrtc::VideoFrameType::kVideoFrameKey
                  : webrtc::VideoFrameType::kVideoFrameDelta);
    encoded_image.SetRtpTimestamp(rtp_timestamp);

    if (decoder_->Decode(encoded_image, /*render_time_ms=*/0) != 0) {
      LOG(ERROR) << "Failed to decode frame " << frame_index;
      return std::nullopt;
    }

    std::optional<webrtc::VideoFrame> decoded_frame = callback_.TakeFrame();
    if (!decoded_frame.has_value() ||
        decoded_frame->rtp_timestamp() != rtp_timestamp) {
      return std::nullopt;
    }
    return decoded_frame;
  }

 private:
  class FrameCaptureCallback : public webrtc::DecodedImageCallback {
   public:
    using webrtc::DecodedImageCallback::Decoded;

    int32_t Decoded(webrtc::VideoFrame& decoded_image) override {
      last_frame_ = decoded_image;
      return 0;
    }

    std::optional<webrtc::VideoFrame> TakeFrame() {
      auto out = std::move(last_frame_);
      last_frame_.reset();
      return out;
    }

   private:
    std::optional<webrtc::VideoFrame> last_frame_;
  };

  explicit BenchmarkVideoDecoder(std::unique_ptr<webrtc::VideoDecoder> decoder)
      : decoder_(std::move(decoder)) {
    decoder_->RegisterDecodeCompleteCallback(&callback_);
  }

  // Must be declared before `decoder_` so `callback_` outlives `decoder_`
  // during member destruction.
  FrameCaptureCallback callback_;
  std::unique_ptr<webrtc::VideoDecoder> decoder_;
};

struct DecodedYuvFrame {
  webrtc::scoped_refptr<const webrtc::PlanarYuv8Buffer> buffer;
  bool is_i444 = false;
};

std::optional<DecodedYuvFrame> ExtractDecodedYuvFrame(
    const webrtc::VideoFrame& decoded_frame,
    const webrtc::DesktopSize& size,
    ColorSpace target_color_space) {
  auto buf = decoded_frame.video_frame_buffer();
  if (!buf || buf->width() < size.width() || buf->height() < size.height()) {
    return std::nullopt;
  }
  if (target_color_space == ColorSpace::kI444 &&
      buf->type() == webrtc::VideoFrameBuffer::Type::kI444) {
    const webrtc::I444BufferInterface* dec_i444 = buf->GetI444();
    if (!dec_i444) {
      return std::nullopt;
    }
    return DecodedYuvFrame{
        .buffer =
            webrtc::scoped_refptr<const webrtc::PlanarYuv8Buffer>(dec_i444),
        .is_i444 = true,
    };
  }
  webrtc::scoped_refptr<webrtc::I420BufferInterface> dec_i420 = buf->ToI420();
  if (!dec_i420) {
    return std::nullopt;
  }
  return DecodedYuvFrame{
      .buffer = std::move(dec_i420),
      .is_i444 = false,
  };
}

double ComputeFullFramePsnr(const webrtc::DesktopSize& size,
                            bool is_i444,
                            base::span<const uint8_t> ref_y,
                            base::span<const uint8_t> ref_u,
                            base::span<const uint8_t> ref_v,
                            const webrtc::PlanarYuv8Buffer& dec_buf) {
  const int width = size.width();
  const int height = size.height();
  const int uv_w = is_i444 ? width : (width + 1) / 2;
  const int uv_h = is_i444 ? height : (height + 1) / 2;

  uint64_t sse_y = libyuv::ComputeSumSquareErrorPlane(
      ref_y.data(), width, dec_buf.DataY(), dec_buf.StrideY(), width, height);
  uint64_t sse_u = libyuv::ComputeSumSquareErrorPlane(
      ref_u.data(), uv_w, dec_buf.DataU(), dec_buf.StrideU(), uv_w, uv_h);
  uint64_t sse_v = libyuv::ComputeSumSquareErrorPlane(
      ref_v.data(), uv_w, dec_buf.DataV(), dec_buf.StrideV(), uv_w, uv_h);
  uint64_t total_samples = static_cast<uint64_t>(width) * height +
                           2ULL * static_cast<uint64_t>(uv_w) * uv_h;
  return libyuv::SumSquareErrorToPsnr(sse_y + sse_u + sse_v, total_samples);
}

std::optional<double> ComputeDirtyRegionPsnr(
    const webrtc::DesktopRegion& updated_region,
    base::span<const uint8_t> ref_y,
    int ref_stride_y,
    base::span<const uint8_t> dec_y,
    int dec_stride_y) {
  if (updated_region.is_empty()) {
    return std::nullopt;
  }
  uint64_t dirty_sse_y = 0;
  uint64_t dirty_samples = 0;
  for (webrtc::DesktopRegion::Iterator r(updated_region); !r.IsAtEnd();
       r.Advance()) {
    const webrtc::DesktopRect& rect = r.rect();
    const size_t ref_offset =
        base::checked_cast<size_t>(rect.top()) * ref_stride_y +
        base::checked_cast<size_t>(rect.left());
    const size_t dec_offset =
        base::checked_cast<size_t>(rect.top()) * dec_stride_y +
        base::checked_cast<size_t>(rect.left());
    dirty_sse_y += libyuv::ComputeSumSquareErrorPlane(
        ref_y.subspan(ref_offset).data(), ref_stride_y,
        dec_y.subspan(dec_offset).data(), dec_stride_y, rect.width(),
        rect.height());
    dirty_samples += static_cast<uint64_t>(rect.width()) * rect.height();
  }
  if (dirty_samples == 0) {
    return std::nullopt;
  }
  return libyuv::SumSquareErrorToPsnr(dirty_sse_y, dirty_samples);
}

QualityStats EvaluateDecodedQuality(
    const EncoderConfig& encoder_config,
    const webrtc::DesktopSize& size,
    base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
        preloaded_frames,
    base::span<FrameMetric> frame_metrics) {
  QualityStats stats;
  if (frame_metrics.empty() || preloaded_frames.size() < frame_metrics.size()) {
    return stats;
  }

  std::unique_ptr<BenchmarkVideoDecoder> decoder =
      BenchmarkVideoDecoder::Create(encoder_config.codec);
  if (!decoder) {
    return stats;
  }

  const int width = size.width();
  const int height = size.height();
  const webrtc::DesktopRect full_rect =
      webrtc::DesktopRect::MakeWH(width, height);
  const size_t y_rows = static_cast<size_t>(height);
  const size_t y_plane_size = static_cast<size_t>(width) * y_rows;
  std::vector<uint8_t> ref_y(y_plane_size);
  std::vector<uint8_t> ref_u(y_plane_size);
  std::vector<uint8_t> ref_v(y_plane_size);

  double sum_psnr = 0.0;
  double min_psnr = 128.0;
  double final_psnr = 0.0;
  double sum_dirty_psnr = 0.0;
  double min_dirty_psnr = 128.0;
  double sum_ssim = 0.0;
  double min_ssim = 1.0;
  double final_ssim = 0.0;
  size_t ssim_count = 0;

  for (size_t i = 0; i < frame_metrics.size(); ++i) {
    auto& m = frame_metrics[i];
    webrtc::scoped_refptr<webrtc::EncodedImageBuffer> encoded_data =
        std::move(m.encoded_data);
    if (!encoded_data || encoded_data->size() == 0 ||
        m.frame_index >= preloaded_frames.size()) {
      continue;
    }

    std::optional<webrtc::VideoFrame> decoded_frame = decoder->Decode(
        size, m.frame_index, m.key_frame, std::move(encoded_data));
    if (!decoded_frame.has_value()) {
      continue;
    }

    std::optional<DecodedYuvFrame> decoded_yuv = ExtractDecodedYuvFrame(
        *decoded_frame, size, encoder_config.color_space);
    if (!decoded_yuv.has_value()) {
      continue;
    }

    const webrtc::DesktopFrame& src_frame = *preloaded_frames[m.frame_index];
    const int uv_w = decoded_yuv->is_i444 ? width : (width + 1) / 2;
    ConvertDesktopFrameRectToYuv(src_frame, full_rect, decoded_yuv->is_i444,
                                 ref_y, width, ref_u, uv_w, ref_v, uv_w);

    const webrtc::PlanarYuv8Buffer& dec_buf = *decoded_yuv->buffer;
    double frame_psnr = ComputeFullFramePsnr(size, decoded_yuv->is_i444, ref_y,
                                             ref_u, ref_v, dec_buf);

    sum_psnr += frame_psnr;
    min_psnr = std::min(min_psnr, frame_psnr);
    final_psnr = frame_psnr;
    stats.frames_decoded++;

    // Compute Y-plane PSNR specifically over delta-frame updated_region()
    // rectangles to catch skipped active-map blocks or dirty-rect conversion
    // bugs without dilution from unchanged background pixels or initial
    // keyframe CBR quantization.
    if (!m.key_frame) {
      // SAFETY: `dec_buf` is a `webrtc::PlanarYuv8Buffer` whose height was
      // verified to be at least `height` (`y_rows`) in
      // `ExtractDecodedYuvFrame()`, guaranteeing at least
      // `dec_buf.StrideY() * y_rows` valid bytes.
      auto dec_y_span = UNSAFE_BUFFERS(base::span(
          dec_buf.DataY(), static_cast<size_t>(dec_buf.StrideY()) * y_rows));
      if (std::optional<double> dirty_psnr =
              ComputeDirtyRegionPsnr(src_frame.updated_region(), ref_y, width,
                                     dec_y_span, dec_buf.StrideY())) {
        sum_dirty_psnr += *dirty_psnr;
        min_dirty_psnr = std::min(min_dirty_psnr, *dirty_psnr);
        stats.dirty_frames_decoded++;
      }
    }

    // Compute Y-plane SSIM on keyframe, final frame, and every 5th frame.
    if (m.key_frame || i + 1 == frame_metrics.size() || (i % 5 == 0)) {
      double frame_ssim =
          libyuv::CalcFrameSsim(ref_y.data(), width, dec_buf.DataY(),
                                dec_buf.StrideY(), width, height);
      sum_ssim += frame_ssim;
      min_ssim = std::min(min_ssim, frame_ssim);
      final_ssim = frame_ssim;
      ssim_count++;
    }
  }

  if (stats.frames_decoded > 0) {
    stats.mean_psnr_db = sum_psnr / stats.frames_decoded;
    stats.min_psnr_db = min_psnr;
    stats.final_frame_psnr_db = final_psnr;
  }
  if (stats.dirty_frames_decoded > 0) {
    stats.dirty_region_mean_psnr_db =
        sum_dirty_psnr / stats.dirty_frames_decoded;
    stats.dirty_region_min_psnr_db = min_dirty_psnr;
  }
  if (ssim_count > 0) {
    stats.mean_ssim = sum_ssim / ssim_count;
    stats.min_ssim = min_ssim;
    stats.final_frame_ssim = final_ssim;
  }
  return stats;
}

base::DictValue SummarizeAndPrintResults(const EncoderConfig& encoder_config,
                                         const RuntimeParams& runtime_params,
                                         const RunResults& run_results) {
  const auto& frame_metrics = run_results.frame_metrics;
  const auto& quality_stats = run_results.quality_stats;
  std::vector<double> all_times_ms;
  std::vector<double> keyframe_times_ms;
  std::vector<double> delta_times_ms;

  std::vector<size_t> all_sizes;
  std::vector<size_t> keyframe_sizes;
  std::vector<size_t> delta_sizes;

  std::vector<int> all_quantizers;
  std::vector<int> delta_quantizers;

  all_times_ms.reserve(frame_metrics.size());
  all_sizes.reserve(frame_metrics.size());
  all_quantizers.reserve(frame_metrics.size());

  for (const auto& m : frame_metrics) {
    all_times_ms.push_back(m.encode_time_ms);
    all_sizes.push_back(m.size_bytes);
    all_quantizers.push_back(m.quantizer);
    if (m.key_frame) {
      keyframe_times_ms.push_back(m.encode_time_ms);
      keyframe_sizes.push_back(m.size_bytes);
    } else {
      delta_times_ms.push_back(m.encode_time_ms);
      delta_sizes.push_back(m.size_bytes);
      delta_quantizers.push_back(m.quantizer);
    }
  }

  LatencyStats all_latency = ComputeLatencyStats(all_times_ms);
  LatencyStats kf_latency = ComputeLatencyStats(keyframe_times_ms);
  LatencyStats delta_latency = ComputeLatencyStats(delta_times_ms);

  SizeStats all_size_stats = ComputeSizeStats(all_sizes);
  SizeStats kf_size_stats = ComputeSizeStats(keyframe_sizes);
  SizeStats delta_size_stats = ComputeSizeStats(delta_sizes);

  QuantizerStats all_qp_stats = ComputeQuantizerStats(all_quantizers);
  QuantizerStats delta_qp_stats = ComputeQuantizerStats(delta_quantizers);

  double wall_clock_ms =
      (run_results.end_time - run_results.start_time).InMillisecondsF();
  double wall_clock_fps = (wall_clock_ms > 0.0 && !frame_metrics.empty())
                              ? (frame_metrics.size() * 1000.0) / wall_clock_ms
                              : 0.0;
  double encoder_fps =
      (all_latency.total_ms > 0.0 && !frame_metrics.empty())
          ? (frame_metrics.size() * 1000.0) / all_latency.total_ms
          : 0.0;
  double updated_area_pct =
      (run_results.total_pixels > 0)
          ? (run_results.updated_pixels * 100.0) / run_results.total_pixels
          : 0.0;
  const size_t stream_frames = run_results.frames_captured > 0
                                   ? run_results.frames_captured
                                   : frame_metrics.size();
  double achieved_bitrate_kbps =
      (stream_frames > 0 && runtime_params.fps > 0.0)
          ? (static_cast<double>(all_size_stats.total_bytes) * 8.0 *
             runtime_params.fps) /
                (stream_frames * 1000.0)
          : 0.0;

  std::ios old_state(nullptr);
  old_state.copyfmt(std::cout);
  std::cout << std::fixed << std::setprecision(2);

  std::cout << "=================================================="
            << std::endl;
  std::cout << "RESULTS: " << encoder_config.name << " ("
            << VideoBenchmarkCodecToString(encoder_config.codec) << ", "
            << runtime_params.size.width() << "x"
            << runtime_params.size.height() << ", " << runtime_params.scenario
            << ", " << runtime_params.fps << " FPS)" << std::endl;
  std::cout << "Config:  Profile "
            << (encoder_config.profile == Profile::k1 ? "1 (I444)" : "0 (I420)")
            << " | Speed " << encoder_config.encoder_speed << " | Active Map: "
            << (encoder_config.use_active_map ? "enabled" : "disabled")
            << " | Target Bitrate: " << encoder_config.bitrate_kbps << " kbps"
            << std::endl;
  std::cout << "--------------------------------------------------"
            << std::endl;
  std::cout << "Frames encoded:           " << frame_metrics.size() << " ("
            << kf_latency.count << " key, " << delta_latency.count << " delta";
  if (run_results.frames_dropped > 0) {
    std::cout << ", " << run_results.frames_dropped << " empty dropped";
  }
  std::cout << ")" << std::endl;
  std::cout << "Average updated area:     " << updated_area_pct << "%"
            << std::endl;
  std::cout << "Wall-clock time:          " << wall_clock_ms << " ms ("
            << wall_clock_fps << " FPS)" << std::endl;
  std::cout << "Encoder-only time:        " << all_latency.total_ms << " ms ("
            << encoder_fps << " FPS)" << std::endl;
  std::cout << "--------------------------------------------------"
            << std::endl;
  std::cout << "Encode Latency (All):     mean=" << all_latency.mean_ms
            << " ms | p50=" << all_latency.p50_ms
            << " ms | p90=" << all_latency.p90_ms
            << " ms | p99=" << all_latency.p99_ms
            << " ms | max=" << all_latency.max_ms << " ms" << std::endl;
  if (kf_latency.count > 0) {
    std::cout << "Encode Latency (Key):     mean=" << kf_latency.mean_ms
              << " ms | max=" << kf_latency.max_ms << " ms" << std::endl;
  }
  if (delta_latency.count > 0) {
    std::cout << "Encode Latency (Delta):   mean=" << delta_latency.mean_ms
              << " ms | p50=" << delta_latency.p50_ms
              << " ms | p90=" << delta_latency.p90_ms
              << " ms | p99=" << delta_latency.p99_ms
              << " ms | max=" << delta_latency.max_ms << " ms" << std::endl;
  }
  std::cout << "--------------------------------------------------"
            << std::endl;
  std::cout << "Stream Bitrate:           " << achieved_bitrate_kbps
            << " kbps (target: " << encoder_config.bitrate_kbps << " kbps)"
            << std::endl;
  std::cout << "Total Encoded Size:       " << all_size_stats.total_bytes
            << " bytes (" << (all_size_stats.total_bytes / 1024.0) << " KiB)"
            << std::endl;
  std::cout << "Frame Size (All):         avg=" << all_size_stats.avg_bytes
            << " B | max=" << all_size_stats.max_bytes << " B" << std::endl;
  if (kf_size_stats.count > 0) {
    std::cout << "Frame Size (Key):         avg=" << kf_size_stats.avg_bytes
              << " B | max=" << kf_size_stats.max_bytes << " B" << std::endl;
  }
  if (delta_size_stats.count > 0) {
    std::cout << "Frame Size (Delta):       avg=" << delta_size_stats.avg_bytes
              << " B | max=" << delta_size_stats.max_bytes << " B" << std::endl;
  }
  if (all_qp_stats.count > 0) {
    std::cout << "Quantizer / QP (All):     avg=" << all_qp_stats.avg_qp
              << " | min=" << all_qp_stats.min_qp
              << " | max=" << all_qp_stats.max_qp << std::endl;
  }
  if (delta_qp_stats.count > 0) {
    std::cout << "Quantizer / QP (Delta):   avg=" << delta_qp_stats.avg_qp
              << " | min=" << delta_qp_stats.min_qp
              << " | max=" << delta_qp_stats.max_qp << std::endl;
  }
  if (quality_stats.frames_decoded > 0) {
    std::cout << "Decoded Quality (PSNR):   mean=" << quality_stats.mean_psnr_db
              << " dB | min=" << quality_stats.min_psnr_db
              << " dB | final=" << quality_stats.final_frame_psnr_db << " dB";
    if (quality_stats.dirty_frames_decoded > 0) {
      std::cout << " | dirty_mean=" << quality_stats.dirty_region_mean_psnr_db
                << " dB | dirty_min=" << quality_stats.dirty_region_min_psnr_db
                << " dB";
    }
    std::cout << std::endl;
    std::cout << std::setprecision(4)
              << "Decoded Quality (SSIM):   mean=" << quality_stats.mean_ssim
              << " | min=" << quality_stats.min_ssim
              << " | final=" << quality_stats.final_frame_ssim
              << std::setprecision(2) << std::endl;
  }
  if (!run_results.trace_path.empty() && run_results.trace_bytes > 0) {
    std::cout << "Perfetto Trace:           "
              << run_results.trace_path.AsUTF8Unsafe() << " ("
              << (run_results.trace_bytes / 1024.0) << " KiB)" << std::endl;
  }
  std::cout << "=================================================="
            << std::endl;

  std::cout.copyfmt(old_state);

  base::DictValue result;
  result.Set("encoder_name", encoder_config.name);
  result.Set("codec", VideoBenchmarkCodecToString(encoder_config.codec));
  result.Set("profile", encoder_config.profile == Profile::k1 ? 1 : 0);
  result.Set("color_space",
             encoder_config.color_space == ColorSpace::kI444 ? "I444" : "I420");
  result.Set("encoder_speed", encoder_config.encoder_speed);
  result.Set("use_active_map", encoder_config.use_active_map);
  result.Set("target_bitrate_kbps", encoder_config.bitrate_kbps);
  result.Set("scenario", runtime_params.scenario);
  result.Set("width", runtime_params.size.width());
  result.Set("height", runtime_params.size.height());
  result.Set("target_fps", runtime_params.fps);

  result.Set("frames_captured", static_cast<int>(stream_frames));
  result.Set("frames_encoded", static_cast<int>(frame_metrics.size()));
  result.Set("empty_frames_dropped",
             static_cast<int>(run_results.frames_dropped));
  result.Set("keyframes_encoded", static_cast<int>(kf_latency.count));
  result.Set("delta_frames_encoded", static_cast<int>(delta_latency.count));
  result.Set("updated_area_percent", updated_area_pct);
  result.Set("wall_clock_time_ms", wall_clock_ms);
  result.Set("wall_clock_fps", wall_clock_fps);
  result.Set("encoder_time_ms", all_latency.total_ms);
  result.Set("encoder_fps", encoder_fps);
  result.Set("achieved_bitrate_kbps", achieved_bitrate_kbps);
  result.Set("total_encoded_bytes",
             static_cast<double>(all_size_stats.total_bytes));

  auto latency_to_dict = [](const LatencyStats& s) {
    base::DictValue d;
    d.Set("count", static_cast<int>(s.count));
    d.Set("total_ms", s.total_ms);
    d.Set("mean_ms", s.mean_ms);
    d.Set("p50_ms", s.p50_ms);
    d.Set("p90_ms", s.p90_ms);
    d.Set("p99_ms", s.p99_ms);
    d.Set("max_ms", s.max_ms);
    return d;
  };
  result.Set("latency_all", latency_to_dict(all_latency));
  result.Set("latency_keyframe", latency_to_dict(kf_latency));
  result.Set("latency_delta", latency_to_dict(delta_latency));

  auto size_to_dict = [](const SizeStats& s) {
    base::DictValue d;
    d.Set("count", static_cast<int>(s.count));
    d.Set("total_bytes", static_cast<double>(s.total_bytes));
    d.Set("avg_bytes", s.avg_bytes);
    d.Set("max_bytes", static_cast<double>(s.max_bytes));
    return d;
  };
  result.Set("frame_size_all", size_to_dict(all_size_stats));
  result.Set("frame_size_keyframe", size_to_dict(kf_size_stats));
  result.Set("frame_size_delta", size_to_dict(delta_size_stats));

  auto qp_to_dict = [](const QuantizerStats& s) {
    base::DictValue d;
    d.Set("count", static_cast<int>(s.count));
    d.Set("avg_qp", s.avg_qp);
    d.Set("min_qp", s.min_qp);
    d.Set("max_qp", s.max_qp);
    return d;
  };
  result.Set("quantizer_all", qp_to_dict(all_qp_stats));
  result.Set("quantizer_delta", qp_to_dict(delta_qp_stats));

  base::DictValue quality_dict;
  quality_dict.Set("frames_decoded",
                   static_cast<int>(quality_stats.frames_decoded));
  quality_dict.Set("dirty_frames_decoded",
                   static_cast<int>(quality_stats.dirty_frames_decoded));
  quality_dict.Set("mean_psnr_db", quality_stats.mean_psnr_db);
  quality_dict.Set("min_psnr_db", quality_stats.min_psnr_db);
  quality_dict.Set("final_frame_psnr_db", quality_stats.final_frame_psnr_db);
  quality_dict.Set("dirty_region_mean_psnr_db",
                   quality_stats.dirty_region_mean_psnr_db);
  quality_dict.Set("dirty_region_min_psnr_db",
                   quality_stats.dirty_region_min_psnr_db);
  quality_dict.Set("mean_ssim", quality_stats.mean_ssim);
  quality_dict.Set("min_ssim", quality_stats.min_ssim);
  quality_dict.Set("final_frame_ssim", quality_stats.final_frame_ssim);
  result.Set("quality", std::move(quality_dict));
  if (!run_results.trace_path.empty() && run_results.trace_bytes > 0) {
    static constexpr char kTraceFileKey[] = "trace_file";
    static constexpr char kTraceBytesKey[] = "trace_bytes";
    result.Set(kTraceFileKey, run_results.trace_path.AsUTF8Unsafe());
    result.Set(kTraceBytesKey, static_cast<double>(run_results.trace_bytes));
  }

  return result;
}

class EncoderBenchmark {
 public:
  // `profiler_env` may be nullptr to disable profiling; if non-null, it is
  // retained and must outlive this `EncoderBenchmark`.
  explicit EncoderBenchmark(
      test::BenchmarkProfilerEnvironment* profiler_env = nullptr,
      std::string_view trace_categories =
          test::kDefaultBenchmarkTraceCategories)
      : profiler_env_(profiler_env), trace_categories_(trace_categories) {
    capture_task_runner_ = base::ThreadPool::CreateSingleThreadTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
        base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    encode_task_runner_ = base::ThreadPool::CreateSingleThreadTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
        base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    capture_task_runner_->PostTask(
        FROM_HERE, base::BindOnce([]() {
          SetCurrentThreadTrackName("CRD Benchmark Capture");
        }));
    encode_task_runner_->PostTask(
        FROM_HERE, base::BindOnce([]() {
          SetCurrentThreadTrackName("CRD Benchmark VideoEncoder");
        }));
  }

  ~EncoderBenchmark() {
    // Flush both runners to ensure no use-after-free.
    base::RunLoop capture_loop;
    capture_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                           capture_loop.QuitClosure());
    capture_loop.Run();

    base::RunLoop encode_loop;
    encode_task_runner_->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::DestroyEncoderOnEncodeThread,
                       base::Unretained(this)),
        encode_loop.QuitClosure());
    encode_loop.Run();
  }

  base::DictValue Run(
      const EncoderConfig& encoder_config,
      const RuntimeParams& runtime_params,
      base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
          preloaded_frames,
      const base::FilePath& trace_path = base::FilePath()) {
    encoder_config_ = encoder_config;
    runtime_params_ = runtime_params;
    encoder_config_.bitrate_kbps = GetTargetBitrateKbps(
        encoder_config_.bitrate_kbps, runtime_params_.size);
    preloaded_frames_ = preloaded_frames;
    next_frame_index_ = 0;
    top_off_active_ = false;
    last_encoded_frame_index_.reset();
    run_results_ = RunResults();
    run_results_.trace_path = trace_path;
    run_results_.frame_metrics.reserve(preloaded_frames.size());

    if (preloaded_frames.empty()) {
      LOG(ERROR) << "No frames available to encode.";
      return base::DictValue();
    }

    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    main_task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();

    // Ensure encoder is initialized and warmed up before starting the timer.
    // RunLoop::QuitClosure() is thread-safe and is invoked on
    // `encode_task_runner_` once the warm-up encode and encoder creation
    // complete.
    base::RunLoop init_loop;
    encode_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::InitializeEncoderOnEncodeThread,
                       base::Unretained(this),
                       base::ScopedClosureRunner(init_loop.QuitClosure())));
    init_loop.Run();

    if (!encoder_initialized_) {
      LOG(ERROR) << "Failed to initialize encoder: " << encoder_config_.name;
      preloaded_frames_ = {};
      run_results_ = RunResults();
      return base::DictValue();
    }

    std::cout << "Running encoder '" << encoder_config_.name << "'..."
              << std::endl;
    {
      test::ScopedBenchmarkTraceSession trace_session(profiler_env_, trace_path,
                                                      trace_categories_);
      {
        TRACE_EVENT(kRemotingTraceCategory, "EncoderBenchmark::Run", "encoder",
                    encoder_config_.name, "scenario", runtime_params_.scenario,
                    "width", runtime_params_.size.width(), "height",
                    runtime_params_.size.height());
        run_results_.start_time = base::TimeTicks::Now();

        capture_task_runner_->PostTask(
            FROM_HERE,
            base::BindOnce(&EncoderBenchmark::CaptureNextFrameOnCaptureThread,
                           base::Unretained(this)));

        run_loop.Run();
        run_results_.end_time = base::TimeTicks::Now();
      }
      run_results_.trace_bytes = trace_session.StopAndSave();
    }

    // Destroy the encoder between runs to ensure clean state.
    base::RunLoop destroy_loop;
    encode_task_runner_->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::DestroyEncoderOnEncodeThread,
                       base::Unretained(this)),
        destroy_loop.QuitClosure());
    destroy_loop.Run();

    run_results_.quality_stats =
        EvaluateDecodedQuality(encoder_config_, runtime_params_.size,
                               preloaded_frames_, run_results_.frame_metrics);
    preloaded_frames_ = {};
    base::DictValue summary = SummarizeAndPrintResults(
        encoder_config_, runtime_params_, run_results_);
    run_results_ = RunResults();
    return summary;
  }

 private:
  void InitializeEncoderOnEncodeThread(
      base::ScopedClosureRunner on_initialized) {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    warmup_encoder_ = CreateEncoder(encoder_config_);
    if (!warmup_encoder_) {
      encoder_initialized_ = false;
      return;
    }

    // Run a single warm-up encode on a temporary instance to warm up the
    // encode thread, SIMD dispatch tables, and allocator caches without
    // mutating the rate-control state of |encoder_|.
    WebrtcVideoEncoder::FrameParams warmup_params;
    warmup_params.bitrate_kbps = encoder_config_.bitrate_kbps;
    warmup_params.duration = base::Hertz(runtime_params_.fps);
    warmup_params.fps = static_cast<int>(std::round(runtime_params_.fps));
    warmup_params.key_frame = true;
    warmup_params.clear_active_map = true;
    warmup_encoder_->Encode(
        preloaded_frames_[0]->Share(), warmup_params,
        base::BindOnce(&EncoderBenchmark::OnWarmupEncodedOnEncodeThread,
                       base::Unretained(this), std::move(on_initialized)));
  }

  void OnWarmupEncodedOnEncodeThread(
      base::ScopedClosureRunner on_initialized,
      WebrtcVideoEncoder::EncodeResult /*result*/,
      std::unique_ptr<WebrtcVideoEncoder::EncodedFrame> /*frame*/) {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    // Defer resetting |warmup_encoder_| and creating |encoder_| to a follow-up
    // task on |encode_task_runner_| so synchronous encoders finish unwinding
    // Encode() before |warmup_encoder_| is destroyed, and two encoder instances
    // are never alive simultaneously.
    encode_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::FinishWarmupOnEncodeThread,
                       base::Unretained(this), std::move(on_initialized)));
  }

  void FinishWarmupOnEncodeThread(base::ScopedClosureRunner on_initialized) {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    warmup_encoder_.reset();
    encoder_ = CreateEncoder(encoder_config_);
    encoder_initialized_ = (encoder_ != nullptr);
  }

  void DestroyEncoderOnEncodeThread() {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    warmup_encoder_.reset();
    encoder_.reset();
    encoder_initialized_ = false;
  }

  void CaptureNextFrameOnCaptureThread() {
    DCHECK(capture_task_runner_->RunsTasksInCurrentSequence());
    DCHECK_GT(runtime_params_.fps, 0.0);

    while (next_frame_index_ < preloaded_frames_.size()) {
      const size_t frame_index = next_frame_index_++;
      std::unique_ptr<webrtc::DesktopFrame> frame =
          preloaded_frames_[frame_index]->Share();

      const bool key_frame = (frame_index == 0);
      const base::TimeDelta time_since_last_encode =
          last_encoded_frame_index_.has_value()
              ? base::Seconds(static_cast<double>(frame_index -
                                                  *last_encoded_frame_index_) /
                              runtime_params_.fps)
              : base::TimeDelta::Max();

      // Stats are tracked across all captured stream frames on the capture
      // thread. Use int64_t to prevent overflow for large dimensions.
      run_results_.frames_captured++;
      run_results_.total_pixels += static_cast<int64_t>(frame->size().width()) *
                                   static_cast<int64_t>(frame->size().height());
      for (webrtc::DesktopRegion::Iterator r(frame->updated_region());
           !r.IsAtEnd(); r.Advance()) {
        run_results_.updated_pixels += static_cast<int64_t>(r.rect().width()) *
                                       static_cast<int64_t>(r.rect().height());
      }

      // Mirror WebrtcVideoEncoderWrapper::Encode(): once quality top-off
      // completes, drop zero-damage frames up to kKeepAliveInterval so empty
      // idle frames do not skew delta encode latency and frame-size stats.
      if (!key_frame && frame->updated_region().is_empty() &&
          !top_off_active_ && time_since_last_encode < kKeepAliveInterval) {
        run_results_.frames_dropped++;
        continue;
      }

      last_encoded_frame_index_ = frame_index;

      WebrtcVideoEncoder::FrameParams params;
      params.bitrate_kbps = encoder_config_.bitrate_kbps;
      params.duration = base::Hertz(runtime_params_.fps);
      params.fps = static_cast<int>(std::round(runtime_params_.fps));
      params.key_frame = key_frame;
      params.clear_active_map = !top_off_active_;
      params.screen_id = 0;
      params.trace_id = NextPerfettoFrameTraceId();

      TRACE_EVENT(kRemotingVideoTraceCategory,
                  "EncoderBenchmark::DispatchFrame",
                  perfetto::Flow::Global(params.trace_id), "frame_index",
                  frame_index, "key_frame", key_frame);

      encode_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&EncoderBenchmark::EncodeFrameOnEncodeThread,
                         base::Unretained(this), frame_index, std::move(frame),
                         params));
      return;
    }

    main_task_runner_->PostTask(FROM_HERE, quit_closure_);
  }

  void EncodeFrameOnEncodeThread(
      size_t frame_index,
      std::unique_ptr<webrtc::DesktopFrame> frame,
      const WebrtcVideoEncoder::FrameParams& params) {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    if (!encoder_) {
      LOG(ERROR) << "Encoder was not initialized.";
      main_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&EncoderBenchmark::OnFrameEncodedCompleteOnMainThread,
                         base::Unretained(this)));
      return;
    }
    encoder_->Encode(
        std::move(frame), params,
        base::BindOnce(&EncoderBenchmark::OnFrameEncodedOnEncodeThread,
                       base::Unretained(this), frame_index,
                       base::TimeTicks::Now()));
  }

  void OnFrameEncodedOnEncodeThread(
      size_t frame_index,
      base::TimeTicks encode_start_time,
      WebrtcVideoEncoder::EncodeResult result,
      std::unique_ptr<WebrtcVideoEncoder::EncodedFrame> frame) {
    DCHECK(encode_task_runner_->RunsTasksInCurrentSequence());
    base::TimeDelta elapsed = base::TimeTicks::Now() - encode_start_time;
    if (result == WebrtcVideoEncoder::EncodeResult::SUCCEEDED && frame) {
      FrameMetric metric;
      metric.frame_index = frame_index;
      metric.encode_time_ms = elapsed.InMillisecondsF();
      metric.size_bytes = frame->data ? frame->data->size() : 0;
      metric.quantizer = frame->quantizer;
      metric.key_frame = frame->key_frame;
      metric.encoded_data = frame->data;
      run_results_.frame_metrics.push_back(std::move(metric));
      top_off_active_ = (frame->quantizer > WebrtcVideoEncoder::kMinQuantizer);
    } else {
      LOG(ERROR) << "Encoder failed to encode frame.";
      top_off_active_ = false;
    }
    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::OnFrameEncodedCompleteOnMainThread,
                       base::Unretained(this)));
  }

  void OnFrameEncodedCompleteOnMainThread() {
    DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
    capture_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&EncoderBenchmark::CaptureNextFrameOnCaptureThread,
                       base::Unretained(this)));
  }

  raw_ptr<test::BenchmarkProfilerEnvironment> profiler_env_ = nullptr;
  std::string trace_categories_;
  scoped_refptr<base::SingleThreadTaskRunner> capture_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> encode_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> main_task_runner_;
  std::unique_ptr<WebrtcVideoEncoder> warmup_encoder_;
  std::unique_ptr<WebrtcVideoEncoder> encoder_;
  bool encoder_initialized_ = false;

  EncoderConfig encoder_config_;
  RuntimeParams runtime_params_;

  base::raw_span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
      preloaded_frames_;
  size_t next_frame_index_ = 0;
  bool top_off_active_ = false;
  std::optional<size_t> last_encoded_frame_index_;
  RunResults run_results_;
  base::RepeatingClosure quit_closure_;
};

void PrintHelp(const char* executable_name) {
  std::cout << "Usage: " << executable_name << R"( [options]

Options:
  --config=<path>        Path to JSON benchmark configuration file
  --chrome-path=<path>   Override path to the Chrome/Chromium binary
  --frame-dir=<path>     Override path to pre-generated PNG frames
  --output-json=<path>   Write benchmark results to the specified JSON file
  --trace-dir=<path>     Write per-run Perfetto .pftrace files into <path>
  --trace-file=<path>    Write single-run Perfetto .pftrace file to <path>
  --trace-categories=<csv>
                         Override enabled Perfetto TrackEvent categories
  --perf-ctl-fd=<fd>     Linux perf control FIFO fd (perf record --control)
  --perf-ctl-ack-fd=<fd> Optional Linux perf ack FIFO fd
  --help                 Print this help message and JSON schema

Supported scenarios ("scenarios" array in JSON config):
  Single-regime scenarios (all included when specifying "all"):
    desktop_clock, scroll_vertical, scroll_horizontal, moving_window,
    busy_developer, low_motion, high_motion, chaos_stress
  Composite multi-regime workflow scenario:
    desktop_workflow     6-phase sequence (idle -> scroll -> reading pause ->
                         window drag -> chaos burst -> idle recovery) on a
                         single encoder instance; "frames" >= 180 recommended
                         at 30 FPS so idle phases include 1 Hz clock ticks.

Example JSON configuration:
{
  "frames": 180,
  "fps": 30.0,
  "bitrate_kbps": 5000,
  "sizes": ["1920x1080", "2560x1440", "3840x2160"],
  "scenarios": ["desktop_clock", "scroll_vertical", "desktop_workflow"],
  "encoders": [
    {
      "name": "av1_s11_no_am",
      "codec": "av1",
      "profile": 0,
      "encoder_speed": 11,
      "use_active_map": false
    },
    {
      "name": "vp9_s9_i420",
      "codec": "vp9",
      "profile": 0,
      "encoder_speed": 9
    },
    {
      "name": "vp8_default",
      "codec": "vp8"
    }
  ]
}
)";
}

bool ConfigureBenchmarkProfiling(const base::CommandLine& cmd_line,
                                 BenchmarkConfig& config) {
  static constexpr char kTraceDirSwitch[] = "trace-dir";
  static constexpr char kTraceFileSwitch[] = "trace-file";
  static constexpr char kTraceCategoriesSwitch[] = "trace-categories";
  static constexpr char kPerfCtlFdSwitch[] = "perf-ctl-fd";
  static constexpr char kPerfCtlAckFdSwitch[] = "perf-ctl-ack-fd";

  if (cmd_line.HasSwitch(kTraceDirSwitch)) {
    base::FilePath trace_dir = cmd_line.GetSwitchValuePath(kTraceDirSwitch);
    if (trace_dir.empty()) {
      LOG(ERROR) << "--" << kTraceDirSwitch << " requires a non-empty path.";
      return false;
    }
    config.trace_dir = std::move(trace_dir);
  }
  if (cmd_line.HasSwitch(kTraceFileSwitch)) {
    base::FilePath trace_file_path =
        cmd_line.GetSwitchValuePath(kTraceFileSwitch);
    if (trace_file_path.empty()) {
      LOG(ERROR) << "--" << kTraceFileSwitch << " requires a non-empty path.";
      return false;
    }
    config.trace_file_path = std::move(trace_file_path);
  }
  if (cmd_line.HasSwitch(kTraceCategoriesSwitch)) {
    std::string trace_categories =
        cmd_line.GetSwitchValueASCII(kTraceCategoriesSwitch);
    PerfettoTraceConfig trace_config;
    trace_config.enabled_categories =
        base::SplitString(trace_categories, ",", base::TRIM_WHITESPACE,
                          base::SPLIT_WANT_NONEMPTY);
    if (!trace_config.IsValid()) {
      LOG(ERROR) << "--" << kTraceCategoriesSwitch
                 << " must specify at least one enabled Perfetto category.";
      return false;
    }
    config.trace_categories = std::move(trace_categories);
  }
  if (cmd_line.HasSwitch(kPerfCtlFdSwitch) ||
      cmd_line.HasSwitch(kPerfCtlAckFdSwitch)) {
#if !BUILDFLAG(IS_POSIX)
    LOG(ERROR) << "--" << kPerfCtlFdSwitch << " and --" << kPerfCtlAckFdSwitch
               << " are only supported on POSIX platforms.";
    return false;
#else
    if (cmd_line.HasSwitch(kPerfCtlFdSwitch)) {
      if (!base::StringToInt(cmd_line.GetSwitchValueASCII(kPerfCtlFdSwitch),
                             &config.perf_ctl_fd) ||
          config.perf_ctl_fd < 0) {
        LOG(ERROR) << "Invalid non-negative integer for --" << kPerfCtlFdSwitch
                   << ".";
        return false;
      }
    }
    if (cmd_line.HasSwitch(kPerfCtlAckFdSwitch)) {
      if (!base::StringToInt(cmd_line.GetSwitchValueASCII(kPerfCtlAckFdSwitch),
                             &config.perf_ctl_ack_fd) ||
          config.perf_ctl_ack_fd < 0) {
        LOG(ERROR) << "Invalid non-negative integer for --"
                   << kPerfCtlAckFdSwitch << ".";
        return false;
      }
    }
    if (config.perf_ctl_ack_fd >= 0 && config.perf_ctl_fd < 0) {
      LOG(ERROR) << "--" << kPerfCtlAckFdSwitch << " requires --"
                 << kPerfCtlFdSwitch << ".";
      return false;
    }
    if (config.perf_ctl_ack_fd >= 0 &&
        config.perf_ctl_ack_fd == config.perf_ctl_fd) {
      LOG(ERROR) << "--" << kPerfCtlAckFdSwitch << " must differ from --"
                 << kPerfCtlFdSwitch << ".";
      return false;
    }
#endif
  }

  if (!config.trace_file_path.empty()) {
    if (!config.trace_dir.empty()) {
      LOG(ERROR) << "--" << kTraceFileSwitch << " cannot be combined with --"
                 << kTraceDirSwitch << " or JSON '" << kTraceDirKey << "'.";
      return false;
    }
    const bool single_run = config.scenarios.size() == 1 &&
                            config.sizes.size() == 1 &&
                            config.encoders.size() == 1;
    if (!single_run) {
      LOG(ERROR) << "--" << kTraceFileSwitch
                 << " requires a single-run configuration (1 scenario, 1 size, "
                    "1 encoder); use --"
                 << kTraceDirSwitch << " for multi-run benchmarks.";
      return false;
    }
  }

  return true;
}

bool InitializeBenchmarkConfig(const base::CommandLine& cmd_line,
                               BenchmarkConfig& config) {
  static constexpr char kConfigSwitch[] = "config";
  static constexpr const char* kRemovedSwitches[] = {
      "codec",    "profile", "encoder-speed", "use-active-map", "bitrate",
      "duration", "fps",     "max-frames",    "scenarios",      "sizes"};
  for (const char* removed : kRemovedSwitches) {
    if (cmd_line.HasSwitch(removed)) {
      LOG(ERROR) << "--" << removed
                 << " is no longer supported on the command line. Provide a "
                    "JSON config file via --"
                 << kConfigSwitch << "=<path> (see --" << kHelpSwitch << ").";
      return false;
    }
  }

  config.sizes = GetDefaultVideoBenchmarkSizes();
  config.scenarios = GetDefaultVideoBenchmarkScenarios();
  EncoderConfig default_encoder;
  default_encoder.name = DefaultVideoBenchmarkEncoderName(default_encoder);
  config.encoders = {default_encoder};

  if (cmd_line.HasSwitch(kConfigSwitch)) {
    base::FilePath config_path = cmd_line.GetSwitchValuePath(kConfigSwitch);
    auto extra_key_handler = base::BindRepeating(
        [](BenchmarkConfig* out_config, std::string_view key,
           const base::Value& value) {
          if (key != kTraceDirKey) {
            return false;
          }
          if (!value.is_string()) {
            LOG(ERROR) << "'" << kTraceDirKey << "' must be a string.";
            return false;
          }
          out_config->trace_dir =
              base::FilePath::FromUTF8Unsafe(value.GetStr());
          return true;
        },
        base::Unretained(&config));
    if (!LoadVideoBenchmarkConfigFile(config_path, config, extra_key_handler)) {
      return false;
    }
  }

  ApplyVideoBenchmarkCommonSwitches(cmd_line, config);
  return ConfigureBenchmarkProfiling(cmd_line, config);
}

}  // namespace

}  // namespace remoting

int main(int argc, char** argv) {
  base::CommandLine::Init(argc, argv);
  base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();

  if (cmd_line->HasSwitch(remoting::kHelpSwitch)) {
    remoting::PrintHelp(argv[0]);
    return 0;
  }

  TestTimeouts::Initialize();
  base::test::TaskEnvironment task_environment;

  remoting::BenchmarkConfig config;
  if (!remoting::InitializeBenchmarkConfig(*cmd_line, config)) {
    return 1;
  }

  std::optional<remoting::test::BenchmarkProfilerEnvironment> profiler_env;
  if (!config.trace_dir.empty() || !config.trace_file_path.empty() ||
      config.perf_ctl_fd >= 0) {
    profiler_env.emplace(config.perf_ctl_fd, config.perf_ctl_ack_fd,
                         "CRD VideoEncoder Benchmark");
  }

  remoting::EncoderBenchmark benchmark(profiler_env ? &*profiler_env : nullptr,
                                       config.trace_categories);
  base::ListValue all_results;

  for (const auto& scenario : config.scenarios) {
    for (const auto& size : config.sizes) {
      auto preloaded_frames = remoting::LoadFrames(config, scenario, size);
      if (preloaded_frames.empty()) {
        LOG(ERROR) << "No frames generated for scenario '" << scenario
                   << "' at " << size.width() << "x" << size.height() << ".";
        continue;
      }

      remoting::RuntimeParams runtime_params;
      runtime_params.fps = config.fps;
      runtime_params.size = size;
      runtime_params.scenario = scenario;

      for (const auto& encoder_config : config.encoders) {
        base::FilePath trace_path =
            !config.trace_file_path.empty()
                ? config.trace_file_path
                : remoting::test::BuildBenchmarkTraceFilePath(  // IN-TEST
                      config.trace_dir, scenario, size.width(), size.height(),
                      encoder_config.name);
        base::DictValue run_result = benchmark.Run(
            encoder_config, runtime_params, preloaded_frames, trace_path);
        if (!run_result.empty()) {
          all_results.Append(std::move(run_result));
        }
      }
    }
  }

  if (!config.output_json_path.empty()) {
    base::DictValue root_output;
    root_output.Set("results", std::move(all_results));
    std::string json_output;
    if (base::JSONWriter::WriteWithOptions(
            root_output, base::JSONWriter::OPTIONS_PRETTY_PRINT,
            &json_output) &&
        base::WriteFile(config.output_json_path, json_output)) {
      std::cout << "Wrote benchmark results to " << config.output_json_path
                << std::endl;
    } else {
      LOG(ERROR) << "Failed to write JSON results to "
                 << config.output_json_path;
      return 1;
    }
  }

  return 0;
}
