// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_CLIPBOARD_TYPES_H_
#define CONTENT_PUBLIC_BROWSER_CLIPBOARD_TYPES_H_

#include <optional>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/types/optional_ref.h"
#include "base/unguessable_token.h"
#include "content/common/content_export.h"
#include "content/public/browser/global_routing_id.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"

namespace base {
class FilePath;
}  // namespace base

namespace content {
class BrowserContext;
class RenderFrameHost;
class WebContents;

// Structure of data pasted from clipboard, to be used by scanning code to
// determine if it should be allowed to be pasted.
struct CONTENT_EXPORT ClipboardPasteData {
  ClipboardPasteData();
  ClipboardPasteData(const ClipboardPasteData&);
  ClipboardPasteData& operator=(const ClipboardPasteData&);
  ClipboardPasteData(ClipboardPasteData&&);
  ClipboardPasteData& operator=(ClipboardPasteData&&);
  ~ClipboardPasteData();

  // Returns true if all the filds in the struct are null/empty.
  bool empty() const;

  // Returns the sum of the size in bytes of all fields except `file_paths`.
  // UTF-16 fields count 2 bytes per code unit, and `custom_data` counts both
  // its types and values. Since the meaning of that size could be ambiguous
  // given the differences between what fields actually represent, this should
  // only be used when only one field has been populated.
  size_t size() const;

  // Override the members of `this` with non-empty members in `other`. This is
  // used to merge `ClipboardPasteData` objects representing a single type of
  // clipboard data into one representing all of them.
  void Merge(ClipboardPasteData other);

  // UTF-16 encoded plain text data to scan.
  std::u16string text;

  // UTF-16 encoded HTML data to scan.
  std::u16string html;

  // UTF-16 encoded SVG data to scan.
  std::u16string svg;

  // UTF-8 encoded RTF data to scan.
  std::string rtf;

  // PNG bytes to scan.
  std::vector<uint8_t> png;

  // Bitmap to scan.
  SkBitmap bitmap;

  // A list of full file paths to scan.
  std::vector<base::FilePath> file_paths;

  // Custom data to scan, keyed by type.
  base::flat_map<std::u16string, std::u16string> custom_data;
};

// Class representing an endpoint tied to a clipboard interaction. This can
// represent either a source or destination.
class CONTENT_EXPORT ClipboardEndpoint {
 public:
  // Endpoint for something outside of Chrome's control, such as a copy from a
  // different application. On CrOS, `data_transfer_endpoint` might still be
  // populated with relevant information.
  static ClipboardEndpoint ForOutsideChrome(
      base::optional_ref<const ui::DataTransferEndpoint>
          data_transfer_endpoint);

  // Endpoint for a Chrome tab that has no render frame host or web contents,
  // but may have a URL or profile (e.g. a tab that has yet to be loaded, or
  // the source of clipboard data whose tab was closed after the copy).
  static ClipboardEndpoint ForUnloadedTab(
      base::optional_ref<const ui::DataTransferEndpoint> data_transfer_endpoint,
      base::RepeatingCallback<BrowserContext*()> browser_context_fetcher);

  // Endpoint for a Chrome tab that is still alive.
  static ClipboardEndpoint ForFrame(
      base::optional_ref<const ui::DataTransferEndpoint> data_transfer_endpoint,
      base::RepeatingCallback<BrowserContext*()> browser_context_fetcher,
      RenderFrameHost& rfh);

  // Endpoint for a service worker. Like ForUnloadedTab(), but marks the
  // endpoint so policy checks that would otherwise be skipped for lack of a
  // tab can still run.
  static ClipboardEndpoint ForServiceWorker(
      base::optional_ref<const ui::DataTransferEndpoint> data_transfer_endpoint,
      base::RepeatingCallback<BrowserContext*()> browser_context_fetcher);

  ClipboardEndpoint(const ClipboardEndpoint&);
  ClipboardEndpoint& operator=(const ClipboardEndpoint&);

  ~ClipboardEndpoint();

  // `ui::DataTransferEndpoint` representation of the endpoint. This is empty in
  // some cases like copying from Chrome's omnibox, or copying from outside the
  // browser on non-CrOS platforms.
  const std::optional<ui::DataTransferEndpoint>& data_transfer_endpoint()
      const {
    return data_transfer_endpoint_;
  }

  // BrowserContext of a clipboard source/destination when it corresponds to a
  // browser tab. This can be null if the endpoint is not a Chrome tab, or if
  // the BrowserContext is gone when the object represents a clipboard source.
  BrowserContext* browser_context() const;

