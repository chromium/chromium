// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/hls_data_source_provider_impl.h"

#include <algorithm>
#include <string_view>

#include "base/feature_list.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "media/base/cross_origin_data_source.h"
#include "media/base/media_switches.h"
#include "media/formats/hls/types.h"
#include "net/base/data_url.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "url/url_constants.h"
#include "url/url_util.h"

namespace media {

namespace {

bool HasDisallowedLocalScheme(const GURL& uri, const url::Origin& origin) {
  const auto& local_schemes = url::GetLocalSchemes();
  return std::ranges::contains(local_schemes, uri.scheme()) ||
         (!origin.opaque() &&
          std::ranges::contains(local_schemes, origin.scheme()));
}

bool IsExplicitHlsManifestMimeType(std::string_view mt) {
  return base::EqualsCaseInsensitiveASCII(mt, "application/x-mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt, "audio/mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt, "audio/x-mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt, "application/mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt, "video/mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt, "vnd.apple.mpegurl") ||
         base::EqualsCaseInsensitiveASCII(mt,
                                          "application/vnd.apple.mpegurl") ||
         base::EqualsCaseInsensitiveASCII(
             mt, "application/vnd.apple.mpegurl.audio");
}

bool IsAllowedHlsManifestResponse(std::string_view mt, bool has_nosniff) {
  if (IsExplicitHlsManifestMimeType(mt)) {
    return true;
  }
  if (has_nosniff) {
    return false;
  }
  return mt.empty() ||
         base::EqualsCaseInsensitiveASCII(mt, "application/octet-stream") ||
         base::EqualsCaseInsensitiveASCII(mt, "text/plain");
}

perfetto::NamedTrack GetTracingTrack(
    const HlsDataSourceProviderImpl* provider) {
  return perfetto::NamedTrack::FromPointer("media::HlsDataSourceProviderImpl",
                                           provider);
}

// A small-ish size that it should probably be able to get most manifests in
// a single chunk. Chosen somewhat arbitrarily otherwise.
constexpr size_t kDefaultReadSize = 1024 * 16;

void OnMultiBufferReadComplete(
    std::unique_ptr<HlsDataSourceStream> stream,
    HlsDataSourceProviderImpl::ReadCb callback,
    size_t requested_read_size,
    perfetto::NamedTrack trace_track,
    int read_size) {
  TRACE_EVENT_END("media", trace_track, "size", read_size);
  switch (read_size) {
    case DataSource::kReadError: {
      stream->UnlockStreamPostWrite(0, true);
      return std::move(callback).Run(
          base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadError));
    }
    case DataSource::kAborted: {
      stream->UnlockStreamPostWrite(0, true);
      return std::move(callback).Run(
          base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadAborted));
    }
    default: {
      CHECK_GE(read_size, 0);
      stream->UnlockStreamPostWrite(read_size, 0 == read_size);
      std::move(callback).Run(std::move(stream));
    }
  }
}

}  // namespace

HlsDataSourceProviderImpl::HlsDataSourceProviderImpl(
    std::unique_ptr<CrossOriginDataSource::Factory> factory)
    : data_source_factory_(std::move(factory)) {}

HlsDataSourceProviderImpl::~HlsDataSourceProviderImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [id, source] : data_source_map_) {
    source->Stop();
  }

  // The map _must_ be cleared after aborting all sources and before the factory
  // is reset.
  data_source_map_.clear();
  data_source_factory_.reset();
}

void HlsDataSourceProviderImpl::ReadFromUrl(UrlDataSegment segment,
                                            ReadCb callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto stream_id = stream_id_generator_.GenerateNextId();
  auto stream = std::make_unique<HlsDataSourceStream>(
      stream_id, std::move(segment),
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&HlsDataSourceProviderImpl::OnStreamReleased,
                         weak_factory_.GetWeakPtr(), stream_id)));
  ReadFromExistingStream(std::move(stream), std::move(callback));
}

