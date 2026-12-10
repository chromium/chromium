// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_

#include <string>

#include "chrome/browser/extensions/api/glic_private/glic_private_function_base.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "components/tabs/public/tab_interface.h"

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

 protected:
  ~GlicPrivateGetContextFromTabFunction() override;
  ResponseAction Run() override;

 private:
  void OnContextFetched(std::string document_id,
                        glic::InstanceId expected_instance_id,
                        tabs::TabHandle tab_handle,
                        glic::GlicGetContextResult result);
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_API_H_
