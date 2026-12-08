// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PENDING_FILE_CHOOSER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PENDING_FILE_CHOOSER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/shell_dialogs/select_file_dialog.h"

namespace base {
class FilePath;
}

namespace content {
class NavigationHandle;
}  // namespace content

namespace content::protocol {

// Tracks a file chooser dialog intercepted by DevTools in the browser process.
// Cancels the chooser callback automatically if the originating frame leaves
// `kActive`, navigates cross-document, is swapped/deleted, or if all references
// to this object are dropped before DevTools responds.
class CONTENT_EXPORT PendingFileChooser
    : public base::RefCounted<PendingFileChooser>,
      public WebContentsObserver {
 public:
  using FileChooserCallback =
      base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>;

  PendingFileChooser(std::string request_id,
                     RenderFrameHost& render_frame_host,
                     ui::SelectFileDialog::Type type,
                     FileChooserCallback callback);

  PendingFileChooser(const PendingFileChooser&) = delete;
  PendingFileChooser& operator=(const PendingFileChooser&) = delete;

  const std::string& request_id() const { return request_id_; }
  ui::SelectFileDialog::Type type() const { return type_; }
  bool is_pending() const { return !callback_.is_null(); }

  // Transfers ownership of the underlying callback and stops observing the
  // WebContents so subsequent lifecycle events or destruction become no-ops.
  FileChooserCallback TakeCallback();

  // Returns a closure that cancels this pending chooser when run (a no-op if
  // already resolved or canceled).
  base::OnceClosure GetCancelClosure();

  // WebContentsObserver:
  void RenderFrameDeleted(RenderFrameHost* render_frame_host) override;
  void RenderFrameHostStateChanged(
      RenderFrameHost* render_frame_host,
      RenderFrameHost::LifecycleState old_state,
      RenderFrameHost::LifecycleState new_state) override;
  void RenderFrameHostChanged(RenderFrameHost* old_host,
                              RenderFrameHost* new_host) override;
  void DidFinishNavigation(NavigationHandle* navigation_handle) override;

 private:
  friend class base::RefCounted<PendingFileChooser>;

  ~PendingFileChooser() override;

  void CancelAndKeepAlive();
  void Cancel();

  const std::string request_id_;
  const GlobalRenderFrameHostId rfh_id_;
  const ui::SelectFileDialog::Type type_;
  FileChooserCallback callback_;
  base::WeakPtrFactory<PendingFileChooser> weak_factory_{this};
};

}  // namespace content::protocol

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PENDING_FILE_CHOOSER_H_
