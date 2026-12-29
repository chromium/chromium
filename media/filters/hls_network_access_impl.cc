// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/hls_network_access_impl.h"

#include <algorithm>

#include "base/feature_list.h"
#include "base/task/bind_post_task.h"
#include "media/base/media_switches.h"
#include "url/url_constants.h"

namespace media {

namespace {

// Returns true if `uri` is same-origin with `frame_origin`, or is an HTTP URL
// on the same host that mixed-content autoupgrade could upgrade to an HTTPS
// `frame_origin`.
bool IsFrameOriginOrHttpsUpgradeUri(const GURL& uri,
                                    const url::Origin& frame_origin) {
  if (!uri.is_valid()) {
    return false;
  }
  if (url::Origin::Create(uri) == frame_origin) {
    return true;
  }
  if (!uri.SchemeIs(url::kHttpScheme) || frame_origin.opaque() ||
      frame_origin.scheme() != url::kHttpsScheme ||
      uri.host() != frame_origin.host()) {
    return false;
  }
  GURL::Replacements replacements;
  replacements.SetSchemeStr(url::kHttpsScheme);
  return url::Origin::Create(uri.ReplaceComponents(replacements)) ==
         frame_origin;
}

void RunManifestSecurityChecks(
    url::Origin frame_origin,
    GURL request_uri,
    DataSource::FrameOriginPolicy frame_origin_policy,
    HlsDataSourceProvider::ReadCb cb,
    HlsDataSourceProvider::ReadResult result) {
  if (!result.has_value()) {
    std::move(cb).Run(base::unexpected(std::move(result).error().AddHere()));
    return;
  }

  auto stream = std::move(result).value();

  // Defense-in-depth: MultiBuffer enforces `frame_origin_policy` before issuing
  // requests/redirects or accepting response bodies. Re-check resolved response
  // origins here for non-MultiBuffer data sources as well. For
  // `kBlockCrossOriginRedirects`, gate on `did_redirect` so a non-redirected
  // synthetic `new Response()` root manifest authored by the frame's own
  // service worker (whose `GetUrlDataOrigin()` resolves to `frame_origin`) is
  // not rejected; MultiBuffer already blocks real service worker
  // `fetch(frame_origin)` substitutions in `DidReceiveResponse()`.
  if (frame_origin_policy != DataSource::FrameOriginPolicy::kAllow &&
      std::ranges::contains(stream->SecurityInfo().response_origins,
                            frame_origin) &&
      (frame_origin_policy == DataSource::FrameOriginPolicy::kBlock ||
       (stream->SecurityInfo().did_redirect &&
        !IsFrameOriginOrHttpsUpgradeUri(request_uri, frame_origin))) &&
      base::FeatureList::IsEnabled(kHlsBlockCrossOriginManifestFrameAccess)) {
    std::move(cb).Run(base::unexpected(HlsDemuxerStatus(
        HlsDemuxerStatus::Codes::kNetworkReadStopped, "insecure manifest")));
    return;
  }

  std::move(cb).Run(std::move(stream));
}

}  // namespace

class HlsNetworkAccessImpl::ParallelFetchState
    : public base::RefCountedThreadSafe<ParallelFetchState> {
 public:
  ParallelFetchState(base::WeakPtr<HlsNetworkAccessImpl> network_access,
                     url::Origin manifest_origin,
                     scoped_refptr<hls::MediaSegment::EncryptionData> enc_data,
                     HlsDataSourceProvider::ReadCb cb)
      : network_access_(std::move(network_access)),
        manifest_origin_(std::move(manifest_origin)),
        enc_data_(std::move(enc_data)),
        completion_cb_(std::move(cb)) {}

  void Start(std::optional<GURL> key_uri,
             std::optional<HlsDataSourceProvider::UrlDataSegment> init_segment,
             HlsDataSourceProvider::UrlDataSegment media_segment,
             bool read_chunked,
             DataSource::FrameOriginPolicy frame_origin_policy) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (key_uri) {
      key_pending_ = true;
      if (network_access_) {
        network_access_->ReadAllInternal(
            *key_uri, base::BindOnce(&ParallelFetchState::OnKeyLoaded, this),
            DataSource::CacheMode::kHitCache,
            DataSource::EncodingMode::kIdentity, /*is_manifest=*/false,
            frame_origin_policy);
      }
    }

    if (init_segment) {
      init_pending_ = true;
      if (network_access_) {
        auto cb = base::BindOnce(&ParallelFetchState::OnInitLoaded, this);
        cb = base::BindOnce(&HlsNetworkAccessImpl::ReadUntilExhaustedHelper,
                            network_access_, std::move(cb));

        network_access_->ReadSegmentInternal(*std::move(init_segment),
                                             std::move(cb));
      }
    }

    segment_pending_ = true;
    if (network_access_) {
      auto cb = base::BindOnce(&ParallelFetchState::OnSegmentLoaded, this);
      if (!read_chunked) {
        cb = base::BindOnce(&HlsNetworkAccessImpl::ReadUntilExhaustedHelper,
                            network_access_, std::move(cb));
      }
      network_access_->ReadSegmentInternal(media_segment, std::move(cb));
    }
  }

