// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/cast/sender/performance_metrics_overlay.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/stack_allocated.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "skia/ext/font_utils.h"
#include "third_party/libyuv/include/libyuv/convert.h"
#include "third_party/libyuv/include/libyuv/planar_functions.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFontMetrics.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/gfx/geometry/rect.h"

namespace media::cast {

namespace {

constexpr int kNumHeaderLines = 4;
constexpr int kNumUtilizationBars = 2;
constexpr int kMaxCharsPerLine = 42;
constexpr float kMinFontSize = 10.0f;
constexpr float kMaxFontSize = 36.0f;
constexpr size_t kMaxSmootherSamples = 240;

// Semi-transparent (~80% opaque) dark monochrome backdrop with dimmed labels
// and bright values so live numbers stay readable over dark and bright scenes.
constexpr uint8_t kNeutralChroma = 128;
constexpr uint8_t kBackgroundLuma = 16;
constexpr int kBackgroundAlphaNum = 4;
constexpr int kBackgroundAlphaDen = 5;
constexpr uint8_t kBorderLuma = 72;
constexpr uint8_t kTrackLuma = 76;
constexpr uint8_t kHeaderLuma = 248;
constexpr uint8_t kDimLabelLuma = 168;
constexpr uint8_t kValueLuma = 242;
constexpr uint8_t kNormalBarLuma = 220;
constexpr uint8_t kOverloadBarLuma = 255;

struct TextSpan {
  std::string_view text;
  uint8_t luma = kValueLuma;
};

sk_sp<SkTypeface> GetOverlayTypeface() {
  static const base::NoDestructor<sk_sp<SkTypeface>> kTypeface([]() {
    sk_sp<SkTypeface> tf =
        skia::MakeTypefaceFromName("monospace", SkFontStyle::Normal());
    return tf ? tf : skia::DefaultTypeface();
  }());
  return *kTypeface;
}

uint8_t BlendSample(uint8_t bg, uint8_t fg, int alpha_num, int alpha_den) {
  return static_cast<uint8_t>((static_cast<int>(bg) * (alpha_den - alpha_num) +
                               static_cast<int>(fg) * alpha_num +
                               alpha_den / 2) /
                              alpha_den);
}

double FiniteOrZero(double value) {
  return std::isfinite(value) ? value : 0.0;
}

scoped_refptr<VideoFrame> CopyVideoFrame(scoped_refptr<VideoFrame> source) {
  // Currently Cast supports I420 and NV12.
  CHECK(source->format() == PIXEL_FORMAT_I420 ||
        source->format() == PIXEL_FORMAT_NV12);

  const scoped_refptr<VideoFrame> frame = VideoFrame::CreateFrame(
      source->format(), source->coded_size(), source->visible_rect(),
      source->natural_size(), source->timestamp());
  if (!frame) {
    return nullptr;
  }

  if (source->format() == PIXEL_FORMAT_I420) {
    libyuv::I420Copy(source->data(VideoFrame::Plane::kY),
                     source->stride(VideoFrame::Plane::kY),
                     source->data(VideoFrame::Plane::kU),
                     source->stride(VideoFrame::Plane::kU),
                     source->data(VideoFrame::Plane::kV),
                     source->stride(VideoFrame::Plane::kV),
                     frame->writable_data(VideoFrame::Plane::kY),
                     frame->stride(VideoFrame::Plane::kY),
                     frame->writable_data(VideoFrame::Plane::kU),
                     frame->stride(VideoFrame::Plane::kU),
                     frame->writable_data(VideoFrame::Plane::kV),
                     frame->stride(VideoFrame::Plane::kV),
                     source->coded_size().width(),
                     source->coded_size().height());
  } else {
    libyuv::NV12Copy(source->data(VideoFrame::Plane::kY),
                     source->stride(VideoFrame::Plane::kY),
                     source->data(VideoFrame::Plane::kUV),
                     source->stride(VideoFrame::Plane::kUV),
                     frame->writable_data(VideoFrame::Plane::kY),
                     frame->stride(VideoFrame::Plane::kY),
                     frame->writable_data(VideoFrame::Plane::kUV),
                     frame->stride(VideoFrame::Plane::kUV),
                     source->coded_size().width(),
                     source->coded_size().height());
  }

  frame->metadata().MergeMetadataFrom(source->metadata());
  frame->set_color_space(source->ColorSpace());
  frame->set_hdr_metadata(source->hdr_metadata());

  // Copy back any feedback metadata written onto `frame` before `source`'s
  // destruction observers run. `base::Unretained(frame.get())` is safe because
  // `frame` runs its destruction observers before destroying itself.
  frame->AddDestructionObserver(base::BindOnce(
      [](const VideoFrame* sent_frame, scoped_refptr<VideoFrame> source_frame) {
        source_frame->set_metadata(sent_frame->metadata());
      },
      base::Unretained(frame.get()), std::move(source)));

  return frame;
}

class OverlayCanvas {
  STACK_ALLOCATED();

