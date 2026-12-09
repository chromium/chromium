// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/file_picker_interceptor.h"

#include <string_view>
#include <utility>

#include "base/containers/extend.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/strings/escape.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/execution_engine.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/common/file_system/file_system_types.h"
#include "storage/common/file_system/file_system_util.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

using ::blink::mojom::FileChooserFileInfo;
using ::blink::mojom::FileChooserFileInfoPtr;
using ::blink::mojom::FileChooserParams;

// Builds the `filesystem:` URL that names `file` for `origin`. The isolated
// file system id is origin independent, so the URL can be built lazily, once
// the frame requesting the chooser is known.
//
// The registered name is a file name, not a URL fragment, so it is escaped:
// otherwise characters such as '#', '?' and '%' would end the path or be
// decoded as escapes. Both the file system backend and Blink (for File.name)
// unescape the last path component, so the original name is preserved.
GURL BuildFileSystemURL(const url::Origin& origin,
                        const FilePickerInterceptor::StagedFile& file) {
  return GURL(storage::GetIsolatedFileSystemRootURIString(
                  origin.GetURL(), file.filesystem_id(), std::string())
                  .append(base::EscapePath(file.register_name())));
}

// Whether `url` cracks back to `file`'s isolated file system.
//
// FileChooserImpl grants the renderer read access to whatever file system the
// URL cracks to, and does not handle URLs that fail to crack: it passes the
// resulting empty id on to IsolatedContext, which crashes. Only URLs that are
// known to name `file` may therefore be handed out.
bool ResolvesToStagedFile(storage::FileSystemContext& context,
                          const GURL& url,
                          const FilePickerInterceptor::StagedFile& file) {
  const storage::FileSystemURL cracked =
      context.CrackURLInFirstPartyContext(url);
  return cracked.is_valid() &&
         cracked.type() == storage::kFileSystemTypeInMemory &&
         cracked.mount_filesystem_id() == file.filesystem_id();
}

// Keeps the files handed to a document readable for as long as the document
// exists. Files from several uploads to the same document, e.g. for different
// inputs of one form, are all kept.
class HandedOutFiles : public content::DocumentUserData<HandedOutFiles> {
 public:
  void Add(std::vector<FilePickerInterceptor::StagedFile> files) {
    base::Extend(files_, std::move(files));
  }

 private:
  explicit HandedOutFiles(content::RenderFrameHost* render_frame_host)
      : DocumentUserData(render_frame_host) {}

  friend DocumentUserData;
  DOCUMENT_USER_DATA_KEY_DECL();

  std::vector<FilePickerInterceptor::StagedFile> files_;
};

DOCUMENT_USER_DATA_KEY_IMPL(HandedOutFiles);

// If `kGlicActorBlockFilePicker` is enabled and an actor task controls
// `web_contents`, cancels the file chooser request instead of letting the
// native file picker be shown, fails the action being invoked with
// `kFilePickerBlocked`, and returns true. The native picker cannot be operated
// by the actor, and would otherwise block the task until the user dismisses it.
// `listener` is only consumed when this returns true.
bool MaybeBlockFileChooser(content::WebContents& web_contents,
                           scoped_refptr<content::FileSelectListener>& listener,
                           const FileChooserParams& params) {
  if (!base::FeatureList::IsEnabled(kGlicActorBlockFilePicker)) {
    return false;
  }

  // Resolve to the outermost WebContents so non-MPArch embedded guest views
  // inside an actor-controlled tab are also matched against the acting task.
  content::WebContents* outermost_web_contents =
      web_contents.GetOutermostWebContents();
  if (!outermost_web_contents) {
    return false;
  }

  ActorKeyedService* actor_service =
      ActorKeyedService::Get(outermost_web_contents->GetBrowserContext());
  if (!actor_service) {
    return false;
  }

  // Only choosers opened while the actor controls the tab are suppressed. Once
  // the user has taken over, e.g. the task is paused, the page's file chooser
  // works as usual.
  const ActorTask* task =
      actor_service->GetActingActorTaskForWebContents(outermost_web_contents);
  if (!task) {
    return false;
  }

  actor_service->GetJournal().Log(
      outermost_web_contents->GetLastCommittedURL(), task->id(),
      "FilePickerBlocked",
      JournalDetailsBuilder().Add("mode", params.mode).Build());

  // Settle the request as if the user dismissed the picker, so the page sees a
  // `cancel` event rather than a chooser that never resolves.
  listener->FileSelectionCanceled();
  listener.reset();

  // Fail the action that opened the chooser, e.g. a click on an
  // `<input type=file>`, so the model learns that it needs the file upload tool
  // instead. This is a no-op if no tool is being invoked, e.g. the chooser was
  // opened by a script between actions; the chooser is suppressed regardless.
  // Note: `FileChooser::OpenFileChooser` arrives on an unassociated Mojo pipe
  // while tool completion uses `chrome_render_frame_`. Under deferred
  // observation in a multi-action bundle (`kActorStabilizeOncePerBundle`), the
  // engine may already have left `State::kToolInvoke` for the triggering click
  // when this arrives; the chooser is still suppressed in all cases.
  task->GetExecutionEngine().FailCurrentTool(
      mojom::ActionResultCode::kFilePickerBlocked);
  return true;
}

}  // namespace

