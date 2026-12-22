// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_INFO_ANDROID_PAGE_INFO_CONTROLLER_ANDROID_H_
#define COMPONENTS_PAGE_INFO_ANDROID_PAGE_INFO_CONTROLLER_ANDROID_H_

#include <stdint.h>

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/page_info/android/jni_headers/PageInfoController_shared_jni.h"
#include "components/page_info/page_info.h"
#include "components/page_info/page_info_ui.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

// Android implementation of the page info UI.
class PageInfoControllerAndroid : public PageInfoUI {
 public:
  PageInfoControllerAndroid(
      jni_zero::JavaRef<JPageInfoController> java_page_info,
      content::WebContents* web_contents,
      PageInfo::Surface surface = PageInfo::Surface::kDefault);

  PageInfoControllerAndroid(const PageInfoControllerAndroid&) = delete;
  PageInfoControllerAndroid& operator=(const PageInfoControllerAndroid&) =
      delete;

  ~PageInfoControllerAndroid() override;
  void RecordPageInfoAction(int32_t action);
  void UpdatePermissions();

  void OnSuspiciousSiteBackToSafety();
  void OnSuspiciousSiteMarkAsSafe();
  void OpenSafeBrowsingHelpCenter();
  void SetIsSuspiciousSite(bool is_suspicious_site);

  // PageInfoUI implementations.
  void SetPermissionInfo(const PermissionInfoList& permission_info_list,
                         ChosenObjectInfoList chosen_object_info_list) override;
  void SetIdentityInfo(const IdentityInfo& identity_info) override;
  void SetPageFeatureInfo(const PageFeatureInfo& info) override;

 private:
  // Returns an optional value which is set if this permission should be
  // displayed in Page Info. Most permissions will only be displayed if they are
  // set to some non-default value, but there are some permissions which require
  // customized behavior.
  std::optional<PermissionSetting> GetSettingToDisplay(
      const PageInfo::PermissionInfo& permission);

  // The presenter that controlls the Page Info UI.
  std::unique_ptr<PageInfo> presenter_;

  // The java prompt implementation.
  jni_zero::ScopedJavaGlobalRef<JPageInfoController> controller_jobject_;

  GURL url_;

  raw_ptr<content::WebContents> web_contents_;

  bool is_suspicious_site_ = false;
};

#endif  // COMPONENTS_PAGE_INFO_ANDROID_PAGE_INFO_CONTROLLER_ANDROID_H_
