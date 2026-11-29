// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tab_contents/chrome_web_contents_view_handle_drop.h"

#include <algorithm>
#include <optional>

#include "base/containers/flat_map.h"
#include "base/files/file_enumerator.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/glic/host/glic_drag_and_drop_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/common/files_scan_data.h"
#include "components/safe_browsing/buildflags.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/url_constants.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "ui/base/clipboard/file_info.h"

#if (BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)) && \
    BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "ui/base/clipboard/clipboard_format_type.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#include "components/enterprise/connectors/core/features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/storage_partition.h"
#include "storage/browser/file_system/file_system_context.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

#if BUILDFLAG(IS_CHROMEOS)

// TODO(523329793): factor out common method for fusebox file substitution that
// is shared between drag-and-drop and file_select_helper.cc
base::FilePath MaybeSubstituteFuseboxFilePath(
    Profile* profile,
    content::WebContents* web_contents,
    const GURL& file_system_url) {
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  content::SiteInstance* site_instance = rfh ? rfh->GetSiteInstance() : nullptr;
  storage::FileSystemContext* file_system_context =
      site_instance
          ? profile->GetStoragePartition(site_instance)->GetFileSystemContext()
          : nullptr;
  if (!file_system_context) {
    return base::FilePath();
  }

  const storage::FileSystemURL cracked_url =
      file_system_context->CrackURLInFirstPartyContext(file_system_url);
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
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void CompletionCallback(
    content::DropData drop_data,
    std::unique_ptr<enterprise_connectors::FilesScanData> files_scan_data,
    content::WebContentsViewDelegate::DropCompletionCallback callback,
    base::flat_map<int, int> virtual_file_to_scan_file_index [[maybe_unused]],
    const enterprise_connectors::ContentAnalysisDelegate::Data& data,
    enterprise_connectors::ContentAnalysisDelegate::Result& result) {
  // If there are no negative results, proceed with just `drop_data`.
  bool all_text_results_allowed =
      !std::ranges::contains(result.text_results, false);
  bool all_file_results_allowed =
      !std::ranges::contains(result.paths_results, false);
  bool all_image_results_allowed = result.image_result;

  if (all_text_results_allowed && all_file_results_allowed &&
      all_image_results_allowed) {
    std::move(callback).Run(std::move(drop_data));
    return;
  }

  // For text or image drag-drops, block the drop if any result is negative.
  if (!all_text_results_allowed || !all_image_results_allowed) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  // TODO(523333192): with the addition of virtual file support, the file
  // indexes could be confusing. Consider refactoring for readability. Right
  // now, result.paths_results is split as follows:
  // * elements [0, drop_data.filenames.size()) are local files
  // * elements
  //      [drop_data.filenames.size(),
  //      drop_data.filenames.size() + fusebox_backed_virtual_files.size())
  //      are virtual files

  // For file drag-drops, block file paths depending on the verdict obtained for
  // child paths.
  CHECK(files_scan_data, base::NotFatalUntil::M162);
  absl::flat_hash_set<size_t> file_indexes_to_block =
      files_scan_data->IndexesToBlock(result.paths_results);

  // If every file path should be blocked, the drop is aborted, otherwise it
  // continues by blocking sub-elements of the list. When everything is blocked,
  // it implies that no `result.paths_results` is allowed.
  if (file_indexes_to_block.size() ==
      drop_data.filenames.size() + drop_data.file_system_files.size()) {
    for (size_t i = 0; i < data.paths.size(); ++i) {
      result.paths_results[i] = false;
    }

    std::move(callback).Run(std::nullopt);
    return;
  }

  // A specific index could be blocked due to its parent folder being
  // blocked and not because it got a bad verdict itself, so `result` needs
  // to be updated to reflect that.
  CHECK_EQ(data.paths.size(), files_scan_data->expanded_paths_indexes().size(),
           base::NotFatalUntil::M162);
  for (size_t i = 0; i < data.paths.size(); ++i) {
    int parent_index =
        files_scan_data->expanded_paths_indexes().at(data.paths[i]);
    if (file_indexes_to_block.contains(parent_index)) {
      result.paths_results[i] = false;
    }
  }

  std::vector<ui::FileInfo> final_filenames;
  for (size_t i = 0; i < drop_data.filenames.size(); ++i) {
    if (file_indexes_to_block.contains(i)) {
      continue;
    }
    final_filenames.push_back(std::move(drop_data.filenames[i]));
  }
  drop_data.filenames = std::move(final_filenames);

#if BUILDFLAG(IS_CHROMEOS)
  std::vector<content::DropData::FileSystemFileInfo> final_file_system_files;
  for (size_t i = 0; i < drop_data.file_system_files.size(); ++i) {
    if (virtual_file_to_scan_file_index.contains(i)) {
      int scan_file_index = virtual_file_to_scan_file_index[i];
      if (file_indexes_to_block.contains(scan_file_index)) {
        continue;
      }
    }
    final_file_system_files.push_back(
        std::move(drop_data.file_system_files[i]));
  }
  drop_data.file_system_files = std::move(final_file_system_files);
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::move(callback).Run(std::move(drop_data));
}

// Helper class to handle WebContents being destroyed while files are opened in
// the threadpool. This class deletes itself either when it's no longer needed
// when ScanData is called, or when its corresponding web contents is destroyed
// so its weak ptrs are invalidated.
class HandleDropScanData : public content::WebContentsObserver {
 public:
  HandleDropScanData(
      content::WebContents* web_contents,
      content::DropData drop_data,
      enterprise_connectors::ContentAnalysisDelegate::Data analysis_data,
      content::WebContentsViewDelegate::DropCompletionCallback callback,
      base::flat_map<int, int> virtual_file_to_scan_file_index)
      : content::WebContentsObserver(web_contents),
        drop_data_(std::move(drop_data)),
        analysis_data_(std::move(analysis_data)),
        callback_(std::move(callback)),
        virtual_file_to_scan_file_index_(
            std::move(virtual_file_to_scan_file_index)) {}

  void ScanData(
      std::unique_ptr<enterprise_connectors::FilesScanData> files_scan_data) {
    CHECK(web_contents(), base::NotFatalUntil::M162);
    if (files_scan_data) {
      for (const auto& path : files_scan_data->expanded_paths()) {
        analysis_data_.paths.push_back(path);
      }
    }
    enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
        web_contents(), std::move(analysis_data_),
        base::BindOnce(&CompletionCallback, std::move(drop_data_),
                       std::move(files_scan_data), std::move(callback_),
                       std::move(virtual_file_to_scan_file_index_)),
        enterprise_connectors::DeepScanAccessPoint::DRAG_AND_DROP);

    delete this;
  }

  void WebContentsDestroyed() override { delete this; }

  base::WeakPtr<HandleDropScanData> GetWeakPtr() {
    return weakptr_factory_.GetWeakPtr();
  }

 private:
  content::DropData drop_data_;
  enterprise_connectors::ContentAnalysisDelegate::Data analysis_data_;
  content::WebContentsViewDelegate::DropCompletionCallback callback_;
  base::flat_map<int, int> virtual_file_to_scan_file_index_;

  base::WeakPtrFactory<HandleDropScanData> weakptr_factory_{this};
};

}  // namespace
#endif  // (BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) ||
        // BUILDFLAG(IS_ANDROID)) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

