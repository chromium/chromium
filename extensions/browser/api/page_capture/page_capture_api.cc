// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/page_capture/page_capture_api.h"

#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/thread_pool.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/blob_handle.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/mhtml_generation_params.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/permissions/permissions_data.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

using content::BrowserThread;
using content::WebContents;

namespace SaveAsMHTML = api::page_capture::SaveAsMHTML;

namespace {

constexpr char kFileTooBigError[] = "The MHTML file generated is too big.";
constexpr char kMHTMLGenerationFailedError[] = "Failed to generate MHTML.";
constexpr char kTemporaryFileError[] = "Failed to create a temporary file.";
constexpr char kTabClosedError[] = "Cannot find the tab for this request.";
constexpr char kTabNavigatedError[] =
    "Tab navigated before capture could complete.";
constexpr char kPageCaptureNotAllowed[] =
    "Don't have permissions required to capture this page.";

storage::ScopedFile CreateTemporaryMHTMLFile() {
  base::FilePath path;
  if (!base::CreateTemporaryFile(&path)) {
    return storage::ScopedFile();
  }
  return storage::ScopedFile(
      path,
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN}));
}

PageCaptureSaveAsMHTMLFunction::TestDelegate* test_delegate_ = nullptr;

}  // namespace

PageCaptureSaveAsMHTMLFunction::PageCaptureSaveAsMHTMLFunction() = default;

PageCaptureSaveAsMHTMLFunction::~PageCaptureSaveAsMHTMLFunction() = default;

void PageCaptureSaveAsMHTMLFunction::SetTestDelegate(TestDelegate* delegate) {
  test_delegate_ = delegate;
}

ExtensionFunction::ResponseAction PageCaptureSaveAsMHTMLFunction::Run() {
  params_ = SaveAsMHTML::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params_);

  WebContents* web_contents = GetWebContents();
  if (!web_contents) {
    return RespondNow(Error(kTabClosedError));
  }

  std::string error;
  if (!CanCaptureCurrentPage(*web_contents, &error)) {
    return RespondNow(Error(std::move(error)));
  }
  // Store the document ID for the WebContents to check it hasn't changed by the
  // time we do the capture.
  document_id_ = ExtensionApiFrameIdMap::GetDocumentId(
      web_contents->GetPrimaryMainFrame());

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()}, base::BindOnce(&CreateTemporaryMHTMLFile),
      base::BindOnce(&PageCaptureSaveAsMHTMLFunction::TemporaryFileCreated,
                     this));
  return RespondLater();
}

bool PageCaptureSaveAsMHTMLFunction::CanCaptureFrame(
    content::RenderFrameHost* render_frame_host) const {
  CHECK(render_frame_host);
  CHECK(extension());
  auto* web_contents = WebContents::FromRenderFrameHost(render_frame_host);
  CHECK(web_contents);

  const url::Origin& origin = render_frame_host->GetLastCommittedOrigin();
  GURL check_url;
  const GURL& committed_url = render_frame_host->GetLastCommittedURL();
  if (render_frame_host->IsInPrimaryMainFrame() &&
      committed_url.SchemeIs(url::kDataScheme)) {
    // Top-level data: URLs must be checked as data: URLs so
    // CanCaptureVisiblePage enforces activeTab even if navigated from an
    // http/https initiator.
    check_url = committed_url;
  } else if (origin.opaque()) {
    const url::SchemeHostPort& precursor =
        origin.GetTupleOrPrecursorTupleIfOpaque();
    if (precursor.IsValid()) {
      check_url = precursor.GetURL();
    } else {
      check_url = committed_url;
    }
  } else {
    check_url = origin.GetURL();
  }

  // Special case: file:// URLs. `CanCaptureVisiblePage()` checks host
  // permissions for file:// URLs, which pageCapture does not require. Instead,
  // check enterprise policy restrictions and whether the extension has file
  // access enabled.
  if (check_url.SchemeIs(url::kFileScheme)) {
    if (extension()->location() != mojom::ManifestLocation::kComponent &&
        extension()->permissions_data()->IsPolicyBlockedHost(check_url)) {
      return false;
    }
    return util::AllowFileAccess(extension()->id(),
                                 web_contents->GetBrowserContext());
  }

  std::string unused_error;
  return extension()->permissions_data()->CanCaptureVisiblePage(
      check_url, sessions::SessionTabHelper::IdForTab(web_contents).id(),
      &unused_error, CaptureRequirement::kPageCapture);
}

