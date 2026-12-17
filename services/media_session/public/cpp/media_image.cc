// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/media_session/public/cpp/media_image.h"

namespace media_session {

MediaImage::MediaImage() = default;

MediaImage::MediaImage(const MediaImage& other) = default;

MediaImage::~MediaImage() = default;

bool MediaImage::operator==(const MediaImage& other) const = default;

}  // namespace media_session
