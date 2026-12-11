// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_TEST_HELPERS_H_
#define EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_TEST_HELPERS_H_

#include <cstdint>
#include <limits>
#include <memory>
#include <string>

#include "base/containers/span.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace extensions {
class MimeHandlerStreamDelegate;
class StreamContainer;
}  // namespace extensions

namespace extensions::mime_handler {

// A fake navigation ID that stands for a navigation that does not exist.
// int64_t max is the safest value that is still a valid ID: no real
// navigation is expected to carry it.
inline constexpr int64_t kFakeNavigationId =
    std::numeric_limits<int64_t>::max();

// Loads `stream` in `embedder_host` the way production does, so that
// `MimeHandlerStreamManager` claims it. Starts a renderer-initiated
// navigation to `stream->original_url()`, adds the stream when the
// navigation starts, in place of response interception, and commits.
// Creates the manager for the embedder's WebContents if it does not exist.
// Returns the final embedder host, which may differ from `embedder_host`, or
// null if the navigation failed or the manager did not claim `stream`.
[[nodiscard]] content::RenderFrameHost* LoadAndClaimStreamGetEmbedderHost(
    content::RenderFrameHost* embedder_host,
    std::unique_ptr<StreamContainer> stream,
    std::unique_ptr<MimeHandlerStreamDelegate> delegate);

// Generates a sample `extensions::StreamContainer` for unit tests.
// `container_number` is used as the tab ID and appended to the extension ID
// and all URLs.
std::unique_ptr<extensions::StreamContainer> GenerateSampleStreamContainer(
    int container_number,
    bool embedded = true);

// `mojo::DataPipeDrainer::Client` that accumulates received bytes into a
// string and flips a flag on EOF. Drives consumer reads in tests via
// `base::test::RunUntil([&]{ return client.complete(); })`.
//
// `mojo::BlockingCopyToString()` cannot be used against producers that
// close the consumer end via a posted task on the calling sequence
// (e.g., `mojo::DataPipeProducer`, which `MimeHandlerBodyCache::CreatePipe()`
// drives the replay through): its `mojo::Wait` parks the calling
// thread and starves the message loop that owns the close.
class StringDrainerClient : public mojo::DataPipeDrainer::Client {
 public:
  // mojo::DataPipeDrainer::Client:
  void OnDataAvailable(base::span<const uint8_t> data) override;
  void OnDataComplete() override;

  bool complete() const { return complete_; }
  std::string TakeAccumulated() { return std::move(accumulated_); }

 private:
  std::string accumulated_;
  bool complete_ = false;
};

}  // namespace extensions::mime_handler

#endif  // EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_TEST_HELPERS_H_