 public:
  // `frame` must be non-null and outlive this OverlayCanvas.
  explicit OverlayCanvas(VideoFrame* frame)
      : frame_(*frame),
        width_(frame->visible_rect().width()),
        height_(frame->visible_rect().height()),
        y_stride_(frame->stride(VideoFrame::Plane::kY)),
        y_data_(frame->GetWritableVisiblePlaneData(VideoFrame::Plane::kY)) {
    CHECK(frame);
    CHECK_GT(y_stride_, 0);
  }

  void BlendLuma(const gfx::Rect& rect,
                 uint8_t luma,
                 int alpha_num,
                 int alpha_den) {
    const gfx::Rect clipped = Clip(rect);
    if (clipped.IsEmpty()) {
      return;
    }
    const size_t stride = static_cast<size_t>(y_stride_);
    const size_t x = static_cast<size_t>(clipped.x());
    const size_t w = static_cast<size_t>(clipped.width());
    for (int py = clipped.y(); py < clipped.bottom(); ++py) {
      for (uint8_t& px :
           y_data_.subspan(static_cast<size_t>(py) * stride + x, w)) {
        px = BlendSample(px, luma, alpha_num, alpha_den);
      }
    }
  }

  // Pulls chroma samples lying completely within `rect` toward neutral gray
  // so the monochrome backdrop does not tint bright text over saturated video.
  void BlendChroma(const gfx::Rect& rect,
                   uint8_t target_chroma,
                   int alpha_num,
                   int alpha_den) {
    const gfx::Rect clipped = Clip(rect);
    if (clipped.IsEmpty()) {
      return;
    }
    const int uv_x0 = (clipped.x() + 1) / 2;
    const int uv_x1 = clipped.right() / 2;
    const int uv_y0 = (clipped.y() + 1) / 2;
    const int uv_y1 = clipped.bottom() / 2;
    const int uv_width = uv_x1 - uv_x0;
    if (uv_width <= 0 || uv_y1 <= uv_y0) {
      return;
    }

    if (frame_->format() == PIXEL_FORMAT_I420) {
      const size_t u_stride =
          static_cast<size_t>(frame_->stride(VideoFrame::Plane::kU));
      const size_t v_stride =
          static_cast<size_t>(frame_->stride(VideoFrame::Plane::kV));
      base::span<uint8_t> u_data =
          frame_->GetWritableVisiblePlaneData(VideoFrame::Plane::kU);
      base::span<uint8_t> v_data =
          frame_->GetWritableVisiblePlaneData(VideoFrame::Plane::kV);
      for (int uv_y = uv_y0; uv_y < uv_y1; ++uv_y) {
        for (uint8_t& px : u_data.subspan(static_cast<size_t>(uv_y) * u_stride +
                                              static_cast<size_t>(uv_x0),
                                          static_cast<size_t>(uv_width))) {
          px = BlendSample(px, target_chroma, alpha_num, alpha_den);
        }
        for (uint8_t& px : v_data.subspan(static_cast<size_t>(uv_y) * v_stride +
                                              static_cast<size_t>(uv_x0),
                                          static_cast<size_t>(uv_width))) {
          px = BlendSample(px, target_chroma, alpha_num, alpha_den);
        }
      }
    } else if (frame_->format() == PIXEL_FORMAT_NV12) {
      const size_t uv_stride =
          static_cast<size_t>(frame_->stride(VideoFrame::Plane::kUV));
      base::span<uint8_t> uv_data =
          frame_->GetWritableVisiblePlaneData(VideoFrame::Plane::kUV);
      const size_t byte_x0 = static_cast<size_t>(uv_x0) * 2;
      const size_t byte_width = static_cast<size_t>(uv_width) * 2;
      for (int uv_y = uv_y0; uv_y < uv_y1; ++uv_y) {
        for (uint8_t& px : uv_data.subspan(
                 static_cast<size_t>(uv_y) * uv_stride + byte_x0, byte_width)) {
          px = BlendSample(px, target_chroma, alpha_num, alpha_den);
        }
      }
    }
  }