void HandleOnPerformingDrop(
    content::WebContents* web_contents,
    content::DropData drop_data,
    content::WebContentsViewDelegate::DropCompletionCallback callback) {
  CHECK(callback);

  content::WebContents* scan_target =
      glic::GetGlicGuestWebContents(web_contents);
  if (scan_target) {
    // For Glic-specific web sourced drag and drop operations, we bypass the
    // standard Enterprise Cloud Content Analysis scanning (Safe Browsing/deep
    // scanning) here. This is intended because we will run DLP scanning for
    // the payload as part of the Glic invocation, and if that fails the user
    // won't see the content anyway.
    if (glic::IsChromeWebDrag(drop_data)) {
      glic::StartDragAndDropInvoke(web_contents, drop_data);
      // Do not forward the DOM drop to the guest renderer (`std::nullopt`
      // triggers `DragTargetDragLeave` to dismiss the guest drop-target
      // overlay). The dropped content is delivered asynchronously via Glic
      // Invoke only after DLP policy checks succeed.
      std::move(callback).Run(std::nullopt);
      return;
    }
  } else {
    scan_target = web_contents;
  }

  absl::Cleanup cleanup = [&] {
    if (scan_target->GetDelegate()) {
      scan_target->GetDelegate()->HandleDragEnded();
    }
    std::move(callback).Run(std::move(drop_data));
  };

#if (BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)) && \
    BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  Profile* profile =
      Profile::FromBrowserContext(scan_target->GetBrowserContext());
  auto connector =
      drop_data.filenames.empty() && drop_data.file_system_files.empty()
          ? enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY
          : enterprise_connectors::AnalysisConnector::FILE_ATTACHED;
#if BUILDFLAG(IS_ANDROID)
  // On Android, when enterprise scan is enabled, only drops that contain files
  // are scanned (Text and HTML drops are considered as paste and skipped for
  // now). Drops that aren't scanned are forwarded unchanged, including the
  // renderer's `document_is_handling_drag`.
  if (connector != enterprise_connectors::AnalysisConnector::FILE_ATTACHED ||
      !base::FeatureList::IsEnabled(
          enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank) ||
      !enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          profile, scan_target->GetLastCommittedURL(), &data, connector)) {
    return;
  }
