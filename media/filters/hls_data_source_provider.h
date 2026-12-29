// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_HLS_DATA_SOURCE_PROVIDER_H_
#define MEDIA_FILTERS_HLS_DATA_SOURCE_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

#include "base/containers/queue.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/types/id_type.h"
#include "media/base/data_source.h"
#include "media/base/media_export.h"
#include "media/base/status.h"
#include "media/filters/hls_demuxer_status.h"
#include "media/formats/hls/security_metadata.h"
#include "media/formats/hls/types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace media {

class HlsDataSourceStream;

// Interface which can provide data sources, given a URI and an optional
// byterange. This interface should be used via `base::SequenceBound` to proxy
// requests across the media thread and the main thread.
class MEDIA_EXPORT HlsDataSourceProvider {
 public:
  virtual ~HlsDataSourceProvider() = 0;

  using ReadResult =
      base::expected<std::unique_ptr<HlsDataSourceStream>, HlsDemuxerStatus>;
  using ReadCb = HlsDemuxerStatusCb<std::unique_ptr<HlsDataSourceStream>>;

  // Represents reading from a specific URI at the given byte range. Multiple
  // segments can be added to a read queue to join chunks together from either
  // multiple URIs or from multiple disjoing ranges on the same URI.
  struct UrlDataSegment {
    const GURL uri;
    const std::optional<hls::types::ByteRange> range;
    const DataSource::CacheMode cache_mode;
    const DataSource::EncodingMode encoding_mode =
        DataSource::EncodingMode::kIdentity;
    const bool is_manifest = false;
    const DataSource::FrameOriginPolicy frame_origin_policy =
        DataSource::FrameOriginPolicy::kAllow;
  };
  // Kicks off a read to a single segment, and replies with a stream
  // reference which can be used to continue fetching partial data.
  virtual void ReadFromUrl(UrlDataSegment segment, ReadCb callback) = 0;

  // Continues to read from an existing stream.
  virtual void ReadFromExistingStream(
      std::unique_ptr<HlsDataSourceStream> stream,
      ReadCb callback) = 0;

  // Aborts all pending reads and calls `callback` when finished.
  virtual void AbortPendingReads(base::OnceClosure callback) = 0;
};

// A buffer-owning wrapper for an HlsDataSource which can be instructed to
// read an entire data source, or to retrieve it in chunks.
class MEDIA_EXPORT HlsDataSourceStream {
 public:
  // The response to a stream read includes a raw pointer back to the stream
  // which allows accessing the data from a read as well as caching a partially
  // read stream handle for continued downloading.
  using StreamId = base::IdType32<HlsDataSourceStream>;

  // Create a stream where `on_destructed_cb` is used to give notice that this
  // class is being destroyed. This class isn't safe to access from anything
  // except for an ownership-holding smart pointer, as the destruction cb may
  // do work across threads.
  HlsDataSourceStream(StreamId stream_id,
                      HlsDataSourceProvider::UrlDataSegment segment,
                      base::OnceClosure on_destructed_cb);
  ~HlsDataSourceStream();

  // Streams use an ID associated with a MultiBufferDataSource without
  // owning it.
  StreamId stream_id() const { return stream_id_; }

  bool is_manifest() const { return segment_.is_manifest; }

  DataSource::FrameOriginPolicy frame_origin_policy() const {
    return segment_.frame_origin_policy;
  }

  // Gets the URI from which the data was ultimately read, after any redirects.
  // Before the data has been read and this URL can be determined, it returns
  // nullopt, rather than guessing the URI based on the pre-redirect URI.
  const std::optional<GURL>& uri() const { return uri_; }

  // This is the byte position in the MultiBufferDataSource where new data
  // will be read from. This only ever goes up, because these streams are not
  // rewindable.
  size_t read_position() const { return read_position_; }

  size_t buffer_size() const { return buffer_.size(); }

  std::optional<size_t> max_read_position() const { return max_read_position_; }

  base::span<const uint8_t> data() const { return buffer_; }

  uint64_t memory_usage() const { return memory_usage_; }

  const hls::SecurityMetadata& SecurityInfo() const { return security_info_; }

