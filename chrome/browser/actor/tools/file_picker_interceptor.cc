// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/file_picker_interceptor.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/filename_util.h"
#include "net/base/mime_sniffer.h"
#include "net/base/mime_util.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/common/file_system/file_system_types.h"
#include "storage/common/file_system/file_system_util.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/obfuscation/core/download_obfuscator.h"
#include "components/enterprise/obfuscation/core/utils.h"
#include "crypto/hash.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/enterprise/connectors/core/features.h"
#endif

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

constexpr base::FilePath::CharType kActorScanTempDirBasePrefix[] =
    FILE_PATH_LITERAL("chrome_actor_scan_");

// Returns a per-process prefix `chrome_actor_scan_<token>_` so startup orphan
// cleanup only deletes leftover directories from prior browser sessions.
const base::FilePath::StringType& GetCurrentProcessActorScanTempDirPrefix() {
  static const base::NoDestructor<base::FilePath::StringType> kPrefix([]() {
    std::string token = base::UnguessableToken::Create().ToString();
    base::FilePath::StringType prefix(kActorScanTempDirBasePrefix);
    prefix.append(base::FilePath::FromASCII(token).value());
    prefix.append(FILE_PATH_LITERAL("_"));
    return prefix;
  }());
  return *kPrefix;
}

void DeleteOrphanedScanDirsOnBackgroundThread(
    base::FilePath profile_path,
    base::FilePath::StringType current_process_prefix) {
  base::FileEnumerator enumerator(
      profile_path, /*recursive=*/false, base::FileEnumerator::DIRECTORIES,
      base::FilePath::StringType(kActorScanTempDirBasePrefix) +
          FILE_PATH_LITERAL("*"));
  for (base::FilePath dir = enumerator.Next(); !dir.empty();
       dir = enumerator.Next()) {
    const base::FilePath::StringType name = dir.BaseName().value();
    if (base::StartsWith(name, current_process_prefix)) {
      continue;
    }
    base::DeletePathRecursively(dir);
  }
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
bool IsFileAttachedScanningEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank);
#else
  return true;
#endif
}

struct ScanFileInput {
  std::string register_name;
  scoped_refptr<storage::InMemoryFileRegistry::File> file;
};

void DeleteScanTempDirAsync(base::FilePath temp_dir) {
  if (temp_dir.empty()) {
    return;
  }
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(base::IgnoreResult(&base::DeletePathRecursively),
                     std::move(temp_dir)));
}

// Detects the MIME type from in-memory plaintext `contents` and `path`,
// matching `FileAnalysisRequestBase::GetFileMimeType()` so obfuscated temp
// files still report accurate plaintext MIME metadata.
std::string DetectInMemoryMimeType(const base::FilePath& path,
                                   std::string_view contents) {
  std::string sniffed_mime_type;
  constexpr size_t kMaxSniffBytes = 5120;
  bool sniff_found = net::SniffMimeTypeFromLocalData(
      contents.substr(0, std::min(contents.size(), kMaxSniffBytes)),
      &sniffed_mime_type);
  if (sniff_found && !sniffed_mime_type.empty() &&
      sniffed_mime_type != "text/*" &&
      sniffed_mime_type != "application/octet-stream") {
    return sniffed_mime_type;
  }

  base::FilePath::StringType ext = path.FinalExtension();
  if (ext.empty()) {
    return sniffed_mime_type;
  }
  if (ext[0] == FILE_PATH_LITERAL('.')) {
    ext = ext.substr(1);
  }
  std::string ext_mime_type;
  if (net::GetMimeTypeFromExtension(ext, &ext_mime_type) &&
      !ext_mime_type.empty()) {
    return ext_mime_type;
  }
  return sniffed_mime_type;
}

// Writes `contents` encrypted with `DownloadObfuscator` and returns the
// uppercase hex SHA-256 digest of the plaintext contents, or `std::nullopt` on
// failure.
std::optional<std::string> WriteObfuscatedFile(
    const base::FilePath& file_path,
    base::span<const uint8_t> contents) {
  base::File file(file_path,
                  base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    return std::nullopt;
  }
  enterprise_obfuscation::DownloadObfuscator obfuscator;
  constexpr size_t kPlaintextChunkSize = enterprise_obfuscation::kMaxChunkSize -
                                         enterprise_obfuscation::kAuthTagSize;
  size_t offset = 0;
  do {
    const size_t chunk_len =
        std::min(kPlaintextChunkSize, contents.size() - offset);
    const bool is_last = (offset + chunk_len == contents.size());
    base::expected<std::vector<uint8_t>, enterprise_obfuscation::Error>
        encrypted = obfuscator.ObfuscateChunk(
            contents.subspan(offset, chunk_len), is_last);
    if (!encrypted.has_value() || !file.WriteAtCurrentPosAndCheck(*encrypted)) {
      return std::nullopt;
    }
    offset += chunk_len;
  } while (offset < contents.size());

  std::optional<crypto::hash::Hasher> hasher = obfuscator.GetUnobfuscatedHash();
  if (!hasher.has_value()) {
    return std::nullopt;
  }
  std::array<uint8_t, crypto::hash::kSha256Size> digest;
  hasher->Finish(digest);
  return base::HexEncode(digest);
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

}  // namespace

