// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_select_helper.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/threading/hang_watcher.h"
#include "build/build_config.h"
#include "chrome/browser/actor/tools/file_picker_interceptor.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/grit/generated_resources.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "net/base/filename_util.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/shell_dialogs/selected_file_info.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/site_instance.h"
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "mojo/public/cpp/bindings/callback_helpers.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
#include "base/android/content_uri_utils.h"
#include "components/enterprise/connectors/core/features.h"
#else
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/picture_in_picture/scoped_disallow_picture_in_picture.h"
#include "chrome/browser/picture_in_picture/scoped_tuck_picture_in_picture.h"
#endif  // BUILDFLAG(IS_ANDROID)

using blink::mojom::FileChooserFileInfo;
using blink::mojom::FileChooserFileInfoPtr;
using blink::mojom::FileChooserParams;
using blink::mojom::FileChooserParamsPtr;
using content::BrowserThread;
using content::WebContents;

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCancelButtonId);

namespace {

#if !BUILDFLAG(IS_ANDROID)
// The minimum size of the top-level window to safely show a file chooser
// dialog without occlusion risk (See crbug.com/479258455).
constexpr gfx::Size kMinFileChooserWindowSize(400, 300);

gfx::Size GetMinFileChooserWindowSize() {
  if (!base::FeatureList::IsEnabled(features::kFileChooserMinWindowSize)) {
    return gfx::Size();
  }
  return kMinFileChooserWindowSize;
}

void LogFileChooserWindowTooSmallDetails(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  const gfx::Size size =
      content::WebContentsBasedCanceller::GetTopLevelWindowSize(web_contents);
  if (!size.IsEmpty()) {
    base::UmaHistogramCounts10000("Content.FileChooser.SuppressedWindowWidth",
                                  size.width());
    base::UmaHistogramCounts10000("Content.FileChooser.SuppressedWindowHeight",
                                  size.height());
  }
  if (content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame()) {
    rfh->AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kWarning,
        "File chooser dialog was suppressed because the top-level window "
        "size is smaller than the minimum required size (400x300).");
  }
}

void LogFileChooserSuppressedByWindowSize(content::WebContents* web_contents,
                                          bool suppressed) {
  base::UmaHistogramBoolean("Content.FileChooser.SuppressedByWindowSize",
                            suppressed);
  if (suppressed) {
    LogFileChooserWindowTooSmallDetails(web_contents);
  }
}

void LogFileChooserCancelledByWindowResize(content::WebContents* web_contents,
                                           bool cancelled) {
  base::UmaHistogramBoolean("Content.FileChooser.CancelledByWindowResize",
                            cancelled);
  if (cancelled) {
    LogFileChooserWindowTooSmallDetails(web_contents);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

void DeleteFiles(std::vector<base::FilePath> paths) {
  for (auto& file_path : paths)
    base::DeleteFile(file_path);
}

bool IsValidProfile(Profile* profile) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!profile) {
    return false;
  }
  // No profile manager in unit tests.
  if (!g_browser_process->profile_manager()) {
    return true;
  }
  return g_browser_process->profile_manager()->IsValidProfile(profile);
}

#if BUILDFLAG(IS_ANDROID)
std::u16string GetDisplayName(const base::FilePath& content_uri) {
  std::u16string display_name;
  if (!base::MaybeGetFileDisplayName(content_uri, &display_name)) {
    display_name = content_uri.BaseName().AsUTF16Unsafe();
  }
  return display_name;
}
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
// Returns whether files picked by the user can be scanned by enterprise
// content analysis.
bool IsFileAttachedScanningEnabled() {
#if BUILDFLAG(IS_ANDROID)
  // On Android, scanning stays behind a flag until the content analysis UI is
  // implemented there.
  return base::FeatureList::IsEnabled(
      enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank);
#else
  return true;
#endif  // BUILDFLAG(IS_ANDROID)
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

}  // namespace

struct FileSelectHelper::ActiveDirectoryEnumeration {
  explicit ActiveDirectoryEnumeration(const std::u16string& display_name)
      : display_name_(display_name) {}

  std::unique_ptr<net::DirectoryLister> lister_;
  const std::u16string display_name_;
  std::vector<blink::mojom::NativeFileInfoPtr> results_;
};

FileSelectHelper::FileSelectHelper(Profile* profile)
    : profile_(profile),
      render_frame_host_(nullptr),
      web_contents_(nullptr),
      select_file_dialog_(),
      select_file_types_(),
      dialog_type_(ui::SelectFileDialog::SELECT_OPEN_FILE),
      dialog_mode_(FileChooserParams::Mode::kOpen) {}

FileSelectHelper::~FileSelectHelper() {
  // There may be pending file dialogs, we need to tell them that we've gone
  // away so they don't try and call back to us.
  if (select_file_dialog_)
    select_file_dialog_->ListenerDestroyed();
}

