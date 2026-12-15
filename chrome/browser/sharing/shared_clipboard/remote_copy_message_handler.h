// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SHARING_SHARED_CLIPBOARD_REMOTE_COPY_MESSAGE_HANDLER_H_
#define CHROME_BROWSER_SHARING_SHARED_CLIPBOARD_REMOTE_COPY_MESSAGE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/image_decoder/image_decoder.h"
#include "components/sharing_message/sharing_message_handler.h"
#include "ui/base/clipboard/clipboard.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/feature_list.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

class Profile;

namespace network {
class SimpleURLLoader;
}  // namespace network

#if BUILDFLAG(IS_CHROMEOS)
BASE_DECLARE_FEATURE(kBlockRemoteCopyInPinnedMode);
#endif  // BUILDFLAG(IS_CHROMEOS)

// Handles incoming messages for the remote copy feature. On ChromeOS, incoming
// messages are ignored and in-flight image fetches/decodes are cancelled while
// the screen is pinned.
class RemoteCopyMessageHandler : public SharingMessageHandler,
                                 public ImageDecoder::ImageRequest {
 public:
  explicit RemoteCopyMessageHandler(Profile* profile);
  RemoteCopyMessageHandler(const RemoteCopyMessageHandler&) = delete;
  RemoteCopyMessageHandler& operator=(const RemoteCopyMessageHandler&) = delete;
  ~RemoteCopyMessageHandler() override;

  // SharingMessageHandler implementation:
  void OnMessage(components_sharing_message::SharingMessage message,
                 DoneCallback done_callback) override;

  // ImageDecoder::ImageRequest implementation:
  void OnImageDecoded(const SkBitmap& decoded_image) override;
  void OnDecodeImageFailed() override;

  bool IsImageSourceAllowed(const GURL& image_url);

  void SetAllowedOriginForTesting(const GURL& origin);

 private:
  friend class RemoteCopyBrowserTest;
#if BUILDFLAG(IS_CHROMEOS)
  class PinnedStateObserver;
#endif  // BUILDFLAG(IS_CHROMEOS)

  void HandleText(const std::string& text);
  void HandleImage(const std::string& image_url);
  void OnURLLoadComplete(std::optional<std::string> content);
  void WriteImageAndShowNotification(const SkBitmap& image);
  void ShowNotification(const std::u16string& title, const SkBitmap& image);
  void DetectWrite(const ui::ClipboardSequenceNumberToken& old_sequence_number,
                   base::TimeTicks start_ticks,
                   bool is_image);
  void CancelAsyncTasks();
  bool IsRemoteCopyBlocked() const;
#if BUILDFLAG(IS_CHROMEOS)
  bool IsScreenPinned() const;
  void OnPinnedStateChanged();
#endif  // BUILDFLAG(IS_CHROMEOS)

  raw_ptr<Profile> profile_ = nullptr;
  std::unique_ptr<network::SimpleURLLoader> url_loader_;
  std::string device_name_;
  GURL allowed_origin_;
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<PinnedStateObserver> pinned_state_observer_;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

#endif  // CHROME_BROWSER_SHARING_SHARED_CLIPBOARD_REMOTE_COPY_MESSAGE_HANDLER_H_