struct FilePickerInterceptor::MaterializedScanFiles {
  MaterializedScanFiles() = default;
  ~MaterializedScanFiles() = default;

  std::vector<base::FilePath> paths;
  base::ScopedClosureRunner cleanup_temp_dir;
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  base::flat_map<base::FilePath, enterprise_connectors::ObfuscatedFileMetadata>
      obfuscated_files;

  static std::unique_ptr<MaterializedScanFiles> Create(
      base::FilePath parent_dir,
      std::vector<ScanFileInput> scan_inputs,
      bool obfuscate) {
    auto out = std::make_unique<MaterializedScanFiles>();
    base::FilePath temp_dir;
    const base::FilePath::StringType& prefix =
        GetCurrentProcessActorScanTempDirPrefix();
    const bool created =
        !parent_dir.empty()
            ? base::CreateTemporaryDirInDir(parent_dir, prefix, &temp_dir)
            : base::CreateNewTempDirectory(prefix, &temp_dir);
    if (!created) {
      return nullptr;
    }

    base::ScopedClosureRunner cleanup_on_failure(base::BindOnce(
        base::IgnoreResult(&base::DeletePathRecursively), temp_dir));

    out->paths.reserve(scan_inputs.size());
    for (size_t i = 0; i < scan_inputs.size(); ++i) {
      base::FilePath subdir = temp_dir.AppendASCII(base::NumberToString(i));
      if (!base::CreateDirectory(subdir)) {
        return nullptr;
      }
      base::FilePath safe_name = net::GenerateFileName(
          GURL(), std::string(), std::string(), scan_inputs[i].register_name,
          std::string(), "upload");
      base::FilePath file_path = subdir.Append(safe_name.BaseName());
      if (obfuscate) {
        std::optional<std::string> sha256 = WriteObfuscatedFile(
            file_path, base::as_byte_span(scan_inputs[i].file->contents()));
        if (!sha256.has_value()) {
          return nullptr;
        }
        out->obfuscated_files.emplace(
            file_path, enterprise_connectors::ObfuscatedFileMetadata{
                           DetectInMemoryMimeType(
                               file_path, scan_inputs[i].file->contents()),
                           std::move(*sha256)});
      } else if (!base::WriteFile(file_path, scan_inputs[i].file->contents())) {
        return nullptr;
      }
      out->paths.push_back(std::move(file_path));
    }

    cleanup_on_failure.ReplaceClosure(base::DoNothing());
    out->cleanup_temp_dir = base::ScopedClosureRunner(
        base::BindOnce(&DeleteScanTempDirAsync, std::move(temp_dir)));
    return out;
  }
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
};

struct FilePickerInterceptor::PendingContentScan {
  PendingContentScan() = default;
  ~PendingContentScan() = default;

  scoped_refptr<content::FileSelectListener> listener;
  FileChooserParams::Mode mode = FileChooserParams::Mode::kOpen;
  std::vector<FileChooserFileInfoPtr> chooser_files;
  std::vector<StagedFile> staged_files;
  DeferredCompletionCallback completion_callback;
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  enterprise_connectors::ContentAnalysisDelegate::Data data;
#endif
};

FilePickerInterceptor::FilePickerInterceptor(
    content::WebContents* web_contents,
    content::WeakDocumentPtr target_document,
    std::vector<StagedFile> files,
    base::TimeDelta timeout,
    base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate,
    TaskId task_id,
    base::WeakPtr<AggregatedJournal> journal,
    BeginDeferredCompletionCallback begin_deferred_completion)
    : content::WebContentsUserData<FilePickerInterceptor>(*web_contents),
      content::WebContentsObserver(web_contents),
      target_document_(std::move(target_document)),
      files_(std::move(files)),
      task_id_(task_id),
      journal_(std::move(journal)),
      begin_deferred_completion_(std::move(begin_deferred_completion)) {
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

FilePickerInterceptor::~FilePickerInterceptor() {
  if (pending_scan_ && pending_scan_->listener) {
    pending_scan_->listener->FileSelectionCanceled();
    pending_scan_->listener.reset();
  }
}

// static
void FilePickerInterceptor::Install(
    content::RenderFrameHost& target_frame,
    std::vector<StagedFile> files,
    base::TimeDelta timeout,
    base::WeakPtr<actor_login::ActionSequenceDelegate> sequence_delegate,
    TaskId task_id,
    base::WeakPtr<AggregatedJournal> journal,
    BeginDeferredCompletionCallback begin_deferred_completion) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&target_frame);
  // Only one staging can be active at a time; drop any previous one.
  Remove(*web_contents);
  web_contents->SetUserData(
      UserDataKey(),
      base::WrapUnique(new FilePickerInterceptor(
          web_contents, target_frame.GetWeakDocumentPtr(), std::move(files),
          timeout, std::move(sequence_delegate), task_id, std::move(journal),
          std::move(begin_deferred_completion))));
}