FilePickerInterceptor::FilePickerInterceptor(
    content::WebContents* web_contents,
    content::WeakDocumentPtr target_document,
    std::vector<StagedFile> files,
    base::TimeDelta timeout,
    base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate,
    TaskId task_id,
    base::WeakPtr<AggregatedJournal> journal)
    : content::WebContentsUserData<FilePickerInterceptor>(*web_contents),
      content::WebContentsObserver(web_contents),
      target_document_(std::move(target_document)),
      files_(std::move(files)),
      task_id_(task_id),
      journal_(std::move(journal)) {
  // `base::Unretained(this)` is safe because both `staging_timer_` and
  // `sequence_ended_subscription_` are owned by `this` and cancel callbacks on
  // destruction.
  staging_timer_.Start(FROM_HERE, timeout,
                       base::BindOnce(&FilePickerInterceptor::OnStagingTimeout,
                                      base::Unretained(this)));
  if (sequence_delegate) {
    sequence_ended_subscription_ =
        sequence_delegate->RegisterActionSequenceEnded(
            base::BindOnce(&FilePickerInterceptor::OnActionSequenceEnded,
                           base::Unretained(this)));
  }
}

FilePickerInterceptor::~FilePickerInterceptor() = default;

// static
void FilePickerInterceptor::Install(
    content::RenderFrameHost& target_frame,
    std::vector<StagedFile> files,
    base::TimeDelta timeout,
    base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate,
    TaskId task_id,
    base::WeakPtr<AggregatedJournal> journal) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&target_frame);
  // Only one staging can be active at a time; drop any previous one.
  Remove(*web_contents);
  web_contents->SetUserData(
      UserDataKey(),
      base::WrapUnique(new FilePickerInterceptor(
          web_contents, target_frame.GetWeakDocumentPtr(), std::move(files),
          timeout, std::move(sequence_delegate), task_id, std::move(journal))));
}

// static
void FilePickerInterceptor::Remove(content::WebContents& web_contents) {
  web_contents.RemoveUserData(UserDataKey());
}

bool FilePickerInterceptor::IsStagedForDocument(
    content::RenderFrameHost& render_frame_host) const {
  return target_document_.AsRenderFrameHostIfValid() == &render_frame_host;
}

bool FilePickerInterceptor::HandleFileChooser(
    content::RenderFrameHost& render_frame_host,
    scoped_refptr<content::FileSelectListener>& listener,
    const FileChooserParams& params) {
  auto log_result = [&](bool handled, std::string_view reason,
                        JournalDetailsBuilder details = {}) {
    if (!journal_) {
      return;
    }
    // Log the tab's URL rather than `render_frame_host.GetLastCommittedURL()`
    // so an unrelated cross-origin subframe triggering
    // `target_document_mismatch` does not record its URL into the journal.
    journal_->Log(GetWebContents().GetLastCommittedURL(), task_id_,
                  "FilePickerInterceptor::HandleFileChooser",
                  std::move(details)
                      .Add("handled", handled)
                      .Add("reason", reason)
                      .Build());
  };

  // The files were staged for one document only. Any other document in the
  // tab, e.g. a cross-origin subframe, must not receive them.
  if (target_document_.AsRenderFrameHostIfValid() != &render_frame_host) {
    log_result(false, "target_document_mismatch");
    return false;
  }

  if (files_.empty()) {
    log_result(false, "no_staged_files");
    return false;
  }

  // Only plain file open requests are answered with staged files; save dialogs
  // and directory uploads are declined here.
  if (params.mode != FileChooserParams::Mode::kOpen &&
      params.mode != FileChooserParams::Mode::kOpenMultiple) {
    log_result(false, "unsupported_mode",
               JournalDetailsBuilder().Add("mode", params.mode));
    return false;
  }

  // Staged files exist only in memory and therefore have no native path, so
  // requests that need one (e.g. `<input type=file webkitdirectory>`) cannot
  // be answered here.
  if (params.need_local_path) {
    log_result(false, "need_local_path");
    return false;
  }

  const url::Origin origin = render_frame_host.GetLastCommittedOrigin();
  storage::FileSystemContext* file_system_context =
      render_frame_host.GetStoragePartition()->GetFileSystemContext();
  std::vector<FileChooserFileInfoPtr> chooser_files;
  std::vector<StagedFile> handed_out_files;
  for (StagedFile& file : files_) {
    GURL url = BuildFileSystemURL(origin, file);
    if (!url.is_valid() ||
        !ResolvesToStagedFile(*file_system_context, url, file)) {
      continue;
    }
    chooser_files.push_back(FileChooserFileInfo::NewFileSystem(
        blink::mojom::FileSystemFileInfo::New(
            std::move(url), file.modification_time(), file.length())));
    handed_out_files.push_back(std::move(file));

    if (params.mode == FileChooserParams::Mode::kOpen) {
      // The input only accepts a single file.
      break;
    }
  }

  if (chooser_files.empty()) {
    log_result(false, "no_valid_file_urls",
               JournalDetailsBuilder().Add("staged_file_count", files_.size()));
    return false;
  }

  const size_t handed_out_count = chooser_files.size();
  // The renderer reads the files lazily, e.g. when the form is submitted, so
  // they must stay alive for as long as the document they are handed to.
  HandedOutFiles::GetOrCreateForCurrentDocument(&render_frame_host)
      ->Add(std::move(handed_out_files));
  listener->FileSelected(std::move(chooser_files), base::FilePath(),
                         params.mode);
  listener.reset();

  log_result(true, "handled",
             JournalDetailsBuilder()
                 .Add("mode", params.mode)
                 .Add("file_count", handed_out_count));

  // The staging is used up. Staged files that were not handed out are
  // discarded; `this` is deleted.
  Remove(GetWebContents());
  return true;
}

