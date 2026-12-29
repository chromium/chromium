// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_HLS_NETWORK_ACCESS_IMPL_H_
#define MEDIA_FILTERS_HLS_NETWORK_ACCESS_IMPL_H_

#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "media/filters/hls_data_source_provider.h"
#include "media/filters/hls_network_access.h"
#include "url/origin.h"

namespace media {

class MEDIA_EXPORT HlsNetworkAccessImpl final : public HlsNetworkAccess {
 public:
  HlsNetworkAccessImpl(base::SequenceBound<HlsDataSourceProvider> dsp,
                       url::Origin frame_origin);

  ~HlsNetworkAccessImpl() override;

  // HlsNetworkAccess implementation
  void ReadManifest(const GURL& uri,
                    HlsDataSourceProvider::ReadCb cb,
                    DataSource::FrameOriginPolicy frame_origin_policy) override;
  void ReadMediaSegment(const hls::MediaSegment& segment,
                        bool read_chunked,
                        bool include_init_segment,
                        HlsDataSourceProvider::ReadCb cb) override;
  void ReadStream(std::unique_ptr<HlsDataSourceStream> stream,
                  HlsDataSourceProvider::ReadCb cb) override;
  void AbortPendingReads(base::OnceClosure cb) override;

 private:
  class ParallelFetchState;
  static void ReadUntilExhaustedHelper(
      base::WeakPtr<HlsNetworkAccessImpl> network_access,
      HlsDataSourceProvider::ReadCb cb,
      HlsDataSourceProvider::ReadResult result);
  void MediaSegmentSecurityChecks(HlsDataSourceProvider::ReadCb cb,
                                  url::Origin manifest_origin,
                                  HlsDataSourceProvider::ReadResult result);
  void ReadUntilExhausted(HlsDataSourceProvider::ReadCb cb,
                          HlsDataSourceProvider::ReadResult result);
  void ReadSegmentInternal(HlsDataSourceProvider::UrlDataSegment segment,
                           HlsDataSourceProvider::ReadCb cb);
  void ReadAllInternal(
      const GURL& uri,
      HlsDataSourceProvider::ReadCb cb,
      DataSource::CacheMode cache_mode = DataSource::CacheMode::kHitCache,
      DataSource::EncodingMode encoding_mode =
          DataSource::EncodingMode::kIdentity,
      bool is_manifest = false,
      DataSource::FrameOriginPolicy frame_origin_policy =
          DataSource::FrameOriginPolicy::kAllow);

  // Ensure that safe member fields are only accessed on the media sequence.
  SEQUENCE_CHECKER(media_sequence_checker_);

  base::SequenceBound<HlsDataSourceProvider> data_source_provider_
      GUARDED_BY_CONTEXT(media_sequence_checker_);
  const url::Origin frame_origin_;
  base::WeakPtrFactory<HlsNetworkAccessImpl> weak_factory_{this};
};

}  // namespace media

#endif  // MEDIA_FILTERS_HLS_NETWORK_ACCESS_IMPL_H_