  // WebContents of a clipboard source/destination when it corresponds to a
  // browser tab. This can be null if the endpoint is not a Chrome tab, or if
  // the tab has been closed.
  WebContents* web_contents() const;

  // RenderFrameHost that initiated the clipboard interaction when it
  // corresponds to a browser tab. This can be null if the endpoint is not a
  // Chrome tab, or if the frame has since been destroyed.
  RenderFrameHost* render_frame_host() const;

  // True when this endpoint is a service worker, which never has a tab.
  bool is_service_worker() const { return is_service_worker_; }

 private:
  // The only constructor. Every caller goes through one of the ForXxx()
  // factories above and so has to say which kind of endpoint it means, and
  // cannot pick the service worker flag's value itself. `rfh` is null for
  // everything that has no live tab.
  ClipboardEndpoint(
      base::optional_ref<const ui::DataTransferEndpoint> data_transfer_endpoint,
      base::RepeatingCallback<BrowserContext*()> browser_context_fetcher,
      RenderFrameHost* rfh,
      bool is_service_worker);

  // The `ui::DataTransferEndpoint` corresponding to the clipboard interaction.
  // An empty value represents a copy from Chrome's omnibox, a copy from a
  // different desktop application (outside of CrOS), etc.
  std::optional<ui::DataTransferEndpoint> data_transfer_endpoint_;

  bool is_service_worker_ = false;

  // Fetcher method to provide a `BrowserContext` if the endpoint has one. This
  // is done so code that instantiates this class can bind a function with
  // proper lifetime management instead of storing a raw_ptr<BrowserContext>
  // that might eventually be dangling.
  base::RepeatingCallback<BrowserContext*()> browser_context_fetcher_;

  // null if the endpoint has no associated WebContents, or if it's been closed.
  base::WeakPtr<WebContents> web_contents_;

  // ID of the RenderFrameHost that initiated the clipboard interaction.
  // Defaults to an invalid ID when the endpoint has no associated frame.
  GlobalRenderFrameHostId render_frame_host_id_;
};

// Chromium-only type to associate clipboard data with the RFH and
// BrowserContext it originated from. This should only be used internally by the
// browser process to retrieve the source RFH or BrowserContext; renderers must
// never have access to the serialized tokens.
CONTENT_EXPORT const ui::ClipboardFormatType& SourceRFHTokenType();

// Parsed tokens from a `SourceRFHTokenType()` clipboard payload.
struct SourceClipboardTokenData {
  std::optional<GlobalRenderFrameHostToken> rfh_token;
  std::optional<base::UnguessableToken> browser_context_token;
};

// Reads the source RFH and BrowserContext tokens from a `SourceRFHTokenType()`
// clipboard payload.
SourceClipboardTokenData ReadSourceClipboardTokenData(std::string_view data);

// Returns a representation of the last source `ClipboardEndpoint`. If there is
// an RFH token in the clipboard, this matches the last clipboard write: an
// endpoint for that RFH while it exists, or
// `ClipboardEndpoint::ForUnloadedTab()` if the RFH is gone but its
// `BrowserContext` still exists and `clipboard_buffer` is the copy/paste
// buffer. Otherwise, this is an endpoint built from `Clipboard::GetSource()`
// called with `clipboard_buffer`.
//
// //content maintains additional metadata on top of what the //ui layer already
// tracks about clipboard data's source, e.g. the WebContents that provided the
// data. This function allows retrieving both the //ui metadata and the
// //content metadata in a single call.
CONTENT_EXPORT void GetSourceClipboardEndpoint(
    const ui::DataTransferEndpoint* data_dst,
    ui::ClipboardBuffer clipboard_buffer,
    base::OnceCallback<void(ClipboardEndpoint)> callback);

// Adds source-tracking metadata to `clipboard_writer` to mark its data as
// originating from `rfh`. This also writes the unique token of the
// `BrowserContext` of `rfh`, so that `GetSourceClipboardEndpoint()` can still
// attribute the data to it once `rfh` is gone.
CONTENT_EXPORT void AddSourceDataToClipboardWriter(
    ui::ScopedClipboardWriter& clipboard_writer,
    content::RenderFrameHost& rfh);

// Creates a `ui::DataTransferEndpoint` representing the last committed URL.
CONTENT_EXPORT std::optional<ui::DataTransferEndpoint> CreateDataEndpoint(
    content::RenderFrameHost& rfh);

// Creates a `content::ClipboardEndpoint` representing the last committed URL.
CONTENT_EXPORT ClipboardEndpoint
CreateClipboardEndpoint(content::RenderFrameHost& rfh);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_CLIPBOARD_TYPES_H_