void FileSelectHelper::FileSelected(const ui::SelectedFileInfo& file,
                                    int /* index */) {
  if (IsValidProfile(profile_)) {
    base::FilePath path = file.file_path;
    if (dialog_mode_ != FileChooserParams::Mode::kUploadFolder)
      path = path.DirName();
    profile_->set_last_selected_directory(path);
  }

  if (!render_frame_host_) {
    RunFileChooserEnd();
    return;
  }

  if (dialog_type_ == ui::SelectFileDialog::SELECT_UPLOAD_FOLDER) {
    StartNewEnumeration(file.local_path,
                        base::FilePath(file.display_name).AsUTF16Unsafe());
    return;
  }

  std::vector<ui::SelectedFileInfo> files;
  files.push_back(file);

#if BUILDFLAG(IS_MAC)
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&FileSelectHelper::ProcessSelectedFilesMac, this, files));
#else
  ConvertToFileChooserFileInfoList(files);
#endif  // BUILDFLAG(IS_MAC)
}

void FileSelectHelper::MultiFilesSelected(
    const std::vector<ui::SelectedFileInfo>& files) {
  if (!files.empty() && IsValidProfile(profile_)) {
    base::FilePath path = files[0].file_path;
    if (dialog_mode_ != FileChooserParams::Mode::kUploadFolder)
      path = path.DirName();
    profile_->set_last_selected_directory(path);
  }
#if BUILDFLAG(IS_MAC)
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&FileSelectHelper::ProcessSelectedFilesMac, this, files));
#else
  ConvertToFileChooserFileInfoList(files);
#endif  // BUILDFLAG(IS_MAC)
}

void FileSelectHelper::FileSelectionCanceled() {
  RunFileChooserEnd();
}

void FileSelectHelper::StartNewEnumeration(const base::FilePath& path,
                                           const std::u16string& display_name) {
  base_dir_ = path;
  auto entry = std::make_unique<ActiveDirectoryEnumeration>(display_name);
  entry->lister_ = base::WrapUnique(new net::DirectoryLister(
      path, net::DirectoryLister::NO_SORT_RECURSIVE, this));
  entry->lister_->Start();
  directory_enumeration_ = std::move(entry);
}

void FileSelectHelper::OnListFile(
    const net::DirectoryLister::DirectoryListerData& data) {
  // Directory upload only cares about files.
  if (data.info.IsDirectory())
    return;

  std::vector<std::u16string> base_subdirs;
#if BUILDFLAG(IS_ANDROID)
  for (const auto& subdir : data.info.subdirs()) {
    base_subdirs.push_back(base::UTF8ToUTF16(subdir));
  }
#endif
  directory_enumeration_->results_.push_back(blink::mojom::NativeFileInfo::New(
      data.path, data.info.GetName().AsUTF16Unsafe(), std::move(base_subdirs)));
}

std::unique_ptr<ui::DialogModel> FileSelectHelper::CreateConfirmationDialog(
    const std::u16string& display_name,
    std::vector<FileChooserFileInfoPtr> selected_files,
    base::OnceCallback<void(std::vector<blink::mojom::FileChooserFileInfoPtr>)>
        callback) {
  // Split callback for ok, cancel.
  auto split_callback = base::SplitOnceCallback(std::move(callback));
  auto ok_callback = std::move(split_callback.first);
  // Split again for cancel and close.
  auto cancel_callbacks =
      base::SplitOnceCallback(std::move(split_callback.second));

  ui::DialogModel::Builder dialog_builder;
  dialog_builder
      .SetTitle(l10n_util::GetPluralStringFUTF16(IDS_CONFIRM_FILE_UPLOAD_TITLE,
                                                 selected_files.size()))
      .AddParagraph(ui::DialogModelLabel(l10n_util::GetStringFUTF16(
          IDS_CONFIRM_FILE_UPLOAD_TEXT, display_name)))
      .AddOkButton(
          base::BindOnce(std::move(ok_callback), std::move(selected_files)),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_CONFIRM_FILE_UPLOAD_OK_BUTTON)))
      .AddCancelButton(base::BindOnce(std::move(cancel_callbacks.first),
                                      std::vector<FileChooserFileInfoPtr>()),
                       ui::DialogModel::Button::Params().SetId(kCancelButtonId))
      .SetCloseActionCallback(
          base::BindOnce(std::move(cancel_callbacks.second),
                         std::vector<FileChooserFileInfoPtr>()))
      .SetInitiallyFocusedField(kCancelButtonId)
      .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
      .SetEnableInputProtection(true);
  return dialog_builder.Build();
}