void FilePickerInterceptor::OnStagingTimeout() {
  // The page never opened a file chooser. Discard the staged files; `this` is
  // deleted.
  Remove(GetWebContents());
}

void FilePickerInterceptor::OnActionSequenceEnded(bool success) {
  // If the follow-up click action or enclosing sequence failed or was canceled,
  // discard staged files immediately rather than leaving them armed until
  // timeout.
  if (!success) {
    Remove(GetWebContents());
    return;
  }
  // Even on sequence success, cap the remaining lifetime to a brief grace
  // window for any in-flight `OpenFileChooser` IPC from the click so staged
  // credentialed files are not left armed if the click did not open a chooser.
  constexpr base::TimeDelta kPostSuccessGracePeriod = base::Milliseconds(500);
  if (staging_timer_.IsRunning() &&
      staging_timer_.desired_run_time() - base::TimeTicks::Now() >
          kPostSuccessGracePeriod) {
    staging_timer_.Start(
        FROM_HERE, kPostSuccessGracePeriod,
        base::BindOnce(&FilePickerInterceptor::OnStagingTimeout,
                       base::Unretained(this)));
  }
}

void FilePickerInterceptor::PrimaryPageChanged(content::Page& page) {
  // The page was navigated away from before it opened a file chooser. Discard
  // the staged files so that they are not handed to the new page; `this` is
  // deleted.
  Remove(GetWebContents());
}

void FilePickerInterceptor::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted() &&
      !target_document_.AsRenderFrameHostIfValid()) {
    Remove(GetWebContents());
  }
}

void FilePickerInterceptor::RenderFrameHostChanged(
    content::RenderFrameHost* old_host,
    content::RenderFrameHost* new_host) {
  content::RenderFrameHost* target_rfh =
      target_document_.AsRenderFrameHostIfValid();
  if (!target_rfh) {
    Remove(GetWebContents());
    return;
  }
  for (content::RenderFrameHost* host = target_rfh; host;
       host = host->GetParentOrOuterDocument()) {
    if (host == old_host) {
      Remove(GetWebContents());
      return;
    }
  }
}

void FilePickerInterceptor::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  content::RenderFrameHost* target_rfh =
      target_document_.AsRenderFrameHostIfValid();
  if (!target_rfh || target_rfh == render_frame_host) {
    Remove(GetWebContents());
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(FilePickerInterceptor);

bool MaybeInterceptFileChooser(
    content::RenderFrameHost& render_frame_host,
    scoped_refptr<content::FileSelectListener>& listener,
    const FileChooserParams& params) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host);
  if (!web_contents) {
    return false;
  }

  if (base::FeatureList::IsEnabled(kGlicActorFileUploadTool)) {
    if (FilePickerInterceptor* interceptor =
            FilePickerInterceptor::FromWebContents(web_contents);
        interceptor &&
        interceptor->HandleFileChooser(render_frame_host, listener, params)) {
      return true;
    }
  }

  return MaybeBlockFileChooser(*web_contents, listener, params);
}

}  // namespace actor