// static
void FilePickerInterceptor::Remove(content::WebContents& web_contents) {
  web_contents.RemoveUserData(UserDataKey());
}

// static
void FilePickerInterceptor::CleanupOrphanedScanDirs(
    const base::FilePath& profile_path) {
  if (profile_path.empty()) {
    return;
  }
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&DeleteOrphanedScanDirsOnBackgroundThread, profile_path,
                     GetCurrentProcessActorScanTempDirPrefix()));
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

  if (pending_scan_) {
    log_result(false, "scan_in_progress");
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

  if (MaybeStartEnterpriseContentScan(render_frame_host, listener, params,
                                      chooser_files, handed_out_files)) {
    return true;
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

bool FilePickerInterceptor::MaybeStartEnterpriseContentScan(
    content::RenderFrameHost& render_frame_host,
    scoped_refptr<content::FileSelectListener>& listener,
    const FileChooserParams& params,
    std::vector<FileChooserFileInfoPtr>& chooser_files,
    std::vector<StagedFile>& handed_out_files) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  Profile* profile = Profile::FromBrowserContext(
      render_frame_host.GetProcess()->GetBrowserContext());
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  if (!IsFileAttachedScanningEnabled() ||
      !enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          profile, GetWebContents().GetLastCommittedURL(), &data,
          enterprise_connectors::AnalysisConnector::FILE_ATTACHED)) {
    return false;
  }

  data.initiating_frame_id = render_frame_host.GetGlobalId();
  data.reason =
      enterprise_connectors::ContentAnalysisRequest::FILE_PICKER_DIALOG;

  std::vector<ScanFileInput> inputs;
  inputs.reserve(handed_out_files.size());
  for (const auto& staged : handed_out_files) {
    scoped_refptr<storage::InMemoryFileRegistry::File> mem_file =
        storage::InMemoryFileRegistry::GetInstance()->Find(
            staged.filesystem_id());
    if (!mem_file) {
      listener->FileSelectionCanceled();
      listener.reset();
      DeferredCompletionCallback completion_cb =
          begin_deferred_completion_ ? begin_deferred_completion_.Run()
                                     : DeferredCompletionCallback();
      if (journal_) {
        journal_->Log(GetWebContents().GetLastCommittedURL(), task_id_,
                      "FilePickerInterceptor::HandleFileChooser",
                      JournalDetailsBuilder()
                          .Add("handled", true)
                          .Add("reason", "missing_in_memory_file")
                          .Build());
      }
      Remove(GetWebContents());
      if (completion_cb) {
        std::move(completion_cb)
            .Run(
                mojom::ActionResultCode::kActionBlockedByEnterpriseContentScan);
      }
      return true;
    }
    inputs.push_back({staged.register_name(), std::move(mem_file)});
  }

  // Stop the staging timer so an in-flight content scan is not aborted by the
  // click grace period, while keeping `sequence_ended_subscription_` active so
  // task cancellation aborts the scan.
  staging_timer_.Stop();
  files_.clear();

  pending_scan_ = std::make_unique<PendingContentScan>();
  pending_scan_->listener = std::move(listener);
  pending_scan_->mode = params.mode;
  pending_scan_->chooser_files = std::move(chooser_files);
  pending_scan_->staged_files = std::move(handed_out_files);
  pending_scan_->completion_callback = begin_deferred_completion_
                                           ? begin_deferred_completion_.Run()
                                           : DeferredCompletionCallback();
  pending_scan_->data = std::move(data);

  base::FilePath parent_dir = profile ? profile->GetPath() : base::FilePath();
  const bool obfuscate = pending_scan_->data.settings.cloud_or_local_settings
                             .is_cloud_analysis() &&
                         enterprise_obfuscation::IsFileObfuscationEnabled();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&MaterializedScanFiles::Create, std::move(parent_dir),
                     std::move(inputs), obfuscate),
      base::BindOnce(&FilePickerInterceptor::OnScanFilesMaterialized,
                     weak_ptr_factory_.GetWeakPtr()));
  return true;
#else
  return false;
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