bool PageCaptureSaveAsMHTMLFunction::CanCaptureCurrentPage(
    WebContents& web_contents,
    std::string* error) const {
  bool can_capture_page = CanCaptureFrame(web_contents.GetPrimaryMainFrame());
  if (!can_capture_page && error) {
    *error = kPageCaptureNotAllowed;
  }
  return can_capture_page;
}

void PageCaptureSaveAsMHTMLFunction::TemporaryFileCreated(
    storage::ScopedFile temp_file) {
  if (temp_file.path().empty()) {
    ReturnFailure(kTemporaryFileError);
    return;
  }
  mhtml_file_ = std::move(temp_file);
  if (test_delegate_) {
    test_delegate_->OnTemporaryFileCreated(&mhtml_file_);
  }

  WebContents* web_contents = GetWebContents();
  if (!web_contents) {
    ReturnFailure(kTabClosedError);
    return;
  }
  if (document_id_ != ExtensionApiFrameIdMap::GetDocumentId(
                          web_contents->GetPrimaryMainFrame())) {
    ReturnFailure(kTabNavigatedError);
    return;
  }

  std::string error;
  if (!CanCaptureCurrentPage(*web_contents, &error)) {
    ReturnFailure(error);
    return;
  }

  content::MHTMLGenerationParams params(mhtml_file_.path());
  params.frame_filter = base::BindRepeating(
      &PageCaptureSaveAsMHTMLFunction::CanCaptureFrame, this);
  web_contents->GenerateMHTML(
      params,
      base::BindOnce(&PageCaptureSaveAsMHTMLFunction::MHTMLGenerated, this));
}

void PageCaptureSaveAsMHTMLFunction::MHTMLGenerated(int64_t mhtml_file_size) {
  if (mhtml_file_size <= 0) {
    ReturnFailure(kMHTMLGenerationFailedError);
    return;
  }

  if (mhtml_file_size > std::numeric_limits<int>::max()) {
    ReturnFailure(kFileTooBigError);
    return;
  }

  ReturnSuccess(mhtml_file_size);
}

void PageCaptureSaveAsMHTMLFunction::ReturnFailure(const std::string& error) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  Respond(Error(error));
}

void PageCaptureSaveAsMHTMLFunction::ReturnSuccess(int file_size) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);

  WebContents* web_contents = GetWebContents();
  if (!web_contents) {
    ReturnFailure(kTabClosedError);
    return;
  }

  browser_context()->CreateTempFileBackedBlob(
      std::move(mhtml_file_),
      base::ByteSize(base::checked_cast<uint64_t>(file_size)), "",
      base::BindOnce(&PageCaptureSaveAsMHTMLFunction::OnBlobCreated, this));
}

void PageCaptureSaveAsMHTMLFunction::OnBlobCreated(
    std::unique_ptr<content::BlobHandle> blob) {
  if (!blob) {
    ReturnFailure(kMHTMLGenerationFailedError);
    return;
  }
  std::vector<blink::mojom::SerializedBlobPtr> blobs;
  blobs.push_back(blob->Serialize());
  SetTransferredBlobs(std::move(blobs));
  Respond(NoArguments());
}

WebContents* PageCaptureSaveAsMHTMLFunction::GetWebContents() const {
  // `browser_context()` is null once the function has been shut down, which
  // can happen while waiting for an async step.
  if (!browser_context()) {
    return nullptr;
  }
  content::WebContents* web_contents = nullptr;
  if (!ExtensionsBrowserClient::Get()->IsValidTabId(
          browser_context(), params_->details.tab_id,
          include_incognito_information(), &web_contents)) {
    return nullptr;
  }
  return web_contents;
}

}  // namespace extensions
