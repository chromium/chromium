// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_FILE_CHOOSER_UTILS_H_
#define CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_FILE_CHOOSER_UTILS_H_

#include <vector>

#include "build/build_config.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "content/public/browser/content_browser_client.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"

static_assert(BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) ||
              BUILDFLAG(IS_ANDROID));

#if BUILDFLAG(IS_CHROMEOS)
namespace base {
class FilePath;
}  // namespace base
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace content {
class RenderFrameHost;
}  // namespace content

namespace enterprise_data_protection {

// Runs enterprise content analysis (if enabled by policy) on files selected via
// a file chooser and always invokes `callback` with the allowed subset (or an
// empty vector if no files are allowed). `render_frame_host` must be non-null.
// When `mode` is `kUploadFolder` and any file is blocked, `callback` receives
// an empty vector.
void CheckFileChooserFilesAllowedByPolicy(
    content::RenderFrameHost* render_frame_host,
    std::vector<blink::mojom::FileChooserFileInfoPtr> files,
    blink::mojom::FileChooserParams_Mode mode,
    content::ContentBrowserClient::CheckFileChooserFilesAllowedCallback
        callback);

// Filters `files` according to the content analysis verdicts in
// `paths_results`. `render_frame_host` may be null when ChromeOS Fusebox path
// resolution is not needed. For folder uploads, any blocked file clears `files`
// and marks all entries in `paths_results` as blocked. Exposed for unit tests.
std::vector<blink::mojom::FileChooserFileInfoPtr>
FilterFileChooserFilesAfterContentAnalysisForTesting(
    content::RenderFrameHost* render_frame_host,
    blink::mojom::FileChooserParams_Mode mode,
    std::vector<blink::mojom::FileChooserFileInfoPtr> files,
    std::vector<bool>& paths_results);

#if BUILDFLAG(IS_CHROMEOS)
// Resolves virtual file system paths to local Fusebox paths on ChromeOS.
// `render_frame_host` may be null, in which case an empty `base::FilePath` is
// returned. Exposed for unit tests.
base::FilePath MaybeSubstituteFuseboxFilePathForTesting(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::FileSystemFileInfo& file_system_info);
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace enterprise_data_protection

#endif  // CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_DATA_PROTECTION_FILE_CHOOSER_UTILS_H_