#else
  if (!enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          profile, scan_target->GetLastCommittedURL(), &data, connector)) {
    // If the enterprise policy is not enabled, make sure that the renderer
    // never forces a default action.
    drop_data.document_is_handling_drag = true;
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  // If the page will not handle the drop, no need to perform content analysis.
  if (!drop_data.document_is_handling_drag) {
    return;
  }

  data.reason = enterprise_connectors::ContentAnalysisRequest::DRAG_AND_DROP;

  // Collect the data that needs to be scanned.
  if (!drop_data.url_infos.empty() &&
      !drop_data.url_infos.front().title.empty()) {
    data.text.emplace_back(
        ui::ClipboardFormatType::PlainTextType(),
        base::UTF16ToUTF8(drop_data.url_infos.front().title));
  }
  if (drop_data.text) {
    data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(),
                           base::UTF16ToUTF8(*drop_data.text));
  }
  if (drop_data.html) {
    data.text.emplace_back(ui::ClipboardFormatType::HtmlType(),
                           base::UTF16ToUTF8(*drop_data.html));
  }

  // `callback` should only run asynchronously when scanning is blocking.
  content::WebContentsViewDelegate::DropCompletionCallback scan_callback =
      base::DoNothing();
  if (data.settings.block_until_verdict ==
      enterprise_connectors::BlockUntilVerdict::kBlock) {
    std::move(cleanup).Cancel();
    scan_callback = std::move(callback);
  }

  std::vector<base::FilePath> paths_to_scan;

  // Initialize to local paths.
  for (const auto& filename : drop_data.filenames) {
    paths_to_scan.push_back(filename.path);
  }

  // Append fusebox-backed virtual files. Since, in theory, not all
  // file_system_files would be scanned, we need to define a mapping between
  // `drop_data.file_system_file` indices and `paths_to_scan` indices.
  base::flat_map<int, int> virtual_file_to_scan_file_index;
#if BUILDFLAG(IS_CHROMEOS)
  for (size_t i = 0; i < drop_data.file_system_files.size(); ++i) {
    base::FilePath resolved_path = MaybeSubstituteFuseboxFilePath(
        profile, scan_target, drop_data.file_system_files[i].url);
    if (!resolved_path.empty()) {
      virtual_file_to_scan_file_index[i] = paths_to_scan.size();
      paths_to_scan.push_back(resolved_path);
    }
  }
#endif
  // `handle_drop_scan_data` is created on the heap to stay alive regardless of
  // how long the threadpool work takes or in case `web_contents` is destroyed.
  // It deletes itself when `HandleDropScanData::ScanData` is called or when
  // `web_contents` gets destroyed.

  // TODO(alshawwa): consider a refactor here. Non-const `drop_data` is copied
  // to the `HandleDropScanData` ctor and then inspected later.
  auto* handle_drop_scan_data = new HandleDropScanData(
      scan_target, drop_data, std::move(data), std::move(scan_callback),
      std::move(virtual_file_to_scan_file_index));
  if (paths_to_scan.empty()) {
    handle_drop_scan_data->ScanData(/*files_scan_data=*/nullptr);
  } else {
    auto files_scan_data =
        std::make_unique<enterprise_connectors::FilesScanData>(paths_to_scan);
    auto* files_scan_data_raw = files_scan_data.get();
    files_scan_data_raw->ExpandPaths(base::BindOnce(
        &HandleDropScanData::ScanData, handle_drop_scan_data->GetWeakPtr(),
        std::move(files_scan_data)));
  }
#else
  // Without content analysis there is nothing to scan; `cleanup` forwards the
  // drop unchanged.
  return;
#endif  // (BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) ||
        // BUILDFLAG(IS_ANDROID)) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}