void HlsDataSourceProviderImpl::ReadFromExistingStream(
    std::unique_ptr<HlsDataSourceStream> stream,
    ReadCb callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(stream);
  // There might be no data source attached to the stream yet, so we should
  // try to make one. Creating a new data source will re-enter this function to
  // complete `callback`.
  if (stream->RequiresInit()) {
    auto [new_uri, cache_mode, range_mode, encoding_mode] =
        stream->GetSegmentInfo();
    if (new_uri.SchemeIs(url::kDataScheme)) {
      // If the stream points to a data-schemed URL load it directly.
      std::string mime_type, charset, data;
      if (!net::DataURL::Parse(new_uri, &mime_type, &charset, &data) ||
          data.empty()) {
        std::move(callback).Run(
            base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadError));
        return;
      }
      base::span<const uint8_t> bytes = base::as_byte_span(data);
      if (range_mode == DataSource::RangeMode::kRangeRequest) {
        stream->set_requires_range_request();
        const size_t start = stream->read_position();
        const size_t end = stream->max_read_position().value();
        if (start >= end || end > bytes.size()) {
          std::move(callback).Run(
              base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadError));
          return;
        }
        bytes = bytes.subspan(start, end - start);
      }
      stream->LockStreamForWriting(bytes.size()).copy_from(bytes);
      stream->UnlockStreamPostWrite(bytes.size(), true);
      stream->SetPostRedirectUri(std::move(new_uri));
      std::move(callback).Run(std::move(stream));
      return;
    }

    TRACE_EVENT_BEGIN("media", "HLS::CreateDataSource", GetTracingTrack(this),
                      "uri", new_uri);
    const auto cors_mode =
        (stream->is_manifest() &&
         base::FeatureList::IsEnabled(kHlsRestrictCrossOriginManifests))
            ? DataSource::CorsMode::kRequireCors
            : DataSource::CorsMode::kDefault;
    const auto frame_origin_policy =
        (stream->frame_origin_policy() !=
             DataSource::FrameOriginPolicy::kAllow &&
         base::FeatureList::IsEnabled(kHlsBlockCrossOriginManifestFrameAccess))
            ? stream->frame_origin_policy()
            : DataSource::FrameOriginPolicy::kAllow;
    data_source_factory_->Create(
        std::move(new_uri), cache_mode, encoding_mode, cors_mode,
        frame_origin_policy,
        base::BindOnce(&HlsDataSourceProviderImpl::OnDataSourceCreated,
                       weak_factory_.GetWeakPtr(), range_mode,
                       std::move(stream), std::move(callback)));
    return;
  }

  TRACE_EVENT_BEGIN("media", "HLS::ReadExistingStream", GetTracingTrack(this));
  // A finished stream may have removed any attached data source, so it might
  // not be present in the map.
  if (!stream->CanReadMore()) {
    TRACE_EVENT_END("media", GetTracingTrack(this));
    std::move(callback).Run(std::move(stream));
    return;
  }

  // Any stream which can read more _must_ have an active data source attached.
  auto it = data_source_map_.find(stream->stream_id());
  if (it == data_source_map_.end()) {
    TRACE_EVENT_END("media", GetTracingTrack(this));
    std::move(callback).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadError));
    return;
  }

  if (it->second->HasOpaqueServiceWorkerSubstitution()) {
    TRACE_EVENT_END("media", GetTracingTrack(this));
    std::move(callback).Run(base::unexpected(HlsDemuxerStatus{
        HlsDemuxerStatus::Codes::kNetworkReadStopped,
        "Service worker cannot substitute opaque media responses"}));
    return;
  }

  size_t read_size = kDefaultReadSize;
  const size_t pos = stream->read_position();
  const std::optional<size_t> max_position = stream->max_read_position();
  if (max_position.has_value()) {
    // If the read head is greater than max, `CanReadMore` should have returned
    // false.
    CHECK_GT(max_position.value(), pos);
    read_size = std::min(read_size, max_position.value() - pos);
  }

  base::span<uint8_t> buffer_data = stream->LockStreamForWriting(read_size);
  it->second->Read(
      base::checked_cast<int64_t>(pos), buffer_data,
      base::BindOnce(&OnMultiBufferReadComplete, std::move(stream),
                     std::move(callback), read_size, GetTracingTrack(this)));
}

void HlsDataSourceProviderImpl::OnDataSourceCreated(
    DataSource::RangeMode range_mode,
    std::unique_ptr<HlsDataSourceStream> stream,
    ReadCb callback,
    std::unique_ptr<CrossOriginDataSource> data_source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_source);
  auto stream_id = stream->stream_id();
  auto old_data_source = data_source_map_.find(stream_id);
  if (old_data_source != data_source_map_.end()) {
    old_data_source->second->Stop();
    data_source_map_.erase(old_data_source);
  }
  if (data_source->WouldTaintOrigin()) {
    stream->set_would_taint_origin();
  }
  if (range_mode == DataSource::RangeMode::kRangeRequest) {
    stream->set_requires_range_request();
  }

  if (stream->SecurityInfo().HasIncompatibleRangeAndOrigin()) {
    HlsDemuxerStatus error = {
        HlsDemuxerStatus::Codes::kNetworkReadError,
        "Range requests are not allowed for cross-origin content"};
    std::move(callback).Run(base::unexpected(std::move(error)));
    TRACE_EVENT_END("media", perfetto::Track::FromPointer(this));
    return;
  }

  auto pair = data_source_map_.try_emplace(stream_id, std::move(data_source));
  pair.first->second->Initialize(
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &HlsDataSourceProviderImpl::DataSourceInitialized,
          weak_factory_.GetWeakPtr(), std::move(stream), std::move(callback))));
}