void FileSelectHelper::OnListDone(int error) {
  if (!web_contents_) {
    // Web contents was destroyed under us (probably by closing the tab). We
    // must notify |listener_| and release our reference to
    // ourself. RunFileChooserEnd() performs this.
    RunFileChooserEnd();
    return;
  }

  // This entry needs to be cleaned up when this function is done.
  std::unique_ptr<ActiveDirectoryEnumeration> entry =
      std::move(directory_enumeration_);
  if (error) {
    entry.reset();
    FileSelectionCanceled();
    return;
  }

  std::vector<FileChooserFileInfoPtr> chooser_files;
  for (const auto& native_file : entry->results_) {
    chooser_files.push_back(
        FileChooserFileInfo::NewNativeFile(native_file->Clone()));
  }

  if (dialog_type_ == ui::SelectFileDialog::SELECT_UPLOAD_FOLDER) {
    auto model = CreateConfirmationDialog(
        entry->display_name_, std::move(chooser_files),
        base::BindOnce(&FileSelectHelper::NotifyListenerAndEnd, this));
    chrome::ShowTabModal(std::move(model), web_contents_);
  } else {
    entry.reset();
    listener_->FileSelected(std::move(chooser_files), base_dir_,
                            FileChooserParams::Mode::kUploadFolder);
    listener_.reset();
    EnumerateDirectoryEnd();
  }
}

void FileSelectHelper::ConvertToFileChooserFileInfoList(
    const std::vector<ui::SelectedFileInfo>& files) {
  if (AbortIfWebContentsDestroyed())
    return;

#if BUILDFLAG(IS_CHROMEOS)
  if (!files.empty()) {
    if (!IsValidProfile(profile_)) {
      RunFileChooserEnd();
      return;
    }
    // Converts |files| into FileChooserFileInfo with handling of non-native
    // files.
    content::SiteInstance* site_instance =
        render_frame_host_->GetSiteInstance();
    storage::FileSystemContext* file_system_context =
        profile_->GetStoragePartition(site_instance)->GetFileSystemContext();
    file_manager::util::ConvertSelectedFileInfoListToFileChooserFileInfoList(
        file_system_context, render_frame_host_->GetLastCommittedOrigin(),
        files, base::BindOnce(&FileSelectHelper::NotifyListenerAndEnd, this));
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::vector<FileChooserFileInfoPtr> chooser_files;
  for (const auto& file : files) {
    chooser_files.push_back(
        FileChooserFileInfo::NewNativeFile(blink::mojom::NativeFileInfo::New(
            file.local_path, base::FilePath(file.display_name).AsUTF16Unsafe(),
            std::vector<std::u16string>())));
  }

  NotifyListenerAndEnd(std::move(chooser_files));
}

// static
base::FilePath FileSelectHelper::MaybeSubstituteFuseboxFilePath(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::FileSystemFileInfo& file_system_info) {
#if BUILDFLAG(IS_CHROMEOS)
  if (!render_frame_host) {
    return base::FilePath();
  }
  Profile* profile = Profile::FromBrowserContext(
      render_frame_host->GetProcess()->GetBrowserContext());
  content::SiteInstance* site_instance = render_frame_host->GetSiteInstance();
  storage::FileSystemContext* file_system_context =
      profile->GetStoragePartition(site_instance)->GetFileSystemContext();
  if (!file_system_context) {
    return base::FilePath();
  }

  const storage::FileSystemURL cracked_url =
      file_system_context->CrackURLInFirstPartyContext(file_system_info.url);
  if (!cracked_url.is_valid()) {
    return base::FilePath();
  }

  GURL external_gurl;
  if (!file_manager::util::ConvertAbsoluteFilePathToFileSystemUrl(
          profile, cracked_url.path(), file_manager::util::GetFileManagerURL(),
          &external_gurl)) {
    return base::FilePath();
  }

  const storage::FileSystemURL external_cracked_url =
      file_system_context->CrackURLInFirstPartyContext(external_gurl);
  if (!external_cracked_url.is_valid()) {
    return base::FilePath();
  }

  return fusebox::Server::SubstituteFuseboxFilePath(external_cracked_url);
#else
  return base::FilePath();
#endif
}

// static
void FileSelectHelper::PerformContentAnalysisIfNeeded(
    content::RenderFrameHost* render_frame_host,
    std::vector<FileChooserFileInfoPtr> list,
    FileChooserParams::Mode mode,
    base::OnceCallback<void(std::vector<FileChooserFileInfoPtr>)> callback) {
  CHECK(render_frame_host);
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(render_frame_host);
  if (!web_contents) {
    std::move(callback).Run({});
    return;
  }

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  Profile* profile = Profile::FromBrowserContext(
      render_frame_host->GetProcess()->GetBrowserContext());
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  if (IsFileAttachedScanningEnabled() &&
      enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          profile, web_contents->GetLastCommittedURL(), &data,
          enterprise_connectors::AnalysisConnector::FILE_ATTACHED)) {
    data.initiating_frame_id = render_frame_host->GetGlobalId();
    data.reason =
        enterprise_connectors::ContentAnalysisRequest::FILE_PICKER_DIALOG;
    data.paths.reserve(list.size());
    for (const auto& file : list) {
      if (!file) {
        continue;
      }
      if (file->is_native_file()) {
        data.paths.push_back(file->get_native_file()->file_path);
      }
#if BUILDFLAG(IS_CHROMEOS)
      else if (file->is_file_system()) {
        base::FilePath path = MaybeSubstituteFuseboxFilePath(
            render_frame_host, *file->get_file_system());
        if (!path.empty()) {
          data.paths.push_back(std::move(path));
        }
      }
#endif
    }

    if (data.paths.empty()) {
      std::move(callback).Run(std::move(list));
    } else {
      // `ContentAnalysisDialogController` may destroy the delegate without
      // invoking its completion callback (e.g., on `PrimaryPageChanged()` or
      // `WebContentsDestroyed()`). Wrap `callback` so the
      // `ContentBrowserClient::CheckFileChooserFilesAllowedByPolicy()`
      // contract (always invoking `callback`) is upheld.
      enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
          web_contents, std::move(data),
          base::BindOnce(
              &FileSelectHelper::OnContentAnalysisComplete,
              render_frame_host->GetGlobalId(), mode, std::move(list),
              mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                  std::move(callback), std::vector<FileChooserFileInfoPtr>())),
          enterprise_connectors::DeepScanAccessPoint::UPLOAD);
    }
  } else {
    std::move(callback).Run(std::move(list));
  }