 private:
  friend class base::RefCountedThreadSafe<ParallelFetchState>;
  ~ParallelFetchState() = default;

  void OnKeyLoaded(HlsDataSourceProvider::ReadResult result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    key_pending_ = false;
    key_result_ = std::move(result);
    CheckCompleted();
  }

  void OnInitLoaded(HlsDataSourceProvider::ReadResult result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    init_pending_ = false;
    init_result_ = std::move(result);
    CheckCompleted();
  }

  void OnSegmentLoaded(HlsDataSourceProvider::ReadResult result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    segment_pending_ = false;
    segment_result_ = std::move(result);
    CheckCompleted();
  }

  void OnError(HlsDemuxerStatus status) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(completion_cb_);
    std::move(completion_cb_).Run(base::unexpected(std::move(status)));
  }

  void CheckCompleted() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(completion_cb_);

    if (key_pending_ || init_pending_ || segment_pending_) {
      return;
    }

    if (!network_access_) {
      OnError(HlsDemuxerStatus::Codes::kNetworkReadAborted);
      return;
    }

    if (key_result_.has_value() && !key_result_->has_value()) {
      OnError(std::move(*key_result_).error());
      return;
    }

    if (init_result_.has_value() && !init_result_->has_value()) {
      OnError(std::move(*init_result_).error());
      return;
    }

    if (segment_result_.has_value() && !segment_result_->has_value()) {
      OnError(std::move(*segment_result_).error());
      return;
    }

    if (enc_data_ && key_result_.has_value()) {
      auto key_stream = std::move(*key_result_).value();
      enc_data_->ImportKey(key_stream->AsString());
      enc_data_->ImportKeySecurity(key_stream->SecurityInfo());
      if (enc_data_->NeedsKeyFetch()) {
        OnError({HlsDemuxerStatus::Codes::kNetworkReadError,
                 "Error importing key in encrypted segment fetch"});
        return;
      }
    }

    auto segment_stream = std::move(*segment_result_).value();
    if (init_result_.has_value()) {
      auto init_stream = std::move(*init_result_).value();
      segment_stream->PrependInitStream(std::move(init_stream));
    }

    if (enc_data_) {
      const auto& encryption_metadata = enc_data_->GetSecurityMetadata();
      if (encryption_metadata.has_value()) {
        segment_stream->MergeSecurityMetadata(*encryption_metadata);
      }
    }

    network_access_->MediaSegmentSecurityChecks(
        std::move(completion_cb_), manifest_origin_, std::move(segment_stream));
  }

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtr<HlsNetworkAccessImpl> network_access_
      GUARDED_BY_CONTEXT(sequence_checker_);
  const url::Origin manifest_origin_ GUARDED_BY_CONTEXT(sequence_checker_);
  const scoped_refptr<hls::MediaSegment::EncryptionData> enc_data_
      GUARDED_BY_CONTEXT(sequence_checker_);
  HlsDataSourceProvider::ReadCb completion_cb_
      GUARDED_BY_CONTEXT(sequence_checker_);

  std::optional<HlsDataSourceProvider::ReadResult> key_result_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<HlsDataSourceProvider::ReadResult> init_result_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<HlsDataSourceProvider::ReadResult> segment_result_
      GUARDED_BY_CONTEXT(sequence_checker_);

  bool key_pending_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool init_pending_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool segment_pending_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
};

HlsNetworkAccessImpl::~HlsNetworkAccessImpl() = default;

HlsNetworkAccessImpl::HlsNetworkAccessImpl(
    base::SequenceBound<HlsDataSourceProvider> dsp,
    url::Origin frame_origin)
    : data_source_provider_(std::move(dsp)),
      frame_origin_(std::move(frame_origin)) {
  // This is always created on the main sequence, but used on the media sequence
  DETACH_FROM_SEQUENCE(media_sequence_checker_);
}

void HlsNetworkAccessImpl::ReadSegmentInternal(
    HlsDataSourceProvider::UrlDataSegment segment,
    HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  // Callers of `ReadSegmentInternal` should enforce this.
  CHECK(data_source_provider_);

  data_source_provider_.AsyncCall(&HlsDataSourceProvider::ReadFromUrl)
      .WithArgs(std::move(segment),
                base::BindPostTaskToCurrentDefault(std::move(cb)));
}