  void BlendForeground(const gfx::Rect& box,
                       base::span<const uint8_t> fg_luma,
                       base::span<const uint8_t> fg_alpha) {
    const int box_w = box.width();
    const int box_h = box.height();
    const size_t expected =
        static_cast<size_t>(box_w) * static_cast<size_t>(box_h);
    if (box_w <= 0 || box_h <= 0 || fg_luma.size() < expected ||
        fg_alpha.size() < expected) {
      return;
    }
    const gfx::Rect clipped = Clip(box);
    if (clipped.IsEmpty()) {
      return;
    }
    const size_t y_stride = static_cast<size_t>(y_stride_);
    const int x_off = clipped.x() - box.x();
    const int y_off = clipped.y() - box.y();
    for (int row = 0; row < clipped.height(); ++row) {
      const size_t src_row_off =
          static_cast<size_t>(y_off + row) * static_cast<size_t>(box_w) +
          static_cast<size_t>(x_off);
      const base::span<const uint8_t> luma_row =
          fg_luma.subspan(src_row_off, static_cast<size_t>(clipped.width()));
      const base::span<const uint8_t> alpha_row =
          fg_alpha.subspan(src_row_off, static_cast<size_t>(clipped.width()));
      base::span<uint8_t> dst_row =
          y_data_.subspan(static_cast<size_t>(clipped.y() + row) * y_stride +
                              static_cast<size_t>(clipped.x()),
                          static_cast<size_t>(clipped.width()));
      for (size_t col = 0; col < dst_row.size(); ++col) {
        const uint8_t a = alpha_row[col];
        if (a == 255) {
          dst_row[col] = luma_row[col];
        } else if (a > 0) {
          uint8_t& dst = dst_row[col];
          dst = static_cast<uint8_t>(
              dst + ((static_cast<int>(luma_row[col]) - dst) * a + 127) / 255);
        }
      }
    }
  }

 private:
  gfx::Rect Clip(const gfx::Rect& rect) const {
    gfx::Rect clipped = rect;
    clipped.Intersect(gfx::Rect(0, 0, width_, height_));
    return clipped;
  }

  const raw_ref<VideoFrame> frame_;
  const int width_;
  const int height_;
  const int y_stride_;
  base::span<uint8_t> y_data_;
};

// Renders the HUD foreground (border, bars, and Skia anti-aliased text) into
// reusable box-local luma and alpha buffers so PerformanceOverlay can cache the
// rasterized overlay across frames between 500 ms refreshes.
class HudForegroundBuffer {
  STACK_ALLOCATED();

 public:
  // `luma` and `alpha` must be non-null and outlive this HudForegroundBuffer.
  HudForegroundBuffer(int width,
                      int height,
                      std::vector<uint8_t>* luma,
                      std::vector<uint8_t>* alpha)
      : width_(width), height_(height), luma_(*luma), alpha_(*alpha) {
    CHECK(luma);
    CHECK(alpha);
    const size_t size = static_cast<size_t>(std::max(0, width)) *
                        static_cast<size_t>(std::max(0, height));
    luma_->assign(size, 0);
    alpha_->assign(size, 0);
  }

  void FillRect(const gfx::Rect& rect, uint8_t luma) {
    gfx::Rect clipped = rect;
    clipped.Intersect(gfx::Rect(0, 0, width_, height_));
    if (clipped.IsEmpty()) {
      return;
    }
    const size_t stride = static_cast<size_t>(width_);
    const size_t span_w = static_cast<size_t>(clipped.width());
    for (int y = clipped.y(); y < clipped.bottom(); ++y) {
      const size_t off =
          static_cast<size_t>(y) * stride + static_cast<size_t>(clipped.x());
      std::ranges::fill(base::span(*luma_).subspan(off, span_w), luma);
      std::ranges::fill(base::span(*alpha_).subspan(off, span_w), uint8_t{255});
    }
  }