#else
  std::move(callback).Run(std::move(list));
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
// static
std::vector<blink::mojom::FileChooserFileInfoPtr>
FileSelectHelper::FilterFilesAfterContentAnalysis(
    content::RenderFrameHost* render_frame_host,
    FileChooserParams::Mode mode,
    std::vector<blink::mojom::FileChooserFileInfoPtr> list,
    const enterprise_connectors::ContentAnalysisDelegate::Data& data,
    enterprise_connectors::ContentAnalysisDelegate::Result& result) {
  CHECK_EQ(data.text.size(), 0u, base::NotFatalUntil::M162);
  CHECK_EQ(result.text_results.size(), 0u, base::NotFatalUntil::M162);
  CHECK_EQ(data.paths.size(), result.paths_results.size(),
           base::NotFatalUntil::M162);
  CHECK_GE(list.size(), result.paths_results.size(), base::NotFatalUntil::M162);

  // If the user chooses to upload a folder and the folder contains sensitive
  // files, block the entire folder and update `result` to reflect the block
  // verdict for all files scanned.
  if (mode == FileChooserParams::Mode::kUploadFolder) {
    if (std::ranges::contains(result.paths_results, false)) {
      list.clear();
      for (size_t index = 0; index < data.paths.size(); ++index) {
        result.paths_results[index] = false;
      }
    }
    return list;
  }

  // For single or multiple file uploads, remove any files that did not pass the
  // deep scan. Non-native files not backed by fusebox are skipped.
  size_t i = 0;
  for (auto it = list.begin(); it != list.end();) {
    bool is_scanned = false;
    if ((*it)->is_native_file()) {
      is_scanned = true;
    }
#if BUILDFLAG(IS_CHROMEOS)
    else if ((*it)->is_file_system()) {
      is_scanned = !MaybeSubstituteFuseboxFilePath(render_frame_host,
                                                   *(*it)->get_file_system())
                        .empty();
    }
#endif

    if (is_scanned) {
      if (!result.paths_results[i]) {
        it = list.erase(it);
      } else {
        ++it;
      }
      ++i;
    } else {
      ++it;
    }
  }

  return list;
}

// static
void FileSelectHelper::OnContentAnalysisComplete(
    content::GlobalRenderFrameHostId render_frame_host_id,
    FileChooserParams::Mode mode,
    std::vector<blink::mojom::FileChooserFileInfoPtr> list,
    base::OnceCallback<void(std::vector<blink::mojom::FileChooserFileInfoPtr>)>
        callback,
    const enterprise_connectors::ContentAnalysisDelegate::Data& data,
    enterprise_connectors::ContentAnalysisDelegate::Result& result) {
  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id);
  if (!render_frame_host || !render_frame_host->IsActive() ||
      !WebContents::FromRenderFrameHost(render_frame_host)) {
    std::move(callback).Run({});
    return;
  }

  std::move(callback).Run(FilterFilesAfterContentAnalysis(
      render_frame_host, mode, std::move(list), data, result));
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