void HlsNetworkAccessImpl::ReadAllInternal(
    const GURL& uri,
    HlsDataSourceProvider::ReadCb cb,
    DataSource::CacheMode cache_mode,
    DataSource::EncodingMode encoding_mode,
    bool is_manifest,
    DataSource::FrameOriginPolicy frame_origin_policy) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  // Callers of `ReadAllInternal` should enforce this.
  CHECK(data_source_provider_);
  HlsDataSourceProvider::UrlDataSegment segment(uri, std::nullopt, cache_mode,
                                                encoding_mode, is_manifest,
                                                frame_origin_policy);
  ReadSegmentInternal(
      std::move(segment),
      base::BindOnce(&HlsNetworkAccessImpl::ReadUntilExhaustedHelper,
                     weak_factory_.GetWeakPtr(), std::move(cb)));
}

void HlsNetworkAccessImpl::ReadManifest(
    const GURL& uri,
    HlsDataSourceProvider::ReadCb cb,
    DataSource::FrameOriginPolicy frame_origin_policy) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!data_source_provider_) {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadStopped));
    return;
  }
  if (frame_origin_policy == DataSource::FrameOriginPolicy::kBlock &&
      IsFrameOriginOrHttpsUpgradeUri(uri, frame_origin_) &&
      base::FeatureList::IsEnabled(kHlsBlockCrossOriginManifestFrameAccess)) {
    std::move(cb).Run(base::unexpected(HlsDemuxerStatus(
        HlsDemuxerStatus::Codes::kNetworkReadStopped, "insecure manifest")));
    return;
  }
  ReadAllInternal(uri,
                  base::BindOnce(&RunManifestSecurityChecks, frame_origin_, uri,
                                 frame_origin_policy, std::move(cb)),
                  DataSource::CacheMode::kBypassCache,
                  DataSource::EncodingMode::kAllowGzip, /*is_manifest=*/true,
                  frame_origin_policy);
}

void HlsNetworkAccessImpl::MediaSegmentSecurityChecks(
    HlsDataSourceProvider::ReadCb cb,
    url::Origin manifest_origin,
    HlsDataSourceProvider::ReadResult result) {
  if (!result.has_value()) {
    std::move(cb).Run(base::unexpected(std::move(result).error().AddHere()));
    return;
  }

  auto stream = std::move(result).value();

  // Security considerations:
  //   - The stream may have data from up to three separate origins, including:
  //      - a decryption key (EXT-X-KEY)
  //      - a header (EXT-X-MAP)
  //      - content (EXTINF)
  //   - The header and the content might also include byte ranges as part of
  //     the request. the ranges are not required to have any sort of alignment.
  //   - Most media can be played in a cross-origin-tainted state in which the
  //     media is hosted on a different origin than the frame and where the
  //     media is not served with an appropriate access-control-allow-origin
  //     header. This is not the case with HLS.
  //   - Cross-origin manifests must not load media, init segments, or keys from
  //     the embedding frame's origin. MultiBuffer enforces this pre-request and
  //     pre-redirect via `FrameOriginPolicy::kBlock`; this check provides
  //     defense-in-depth (e.g., for cached encryption key metadata or
  //     non-MultiBuffer data sources).
  if (manifest_origin != frame_origin_ &&
      std::ranges::contains(stream->SecurityInfo().response_origins,
                            frame_origin_) &&
      base::FeatureList::IsEnabled(kHlsBlockCrossOriginManifestFrameAccess)) {
    auto error = HlsDemuxerStatus(HlsDemuxerStatus::Codes::kNetworkReadStopped,
                                  "insecure media request");
    std::move(cb).Run(base::unexpected(std::move(error)));
    return;
  }

  // If every single origin in the security metadata is the same as the
  // manifest's origin, it's safe to allow, even though the frame will see it as
  // tainted data. Note that media content with an access header allowing the
  // manifest origin _will not_ be acceptable here - the origins must be
  // identical. The check below for `would_taint_origin` will allow content
  // served from multiple origins IFF those network responses provide
  // access-control-allow-origin headers for the top frame's origin.
  if (stream->SecurityInfo().IsSafeLoadFromManifestOrigin(manifest_origin)) {
    std::move(cb).Run(std::move(stream));
    return;
  }

  if (!stream->SecurityInfo().would_taint_origin) {
    // This request is considered safe - all the requests happened on either the
    // same origin as the top frame (only reachable when the manifest is also
    // same-origin with the frame), or the responses included
    // access-control-allow-origin headers that marked the top frame safe.
    std::move(cb).Run(std::move(stream));
    return;
  }

  // Anything else is disallowed.
  auto error = HlsDemuxerStatus(HlsDemuxerStatus::Codes::kNetworkReadStopped,
                                "insecure media request");
  std::move(cb).Run(base::unexpected(std::move(error)));
}