  void DrawTextLine(std::initializer_list<TextSpan> spans,
                    int x,
                    int y,
                    float font_size,
                    int line_height,
                    int max_chars,
                    int clip_right,
                    int clip_bottom) {
    const int w_limit = std::min(width_, clip_right);
    const int h_limit = std::min(height_, clip_bottom);
    const int draw_w = w_limit - x;
    const int draw_h = std::min(line_height, h_limit - y);
    if (draw_w <= 0 || draw_h <= 0 || x < 0 || y < 0) {
      return;
    }

    sk_sp<SkTypeface> typeface = GetOverlayTypeface();
    if (!typeface) {
      return;
    }

    SkFont font(typeface, font_size);
    font.setEdging(SkFont::Edging::kAntiAlias);
    font.setSubpixel(true);
    SkFontMetrics fm;
    font.getMetrics(&fm);
    const float baseline = -fm.fAscent;

    SkBitmap alpha_bm;
    if (!alpha_bm.tryAllocPixels(SkImageInfo::MakeA8(draw_w, draw_h))) {
      return;
    }

    const size_t stride = static_cast<size_t>(width_);

    SkCanvas sk_canvas(alpha_bm);
    SkPaint paint;
    paint.setColor(SK_ColorWHITE);

    size_t remaining = static_cast<size_t>(std::max(0, max_chars));
    float pen_x = 0.0f;
    for (const TextSpan& span : spans) {
      if (remaining == 0) {
        break;
      }
      if (span.text.empty()) {
        continue;
      }
      const std::string_view visible = span.text.substr(0, remaining);
      remaining -= visible.size();

      alpha_bm.eraseColor(0);
      sk_canvas.drawSimpleText(visible.data(), visible.size(),
                               SkTextEncoding::kUTF8, pen_x, baseline, font,
                               paint);
      const float advance = font.measureText(visible.data(), visible.size(),
                                             SkTextEncoding::kUTF8);
      const int gx0 = std::max(0, static_cast<int>(std::floor(pen_x)) - 1);
      const int gx1 =
          std::min(draw_w, static_cast<int>(std::ceil(pen_x + advance)) + 2);
      for (int gy = 0; gy < draw_h; ++gy) {
        const size_t dst_off =
            static_cast<size_t>(y + gy) * stride + static_cast<size_t>(x);
        base::span<uint8_t> dst_luma =
            base::span(*luma_).subspan(dst_off, static_cast<size_t>(draw_w));
        base::span<uint8_t> dst_alpha =
            base::span(*alpha_).subspan(dst_off, static_cast<size_t>(draw_w));
        for (int gx = gx0; gx < gx1; ++gx) {
          const uint8_t a = *alpha_bm.getAddr8(gx, gy);
          if (a > dst_alpha[static_cast<size_t>(gx)]) {
            dst_alpha[static_cast<size_t>(gx)] = a;
            dst_luma[static_cast<size_t>(gx)] = span.luma;
          }
        }
      }
      pen_x += advance;
    }
  }