void FileSelectHelper::NotifyListenerAndEnd(
    std::vector<blink::mojom::FileChooserFileInfoPtr> list) {
  if (AbortIfWebContentsDestroyed()) {
    return;
  }
  listener_->FileSelected(std::move(list), base_dir_, dialog_mode_);
  listener_.reset();

  // No members should be accessed from here on.
  RunFileChooserEnd();
}

void FileSelectHelper::DeleteTemporaryFiles() {
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(&DeleteFiles, std::move(temporary_files_)));
}

void FileSelectHelper::CleanUp() {
  if (!temporary_files_.empty()) {
    DeleteTemporaryFiles();

    // Now that the temporary files have been scheduled for deletion, there
    // is no longer any reason to keep this instance around.
    self_ptr_.reset();
  }
}

bool FileSelectHelper::AbortIfWebContentsDestroyed() {
  if (render_frame_host_ == nullptr || web_contents_ == nullptr) {
    RunFileChooserEnd();
    return true;
  }

  return false;
}

void FileSelectHelper::SetFileSelectListenerForTesting(
    scoped_refptr<content::FileSelectListener> listener) {
  CHECK(listener, base::NotFatalUntil::M162);
  CHECK(!listener_, base::NotFatalUntil::M162);
  listener_ = std::move(listener);
}

std::unique_ptr<ui::SelectFileDialog::FileTypeInfo>
FileSelectHelper::GetFileTypesFromAcceptType(
    const std::vector<std::u16string>& accept_types) {
  auto base_file_type = std::make_unique<ui::SelectFileDialog::FileTypeInfo>();
  if (accept_types.empty())
    return base_file_type;

  // Create FileTypeInfo and pre-allocate for the first extension list.
  auto file_type =
      std::make_unique<ui::SelectFileDialog::FileTypeInfo>(*base_file_type);
  file_type->include_all_files = true;
  file_type->extensions.resize(1);
  std::vector<base::FilePath::StringType>* extensions =
      &file_type->extensions.back();

  // Find the corresponding extensions.
  int valid_type_count = 0;
  int description_id = 0;
  for (const auto& accept_type : accept_types) {
    size_t old_extension_size = extensions->size();
    if (accept_type[0] == '.') {
      // If the type starts with a period it is assumed to be a file extension
      // so we just have to add it to the list.
      base::FilePath::StringType ext =
          base::FilePath::FromUTF16Unsafe(accept_type).value();
      extensions->push_back(ext.substr(1));
    } else {
      if (!base::IsStringASCII(accept_type))
        continue;
      std::string ascii_type = base::UTF16ToASCII(accept_type);
      if (ascii_type == "image/*")
        description_id = IDS_IMAGE_FILES;
      else if (ascii_type == "audio/*")
        description_id = IDS_AUDIO_FILES;
      else if (ascii_type == "video/*")
        description_id = IDS_VIDEO_FILES;

      net::GetExtensionsForMimeType(ascii_type, extensions);
    }

    if (extensions->size() > old_extension_size)
      valid_type_count++;
  }

  // If no valid extension is added, bail out.
  if (valid_type_count == 0)
    return base_file_type;

  // Use a generic description "Custom Files" if either of the following is
  // true:
  // 1) There're multiple types specified, like "audio/*,video/*"
  // 2) There're multiple extensions for a MIME type without parameter, like
  //    "ehtml,shtml,htm,html" for "text/html". On Windows, the select file
  //    dialog uses the first extension in the list to form the description,
  //    like "EHTML Files". This is not what we want.
  if (valid_type_count > 1 ||
      (valid_type_count == 1 && description_id == 0 && extensions->size() > 1))
    description_id = IDS_CUSTOM_FILES;

  if (description_id) {
    file_type->extension_description_overrides.push_back(
        l10n_util::GetStringUTF16(description_id));
  }

  return file_type;
}

// static
void FileSelectHelper::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const FileChooserParams& params) {
  // An actor task acting on this tab may handle the chooser request (either
  // answering it with staged files or suppressing it while controlling the
  // tab), in which case no file picker is shown.
  if (actor::MaybeInterceptFileChooser(*render_frame_host, listener, params)) {
    return;
  }

  Profile* profile = Profile::FromBrowserContext(
      render_frame_host->GetProcess()->GetBrowserContext());
  // Top Chrome WebUIs can share TopChromeWebUIProfile across users and must
  // not open a renderer file chooser directly.
  CHECK(!profile->IsTopChromeWebUIProfile());

  // FileSelectHelper will keep itself alive until it sends the result
  // message.
  scoped_refptr<FileSelectHelper> file_select_helper(
      new FileSelectHelper(profile));
  file_select_helper->RunFileChooser(render_frame_host, std::move(listener),
                                     params.Clone());
}