void FilePickerInterceptor::OnScanFilesMaterialized(
    std::unique_ptr<MaterializedScanFiles> materialized) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  if (!materialized) {
    FailPendingScan(
        mojom::ActionResultCode::kActionBlockedByEnterpriseContentScan);
    return;
  }
  if (!pending_scan_) {
    return;
  }
  enterprise_connectors::ContentAnalysisDelegate::Data scan_data =
      std::move(pending_scan_->data);
  scan_data.paths = std::move(materialized->paths);
  scan_data.obfuscated_files = std::move(materialized->obfuscated_files);
  scan_data.cleanup_closure = std::move(materialized->cleanup_temp_dir);
  base::WeakPtr<FilePickerInterceptor> self = weak_ptr_factory_.GetWeakPtr();
  enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
      &GetWebContents(), std::move(scan_data),
      mojo::WrapCallbackWithDropHandler(
          base::BindOnce(
              [](base::WeakPtr<FilePickerInterceptor> inner,
                 const enterprise_connectors::ContentAnalysisDelegate::Data&,
                 enterprise_connectors::ContentAnalysisDelegate::Result&
                     result) {
                if (inner) {
                  inner->CompletePendingScan(result.paths_results);
                }
              },
              self),
          base::BindOnce(
              [](base::WeakPtr<FilePickerInterceptor> inner) {
                if (inner) {
                  Remove(inner->GetWebContents());
                }
              },
              self)),
      enterprise_connectors::DeepScanAccessPoint::ACTOR);
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

void FilePickerInterceptor::CompletePendingScan(
    std::vector<bool> paths_results) {
  if (!pending_scan_) {
    return;
  }
  content::RenderFrameHost* target_rfh =
      target_document_.AsRenderFrameHostIfValid();
  if (!target_rfh) {
    Remove(GetWebContents());
    return;
  }

  CHECK_EQ(pending_scan_->chooser_files.size(), paths_results.size(),
           base::NotFatalUntil::M162);
  CHECK_EQ(pending_scan_->staged_files.size(), paths_results.size(),
           base::NotFatalUntil::M162);
  if (pending_scan_->chooser_files.size() != paths_results.size() ||
      pending_scan_->staged_files.size() != paths_results.size()) {
    FailPendingScan(
        mojom::ActionResultCode::kActionBlockedByEnterpriseContentScan);
    return;
  }

  std::vector<FileChooserFileInfoPtr> approved_chooser_files;
  std::vector<StagedFile> approved_staged_files;
  for (size_t i = 0; i < paths_results.size(); ++i) {
    if (paths_results[i]) {
      approved_chooser_files.push_back(
          std::move(pending_scan_->chooser_files[i]));
      approved_staged_files.push_back(
          std::move(pending_scan_->staged_files[i]));
    }
  }

  if (approved_chooser_files.empty()) {
    FailPendingScan(
        mojom::ActionResultCode::kActionBlockedByEnterpriseContentScan);
    return;
  }

  const size_t handed_out_count = approved_chooser_files.size();
  const FileChooserParams::Mode mode = pending_scan_->mode;
  scoped_refptr<content::FileSelectListener> listener =
      std::move(pending_scan_->listener);
  DeferredCompletionCallback completion_cb =
      std::move(pending_scan_->completion_callback);
  pending_scan_.reset();

  HandedOutFiles::GetOrCreateForCurrentDocument(target_rfh)
      ->Add(std::move(approved_staged_files));
  if (listener) {
    listener->FileSelected(std::move(approved_chooser_files), base::FilePath(),
                           mode);
    listener.reset();
  }
  if (journal_) {
    journal_->Log(GetWebContents().GetLastCommittedURL(), task_id_,
                  "FilePickerInterceptor::HandleFileChooser",
                  JournalDetailsBuilder()
                      .Add("handled", true)
                      .Add("reason", "handled")
                      .Add("mode", mode)
                      .Add("file_count", handed_out_count)
                      .Build());
  }

  Remove(GetWebContents());
  if (completion_cb) {
    std::move(completion_cb).Run(std::nullopt);
  }
}

void FilePickerInterceptor::FailPendingScan(mojom::ActionResultCode reason) {
  if (!pending_scan_) {
    return;
  }
  scoped_refptr<content::FileSelectListener> listener =
      std::move(pending_scan_->listener);
  DeferredCompletionCallback completion_cb =
      std::move(pending_scan_->completion_callback);
  pending_scan_.reset();

  if (listener) {
    listener->FileSelectionCanceled();
    listener.reset();
  }
  if (journal_) {
    journal_->Log(GetWebContents().GetLastCommittedURL(), task_id_,
                  "FilePickerInterceptor::HandleFileChooser",
                  JournalDetailsBuilder()
                      .Add("handled", true)
                      .Add("reason", "blocked_by_enterprise_content_scan")
                      .Build());
  }

  Remove(GetWebContents());
  if (completion_cb) {
    std::move(completion_cb).Run(reason);
  }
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