 private:
  const int width_;
  const int height_;
  const raw_ref<std::vector<uint8_t>> luma_;
  const raw_ref<std::vector<uint8_t>> alpha_;
};

std::string FormatCodecName(VideoCodec codec) {
  if (codec == VideoCodec::kUnknown) {
    return "UNKNOWN";
  }
  return base::ToUpperASCII(GetCodecName(codec));
}

std::string FormatTimecode(base::TimeDelta duration) {
  const int64_t total_tenths =
      std::max<int64_t>(0, duration.InMilliseconds() / 100);
  const int64_t tenths = total_tenths % 10;
  const int64_t total_seconds = total_tenths / 10;
  const int64_t seconds = total_seconds % 60;
  const int64_t minutes = (total_seconds / 60) % 60;
  const int64_t hours = total_seconds / 3600;
  if (hours > 0) {
    return base::StringPrintf("%" PRId64 ":%02" PRId64 ":%02" PRId64
                              ".%" PRId64,
                              hours, minutes, seconds, tenths);
  }
  return base::StringPrintf("%02" PRId64 ":%02" PRId64 ".%" PRId64, minutes,
                            seconds, tenths);
}

int HeaderLineAdvance(const PerformanceOverlayLayout& layout) {
  return layout.line_height +
         std::max(1, base::ClampRound(layout.font_size * 0.1f));
}

int LabelToBarGap(const PerformanceOverlayLayout& layout) {
  return std::max(2, base::ClampRound(layout.font_size * 0.15f));
}

void DrawBackdrop(OverlayCanvas& canvas, const gfx::Rect& box) {
  canvas.BlendLuma(box, kBackgroundLuma, kBackgroundAlphaNum,
                   kBackgroundAlphaDen);
  canvas.BlendChroma(box, kNeutralChroma, kBackgroundAlphaNum,
                     kBackgroundAlphaDen);
}

void RasterizeHudForeground(const PerformanceOverlayLayout& layout,
                            const PerformanceOverlayMetrics& metrics,
                            int frame_width,
                            int frame_height,
                            std::vector<uint8_t>& fg_luma,
                            std::vector<uint8_t>& fg_alpha) {
  HudForegroundBuffer fg(layout.box_width, layout.box_height, &fg_luma,
                         &fg_alpha);

  // 1px border around the box.
  fg.FillRect(gfx::Rect(0, 0, layout.box_width, 1), kBorderLuma);
  fg.FillRect(gfx::Rect(0, layout.box_height - 1, layout.box_width, 1),
              kBorderLuma);
  fg.FillRect(gfx::Rect(0, 0, 1, layout.box_height), kBorderLuma);
  fg.FillRect(gfx::Rect(layout.box_width - 1, 0, 1, layout.box_height),
              kBorderLuma);

  const int x = layout.padding;
  const int clip_right = layout.box_width - layout.padding;
  const int clip_bottom = layout.box_height - layout.padding;
  auto draw_line = [&](std::initializer_list<TextSpan> spans, int y) {
    fg.DrawTextLine(spans, x, y, layout.font_size, layout.line_height,
                    layout.max_chars_per_line, clip_right, clip_bottom);
  };

  int y = layout.padding;
  const int advance = HeaderLineAdvance(layout);

  const std::string codec = FormatCodecName(metrics.video_codec);
  const std::string_view enc_kind =
      metrics.is_hardware_encoder ? " (HW)" : " (SW)";
  const std::string res_fps = base::StringPrintf(
      "  %dx%d  %dfps", frame_width, frame_height,
      std::max(0, base::ClampRound(FiniteOrZero(metrics.fps))));
  draw_line({{codec, kHeaderLuma},
             {enc_kind, kDimLabelLuma},
             {res_fps, kValueLuma},
             {metrics.in_low_latency_mode ? "  LL" : "", kOverloadBarLuma}},
            y);
  y += advance;

  const std::string bitrate =
      metrics.target_bitrate_bps > 0
          ? base::StringPrintf("%dk", metrics.target_bitrate_bps / 1000)
          : "--";
  const std::string bw =
      metrics.estimated_bandwidth_bps > 0
          ? base::StringPrintf(" (BW %dk)",
                               metrics.estimated_bandwidth_bps / 1000)
          : std::string{};
  const std::string rtt =
      metrics.rtt.is_positive()
          ? base::StringPrintf("%" PRId64 "ms", metrics.rtt.InMilliseconds())
          : "--";
  draw_line({{"Bitrate: ", kDimLabelLuma},
             {bitrate, kValueLuma},
             {bw, kDimLabelLuma},
             {"  RTT: ", kDimLabelLuma},
             {rtt, kValueLuma}},
            y);
  y += advance;

  const std::string delay =
      metrics.target_playout_delay.is_positive()
          ? base::StringPrintf("%" PRId64 "ms",
                               metrics.target_playout_delay.InMilliseconds())
          : "--";
  const std::string in_flight =
      base::StringPrintf("%d", std::max(0, metrics.in_flight_frames));
  const std::string enc_q =
      base::StringPrintf("%d", std::max(0, metrics.frames_in_encoder));
  draw_line({{"Delay: ", kDimLabelLuma},
             {delay, kValueLuma},
             {"  In-flight: ", kDimLabelLuma},
             {in_flight, kValueLuma},
             {"  EncQ: ", kDimLabelLuma},
             {enc_q, kValueLuma}},
            y);
  y += advance;

  const std::string cap_val =
      metrics.capture_duration.is_positive()
          ? base::StringPrintf("%.1fms",
                               metrics.capture_duration.InMillisecondsF())
          : "--";
  const std::string timecode = FormatTimecode(metrics.stream_timecode);
  const std::string drops =
      base::StringPrintf("%d", std::max(0, metrics.dropped_frames));
  draw_line(
      {{"Cap: ", kDimLabelLuma},
       {cap_val, kValueLuma},
       {"  Time: ", kDimLabelLuma},
       {timecode, kValueLuma},
       {"  Drops: ", kDimLabelLuma},
       {drops, metrics.dropped_frames > 0 ? kOverloadBarLuma : kValueLuma}},
      y);

  const bool has_encode_util = std::isfinite(metrics.encoder_utilization) &&
                               metrics.encoder_utilization >= 0.0;
  const double encode_util =
      has_encode_util ? metrics.encoder_utilization : 0.0;
  const std::string encode_pct =
      has_encode_util
          ? base::StringPrintf("%d%%", base::ClampRound(encode_util * 100.0))
          : "--";
  const std::string encode_detail =
      metrics.encode_time.is_positive()
          ? base::StringPrintf(" (%.1fms)",
                               metrics.encode_time.InMillisecondsF())
          : std::string{};

  const bool has_lossiness = metrics.lossiness.has_value() &&
                             std::isfinite(*metrics.lossiness) &&
                             *metrics.lossiness >= 0.0;
  const double lossy_util = has_lossiness ? *metrics.lossiness : 0.0;
  const std::string lossy_pct =
      has_lossiness
          ? base::StringPrintf("%d%%", base::ClampRound(lossy_util * 100.0))
          : "--";
  const std::string size_detail =
      metrics.encoded_frame_bytes > 0
          ? base::StringPrintf(
                " (%.1fKB)",
                static_cast<double>(metrics.encoded_frame_bytes) / 1024.0)
          : std::string{};

  struct BarSpec {
    std::string_view label;
    std::string_view value;
    std::string_view detail;
    double utilization;
  };
  const std::array<BarSpec, kNumUtilizationBars> bars = {{
      {"Encode: ", encode_pct, encode_detail, encode_util},
      {"Lossiness: ", lossy_pct, size_detail, lossy_util},
  }};

  const int label_offset = layout.line_height + LabelToBarGap(layout);
  int bar_y = layout.first_bar_y - layout.margin;
  for (const BarSpec& bar : bars) {
    const uint8_t value_luma =
        bar.utilization > 1.0 ? kOverloadBarLuma : kValueLuma;
    draw_line({{bar.label, kDimLabelLuma},
               {bar.value, value_luma},
               {bar.detail, kDimLabelLuma}},
              bar_y - label_offset);
    fg.FillRect(gfx::Rect(x, bar_y, layout.bar_width, layout.bar_height),
                kTrackLuma);
    const double clamped = std::clamp(FiniteOrZero(bar.utilization), 0.0, 1.0);
    const int fill_w = base::ClampRound(clamped * layout.bar_width);
    if (fill_w > 0) {
      fg.FillRect(gfx::Rect(x, bar_y, fill_w, layout.bar_height),
                  bar.utilization > 1.0 ? kOverloadBarLuma : kNormalBarLuma);
    }
    bar_y += layout.bar_pitch;
  }
}

bool HasStructuralChange(const PerformanceOverlayMetrics& prev,
                         const PerformanceOverlayMetrics& next) {
  return prev.video_codec != next.video_codec ||
         prev.is_hardware_encoder != next.is_hardware_encoder ||
         prev.in_low_latency_mode != next.in_low_latency_mode;
}

PerformanceMetricsSmoother::Config ClampConfig(
    PerformanceMetricsSmoother::Config config) {
  config.smoothing_window =
      std::max(base::TimeDelta(), config.smoothing_window);
  config.refresh_interval =
      std::max(base::TimeDelta(), config.refresh_interval);
  return config;
}

}  // namespace

PerformanceMetricsSmoother::PerformanceMetricsSmoother()
    : PerformanceMetricsSmoother(Config{}) {}

PerformanceMetricsSmoother::PerformanceMetricsSmoother(Config config)
    : config_(ClampConfig(config)) {}

PerformanceMetricsSmoother::~PerformanceMetricsSmoother() = default;

const PerformanceOverlayMetrics& PerformanceMetricsSmoother::Update(
    base::TimeTicks now,
    const PerformanceOverlayMetrics& sample) {
  if (!samples_.empty() && now < samples_.back().timestamp) {
    samples_.clear();
  }
  if (config_.smoothing_window.is_zero()) {
    samples_.clear();
  } else {
    const base::TimeTicks cutoff = now - config_.smoothing_window;
    while (!samples_.empty() && samples_.front().timestamp < cutoff) {
      samples_.pop_front();
    }
  }
  while (samples_.size() >= kMaxSmootherSamples) {
    samples_.pop_front();
  }

  samples_.push_back(TimedSample{
      .timestamp = now,
      .fps = FiniteOrZero(sample.fps),
      .capture_duration = std::max(base::TimeDelta(), sample.capture_duration),
      .rtt = std::max(base::TimeDelta(), sample.rtt),
      .in_flight_frames = std::max(0, sample.in_flight_frames),
      .frames_in_encoder = std::max(0, sample.frames_in_encoder),
      .encode_time = std::max(base::TimeDelta(), sample.encode_time),
      .encoded_frame_bytes = std::max(0, sample.encoded_frame_bytes),
      .encoder_utilization = std::isfinite(sample.encoder_utilization)
                                 ? sample.encoder_utilization
                                 : -1.0,
      .lossiness = (sample.lossiness && std::isfinite(*sample.lossiness))
                       ? sample.lossiness
                       : std::nullopt,
  });

  const bool should_refresh =
      !displayed_.has_value() || !last_refresh_time_.has_value() ||
      now < *last_refresh_time_ ||
      (now - *last_refresh_time_) >= config_.refresh_interval ||
      HasStructuralChange(*displayed_, sample);
  if (should_refresh) {
    RefreshSnapshot(now, sample);
  }
  return *displayed_;
}

void PerformanceMetricsSmoother::RefreshSnapshot(
    base::TimeTicks now,
    const PerformanceOverlayMetrics& latest) {
  PerformanceOverlayMetrics smoothed = latest;
  const double count = static_cast<double>(samples_.size());
  double sum_fps = 0.0;
  double sum_capture_us = 0.0;
  double sum_rtt_us = 0.0;
  double sum_in_flight = 0.0;
  double sum_enc_q = 0.0;
  double sum_encode_us = 0.0;
  double sum_encoded_bytes = 0.0;
  double sum_encode_util = 0.0;
  int encode_util_count = 0;
  double sum_lossiness = 0.0;
  int lossiness_count = 0;

  for (const TimedSample& entry : samples_) {
    sum_fps += entry.fps;
    sum_capture_us +=
        static_cast<double>(entry.capture_duration.InMicroseconds());
    sum_rtt_us += static_cast<double>(entry.rtt.InMicroseconds());
    sum_in_flight += static_cast<double>(entry.in_flight_frames);
    sum_enc_q += static_cast<double>(entry.frames_in_encoder);
    sum_encode_us += static_cast<double>(entry.encode_time.InMicroseconds());
    sum_encoded_bytes += static_cast<double>(entry.encoded_frame_bytes);
    if (entry.encoder_utilization >= 0.0) {
      sum_encode_util += entry.encoder_utilization;
      ++encode_util_count;
    }
    if (entry.lossiness.has_value() && *entry.lossiness >= 0.0) {
      sum_lossiness += *entry.lossiness;
      ++lossiness_count;
    }
  }

  smoothed.fps = sum_fps / count;
  smoothed.capture_duration =
      base::Microseconds(base::ClampRound<int64_t>(sum_capture_us / count));
  smoothed.rtt =
      base::Microseconds(base::ClampRound<int64_t>(sum_rtt_us / count));
  smoothed.in_flight_frames = base::ClampRound(sum_in_flight / count);
  smoothed.frames_in_encoder = base::ClampRound(sum_enc_q / count);
  smoothed.encode_time =
      base::Microseconds(base::ClampRound<int64_t>(sum_encode_us / count));
  smoothed.encoded_frame_bytes = base::ClampRound(sum_encoded_bytes / count);
  smoothed.encoder_utilization =
      encode_util_count > 0 ? (sum_encode_util / encode_util_count) : -1.0;
  smoothed.lossiness =
      lossiness_count > 0
          ? std::optional<double>(sum_lossiness / lossiness_count)
          : std::nullopt;

  displayed_ = smoothed;
  last_refresh_time_ = now;
  ++generation_;
}

PerformanceOverlayLayout ComputePerformanceOverlayLayout(int frame_width,
                                                         int frame_height) {
  const int ref_width = std::min(frame_width, frame_height * 16 / 9);
  const float font_size = std::clamp(static_cast<float>(ref_width) / 76.0f,
                                     kMinFontSize, kMaxFontSize);
  const int line_height = std::max(12, base::ClampRound(font_size * 1.3f));

  // Keep box position and dimensions even so edges land on 2x2 chroma
  // boundaries.
  const int margin = std::max(6, base::ClampRound(font_size * 0.65f) & ~1);
  const int padding = std::max(6, base::ClampRound(font_size * 0.6f) & ~1);
  const int bar_width =
      (base::ClampRound(kMaxCharsPerLine * font_size * 0.62f) + 1) & ~1;
  const int box_width = bar_width + 2 * padding;
  const int bar_height = std::max(4, base::ClampRound(font_size * 0.35f));

  const int header_advance =
      line_height + std::max(1, base::ClampRound(font_size * 0.1f));
  const int section_gap = std::max(4, base::ClampRound(font_size * 0.35f));
  const int label_to_bar_gap = std::max(2, base::ClampRound(font_size * 0.15f));
  const int row_gap = std::max(4, base::ClampRound(font_size * 0.4f));
  const int bar_pitch = line_height + label_to_bar_gap + bar_height + row_gap;
  const int first_bar_y = margin + padding + kNumHeaderLines * header_advance +
                          section_gap + line_height + label_to_bar_gap;
  const int raw_box_height = (first_bar_y - margin) +
                             (kNumUtilizationBars - 1) * bar_pitch +
                             bar_height + padding;
  const int box_height = (raw_box_height + 1) & ~1;

  return PerformanceOverlayLayout{
      .font_size = font_size,
      .line_height = line_height,
      .margin = margin,
      .padding = padding,
      .box_width = box_width,
      .box_height = box_height,
      .bar_width = bar_width,
      .bar_height = bar_height,
      .first_bar_y = first_bar_y,
      .bar_pitch = bar_pitch,
      .max_chars_per_line = kMaxCharsPerLine,
  };
}

PerformanceOverlay::CachedHud::CachedHud() = default;
PerformanceOverlay::CachedHud::~CachedHud() = default;

PerformanceOverlay::PerformanceOverlay() = default;
PerformanceOverlay::~PerformanceOverlay() = default;

void PerformanceOverlay::OnFrameEncoded(base::TimeTicks now,
                                        base::TimeTicks encode_start_time,
                                        base::TimeTicks encode_completion_time,
                                        int encoded_frame_bytes) {
  PruneEncodedFrameTimes(now);
  recent_encoded_frame_times_.push_back(now);
  has_encoded_frame_ = true;
  last_encoded_frame_bytes_ = encoded_frame_bytes;
  if (!encode_completion_time.is_null() &&
      encode_completion_time > encode_start_time) {
    last_encode_time_ = encode_completion_time - encode_start_time;
  } else {
    last_encode_time_ = base::TimeDelta();
  }
}

scoped_refptr<VideoFrame> PerformanceOverlay::Render(
    base::TimeTicks now,
    PerformanceOverlayMetrics metrics,
    scoped_refptr<VideoFrame> video_frame) {
  if (!video_frame || (video_frame->format() != PIXEL_FORMAT_I420 &&
                       video_frame->format() != PIXEL_FORMAT_NV12)) {
    return video_frame;
  }
  if (!video_frame->HasDirectCpuAccess()) {
    DVLOG(2) << "Cannot render overlay: Do not have direct CPU access to "
                "VideoFrame's data";
    return video_frame;
  }

  metrics.fps = ComputeFps(now, *video_frame);
  metrics.stream_timecode = video_frame->timestamp();
  if (video_frame->metadata().capture_begin_time &&
      video_frame->metadata().capture_end_time) {
    metrics.capture_duration = *video_frame->metadata().capture_end_time -
                               *video_frame->metadata().capture_begin_time;
  }
  metrics.encode_time = last_encode_time_;
  metrics.encoded_frame_bytes = last_encoded_frame_bytes_;
  const PerformanceOverlayMetrics& smoothed = smoother_.Update(now, metrics);

  const int frame_width = video_frame->visible_rect().width();
  const int frame_height = video_frame->visible_rect().height();
  const bool cache_valid = cached_hud_.generation == smoother_.generation() &&
                           cached_hud_.frame_width == frame_width &&
                           cached_hud_.frame_height == frame_height;
  if (!cache_valid) {
    const PerformanceOverlayLayout layout =
        ComputePerformanceOverlayLayout(frame_width, frame_height);
    if (layout.margin + layout.box_width > frame_width ||
        layout.margin + layout.box_height > frame_height) {
      return video_frame;
    }
    cached_hud_.generation = smoother_.generation();
    cached_hud_.frame_width = frame_width;
    cached_hud_.frame_height = frame_height;
    cached_hud_.layout = layout;
    RasterizeHudForeground(layout, smoothed, frame_width, frame_height,
                           cached_hud_.fg_luma, cached_hud_.fg_alpha);
  }

  const gfx::Rect box(cached_hud_.layout.margin, cached_hud_.layout.margin,
                      cached_hud_.layout.box_width,
                      cached_hud_.layout.box_height);
  if (box.right() > frame_width || box.bottom() > frame_height) {
    return video_frame;
  }

  scoped_refptr<VideoFrame> frame = CopyVideoFrame(video_frame);
  if (!frame) {
    return video_frame;
  }

  OverlayCanvas canvas(frame.get());
  DrawBackdrop(canvas, box);
  canvas.BlendForeground(box, cached_hud_.fg_luma, cached_hud_.fg_alpha);
  return frame;
}

void PerformanceOverlay::PruneEncodedFrameTimes(base::TimeTicks now) {
  if (!recent_encoded_frame_times_.empty() &&
      now < recent_encoded_frame_times_.back()) {
    recent_encoded_frame_times_.clear();
    return;
  }
  const base::TimeTicks cutoff = now - base::Seconds(1);
  while (!recent_encoded_frame_times_.empty() &&
         recent_encoded_frame_times_.front() < cutoff) {
    recent_encoded_frame_times_.pop_front();
  }
}

double PerformanceOverlay::ComputeFps(base::TimeTicks now,
                                      const VideoFrame& video_frame) {
  PruneEncodedFrameTimes(now);
  if (recent_encoded_frame_times_.empty()) {
    last_encode_time_ = base::TimeDelta();
    last_encoded_frame_bytes_ = 0;
  }
  if (recent_encoded_frame_times_.size() >= 2) {
    const double span_seconds = (recent_encoded_frame_times_.back() -
                                 recent_encoded_frame_times_.front())
                                    .InSecondsF();
    if (span_seconds > 0.0) {
      return static_cast<double>(recent_encoded_frame_times_.size() - 1) /
             span_seconds;
    }
  }
  if (!has_encoded_frame_ &&
      video_frame.metadata().frame_duration.has_value() &&
      video_frame.metadata().frame_duration->is_positive()) {
    return 1.0 / video_frame.metadata().frame_duration->InSecondsF();
  }
  return 0.0;
}

}  // namespace media::cast