  void SetSecurityInfoForTesting(hls::SecurityMetadata inf) {
    security_info_ = inf;
  }

  // Sets the URI for this data source - it must come from the post-redirect URI
  // of the datasource.
  void SetPostRedirectUri(GURL uri) { uri_ = std::move(uri); }

  // Merge another security metadata into the current one. This combines the
  // origin sets and merges the security flags.
  void MergeSecurityMetadata(const hls::SecurityMetadata& other);

  // Prepend another stream's data and merge its security metadata.
  // This is used for parallel fetching of init segment and media segment.
  void PrependInitStream(std::unique_ptr<HlsDataSourceStream> init_stream);

  // A stream's origin is considered tainted if any backing data source involved
  // in this playback is tainted.
  void set_would_taint_origin() { security_info_.would_taint_origin = true; }

  // A stream is considered to require a range request if any of the sub-URIs
  // in the stream use range requests.
  void set_requires_range_request() { security_info_.has_range_request = true; }

  // A stream in which any constituent request had a redirect is considered to
  // have a redirect. This state must never unset for security reasons.
  void set_did_redirect() { security_info_.did_redirect = true; }

  // Track all included security origins that are part of this request in order
  // to make sure that we aren't merging cross origin data.
  void TrackOrigin(const url::Origin& origin);

  // Allows the stream creator to update memory usage after the first or after
  // subsequent reads.
  void set_total_memory_usage(uint64_t usage) { memory_usage_ = usage; }

  // Often the network data for HLS consists of plain-text manifest files, so
  // this supports accessing the fetched data as a string view.
  std::string_view AsString() const;

  // Determines whether the stream has been initialized with a data source.
  bool RequiresInit() const;

  // Gets the segment info to initialize the data source. It is invalid to call
  // this method if `RequiresInit` does not return true.
  std::tuple<GURL,
             DataSource::CacheMode,
             DataSource::RangeMode,
             DataSource::EncodingMode>
  GetSegmentInfo();

  // Has the stream read all possible data?
  bool CanReadMore() const;

  // Clears the internal buffer of data. Continual reads will refill the buffer
  // and reading without clearing will append to the end of the buffer.
  void Clear();

  // Used by a HlsDataSourceProvider implementation to finish adding data to
  // the internal buffer.
  void UnlockStreamPostWrite(size_t read_size, bool end_of_stream);

  // Used by a HlsDataSourceProvider implementation to start adding new data,
  // which means ensuring that there is enough space for the expected write, as
  // well as returning the correct buffer address to write into.
  base::span<uint8_t> LockStreamForWriting(size_t ensure_minimum_space);

 private:
  const StreamId stream_id_;

  // Critital info regarding the security of requests.
  hls::SecurityMetadata security_info_;

  // Active buffer data. Reading without clearing will append new data
  // to the end of the buffer. Clearing will not reset the read-head, but will
  // empty this buffer.
  // TODO(crbug.com/40057824): Consider swapping out the vector with a more
  // size-flexible data structure to avoid resizing.
  std::vector<uint8_t> buffer_;

  // The memory usage represents the total memory usage for _all_ streams used
  // in this playback.
  uint64_t memory_usage_ = 0;

  size_t read_position_ = 0;

  // The write index into `buffer_`. This gets reset on flush.
  size_t write_index_ = 0;

  // If this optional value is set, then data can't be read past this maximum
  // value.
  std::optional<size_t> max_read_position_;

  // The data source read response indicated that the stream has ended.
  bool reached_end_of_stream_ = false;

  // The stream is unable to start a second write or clear until it is unlocked
  // by UnlockStreamPostWrite.
  bool stream_locked_ = false;

  // The segment to read from.
  HlsDataSourceProvider::UrlDataSegment segment_;

  // The post-read URL after redirects. This is effectively unknown until any
  // reading has started, hence the optional nature.
  std::optional<GURL> uri_ = std::nullopt;

  // Does this stream require initialization.
  bool requires_init_ = true;

  base::OnceClosure on_destructed_cb_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<HlsDataSourceStream> weak_factory_{this};
};

}  // namespace media

#endif  // MEDIA_FILTERS_HLS_DATA_SOURCE_PROVIDER_H_
