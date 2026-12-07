/*
 * Copyright (C) 2013 Google, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_CUSTOM_FONT_DATA_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_CUSTOM_FONT_DATA_H_

#include "base/containers/span.h"
#include "third_party/blink/renderer/platform/fonts/shaping/font_features.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"

namespace blink {

// The `CustomFontData` provides an interface of loadable font resource and
// lifetime management. `SimpleFontData` owns its instance.
//
// Following classes construct an instance:
//  * `BinaryDataFontFaceSource` as loaded font resource
//  * `LocalFontFaceSource` as derived class `CSSCustomFontData`
//  * `RemoteFontFaceSource` as derived class `CSSCustomFontData`
class PLATFORM_EXPORT CustomFontData : public GarbageCollected<CustomFontData> {
 public:
  CustomFontData() = default;
  virtual ~CustomFontData() = default;
  virtual void Trace(Visitor*) const {}

  virtual void BeginLoadIfNeeded() const {}
  virtual bool IsLoading() const { return false; }
  virtual bool IsLoadingFallback() const { return false; }
  virtual bool ShouldSkipDrawing() const { return false; }
  virtual bool IsPendingDataUrl() const { return false; }

  // Returns true if this font data is backed by an IFT font and may require
  // incremental subset extension during shaping.
  virtual bool IsIftFont() const { return false; }

  // Requests that an IFT font is extended to support `text` with `feature_tags`
  // at this font instance's variation coordinates. Returns true if the rendered
  // font already supports it, or if the font has no patches for it (which is
  // always the case for non-IFT fonts).
  //
  // See https://www.w3.org/TR/IFT/ for IFT fonts.
  //
  // TODO(wmedrano): For performance, consider letting callers mutate an
  // `IftSubsetDefinition` directly instead of passing `text` and `feature_tags`
  // through this indirection (which requires building intermediate containers
  // and copying them into the subset definition).
  virtual bool IftRequireSubset(
      const StringView& text,
      base::span<const FontFeatureTag> feature_tags) const {
    return true;
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_CUSTOM_FONT_DATA_H_