void HlsDataSourceProviderImpl::DataSourceInitialized(
    std::unique_ptr<HlsDataSourceStream> stream,
    ReadCb callback,
    bool success) {
  if (!success) {
    auto it = data_source_map_.find(stream->stream_id());
    CHECK(it != data_source_map_.end());
    data_source_map_.erase(it);
    std::move(callback).Run(
        base::unexpected(HlsDemuxerStatus::Codes::kNetworkReadStopped));
    TRACE_EVENT_END("media", GetTracingTrack(this));
    return;
  }

  auto it = data_source_map_.find(stream->stream_id());
  if (it != data_source_map_.end()) {
    if (it->second->WouldTaintOrigin()) {
      stream->set_would_taint_origin();
    }
    if (it->second->DidRedirect()) {
      stream->set_did_redirect();
    }
    if (it->second->HasOpaqueServiceWorkerSubstitution()) {
      HlsDemuxerStatus error = {
          HlsDemuxerStatus::Codes::kNetworkReadStopped,
          "Service worker cannot substitute opaque media responses"};
      std::move(callback).Run(base::unexpected(std::move(error)));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }
    if (stream->is_manifest() &&
        !IsAllowedHlsManifestResponse(it->second->GetMimeType(),
                                      it->second->HasNoSniff()) &&
        base::FeatureList::IsEnabled(kHlsEnforceManifestMimeAndNosniff)) {
      HlsDemuxerStatus error = {HlsDemuxerStatus::Codes::kInvalidManifest,
                                "Invalid MIME type for HLS manifest"};
      std::move(callback).Run(base::unexpected(std::move(error)));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }
    if (base::FeatureList::IsEnabled(kHlsRestrictCrossOriginManifests) &&
        stream->is_manifest() && stream->SecurityInfo().would_taint_origin) {
      HlsDemuxerStatus error = {HlsDemuxerStatus::Codes::kNetworkReadStopped,
                                "insecure manifest"};
      std::move(callback).Run(base::unexpected(std::move(error)));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }
    const auto& response_uri = it->second->GetUrlDataOrigin();
    if (response_uri.is_empty()) {
      HlsDemuxerStatus error = {HlsDemuxerStatus::Codes::kNetworkReadError,
                                "Invalid security origin for non-existent URL"};
      std::move(callback).Run(base::unexpected(std::move(error)));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }

    if (response_uri.SchemeIs(url::kDataScheme)) {
      // An HlsDataSourceStream created directly from a data url does not use
      // this asynchronous initialization process, which means that this data
      // url response was provided by an http redirect, which is not allowed.
      std::move(callback).Run(base::unexpected(
          HlsDemuxerStatus{HlsDemuxerStatus::Codes::kNetworkReadError}));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }

    auto response_origin = url::Origin::Create(response_uri);
    if (HasDisallowedLocalScheme(response_uri, response_origin)) {
      // For a base page loaded via a local scheme (such as file:// or
      // content://), the chrome network stack allows media content loaded
      // directly via src=, but for security reasons does not allow arbitrary
      // reads from other local URLs (e.g. via JS using `fetch()`). Because
      // `url::Origin` collapses local URLs of the same scheme/authority into a
      // single tuple origin, a locally hosted HLS playlist could otherwise
      // reference arbitrary sibling local files as segments and leak their
      // contents via buffered ranges. Block all local schemes in HLS.
      std::move(callback).Run(base::unexpected(
          HlsDemuxerStatus{HlsDemuxerStatus::Codes::kInvalidContentScheme}));
      TRACE_EVENT_END("media", GetTracingTrack(this));
      return;
    }

    stream->TrackOrigin(std::move(response_origin));
    stream->SetPostRedirectUri(response_uri);
  }

  if (stream->SecurityInfo().HasIncompatibleRangeAndOrigin()) {
    HlsDemuxerStatus error = {
        HlsDemuxerStatus::Codes::kNetworkReadError,
        "Range requests are not allowed for cross-origin content"};
    std::move(callback).Run(base::unexpected(std::move(error)));
    TRACE_EVENT_END("media", GetTracingTrack(this));
    return;
  }

  TRACE_EVENT_END("media", GetTracingTrack(this));
  ReadFromExistingStream(std::move(stream), std::move(callback));
}

void HlsDataSourceProviderImpl::AbortPendingReads(base::OnceClosure cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [id, source] : data_source_map_) {
    source->Abort();
    source->Stop();
  }
  std::move(cb).Run();
}

void HlsDataSourceProviderImpl::OnStreamReleased(
    HlsDataSourceStream::StreamId stream_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = data_source_map_.find(stream_id);
  if (it != data_source_map_.end()) {
    it->second->Stop();
    data_source_map_.erase(it);
  }
}

}  // namespace blink