// static
void FileSelectHelper::EnumerateDirectory(
    content::WebContents* tab,
    scoped_refptr<content::FileSelectListener> listener,
    const base::FilePath& path) {
  Profile* profile = Profile::FromBrowserContext(tab->GetBrowserContext());
  CHECK(!profile->IsTopChromeWebUIProfile());
  // FileSelectHelper will keep itself alive until it sends the result
  // message.
  scoped_refptr<FileSelectHelper> file_select_helper(
      new FileSelectHelper(profile));
  file_select_helper->EnumerateDirectoryImpl(tab, std::move(listener), path);
}

void FileSelectHelper::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    FileChooserParamsPtr params) {
  CHECK(!render_frame_host_, base::NotFatalUntil::M162);
  CHECK(!web_contents_, base::NotFatalUntil::M162);
  CHECK(listener, base::NotFatalUntil::M162);
  CHECK(!listener_, base::NotFatalUntil::M162);
  DCHECK(params->default_file_name.empty() ||
         params->mode == FileChooserParams::Mode::kSave)
      << "The default_file_name parameter should only be specified for Save "
         "file choosers";
  DCHECK(params->default_file_name == params->default_file_name.BaseName())
      << "The default_file_name parameter should not contain path separators";

  render_frame_host_ = render_frame_host;
  web_contents_ = WebContents::FromRenderFrameHost(render_frame_host);
  listener_ = std::move(listener);
  InitLifecycleObserver(web_contents_);

#if !BUILDFLAG(IS_ANDROID)
  if (PictureInPictureWindowManager::GetInstance()
          ->ShouldFileDialogBlockPictureInPicture(web_contents_)) {
    scoped_disallow_picture_in_picture_ =
        std::make_unique<ScopedDisallowPictureInPicture>();
  } else if (PictureInPictureWindowManager::GetInstance()
                 ->ShouldFileDialogTuckPictureInPicture(web_contents_)) {
    scoped_tuck_picture_in_picture_ =
        std::make_unique<ScopedTuckPictureInPicture>();
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  base::ThreadPool::PostTask(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&FileSelectHelper::GetFileTypesInThreadPool, this,
                     std::move(params)));

  // Because this class returns notifications to the RenderViewHost, it is
  // difficult for callers to know how long to keep a reference to this
  // instance. We keep a reference to ourself to keep the instance alive after
  // we return to the caller, until the last callback is received from the
  // file dialog. At that point, we must call RunFileChooserEnd().
  self_ptr_ = this;
}

void FileSelectHelper::GetFileTypesInThreadPool(FileChooserParamsPtr params) {
  select_file_types_ = GetFileTypesFromAcceptType(params->accept_types);
  select_file_types_->allowed_paths =
      params->need_local_path ? ui::SelectFileDialog::FileTypeInfo::NATIVE_PATH
                              : ui::SelectFileDialog::FileTypeInfo::ANY_PATH;

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&FileSelectHelper::GetSanitizedFilenameOnUIThread, this,
                     std::move(params)));
}

void FileSelectHelper::GetSanitizedFilenameOnUIThread(
    FileChooserParamsPtr params) {
  if (AbortIfWebContentsDestroyed())
    return;

  base::FilePath default_file_path = profile_->last_selected_directory().Append(
      GetSanitizedFileName(params->default_file_name));
  RunFileChooserOnUIThread(default_file_path, std::move(params));
}

void FileSelectHelper::RunFileChooserOnUIThread(
    const base::FilePath& default_file_path,
    FileChooserParamsPtr params) {
  CHECK(params, base::NotFatalUntil::M162);
  CHECK(!select_file_dialog_, base::NotFatalUntil::M162);
  if (AbortIfWebContentsDestroyed())
    return;

  // RunFileChooser() hops to the thread pool and back before reaching this
  // point, so the run may already have been ended in the meantime - for
  // example by OnTabDeactivated() when the user switched tabs.
  // RunFileChooserEnd() clears `web_contents_`.
  if (!web_contents_) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  // The dialog is parented to the browser window rather than to the tab, so
  // showing it for a tab that is not the active tab would put it on top of
  // whichever page the user is actually looking at. That is reachable both
  // when the request came from a background tab and when the user switched
  // tabs during the asynchronous work above. Cancel the request instead; the
  // page sees this as a `cancel` event on the input.
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_);
  if (tab && !tab->IsActivated()) {
    RunFileChooserEnd();
    return;
  }
  if (web_contents_->GetVisibility() != content::Visibility::VISIBLE) {
    RunFileChooserEnd();
    return;
  }
  content::RenderFrameHost* rfh = render_frame_host_
                                      ? render_frame_host_.get()
                                      : web_contents_->GetPrimaryMainFrame();
  web_contents_based_canceller_ = content::WebContentsBasedCanceller::Create(
      rfh, content::WebContentsBasedCanceller::CancelCondition::kWindowSize,
      GetMinFileChooserWindowSize());
  LogFileChooserSuppressedByWindowSize(
      web_contents_, /*suppressed=*/!web_contents_based_canceller_);
  if (!web_contents_based_canceller_) {
    RunFileChooserEnd();
    return;
  }
  web_contents_based_canceller_->SetCancelCallback(base::BindOnce(
      &FileSelectHelper::OnCancelledByWindowSize, base::Unretained(this)));
