// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_

#include <memory>
#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_function_base.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/weak_document_ptr.h"
#include "google_apis/gaia/core_account_id.h"
#include "url/gurl.h"

namespace optimization_guide {
class PageContextEligibility;
}  // namespace optimization_guide

namespace extensions {

class GlicPrivateOpenPinnedTabPickerFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.openPinnedTabPicker",
                             GLICPRIVATE_OPENPINNEDTABPICKER)

  GlicPrivateOpenPinnedTabPickerFunction();
  GlicPrivateOpenPinnedTabPickerFunction(
      const GlicPrivateOpenPinnedTabPickerFunction&) = delete;
  GlicPrivateOpenPinnedTabPickerFunction& operator=(
      const GlicPrivateOpenPinnedTabPickerFunction&) = delete;

 protected:
  ~GlicPrivateOpenPinnedTabPickerFunction() override;
  ResponseAction Run() override;
};

class GlicPrivateGetEmbedderDocumentIdFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getEmbedderDocumentId",
                             GLICPRIVATE_GETEMBEDDERDOCUMENTID)

  GlicPrivateGetEmbedderDocumentIdFunction();
  GlicPrivateGetEmbedderDocumentIdFunction(
      const GlicPrivateGetEmbedderDocumentIdFunction&) = delete;
  GlicPrivateGetEmbedderDocumentIdFunction& operator=(
      const GlicPrivateGetEmbedderDocumentIdFunction&) = delete;

 protected:
  ~GlicPrivateGetEmbedderDocumentIdFunction() override;
  bool AllowsTabPickerSubframe() const override;
  ResponseAction Run() override;
};

class GlicPrivateGetPinCandidatesFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getPinCandidates",
                             GLICPRIVATE_GETPINCANDIDATES)

  GlicPrivateGetPinCandidatesFunction();
  GlicPrivateGetPinCandidatesFunction(
      const GlicPrivateGetPinCandidatesFunction&) = delete;
  GlicPrivateGetPinCandidatesFunction& operator=(
      const GlicPrivateGetPinCandidatesFunction&) = delete;

 protected:
  ~GlicPrivateGetPinCandidatesFunction() override;
  bool AllowsTabPickerSubframe() const override;
  ResponseAction Run() override;
};

class GlicPrivatePinTabsFunction : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.pinTabs", GLICPRIVATE_PINTABS)

  GlicPrivatePinTabsFunction();
  GlicPrivatePinTabsFunction(const GlicPrivatePinTabsFunction&) = delete;
  GlicPrivatePinTabsFunction& operator=(const GlicPrivatePinTabsFunction&) =
      delete;

 protected:
  ~GlicPrivatePinTabsFunction() override;
  bool AllowsTabPickerSubframe() const override;
  ResponseAction Run() override;
};

class GlicPrivateGetPinnedTabsFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getPinnedTabs",
                             GLICPRIVATE_GETPINNEDTABS)

  GlicPrivateGetPinnedTabsFunction();
  GlicPrivateGetPinnedTabsFunction(const GlicPrivateGetPinnedTabsFunction&) =
      delete;
  GlicPrivateGetPinnedTabsFunction& operator=(
      const GlicPrivateGetPinnedTabsFunction&) = delete;

 protected:
  ~GlicPrivateGetPinnedTabsFunction() override;
  bool AllowsTabPickerSubframe() const override;
  ResponseAction Run() override;
};

class GlicPrivateGetTabFaviconByIdFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getTabFaviconById",
                             GLICPRIVATE_GETTABFAVICONBYID)

  GlicPrivateGetTabFaviconByIdFunction();
  GlicPrivateGetTabFaviconByIdFunction(
      const GlicPrivateGetTabFaviconByIdFunction&) = delete;
  GlicPrivateGetTabFaviconByIdFunction& operator=(
      const GlicPrivateGetTabFaviconByIdFunction&) = delete;

 protected:
  ~GlicPrivateGetTabFaviconByIdFunction() override;
  ResponseAction Run() override;
};

class GlicPrivateUnpinTabsFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.unpinTabs", GLICPRIVATE_UNPINTABS)

  GlicPrivateUnpinTabsFunction();
  GlicPrivateUnpinTabsFunction(const GlicPrivateUnpinTabsFunction&) = delete;
  GlicPrivateUnpinTabsFunction& operator=(const GlicPrivateUnpinTabsFunction&) =
      delete;

 protected:
  ~GlicPrivateUnpinTabsFunction() override;
  bool AllowsTabPickerSubframe() const override;
  ResponseAction Run() override;
};

class GlicPrivateUnpinAllTabsFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.unpinAllTabs",
                             GLICPRIVATE_UNPINALLTABS)

  GlicPrivateUnpinAllTabsFunction();
  GlicPrivateUnpinAllTabsFunction(const GlicPrivateUnpinAllTabsFunction&) =
      delete;
  GlicPrivateUnpinAllTabsFunction& operator=(
      const GlicPrivateUnpinAllTabsFunction&) = delete;

 protected:
  ~GlicPrivateUnpinAllTabsFunction() override;
  ResponseAction Run() override;
};

class GlicPrivateGetContextFromTabFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getContextFromTab",
                             GLICPRIVATE_GETCONTEXTFROMTAB)

  GlicPrivateGetContextFromTabFunction();
  GlicPrivateGetContextFromTabFunction(
      const GlicPrivateGetContextFromTabFunction&) = delete;
  GlicPrivateGetContextFromTabFunction& operator=(
      const GlicPrivateGetContextFromTabFunction&) = delete;

  // Test-only hook invoked when async tab context extraction completes, right
  // before `ValidatePostAsyncState()`. The callback receives a `resume` closure
  // that finishes `OnContextFetched()`.
  using ContextFetchedPauseCallback =
      base::RepeatingCallback<void(base::OnceClosure resume)>;
  [[nodiscard]] static base::AutoReset<ContextFetchedPauseCallback>
  SetOnBeforeContextFetchedValidationForTesting(
      ContextFetchedPauseCallback callback);

 protected:
  ~GlicPrivateGetContextFromTabFunction() override;
  ResponseAction Run() override;
  void OnBrowserContextShutdown() override;

 private:
  struct RequestSnapshot {
    RequestSnapshot();
    ~RequestSnapshot();
    RequestSnapshot(RequestSnapshot&&);
    RequestSnapshot& operator=(RequestSnapshot&&);

    std::string document_id;
    glic::InstanceId expected_instance_id;
    CoreAccountId expected_account_id;
    tabs::TabHandle tab_handle;
    base::UnguessableToken tab_token;
    content::WeakDocumentPtr expected_document;
    GURL initial_url;
    bool include_annotated_page_content = true;
  };

  base::expected<tabs::TabInterface*, std::string> ValidatePostAsyncState()
      const;
  void ClearPendingAsyncState();

  void OnContextFetched(glic::GlicGetContextResult result);
  void ContinueOnContextFetched(glic::GlicGetContextResult result);
  void OnPageContextEligibilityLoaded(
      optimization_guide::PageContextEligibility* eligibility_api);
  void OnPageContextEligibilityCallbackDropped();
  void MaybeCompleteRequest();

  RequestSnapshot snapshot_;
  std::optional<glic::GlicGetContextResult> pending_result_;
  bool context_fetched_ = false;
  bool eligibility_loaded_ = false;
  raw_ptr<optimization_guide::PageContextEligibility> eligibility_api_ =
      nullptr;
  scoped_refptr<GlicPrivateGetContextFromTabFunction> async_keep_alive_;
  base::WeakPtrFactory<GlicPrivateGetContextFromTabFunction> weak_ptr_factory_{
      this};
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_
