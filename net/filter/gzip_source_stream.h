// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_FILTER_GZIP_SOURCE_STREAM_H_
#define NET_FILTER_GZIP_SOURCE_STREAM_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "net/base/net_export.h"
#include "net/filter/filter_source_stream.h"
#include "net/filter/gzip_header.h"
#include "net/filter/source_stream_type.h"

typedef struct z_stream_s z_stream;

namespace net {

class IOBuffer;

// GZipSourceStream applies gzip and deflate content encoding/decoding to a data
// stream. As specified by HTTP 1.1, with gzip encoding the content is
// wrapped with a gzip header, and with deflate encoding the content is in
// a raw, headerless DEFLATE stream.
//
// Internally GZipSourceStream uses zlib inflate to do decoding: the C library
// in //third_party/zlib, or the Rust `zlib-rs` crate (via `libz-rs-sys`) with
// `features::kRustZlibInNet`.
//
class NET_EXPORT_PRIVATE GzipSourceStream : public FilterSourceStream {
 public:
  GzipSourceStream(const GzipSourceStream&) = delete;
  GzipSourceStream& operator=(const GzipSourceStream&) = delete;

  ~GzipSourceStream() override;

  // Creates a GzipSourceStream. Return nullptr if initialization fails.
  static std::unique_ptr<GzipSourceStream> Create(
      std::unique_ptr<SourceStream> previous,
      SourceStreamType type);

 private:
  enum InputState {
    // Starts processing the input stream. Checks whether the stream is valid
    // and whether a fallback to plain data is needed.
    STATE_START,
    // Gzip header of the input stream is being processed.
    STATE_GZIP_HEADER,
    // Deflate responses may or may not have a zlib header. In this state until
    // enough has been inflated that this stream most likely has a zlib header,
    // or until a zlib header has been added. Data is appended to |replay_data_|
    // in case it needs to be replayed after adding a header.
    STATE_SNIFFING_DEFLATE_HEADER,
    // If a zlib header has to be added to the response, this state will replay
    // data passed to inflate before it was determined that no zlib header was
    // present.
    // See https://crbug.com/677001
    STATE_REPLAY_DATA,
    // The input stream is being decoded.
    STATE_COMPRESSED_BODY,
    // Gzip footer of the input stream is being processed.
    STATE_GZIP_FOOTER,
    // The end of the gzipped body has been reached. If any extra bytes are
    // received, just silently ignore them. Doing this, rather than failing the
    // request or passing the extra bytes alone with the rest of the response
    // body, matches the behavior of other browsers.
    STATE_IGNORING_EXTRA_BYTES,
  };

  // How the decoding of the body ended, for Net.GzipFilter.Status. These
  // values are persisted to logs. Entries should not be renumbered and numeric
  // values should never be reused.
  //
  // LINT.IfChange(GzipFilterDecodingStatus)
  enum class DecodingStatus {
    kInProgress = 0,
    kDone = 1,
    kError = 2,
    kMaxValue = kError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:GzipFilterDecodingStatus)

  GzipSourceStream(std::unique_ptr<SourceStream> previous,
                   SourceStreamType type);

  // Returns true if initialization is successful, false otherwise.
  // For instance, this method returns false if there is not enough memory or
  // if there is a version mismatch.
  bool Init();

  // SourceStream implementation
  std::string GetTypeAsString() const override;
  base::expected<size_t, Error> FilterData(IOBuffer* output_buffer,
                                           size_t output_buffer_size,
                                           IOBuffer* input_buffer,
                                           size_t input_buffer_size,
                                           size_t* consumed_bytes,
                                           bool upstream_end_reached) override;

  // Decodes as much of `input` into `output` as possible with the decoder of
  // this stream, like zlib's inflate() with Z_NO_FLUSH, and removes the bytes
  // that it read and wrote from them. Returns the zlib return code.
  int Decompress(base::span<uint8_t>& input, base::span<uint8_t>& output);

  // Inserts a zlib header to the data stream before calling zlib inflate.
  // This is used to work around server bugs. Returns the zlib return code
  // (Z_OK on success).
  int InsertZlibHeader();

  // Records that decoding failed, with the zlib return code of the decoder call
  // that failed if the decoder failed, and returns the error of FilterData().
  base::unexpected<Error> DecodingFailed(std::optional<int> zlib_error);

  // Records the histograms of the stream, when it's destroyed.
  void RecordHistograms() const;

  // The control block of zlib which actually does the decoding.
  // This data structure is initialized by Init and updated only by
  // FilterData(), with InsertZlibHeader() being the exception as a workaround.
  // Whether it belongs to `libz-rs-sys` or //third_party/zlib is determined by
  // `use_rust_zlib_` (from `features::kRustZlibInNet`).
  std::unique_ptr<z_stream> zlib_stream_;
  bool use_rust_zlib_ = false;

  // While in STATE_SNIFFING_DEFLATE_HEADER, it may be determined that a zlib
  // header needs to be added, and all received data needs to be replayed. In
  // that case, this buffer holds the data to be replayed.
  std::vector<uint8_t> replay_data_;

  // Used to parse the gzip header in gzip stream.
  // It is used when the decoding mode is GZIP_SOURCE_STREAM_GZIP.
  GZipHeader gzip_header_;

  // Tracks how many bytes of gzip footer are yet to be filtered.
  size_t gzip_footer_bytes_left_ = 0;

  // Tracks the state of the input stream.
  InputState input_state_ = STATE_START;

  // Used when replaying data.
  InputState replay_state_ = STATE_COMPRESSED_BODY;

  DecodingStatus decoding_status_ = DecodingStatus::kInProgress;

  // The zlib return code of the call to inflate() that failed, if the decoder
  // failed.
  std::optional<int> zlib_error_;

  // How many decoded bytes the stream returned. It's 64 bits, since a body can
  // be larger than 4 GiB.
  uint64_t produced_bytes_ = 0;

  // The time spent in the decoder. It doesn't include the time waiting for
  // input.
  base::TimeDelta decoding_time_;
};

}  // namespace net

#endif  // NET_FILTER_GZIP_SOURCE_STREAM_H_