#endif  // !BUILDFLAG(IS_ANDROID)

  select_file_dialog_ = ui::SelectFileDialog::Create(
      this, std::make_unique<ChromeSelectFilePolicy>(web_contents_));
  if (!select_file_dialog_)
    return;

  dialog_mode_ = params->mode;
  switch (params->mode) {
    case FileChooserParams::Mode::kOpen:
      dialog_type_ = ui::SelectFileDialog::SELECT_OPEN_FILE;
      break;
    case FileChooserParams::Mode::kOpenMultiple:
      dialog_type_ = ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE;
      break;
    case FileChooserParams::Mode::kUploadFolder:
      dialog_type_ = ui::SelectFileDialog::SELECT_UPLOAD_FOLDER;
      break;
    case FileChooserParams::Mode::kSave:
      dialog_type_ = ui::SelectFileDialog::SELECT_SAVEAS_FILE;
      break;
    default:
      NOTREACHED();
  }

  gfx::NativeWindow owning_window =
      platform_util::GetTopLevel(web_contents_->GetNativeView());

#if BUILDFLAG(IS_ANDROID)
  select_file_dialog_->SetAcceptTypes(params->accept_types);
  select_file_dialog_->SetUseMediaCapture(params->use_media_capture);
#endif

  // Never consider the current scope as hung. The hang watching deadline (if
  // any) is not valid since the user can take unbounded time to choose the
  // file.
  base::HangWatcher::InvalidateActiveExpectations();

  // 1-based index of default extension to show.
  int file_type_index =
      select_file_types_ && !select_file_types_->extensions.empty() ? 1 : 0;

  // TODO(https://crbug.com/340178601): this might go out of scope before
  // SelectFile() finishes - isn't this a potential UAF? is it ever actually
  // used?
  const GURL* caller =
      &render_frame_host_->GetMainFrame()->GetLastCommittedURL();

  select_file_dialog_->SelectFile(
      dialog_type_, params->title, default_file_path, select_file_types_.get(),
      file_type_index, base::FilePath::StringType(), owning_window, caller);

  select_file_types_.reset();
}

// This method is called when we receive the last callback from the file chooser
// dialog or if the renderer was destroyed. Perform any cleanup and release the
// reference we added in RunFileChooser().
void FileSelectHelper::RunFileChooserEnd() {
#if !BUILDFLAG(IS_ANDROID)
  // Ensure picture-in-picture occlusion mitigation stops, even if we need to
  // keep this instance alive for temporary files.
  scoped_disallow_picture_in_picture_.reset();
  scoped_tuck_picture_in_picture_.reset();

  if (web_contents_based_canceller_) {
    LogFileChooserCancelledByWindowResize(web_contents_, /*cancelled=*/false);
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  web_contents_based_canceller_.reset();
  tab_deactivated_subscription_ = {};
  directory_enumeration_.reset();

  // If there are temporary files, then this instance needs to stick around
  // until web_contents_ is destroyed, so that this instance can delete the
  // temporary files.
  if (!temporary_files_.empty()) {
    return;
  }

  if (listener_) {
    listener_->FileSelectionCanceled();
    listener_.reset();
  }
  render_frame_host_ = nullptr;
  web_contents_ = nullptr;
  // If the dialog was actually opened, dispose of our reference.
  if (select_file_dialog_) {
    select_file_dialog_->ListenerDestroyed();
    select_file_dialog_.reset();
  }

  self_ptr_.reset();
}

void FileSelectHelper::EnumerateDirectoryImpl(
    content::WebContents* tab,
    scoped_refptr<content::FileSelectListener> listener,
    const base::FilePath& path) {
  CHECK(listener, base::NotFatalUntil::M162);
  CHECK(!listener_, base::NotFatalUntil::M162);
  dialog_type_ = ui::SelectFileDialog::SELECT_NONE;
  web_contents_ = tab;
  listener_ = std::move(listener);
  InitLifecycleObserver(web_contents_);
  // Because this class returns notifications to the RenderViewHost, it is
  // difficult for callers to know how long to keep a reference to this
  // instance. We keep a reference to ourself to keep the instance alive after
  // we return to the caller, until the last callback is received from the
  // enumeration code. At that point, we must call EnumerateDirectoryEnd().
  self_ptr_ = this;
#if !BUILDFLAG(IS_ANDROID)
  web_contents_based_canceller_ = content::WebContentsBasedCanceller::Create(
      web_contents_->GetPrimaryMainFrame(),
      content::WebContentsBasedCanceller::CancelCondition::kWindowSize,
      GetMinFileChooserWindowSize());
  LogFileChooserSuppressedByWindowSize(
      web_contents_, /*suppressed=*/!web_contents_based_canceller_);
  if (!web_contents_based_canceller_) {
    EnumerateDirectoryEnd();
    return;
  }
  web_contents_based_canceller_->SetCancelCallback(base::BindOnce(
      &FileSelectHelper::OnCancelledByWindowSize, base::Unretained(this)));
#endif
#if BUILDFLAG(IS_ANDROID)
  if (path.IsContentUri()) {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()}, base::BindOnce(&GetDisplayName, path),
        base::BindOnce(&FileSelectHelper::StartNewEnumeration, this, path));
    return;
  }
