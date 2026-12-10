// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_file_chooser_utils.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/not_fatal_until.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/common.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#include "components/enterprise/connectors/core/features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "base/files/file_path.h"
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "url/gurl.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace enterprise_data_protection {

namespace {

using blink::mojom::FileChooserFileInfoPtr;
using blink::mojom::FileChooserParams;

// Returns whether files picked by the user can be scanned by enterprise content
// analysis.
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

#if BUILDFLAG(IS_CHROMEOS)
base::FilePath MaybeSubstituteFuseboxFilePath(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::FileSystemFileInfo& file_system_info) {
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

  storage::FileSystemURL cracked_url =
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
}
#endif  // BUILDFLAG(IS_CHROMEOS)

std::vector<FileChooserFileInfoPtr> FilterFilesAfterContentAnalysis(
    content::RenderFrameHost* render_frame_host,
    FileChooserParams::Mode mode,
    std::vector<FileChooserFileInfoPtr> list,
    std::vector<bool>& paths_results) {
  CHECK_GE(list.size(), paths_results.size(), base::NotFatalUntil::M162);

  // If the user chooses to upload a folder and the folder contains sensitive
  // files, block the entire folder and update `paths_results` to reflect the
  // block verdict for all files scanned.
  if (mode == FileChooserParams::Mode::kUploadFolder) {
    if (std::ranges::contains(paths_results, false)) {
      list.clear();
      std::ranges::fill(paths_results, false);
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
      CHECK_LT(i, paths_results.size());
      if (!paths_results[i]) {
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

void OnContentAnalysisComplete(
    content::GlobalRenderFrameHostId render_frame_host_id,
    FileChooserParams::Mode mode,
    std::vector<FileChooserFileInfoPtr> list,
    content::ContentBrowserClient::CheckFileChooserFilesAllowedCallback
        callback,
    const enterprise_connectors::ContentAnalysisDelegate::Data& data,
    enterprise_connectors::ContentAnalysisDelegate::Result& result) {
  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id);
  if (!render_frame_host || !render_frame_host->IsActive() ||
      !content::WebContents::FromRenderFrameHost(render_frame_host)) {
    std::move(callback).Run({});
    return;
  }

  CHECK_EQ(data.text.size(), 0u, base::NotFatalUntil::M162);
  CHECK_EQ(result.text_results.size(), 0u, base::NotFatalUntil::M162);
  CHECK_EQ(data.paths.size(), result.paths_results.size(),
           base::NotFatalUntil::M162);

  std::move(callback).Run(FilterFilesAfterContentAnalysis(
      render_frame_host, mode, std::move(list), result.paths_results));
}

}  // namespace

void CheckFileChooserFilesAllowedByPolicy(
    content::RenderFrameHost* render_frame_host,
    std::vector<FileChooserFileInfoPtr> files,
    blink::mojom::FileChooserParams_Mode mode,
    content::ContentBrowserClient::CheckFileChooserFilesAllowedCallback
        callback) {
  CHECK(render_frame_host);
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(render_frame_host);
  if (!web_contents) {
    std::move(callback).Run({});
    return;
  }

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
    data.paths.reserve(files.size());
    for (const auto& file : files) {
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
      std::move(callback).Run(std::move(files));
    } else {
      // `ContentAnalysisDialogController` may destroy the delegate without
      // invoking its completion callback (e.g., on `PrimaryPageChanged()` or
      // `WebContentsDestroyed()`). Wrap `callback` so the
      // `ContentBrowserClient::CheckFileChooserFilesAllowedByPolicy()`
      // contract (always invoking `callback`) is upheld.
      enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
          web_contents, std::move(data),
          base::BindOnce(
              &OnContentAnalysisComplete, render_frame_host->GetGlobalId(),
              mode, std::move(files),
              mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                  std::move(callback), std::vector<FileChooserFileInfoPtr>())),
          enterprise_connectors::DeepScanAccessPoint::UPLOAD);
    }
  } else {
    std::move(callback).Run(std::move(files));
  }
}

std::vector<FileChooserFileInfoPtr>
FilterFileChooserFilesAfterContentAnalysisForTesting(
    content::RenderFrameHost* render_frame_host,
    blink::mojom::FileChooserParams_Mode mode,
    std::vector<FileChooserFileInfoPtr> files,
    std::vector<bool>& paths_results) {
  return FilterFilesAfterContentAnalysis(render_frame_host, mode,
                                         std::move(files), paths_results);
}

#if BUILDFLAG(IS_CHROMEOS)
base::FilePath MaybeSubstituteFuseboxFilePathForTesting(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::FileSystemFileInfo& file_system_info) {
  return MaybeSubstituteFuseboxFilePath(render_frame_host, file_system_info);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace enterprise_data_protection
