// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_CROSS_ORIGIN_DATA_SOURCE_H_
#define MEDIA_BASE_CROSS_ORIGIN_DATA_SOURCE_H_

#include "media/base/data_source.h"
#include "media/base/media_export.h"

namespace media {

// This represents any type of DataSource which MAY make cross origin requests,
// as opposed to something like the "MemoryDataSource" which is only reading
// from an already-allocated block of data, and can't be cross origin at all.
class MEDIA_EXPORT CrossOriginDataSource : public DataSource {
 public:
  class MEDIA_EXPORT Factory {
   public:
    virtual ~Factory() = default;
    virtual void Create(
        const GURL& uri,
        CacheMode cache_mode,
        EncodingMode encoding_mode,
        CorsMode cors_mode,
        FrameOriginPolicy frame_origin_policy,
        base::OnceCallback<void(std::unique_ptr<CrossOriginDataSource>)>
            cb) = 0;
  };

  virtual const std::string& GetMimeType() const = 0;

  // Returns true if the response included `X-Content-Type-Options: nosniff`.
  virtual bool HasNoSniff() const = 0;

  // Allows the data source to perform any additional initialization steps.
  // This should always be called after constructing, and before other use.
  virtual void Initialize(base::OnceCallback<void(bool)> init_cb) = 0;
};

}  // namespace media

#endif  // MEDIA_BASE_CROSS_ORIGIN_DATA_SOURCE_H_
