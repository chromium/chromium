// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_shader.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "base/no_destructor.h"
#include "base/notreached.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "third_party/skia/include/core/SkM44.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkString.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"

namespace {

constexpr std::string_view kTabAgentActivitySkSL = R"sksl(
uniform float u_time;
uniform float u_opacity;
uniform float u_static;
uniform float u_is_dark;
uniform float u_pixel_scale;
uniform float2 u_shape_center;
uniform float2 u_shape_size;
uniform float2 u_fade_edges;
uniform float4 u_paint_bounds;
uniform float4 u_border_radius;
layout(color) uniform float4 u_accent;
layout(color) uniform float4 u_comp;
layout(color) uniform float4 u_end;
layout(color) uniform float4 u_rim;
uniform int u_state;
uniform int u_mode;

const float kTwoPi = 6.28318531;
const float kHalfPi = 1.57079632679;
const float kEpsilon = 0.00001;
const float kActPeriod = 3.40;
const float kOuterEdgeFadeDip = 3.0;
const float kTopEdgeClearDip = 1.0;
const float kTopEdgeFadeEndDip = 2.5;

float roundedBox(float2 p, float2 b, float r) {
  float2 q = abs(p) - b + r;
  return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

float extractBorderRadius(float2 p, float4 r) {
  float2 corner = (p.x > 0.0) ? r.zy : r.wx;
  return (p.y > 0.0) ? corner.x : corner.y;
}

float4 premul(float4 col, float alpha) {
  float a = saturate(col.a) * alpha;
  return float4(col.rgb * a, a);
}

float4 compositeOver(float4 over, float4 under) {
  return over + under * (1.0 - over.a);
}

float hash2d(float2 p) {
  const float2 c1 = float2(5.3983, 5.4427);
  const float2 c2 = float2(21.5351, 14.3137);
  p = fract(p * c1);
  p += dot(p.yx, p.xy + c2);
  return fract(p.x * p.y * 95.4337);
}

float valueNoiseTiled2d(float2 p, float2 size) {
  float2 block = floor(p);
  float2 u = fract(p);
  u = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);
  const float2 offset = float2(0.0, 1.0);
  float h0 = hash2d(mod(block + offset.xx, size));
  float h1 = hash2d(mod(block + offset.yx, size));
  float h2 = hash2d(mod(block + offset.xy, size));
  float h3 = hash2d(mod(block + offset.yy, size));
  return mix(mix(h0, h1, u.x), mix(h2, h3, u.x), u.y);
}

float getNoise(float2 uv) {
  const float2 size = float2(8.0);
  return valueNoiseTiled2d(uv * size.x, size);
}

float getBlendedNoise(float time, float2 p) {
  const float speed = 0.032;
  float fractTime = fract(time * speed);
  float2 displace = float2(fractTime, fractTime * 0.82);
  float2 normP = p * 0.25 + 0.2;
  float2 st1 = fract(normP * 2.0 + displace);
  float2 st2 = fract(normP * 2.3 - displace);
  return smoothstep(0.0, 1.0, (getNoise(st1) + getNoise(st2)) * 0.5);
}

float4 activityColorRamp(float4 acc, float4 comp, float4 endCol, float u) {
  float c = saturate(u);
  float4 bridge = mix(acc, endCol, 0.46);
  float4 subtleMid = mix(bridge, comp, 0.66);
  float4 lo = mix(acc, subtleMid, smoothstep(0.0, 0.54, c));
  return mix(lo, endCol, smoothstep(0.46, 1.0, c));
}

float getArcU(float2 p, float2 size, float radius) {
  float W = size.x;
  float H = size.y;
  float r = max(radius, kEpsilon);
  float topLen = max(2.0 * W - 2.0 * r, kEpsilon);
  float sideLen = max(2.0 * H - 2.0 * r, kEpsilon);
  float arcLen = kHalfPi * r;

  float p1 = topLen;
  float p2 = p1 + arcLen;
  float p3 = p2 + sideLen;
  float p4 = p3 + arcLen;
  float p5 = p4 + topLen;
  float p6 = p5 + arcLen;
  float p7 = p6 + sideLen;
  float totalPerimeter = p7 + arcLen;

  float2 s = step(0.0, p);
  float2 signP = s * 2.0 - 1.0;
  float2 center = signP * (size - r);
  float2 d = (p - center) * signP;

  float cond1 = 1.0 - step(d.x, 0.0);
  float isArc = cond1 * (1.0 - step(d.y, 0.0));
  float cond2 = step(0.0, -d.x) * step(0.0, -d.y) *
                (1.0 - step(abs(p.x) * H, abs(p.y) * W));
  float isXEdge = (1.0 - isArc) * saturate(cond1 + cond2);
  float isYEdge = 1.0 - isArc - isXEdge;

  float baseArc = mix(mix(p5, p3, s.x), mix(p7, p1, s.x), s.y);
  float useSwapped = abs(s.x - s.y);
  float2 v = max(mix(d.xy, d.yx, useSwapped), float2(0.0));
  float sum = v.x + v.y;
  float z = sum < kEpsilon ? 0.0 : v.y / sum;
  float t = z * (0.48 + z * (1.56 - 1.04 * z));
  float distArc = baseArc + (1.0 - t) * arcLen;

  float distRight = p2 + clamp(H - r - p.y, 0.0, sideLen);
  float distLeft = p6 + clamp(p.y - (-H + r), 0.0, sideLen);
  float distXEdge = mix(distLeft, distRight, s.x);
  float distTop = clamp(p.x - (-W + r), 0.0, topLen);
  float distBottom = p4 + clamp(W - r - p.x, 0.0, topLen);
  float distYEdge = mix(distBottom, distTop, s.y);

  float dist =
      (isArc * distArc) + (isXEdge * distXEdge) + (isYEdge * distYEdge);
  float shiftedDist =
      mod((dist - 0.5 * topLen) + totalPerimeter, totalPerimeter);
  return 1.0 - saturate(shiftedDist / max(totalPerimeter, kEpsilon));
}

float wrapDist(float a, float b, float period) {
  return mod(a - b + period * 1.5, period) - period * 0.5;
}

float cornerEasedPhase(float rawPhase) {
  float p = fract(rawPhase);
  return fract(p + 0.036 * sin(p * kTwoPi * 2.0));
}

half4 main(float2 coord) {
  if (u_state <= 0 || u_opacity <= 0.0) {
    return half4(0.0);
  }

  // Flip Y so negative p.y maps to the bottom of the tab pill.
  float2 pPx = float2(coord.x - u_shape_center.x, u_shape_center.y - coord.y);
  float2 bounds = u_paint_bounds.zw - u_paint_bounds.xy;
  float smallerSide = min(u_shape_size.x, u_shape_size.y);
  float largerSide = max(bounds.x, bounds.y);
  if (largerSide <= 0.0 || smallerSide <= 0.0) {
    return half4(0.0);
  }
  float4 borderRadius4 = min(u_border_radius, float4(smallerSide * 0.5));
  float pixelToObject = 1.0 / largerSide;
  float invPixelWidth = largerSide * 0.5 * max(u_pixel_scale, 1.0);

  float2 p = pPx * pixelToObject;
  float2 shapeDimensions = u_shape_size * pixelToObject;
  float4 br4 = borderRadius4 * pixelToObject;
  float2 shapeHalfSize = shapeDimensions * 0.5;
  float shorterSide = min(shapeDimensions.x, shapeDimensions.y);

  float br = extractBorderRadius(p, br4);
  float sdBox = roundedBox(p, shapeHalfSize, br);
  float shapeMask = saturate(0.5 - sdBox * invPixelWidth);
  float outside = 1.0 - shapeMask;

  float regionMask = (u_mode == 1) ? shapeMask : outside;
  float sdField = (u_mode == 1) ? max(-sdBox, 0.0) : max(sdBox, 0.0);

  float2 uvBox = (p + shapeHalfSize) / max(shapeDimensions, float2(kEpsilon));
  float x = uvBox.x;

  float t = u_static > 0.5 ? 0.0 : u_time;
  float noise = getBlendedNoise(t, p);
  float str = u_static > 0.5 ? 0.86 : 1.0;
  float outSc = u_static > 0.5 ? 0.78 : 1.0;
  float coreScale = u_is_dark > 0.5 ? 1.15 : 1.26;
  float haloScale = u_is_dark > 0.5 ? 1.21 : 1.38;
  float pausedScale = u_is_dark > 0.5 ? 1.14 : 1.11;

  float4 composited = float4(0.0);

  if (u_state == 1) {
    float drift = u_static > 0.5 ? 0.14 : sin(t * (kTwoPi / 5.2));
    float focusX = 0.5 + 0.28 * drift;
    float flowShift = u_static > 0.5 ? 0.0 : sin(t * (kTwoPi / 7.8));
    float breathe =
        u_static > 0.5 ? 0.55 : (0.5 + 0.5 * sin(t * (kTwoPi / 4.4)));

    float lineX = 1.0 - smoothstep(0.35, 0.50, abs(x - 0.5));
    float bottomMask = 1.0 - smoothstep(-shapeHalfSize.y * 0.96,
                                        -shapeHalfSize.y * 0.32, p.y);
    float edgeMask = lineX * bottomMask;
    float dx = (x - focusX) / 0.30;
    float crest = exp(-dx * dx * 1.45);
    float wave = 0.5 + 0.5 * sin(t * (kTwoPi / 4.2) - (x - 0.5) * 3.4);

    float coreRatio = sdField / max(shorterSide * 0.105, kEpsilon);
    float haloRatio = sdField / max(shorterSide * 0.145, kEpsilon);
    float coreFall = exp(-coreRatio * coreRatio * 1.95);
    float haloFall = exp(-haloRatio * haloRatio * 1.42);

    float gradU = saturate(0.24 + (x - focusX) * 0.72 + flowShift * 0.12 +
                           (noise - 0.5) * 0.08);
    float4 glowCol = activityColorRamp(u_accent, u_comp, u_end, gradU);
    float4 coreCol = u_is_dark > 0.5
        ? mix(glowCol, mix(u_end, float4(1.0), 0.24), 0.52)
        : mix(glowCol, u_rim, 0.74);

    float env = edgeMask * mix(0.56, 1.0, crest) *
                mix(0.90, 1.06, mix(breathe, wave, 0.45)) * str;
    float coreA = saturate(coreFall * 1.24 * env * coreScale) * regionMask;
    float haloA =
        saturate(haloFall * 0.96 * env * mix(0.72, 1.0, outSc) * haloScale) *
        regionMask;

    composited = compositeOver(premul(coreCol, coreA), premul(glowCol, haloA));
  } else {
    float arcR = max(max(br4.x, br4.y), max(br4.z, br4.w));
    float arcU = getArcU(p, shapeHalfSize, min(arcR, shorterSide * 0.5));
    if (u_state == 2) {
      float segPos = u_static > 0.5 ? 0.58 : cornerEasedPhase(-t / kActPeriod);
      float segHalf = 0.28;
      float relU = wrapDist(arcU, segPos, 1.0);
      float distNorm = relU >= 0.0 ? (relU / (segHalf * 0.84))
                                   : (-relU / (segHalf * 1.16));
      float seg = 1.0 - smoothstep(0.08, 1.0, distNorm);
      float segMask = seg * seg;
      float prog = saturate(0.5 - relU / max(segHalf * 1.5, 0.1));

      float coreW = shorterSide * mix(0.105, 0.145, prog);
      float haloW = shorterSide * mix(0.115, 0.155, prog);
      float coreRatio = sdField / max(coreW, kEpsilon);
      float haloRatio = sdField / max(haloW, kEpsilon);
      float core = exp(-coreRatio * coreRatio * 2.25);
      float halo = exp(-haloRatio * haloRatio * 1.55);

      float4 auroraCol = activityColorRamp(u_accent, u_comp, u_end,
                                           prog * 0.86 + (noise - 0.5) * 0.08);
      float4 coreCol = u_is_dark > 0.5
          ? mix(auroraCol, mix(u_end, float4(1.0), 0.16), 0.36)
          : mix(auroraCol, u_rim, 0.44);

      float coreA =
          saturate(core * 0.96 * segMask * str * coreScale) * regionMask;
      float haloA =
          saturate(halo * 0.88 * segMask * str * mix(0.7, 1.0, outSc) *
                   haloScale) *
          regionMask;

      composited =
          compositeOver(premul(coreCol, coreA), premul(auroraCol, haloA));
    } else {
      float pulseRaw =
          u_static > 0.5 ? 0.55 : (0.5 - 0.5 * cos(t * (kTwoPi / 5.6)));
      float pulse = pulseRaw * pulseRaw * (3.0 - 2.0 * pulseRaw);

      float coreSpread = mix(0.050, 0.135, pulse);
      float haloSpread = mix(0.095, 0.165, pulse);
      float coreGain = mix(0.34, 0.64, pulse);
      float haloGain = mix(0.38, 0.74, pulse);
      float flow = u_static > 0.5 ? 0.0 : t / 11.2;
      float gradPhase = 0.5 + 0.32 * sin((arcU + flow) * kTwoPi);

      float coreRatio = sdField / max(shorterSide * coreSpread, kEpsilon);
      float haloRatio = sdField / max(shorterSide * haloSpread, kEpsilon);
      float coreFall = exp(-coreRatio * coreRatio * 2.35);
      float haloFall = exp(-haloRatio * haloRatio * 1.60);

      float4 glowCol =
          activityColorRamp(u_accent, u_comp, u_end,
                            gradPhase * 0.84 + (noise - 0.5) * 0.07);
      float4 coreCol = u_is_dark > 0.5
          ? mix(glowCol, mix(u_end, float4(1.0), 0.18), 0.40)
          : mix(glowCol, mix(u_accent, u_rim, 0.42), 0.50);

      float haloA =
          saturate(haloFall * haloGain * 1.10 * str * mix(0.7, 1.0, outSc) *
                   haloScale * pausedScale) *
          regionMask;
      float coreA =
          saturate(coreFall * coreGain * 1.12 * str * coreScale * pausedScale) *
          regionMask;

      composited =
          compositeOver(premul(coreCol, coreA), premul(glowCol, haloA));
    }
  }

  if (u_mode == 0) {
    float fadeLeft = u_fade_edges.x > 0.5
        ? smoothstep(0.0, kOuterEdgeFadeDip, coord.x - u_paint_bounds.x)
        : 1.0;
    float fadeRight = u_fade_edges.y > 0.5
        ? smoothstep(0.0, kOuterEdgeFadeDip, u_paint_bounds.z - coord.x)
        : 1.0;
    float fadeTop = smoothstep(kTopEdgeClearDip, kTopEdgeFadeEndDip,
                               coord.y - u_paint_bounds.y);
    composited *= mix(min(min(fadeLeft, fadeRight), fadeTop), 1.0, shapeMask);
  }

  composited *= saturate(u_opacity);
  composited.a = saturate(composited.a);
  float dither =
      (hash2d(coord * max(u_pixel_scale, 1.0) + fract(t)) - 0.5) / 255.0;
  composited.rgb =
      clamp(composited.rgb + dither * composited.a, 0.0, composited.a);
  return half4(composited);
}
)sksl";

