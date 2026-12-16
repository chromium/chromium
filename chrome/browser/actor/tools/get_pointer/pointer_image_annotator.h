// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_IMAGE_ANNOTATOR_H_
#define CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_IMAGE_ANNOTATOR_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_span.h"

class SkBitmap;

namespace gfx {
class PointF;
class Rect;
class RectF;
}  // namespace gfx

namespace actor {

// Returns the part `crop_dip` of `viewport`, a screenshot of the viewport in
// device pixels, as a JPEG with a crosshair on each of `points`, for the model
// to see what the user pointed at. `crop_dip` and `points` are in the
// viewport's DIP space; `scale_factor` is the viewport's device pixels per DIP.
// When there are several points each crosshair gets a badge with its 1-based
// index, so the model can tell them apart. Returns nullopt if there is no
// viewport, `scale_factor` is not a plausible scale factor, the crop lies
// outside the viewport or the image cannot be encoded.
//
// Drawing and encoding are CPU-bound; this uses only Skia, so the caller can
// run it on a worker thread.
std::optional<std::vector<uint8_t>> AnnotatePointerImage(
    const SkBitmap& viewport,
    const gfx::Rect& crop_dip,
    base::span<const gfx::PointF> points,
    float scale_factor);

// Same as AnnotatePointerImage, but highlights an area gesture around
// `area_bounds_dip` with a rounded red/white bounding box instead of a
// crosshair. Thin edge-hugging areas overlapping the crop are expanded inward
// slightly so the border remains visible inside the halo padding, and very tall
// crops are proportionally downscaled so stacked multi-snapshot results stay
// within the height bound. Returns nullopt if `area_bounds_dip` is empty,
// non-finite, outside the crop, or the crop image is smaller than the halo
// padding.
std::optional<std::vector<uint8_t>> AnnotatePointerAreaImage(
    const SkBitmap& viewport,
    const gfx::Rect& crop_dip,
    const gfx::RectF& area_bounds_dip,
    float scale_factor);

// One pre-encoded crop JPEG and the header label to draw above it when
// stacking multiple pointer snapshots into a single image.
struct LabeledPointerImage {
  std::string label;
  base::raw_span<const uint8_t> jpeg;
  float scale_factor = 1.0f;
};

// Decodes each JPEG in `images`, draws a header bar above each with its
// `label` (e.g. "1. this"), stacks them top-to-bottom into one image, and
// encodes it as a JPEG. Returns nullopt if `images` is empty, exceeds the
// stack count or pixel-height limit, any JPEG cannot be decoded, any
// `scale_factor` is invalid, or compositing/encoding fails. Safe to run on a
// worker thread.
std::optional<std::vector<uint8_t>> StackLabeledPointerImages(
    base::span<const LabeledPointerImage> images);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_IMAGE_ANNOTATOR_H_
