// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_APC_PRIVATE_APC_PRIVATE_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_APC_PRIVATE_APC_PRIVATE_API_H_

#include <memory>
#include <optional>
#include <string>

#include "base/types/expected.h"
#include "base/values.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/screenshot_access.h"
#include "extensions/buildflags/buildflags.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-forward.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace content {
class WebContents;
}

namespace extensions {

// Captures Annotated Page Content (APC), a viewport screenshot, or both for
// the allowlisted APC Debugging Extension.
class ApcPrivateGetApcSnapshotFunction : public ExtensionFunction {
 public:
  ApcPrivateGetApcSnapshotFunction();

  ApcPrivateGetApcSnapshotFunction(const ApcPrivateGetApcSnapshotFunction&) =
      delete;
  ApcPrivateGetApcSnapshotFunction& operator=(
      const ApcPrivateGetApcSnapshotFunction&) = delete;

 protected:
  ~ApcPrivateGetApcSnapshotFunction() override;

  // ExtensionFunction:
  bool PreRunValidation(std::string* error) override;
  ResponseAction Run() override;

  // Resolves the target tab in the caller's regular profile. Virtual so unit
  // tests can supply a WebContents without a browser window.
  virtual content::WebContents* GetTabById(int tab_id);

  // Checks screenshot preferences and DLP restrictions. Virtual so unit tests
  // can simulate restrictions changing during capture.
  virtual base::expected<void, ScreenshotAccessError> CheckScreenshotAccess(
      content::WebContents* web_contents) const;

  // Fetches page content and any requested screenshot. Virtual so unit tests
  // can control completion, failures, and changes to the page during capture.
  virtual void FetchSnapshot(
      content::WebContents* web_contents,
      const page_content_annotations::FetchPageContextOptions& options,
      page_content_annotations::FetchPageContextResultCallback callback);

 private:
  class PageGuard;

  std::optional<std::string> GetPageValidationError(bool capture_screenshot);

  // Configures Annotated Page Content extraction and optional lossless viewport
  // capture, then starts the fetch with asynchronous completion.
  // Screenshot-only requests also extract Annotated Page Content for redaction.
  void StartSnapshot(content::WebContents* web_contents,
                     bool capture_apc,
                     bool capture_screenshot,
                     blink::mojom::AIPageContentOptionsPtr apc_options);

  // Handles fetch errors or starts serialization on a worker thread.
  void OnSnapshotFetched(
      bool capture_apc,
      bool capture_screenshot,
      page_content_annotations::FetchPageContextResultCallbackArg result);

  // Rechecks page validity and permissions before returning serialized data.
  void OnSnapshotSerialized(
      bool capture_screenshot,
      base::expected<base::ListValue, std::string> result);

  std::unique_ptr<PageGuard> page_guard_;

  DECLARE_EXTENSION_FUNCTION("apcPrivate.getApcSnapshot",
                             APCPRIVATE_GETAPCSNAPSHOT)
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_APC_PRIVATE_APC_PRIVATE_API_H_