#endif
  StartNewEnumeration(path, path.BaseName().AsUTF16Unsafe());
}

// This method is called when we receive the last callback from the enumeration
// code. Perform any cleanup and release the reference we added in
// EnumerateDirectoryImpl().
void FileSelectHelper::EnumerateDirectoryEnd() {
  RunFileChooserEnd();
}

void FileSelectHelper::RenderFrameHostChanged(
    content::RenderFrameHost* old_host,
    content::RenderFrameHost* new_host) {
  // The |old_host| and its children are now pending deletion. Do not give them
  // file access past this point.
  for (content::RenderFrameHost* host = render_frame_host_; host;
       host = host->GetParentOrOuterDocument()) {
    if (host == old_host) {
      render_frame_host_ = nullptr;
      return;
    }
  }
}

void FileSelectHelper::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host == render_frame_host_)
    render_frame_host_ = nullptr;
}

void FileSelectHelper::WebContentsDestroyed() {
  render_frame_host_ = nullptr;
  web_contents_ = nullptr;
  profile_ = nullptr;
  CleanUp();
}

void FileSelectHelper::OnVisibilityChanged(content::Visibility visibility) {
#if !BUILDFLAG(IS_ANDROID)
  if (!web_contents_) {
    return;
  }
  // `SELECT_NONE` indicates a non-chooser directory enumeration (started via
  // `EnumerateDirectory()`). Cancel the enumeration if the WebContents becomes
  // hidden or occluded. Active file chooser dialogs (`dialog_type_ !=
  // SELECT_NONE`) are intentionally not dismissed here because opening the
  // native OS file chooser window itself can occlude the browser window.
  if (visibility != content::Visibility::VISIBLE &&
      dialog_type_ == ui::SelectFileDialog::SELECT_NONE) {
    EnumerateDirectoryEnd();
  }
#endif
}

void FileSelectHelper::InitLifecycleObserver(
    content::WebContents* web_contents) {
  CHECK(web_contents, base::NotFatalUntil::M162);
  content::WebContentsObserver::Observe(web_contents);

  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (tab_interface) {
    tab_deactivated_subscription_ =
        tab_interface->RegisterWillDeactivate(base::BindRepeating(
            &FileSelectHelper::OnTabDeactivated, base::Unretained(this)));
  }
}

void FileSelectHelper::OnTabDeactivated(tabs::TabInterface* tab) {
  RunFileChooserEnd();
}

void FileSelectHelper::OnCancelledByWindowSize() {
#if !BUILDFLAG(IS_ANDROID)
  LogFileChooserCancelledByWindowResize(web_contents_, /*cancelled=*/true);
  web_contents_based_canceller_.reset();
#endif
  RunFileChooserEnd();
}

// static
bool FileSelectHelper::IsAcceptTypeValid(const std::string& accept_type) {
  // TODO(raymes): This only does some basic checks, extend to test more cases.
  // A 1 character accept type will always be invalid (either a "." in the case
  // of an extension or a "/" in the case of a MIME type).
  std::string unused;
  if (accept_type.length() <= 1 ||
      base::ToLowerASCII(accept_type) != accept_type ||
      base::TrimWhitespaceASCII(accept_type, base::TRIM_ALL, &unused) !=
          base::TRIM_NONE) {
    return false;
  }
  return true;
}

// static
base::FilePath FileSelectHelper::GetSanitizedFileName(
    const base::FilePath& suggested_filename) {
  if (suggested_filename.empty())
    return base::FilePath();
  return net::GenerateFileName(
      GURL(), std::string(), std::string(), suggested_filename.AsUTF8Unsafe(),
      std::string(), l10n_util::GetStringUTF8(IDS_DEFAULT_DOWNLOAD_FILENAME));
}
