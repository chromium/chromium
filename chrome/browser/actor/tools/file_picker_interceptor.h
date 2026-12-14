// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_FILE_PICKER_INTERCEPTOR_H_
#define CHROME_BROWSER_ACTOR_TOOLS_FILE_PICKER_INTERCEPTOR_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "storage/browser/file_system/in_memory_file_registry.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"

namespace actor_login {
class ActionSequenceDelegate;
}  // namespace actor_login

namespace base {
class FilePath;
}  // namespace base

namespace content {
class FileSelectListener;
class NavigationHandle;
class Page;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace actor {

class AggregatedJournal;

// Holds the files an actor task has staged for upload to a page, and answers
// the page's file chooser request with them instead of letting the native file
// picker be shown.
//
// The interceptor is installed for the frame holding the target file input by
// FileUploadTool, just before the input is clicked.
// `FileSelectHelper::RunFileChooser()` consults it via
// `MaybeInterceptFileChooser()`; if the request is handled here, no file picker
// dialog is ever created. Only requests from the target frame's document are
// answered, so other frames in the tab, e.g. cross-origin subframes, never get
// the staged files.
//
// The staged files live entirely in browser process memory (see
// storage::InMemoryFileRegistry); nothing is ever written to disk, so there is
// no temporary file to leak if the browser exits unexpectedly.
//
// The staging is discarded if another upload replaces it, the staging timeout
// fires, or the page is navigated away from before a file chooser request
// arrives. Once a request is answered, the interceptor removes itself, and the
// files it handed out are kept for as long as the requesting document exists:
// the renderer reads their contents lazily, e.g. when the form is finally
// submitted, and nothing can read them once the document is gone.
class FilePickerInterceptor
    : public content::WebContentsUserData<FilePickerInterceptor>,
      public content::WebContentsObserver {
 public:
  using StagedFile = storage::InMemoryFileRegistry::ScopedFile;
  using DeferredCompletionCallback =
      base::OnceCallback<void(std::optional<mojom::ActionResultCode>)>;
  using BeginDeferredCompletionCallback =
      base::RepeatingCallback<DeferredCompletionCallback()>;

  FilePickerInterceptor(const FilePickerInterceptor&) = delete;
  FilePickerInterceptor& operator=(const FilePickerInterceptor&) = delete;
  ~FilePickerInterceptor() override;

  // Stages `files` for the current document of `target_frame`, replacing any
  // staging in its tab that has not been used yet. If no file chooser request
  // arrives within `timeout`, if `sequence_delegate` reports sequence failure,
  // or before the target document navigates or is destroyed, the staging is
  // discarded. If `journal` is non-null, `HandleFileChooser()` logs its
  // outcome to `journal` under `task_id`; a null `journal` skips logging.
  // If `begin_deferred_completion` is non-null, it is invoked when enterprise
  // content analysis defers completion of an intercepted file chooser request.
  static void Install(
      content::RenderFrameHost& target_frame,
      std::vector<StagedFile> files,
      base::TimeDelta timeout,
      base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate =
          nullptr,
      TaskId task_id = TaskId(),
      base::WeakPtr<AggregatedJournal> journal = nullptr,
      BeginDeferredCompletionCallback begin_deferred_completion = {});

  // Discards the staging on `web_contents`, if any. Files that were already
  // handed to a page are not affected.
  static void Remove(content::WebContents& web_contents);

  // Schedules a best-effort background sweep to delete any leftover
  // `chrome_actor_scan_*` temporary directories under `profile_path` from
  // previous browser sessions (e.g. after a crash). Directories created by the
  // current browser process are preserved.
  static void CleanupOrphanedScanDirs(const base::FilePath& profile_path);

  // Returns whether files are staged for `render_frame_host`'s current
  // document.
  bool IsStagedForDocument(content::RenderFrameHost& render_frame_host) const;

  // Fulfills a file chooser request using the staged files, then removes the
  // interceptor, deleting `this`. Returns false if the request cannot be
  // handled, e.g. because it does not come from the target document, in which
  // case `listener` is left untouched and the staging stays in place.
  bool HandleFileChooser(content::RenderFrameHost& render_frame_host,
                         scoped_refptr<content::FileSelectListener>& listener,
                         const blink::mojom::FileChooserParams& params);

 private:
  friend class content::WebContentsUserData<FilePickerInterceptor>;

  struct MaterializedScanFiles;
  struct PendingContentScan;

  FilePickerInterceptor(
      content::WebContents* web_contents,
      content::WeakDocumentPtr target_document,
      std::vector<StagedFile> files,
      base::TimeDelta timeout,
      base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate,
      TaskId task_id,
      base::WeakPtr<AggregatedJournal> journal,
      BeginDeferredCompletionCallback begin_deferred_completion);

  void OnStagingTimeout();
  void OnActionSequenceEnded(bool success);
  bool MaybeStartEnterpriseContentScan(
      content::RenderFrameHost& render_frame_host,
      scoped_refptr<content::FileSelectListener>& listener,
      const blink::mojom::FileChooserParams& params,
      std::vector<blink::mojom::FileChooserFileInfoPtr>& chooser_files,
      std::vector<StagedFile>& handed_out_files);
  void OnScanFilesMaterialized(
      std::unique_ptr<MaterializedScanFiles> materialized);
  void CompletePendingScan(std::vector<bool> paths_results);
  void FailPendingScan(mojom::ActionResultCode reason);

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;

  // The only document whose file chooser requests are answered.
  const content::WeakDocumentPtr target_document_;
  std::vector<StagedFile> files_;
  base::OneShotTimer staging_timer_;
  base::CallbackListSubscription sequence_ended_subscription_;
  const TaskId task_id_;
  const base::WeakPtr<AggregatedJournal> journal_;
  BeginDeferredCompletionCallback begin_deferred_completion_;
  std::unique_ptr<PendingContentScan> pending_scan_;

  base::WeakPtrFactory<FilePickerInterceptor> weak_ptr_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// Returns true if the file chooser request from `render_frame_host` was
// handled for an actor task, in which case no file picker must be shown:
// either the task staged files for the document and the request was answered
// with them, or `kGlicActorBlockFilePicker` is enabled and the task controls
// the tab, in which case the request is canceled and the action being invoked
// is failed with `kFilePickerBlocked`. `listener` is only consumed when this
// returns true.
bool MaybeInterceptFileChooser(
    content::RenderFrameHost& render_frame_host,
    scoped_refptr<content::FileSelectListener>& listener,
    const blink::mojom::FileChooserParams& params);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_FILE_PICKER_INTERCEPTOR_H_