void HlsNetworkAccessImpl::ReadMediaSegment(const hls::MediaSegment& segment,
                                            bool read_chunked,
                                            bool include_init,
                                            HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!data_source_provider_) {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadStopped));
    return;
  }

  const auto manifest_origin = segment.GetManifestOrigin();
  const bool is_cross_origin_manifest = manifest_origin != frame_origin_;
  const auto frame_origin_policy = is_cross_origin_manifest
                                       ? DataSource::FrameOriginPolicy::kBlock
                                       : DataSource::FrameOriginPolicy::kAllow;

  std::optional<GURL> key_uri;
  auto enc_data = segment.GetEncryptionData();
  if (enc_data && enc_data->NeedsKeyFetch()) {
    key_uri = enc_data->GetUri();
  }

  std::optional<HlsDataSourceProvider::UrlDataSegment> init_segment;
  if (include_init) {
    if (auto init = segment.GetInitializationSegment()) {
      init_segment.emplace(init->GetUri(), init->GetByteRange(),
                           DataSource::CacheMode::kHitCache,
                           DataSource::EncodingMode::kIdentity,
                           /*is_manifest=*/false, frame_origin_policy);
    }
  }

  if (is_cross_origin_manifest &&
      base::FeatureList::IsEnabled(kHlsBlockCrossOriginManifestFrameAccess)) {
    const bool targets_frame_origin =
        IsFrameOriginOrHttpsUpgradeUri(segment.GetUri(), frame_origin_) ||
        (init_segment &&
         IsFrameOriginOrHttpsUpgradeUri(init_segment->uri, frame_origin_)) ||
        (key_uri && IsFrameOriginOrHttpsUpgradeUri(*key_uri, frame_origin_));
    if (targets_frame_origin) {
      std::move(cb).Run(base::unexpected(
          HlsDemuxerStatus(HlsDemuxerStatus::Codes::kNetworkReadStopped,
                           "insecure media request")));
      return;
    }
  }

  HlsDataSourceProvider::UrlDataSegment media_segment(
      segment.GetUri(), segment.GetByteRange(),
      DataSource::CacheMode::kHitCache, DataSource::EncodingMode::kIdentity,
      /*is_manifest=*/false, frame_origin_policy);

  auto state = base::MakeRefCounted<ParallelFetchState>(
      weak_factory_.GetWeakPtr(), manifest_origin, enc_data, std::move(cb));

  state->Start(std::move(key_uri), std::move(init_segment),
               std::move(media_segment), read_chunked, frame_origin_policy);
}

void HlsNetworkAccessImpl::ReadStream(
    std::unique_ptr<HlsDataSourceStream> stream,
    HlsDataSourceProvider::ReadCb cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  CHECK(stream);
  if (!data_source_provider_) {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadStopped));
    return;
  }
  data_source_provider_
      .AsyncCall(&HlsDataSourceProvider::ReadFromExistingStream)
      .WithArgs(std::move(stream),
                base::BindPostTaskToCurrentDefault(std::move(cb)));
}

void HlsNetworkAccessImpl::AbortPendingReads(base::OnceClosure cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  data_source_provider_.AsyncCall(&HlsDataSourceProvider::AbortPendingReads)
      .WithArgs(std::move(cb));
}

// static
void HlsNetworkAccessImpl::ReadUntilExhaustedHelper(
    base::WeakPtr<HlsNetworkAccessImpl> network_access,
    HlsDataSourceProvider::ReadCb cb,
    HlsDataSourceProvider::ReadResult result) {
  if (network_access) {
    network_access->ReadUntilExhausted(std::move(cb), std::move(result));
  } else {
    std::move(cb).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadAborted));
  }
}

void HlsNetworkAccessImpl::ReadUntilExhausted(
    HlsDataSourceProvider::ReadCb cb,
    HlsDataSourceProvider::ReadResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(media_sequence_checker_);
  if (!result.has_value()) {
    std::move(cb).Run(base::unexpected(std::move(result).error()));
    return;
  }
  auto stream = std::move(result).value();
  if (!stream->CanReadMore()) {
    std::move(cb).Run(std::move(stream));
    return;
  }

  ReadStream(std::move(stream),
             base::BindOnce(&HlsNetworkAccessImpl::ReadUntilExhaustedHelper,
                            weak_factory_.GetWeakPtr(), std::move(cb)));
}

}  // namespace media
