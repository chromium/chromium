// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/pending_file_chooser.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"

namespace content::protocol {

PendingFileChooser::PendingFileChooser(std::string request_id,
                                       RenderFrameHost& render_frame_host,
                                       ui::SelectFileDialog::Type type,
                                       FileChooserCallback callback)
    : WebContentsObserver(WebContents::FromRenderFrameHost(&render_frame_host)),
      request_id_(std::move(request_id)),
      rfh_id_(render_frame_host.GetGlobalId()),
      type_(type),
      callback_(std::move(callback)) {}

PendingFileChooser::~PendingFileChooser() {
  Cancel();
}

PendingFileChooser::FileChooserCallback PendingFileChooser::TakeCallback() {
  Observe(nullptr);
  weak_factory_.InvalidateWeakPtrs();
  return std::move(callback_);
}

base::OnceClosure PendingFileChooser::GetCancelClosure() {
  return base::BindOnce(&PendingFileChooser::CancelAndKeepAlive,
                        weak_factory_.GetWeakPtr());
}

void PendingFileChooser::RenderFrameDeleted(
    RenderFrameHost* render_frame_host) {
  if (render_frame_host->GetGlobalId() == rfh_id_) {
    CancelAndKeepAlive();
  }
}

void PendingFileChooser::RenderFrameHostStateChanged(
    RenderFrameHost* render_frame_host,
    RenderFrameHost::LifecycleState old_state,
    RenderFrameHost::LifecycleState new_state) {
  if (render_frame_host->GetGlobalId() == rfh_id_ &&
      new_state != RenderFrameHost::LifecycleState::kActive) {
    CancelAndKeepAlive();
  }
}

void PendingFileChooser::RenderFrameHostChanged(RenderFrameHost* old_host,
                                                RenderFrameHost* new_host) {
  if (old_host && old_host->GetGlobalId() == rfh_id_) {
    CancelAndKeepAlive();
  }
}

void PendingFileChooser::DidFinishNavigation(
    NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted() &&
      !navigation_handle->IsSameDocument() &&
      navigation_handle->GetRenderFrameHost()->GetGlobalId() == rfh_id_) {
    CancelAndKeepAlive();
  }
}

void PendingFileChooser::CancelAndKeepAlive() {
  scoped_refptr<PendingFileChooser> self(this);
  Cancel();
}

void PendingFileChooser::Cancel() {
  if (FileChooserCallback callback = TakeCallback()) {
    std::move(callback).Run(std::nullopt);
  }
}

}  // namespace content::protocol
