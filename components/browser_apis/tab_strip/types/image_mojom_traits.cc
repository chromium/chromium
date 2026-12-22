// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/tab_strip/types/image_mojom_traits.h"

#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "net/base/data_url.h"
#include "skia/ext/codec_utils.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"

GURL mojo::StructTraits<MojoImageView, NativeImage>::data_url(
    const NativeImage& native) {
  if (native.isNull()) {
    return GURL();
  }
  // Prefer the highest-scale materialized representation so HiDPI DSF
  // favicons are not downgraded to 1x via ImageSkia::bitmap().
  const std::vector<gfx::ImageSkiaRep> reps = native.image_reps();
  const gfx::ImageSkiaRep* best_rep = nullptr;
  for (const gfx::ImageSkiaRep& rep : reps) {
    if (!rep.is_null() && (!best_rep || rep.scale() > best_rep->scale())) {
      best_rep = &rep;
    }
  }
  const SkBitmap bitmap = best_rep ? best_rep->GetBitmap()
                                   : native.GetRepresentation(1.0f).GetBitmap();
  if (bitmap.isNull() || bitmap.drawsNothing()) {
    return GURL();
  }
  return GURL(skia::EncodePngAsDataUri(bitmap.pixmap()));
}

bool mojo::StructTraits<MojoImageView, NativeImage>::Read(MojoImageView view,
                                                          NativeImage* out) {
  GURL data_url;
  if (!view.ReadDataUrl(&data_url)) {
    return false;
  }

  if (data_url.is_empty()) {
    *out = gfx::ImageSkia();
    return true;
  }

  if (!data_url.is_valid()) {
    return false;
  }

  std::string mime_type;
  std::string charset;
  std::string image_data;
  if (!net::DataURL::Parse(data_url, &mime_type, &charset, &image_data)) {
    return false;
  }

  SkBitmap bitmap =
      gfx::PNGCodec::Decode(base::as_bytes(base::span(image_data)));
  if (bitmap.isNull()) {
    return false;
  }

  *out = gfx::ImageSkia::CreateFromBitmap(bitmap, 1.0f);
  return true;
}
