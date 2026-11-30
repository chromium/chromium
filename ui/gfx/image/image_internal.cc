// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/image/image_internal.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"

namespace gfx::internal {

ImageRep::ImageRep(Image::RepresentationType rep) : type_(rep) {}

ImageRep::~ImageRep() = default;

const ImageRepPNG* ImageRep::AsImageRepPNG() const {
  CHECK_EQ(type_, Image::kImageRepPNG);
  return reinterpret_cast<const ImageRepPNG*>(this);
}
ImageRepPNG* ImageRep::AsImageRepPNG() {
  return const_cast<ImageRepPNG*>(
      static_cast<const ImageRep*>(this)->AsImageRepPNG());
}

const ImageRepSkia* ImageRep::AsImageRepSkia() const {
  CHECK_EQ(type_, Image::kImageRepSkia);
  return reinterpret_cast<const ImageRepSkia*>(this);
}
ImageRepSkia* ImageRep::AsImageRepSkia() {
  return const_cast<ImageRepSkia*>(
      static_cast<const ImageRep*>(this)->AsImageRepSkia());
}

ImageRepPNG::ImageRepPNG() : ImageRep(Image::kImageRepPNG) {}

ImageRepPNG::ImageRepPNG(const std::vector<ImagePNGRep>& image_png_reps)
    : ImageRep(Image::kImageRepPNG), image_png_reps_(image_png_reps) {}

ImageRepPNG::~ImageRepPNG() = default;

int ImageRepPNG::Width() const {
  return Size().width();
}

int ImageRepPNG::Height() const {
  return Size().height();
}

gfx::Size ImageRepPNG::Size() const {
  // Read the PNG data to get the image size, caching it.
  if (!size_cache_) {
    for (const auto& it : image_reps()) {
      if (it.scale == 1.0f) {
        size_cache_ = it.Size();
        return *size_cache_;
      }
    }
    size_cache_ = gfx::Size();
  }

  return *size_cache_;
}

ImageRepSkia::ImageRepSkia(ImageSkia image)
    : ImageRep(Image::kImageRepSkia), image_(image) {}

ImageRepSkia::~ImageRepSkia() = default;

int ImageRepSkia::Width() const {
  return image_.width();
}

int ImageRepSkia::Height() const {
  return image_.height();
}

gfx::Size ImageRepSkia::Size() const {
  return image_.size();
}

ImageStorage::ImageStorage(Image::RepresentationType default_type)
    : default_representation_type_(default_type) {}

ImageStorage::~ImageStorage() = default;

Image::RepresentationType ImageStorage::default_representation_type() const {
  DCHECK(IsOnValidSequence());
  return default_representation_type_;
}

bool ImageStorage::HasRepresentation(Image::RepresentationType type) const {
  DCHECK(IsOnValidSequence());
  return representations_.count(type) != 0;
}

size_t ImageStorage::RepresentationCount() const {
  DCHECK(IsOnValidSequence());
  return representations_.size();
}

const ImageRep* ImageStorage::GetRepresentation(
    Image::RepresentationType rep_type,
    bool must_exist) const {
  DCHECK(IsOnValidSequence());
  auto it = representations_.find(rep_type);
  if (it == representations_.end()) {
    CHECK(!must_exist);
    return nullptr;
  }
  return it->second.get();
}

const ImageRep* ImageStorage::AddRepresentation(
    std::unique_ptr<ImageRep> rep) const {
  DCHECK(IsOnValidSequence());
  Image::RepresentationType type = rep->type();
  auto result = representations_.emplace(type, std::move(rep));

  // insert should not fail (implies that there was already a representation
  // of that type in the map).
  CHECK(result.second) << "type was already in map.";

  return result.first->second.get();
}

}  // namespace gfx::internal