int StateToUniformInt(tabs::AgentActivityState state) {
  switch (state) {
    case tabs::AgentActivityState::kNone:
      return 0;
    case tabs::AgentActivityState::kViewing:
      return 1;
    case tabs::AgentActivityState::kWorking:
      return 2;
    case tabs::AgentActivityState::kPaused:
      return 3;
  }
  NOTREACHED();
}

// Single process-wide uniform-free seed shader so `kTabAgentActivitySkSL` is
// compiled once instead of synchronously on the UI thread for each tab.
const sk_sp<cc::PaintShader>& GetSharedShaderSeed() {
  static const base::NoDestructor<sk_sp<cc::PaintShader>> seed(
      cc::PaintShader::MakeSkSLCommand(kTabAgentActivitySkSL, {}, {}, {}, {},
                                       nullptr));
  return *seed;
}

}  // namespace

sk_sp<cc::PaintShader> BuildTabAgentActivityShader(
    tabs::AgentActivityState state,
    const TabAgentActivityPaintParams& params,
    const TabAgentActivityPalette& palette,
    float time_seconds,
    float opacity,
    bool static_pose,
    float pixel_scale) {
  if (state == tabs::AgentActivityState::kNone ||
      params.paint_bounds.IsEmpty() || params.shape_rect.IsEmpty()) {
    return nullptr;
  }

  std::vector<cc::PaintShader::FloatUniform> float_uniforms = {
      {.name = SkString("u_time"), .value = time_seconds},
      {.name = SkString("u_opacity"), .value = opacity},
      {.name = SkString("u_static"), .value = static_pose ? 1.0f : 0.0f},
      {.name = SkString("u_is_dark"), .value = palette.is_dark ? 1.0f : 0.0f},
      {.name = SkString("u_pixel_scale"), .value = std::max(pixel_scale, 1.0f)},
  };

  const gfx::PointF shape_center = params.shape_rect.CenterPoint();
  std::vector<cc::PaintShader::Float2Uniform> float2_uniforms = {
      {.name = SkString("u_shape_center"),
       .value = SkV2{shape_center.x(), shape_center.y()}},
      {.name = SkString("u_shape_size"),
       .value = SkV2{params.shape_rect.width(), params.shape_rect.height()}},
      {.name = SkString("u_fade_edges"),
       .value = SkV2{params.fade_left_edge ? 1.0f : 0.0f,
                     params.fade_right_edge ? 1.0f : 0.0f}},
  };

  // Uniform packs (bl, br, tr, tl) matching extractBorderRadius().
  std::vector<cc::PaintShader::Float4Uniform> float4_uniforms = {
      {.name = SkString("u_paint_bounds"),
       .value =
           SkV4{params.paint_bounds.x(), params.paint_bounds.y(),
                params.paint_bounds.right(), params.paint_bounds.bottom()}},
      {.name = SkString("u_border_radius"),
       .value = SkV4{params.shape_radii.lower_left(),
                     params.shape_radii.lower_right(),
                     params.shape_radii.upper_right(),
                     params.shape_radii.upper_left()}},
      {.name = SkString("u_accent"), .value = palette.accent},
      {.name = SkString("u_comp"), .value = palette.comp},
      {.name = SkString("u_end"), .value = palette.end},
      {.name = SkString("u_rim"), .value = palette.rim},
  };

  std::vector<cc::PaintShader::IntUniform> int_uniforms = {
      {.name = SkString("u_state"), .value = StateToUniformInt(state)},
      {.name = SkString("u_mode"), .value = static_cast<int>(params.mode)},
  };

  const sk_sp<cc::PaintShader>& shared_seed = GetSharedShaderSeed();
  if (!shared_seed) {
    return nullptr;
  }
  return cc::PaintShader::MakeSkSLCommand(
      kTabAgentActivitySkSL, std::move(float_uniforms),
      std::move(float2_uniforms), std::move(float4_uniforms),
      std::move(int_uniforms), shared_seed);
}
