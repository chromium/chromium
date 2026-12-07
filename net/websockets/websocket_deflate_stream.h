// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_WEBSOCKETS_WEBSOCKET_DEFLATE_STREAM_H_
#define NET_WEBSOCKETS_WEBSOCKET_DEFLATE_STREAM_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/memory/scoped_refptr.h"
#include "net/base/completion_once_callback.h"
#include "net/base/net_export.h"
#include "net/log/net_log_with_source.h"
#include "net/websockets/websocket_deflater.h"
#include "net/websockets/websocket_frame.h"
#include "net/websockets/websocket_inflater.h"
#include "net/websockets/websocket_stream.h"

namespace net {

class WebSocketDeflateParameters;
class WebSocketDeflatePredictor;
class IOBufferWithSize;
class NetLogWithSource;

// WebSocketDeflateStream is a WebSocketStream subclass.
// WebSocketDeflateStream is for permessage-deflate WebSocket extension[1].
//
// WebSocketDeflateStream::ReadFrames and WriteFrames may change frame
// boundary. In particular, if a control frame is placed in the middle of
// data message frames, the control frame can overtake data frames.
// Say there are frames df1, df2 and cf, df1 and df2 are frames of a
// data message and cf is a control message frame. cf may arrive first and
// data frames may follow cf.
// Note that message boundary will be preserved, i.e. if the last frame of
// a message m1 is read / written before the last frame of a message m2,
// WebSocketDeflateStream will respect the order.
//
// [1]: https://www.rfc-editor.org/rfc/rfc7692
class NET_EXPORT_PRIVATE WebSocketDeflateStream : public WebSocketStream {
 public:
  static constexpr size_t kChunkSize = 32 * 1024;
  static constexpr int kWindowBits = 15;

  WebSocketDeflateStream(std::unique_ptr<WebSocketStream> stream,
                         const WebSocketDeflateParameters& params,
                         std::unique_ptr<WebSocketDeflatePredictor> predictor);

  WebSocketDeflateStream(const WebSocketDeflateStream&) = delete;
  WebSocketDeflateStream& operator=(const WebSocketDeflateStream&) = delete;

  ~WebSocketDeflateStream() override;

  // WebSocketStream functions.
  int ReadFrames(std::vector<std::unique_ptr<WebSocketFrame>>* frames,
                 CompletionOnceCallback callback) override;
  int WriteFrames(std::vector<std::unique_ptr<WebSocketFrame>>* frames,
                  bool shutdown,
                  CompletionOnceCallback callback) override;
  void Close() override;
  std::string GetSubProtocol() const override;
  std::string GetExtensions() const override;
  const NetLogWithSource& GetNetLogWithSource() const override;

 private:
  enum ReadingState {
    READING_COMPRESSED_MESSAGE,
    READING_UNCOMPRESSED_MESSAGE,
    NOT_READING,
  };

  enum WritingState {
    WRITING_COMPRESSED_MESSAGE,
    WRITING_UNCOMPRESSED_MESSAGE,
    WRITING_POSSIBLY_COMPRESSED_MESSAGE,
    NOT_WRITING,
  };

  // The state of the decompression of the received messages, or of the
  // compression of the sent messages, for the histograms.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(WebSocketPerMessageDeflateStatus)
  enum class ZlibStatus {
    // A message is being decompressed or compressed.
    kInProgress = 0,
    // All the messages are decompressed or compressed.
    kDone = 1,
    // The decompression or the compression failed.
    kError = 2,
    kMaxValue = kError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:WebSocketPerMessageDeflateStatus)

  // Handles asynchronous completion of ReadFrames() call on |stream_|.
  void OnReadComplete(std::vector<std::unique_ptr<WebSocketFrame>>* frames,
                      int result);

  // This function deflates |frames| and stores the result to |frames| itself.
  int Deflate(std::vector<std::unique_ptr<WebSocketFrame>>* frames);
  void OnMessageStart(
      const std::vector<std::unique_ptr<WebSocketFrame>>& frames,
      size_t index);
  int AppendCompressedFrame(
      const WebSocketFrameHeader& header,
      std::vector<std::unique_ptr<WebSocketFrame>>* frames_to_write);
  int AppendPossiblyCompressedMessage(
      std::vector<std::unique_ptr<WebSocketFrame>>* frames,
      std::vector<std::unique_ptr<WebSocketFrame>>* frames_to_write);

  // This function inflates |frames| and stores the result to |frames| itself.
  int Inflate(std::vector<std::unique_ptr<WebSocketFrame>>* frames);

  int InflateAndReadIfNecessary(
      std::vector<std::unique_ptr<WebSocketFrame>>* frames);

  // Records the histograms of the decompression and the compression of the
  // messages of the connection.
  void RecordHistograms() const;

  const std::unique_ptr<WebSocketStream> stream_;
  WebSocketDeflater deflater_;
  WebSocketInflater inflater_;
  ReadingState reading_state_ = NOT_READING;
  WritingState writing_state_ = NOT_WRITING;
  WebSocketFrameHeader::OpCode current_reading_opcode_ =
      WebSocketFrameHeader::kOpCodeText;
  WebSocketFrameHeader::OpCode current_writing_opcode_ =
      WebSocketFrameHeader::kOpCodeText;
  std::unique_ptr<WebSocketDeflatePredictor> predictor_;

  // User callback saved for asynchronous reads.
  CompletionOnceCallback read_callback_;

  // References of Deflater outputs kept until next WriteFrames().
  std::vector<scoped_refptr<IOBufferWithSize>> deflater_outputs_;
  // References of Inflater outputs kept until next ReadFrames().
  std::vector<scoped_refptr<IOBufferWithSize>> inflater_outputs_;

  // Frames received from `stream_` that have not been processed yet.
  // Non-empty only when a previous Inflate() call returned early because
  // `inflater_` was choked. Their payloads are owned by `stream_` and remain
  // valid until the next `stream_->ReadFrames()` call, which must not be made
  // while this is non-empty.
  base::circular_deque<std::unique_ptr<WebSocketFrame>> pending_input_frames_;

  // The compressed data frame whose payload has been passed to `inflater_`
  // but whose inflated output has not been fully emitted yet.
  std::unique_ptr<WebSocketFrame> inflating_frame_;

  // The states of the decompression and the compression, which are unset until
  // the first compressed message.
  std::optional<ZlibStatus> decompression_status_;
  std::optional<ZlibStatus> compression_status_;
};

}  // namespace net

#endif  // NET_WEBSOCKETS_WEBSOCKET_DEFLATE_STREAM_H_
