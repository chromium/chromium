// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_INFO_ANDROID_CONNECTION_SECURITY_CONTROLLER_ANDROID_H_
#define COMPONENTS_PAGE_INFO_ANDROID_CONNECTION_SECURITY_CONTROLLER_ANDROID_H_

#include <memory>

#include "components/page_info/android/jni_headers/PageInfoConnectionSecurityController_shared_jni.h"
#include "components/page_info/page_info.h"
#include "components/page_info/page_info_ui.h"
#include "page_info_client.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

// ConnectionSecurityControllerAndroid is the C++ half of
// PageInfoConnectionSecurityController (in Java). It handles getting the
// identity info (reusing the same logic from desktop for which icons and
// strings to display instead of reimplementing that in Java) and it handles
// when the user revokes the decision to bypass SSL errors (which can only be
// handled in C++).
class ConnectionSecurityControllerAndroid : public PageInfoUI {
 public:
  ConnectionSecurityControllerAndroid(
      jni_zero::JavaRef<JPageInfoConnectionSecurityController> java_page_info,
      content::WebContents* web_contents,
      PageInfo::Surface surface = PageInfo::Surface::kDefault);
  ConnectionSecurityControllerAndroid(
      const ConnectionSecurityControllerAndroid&) = delete;
  ConnectionSecurityControllerAndroid& operator=(
      const ConnectionSecurityControllerAndroid&) = delete;
  ~ConnectionSecurityControllerAndroid() override;

  // PageInfoUI implementation
  void SetIdentityInfo(const IdentityInfo& identity_info) override;

  void LoadIdentityInfo();

  void ResetCertDecisions();

 private:
  std::unique_ptr<PageInfo> presenter_;
  raw_ptr<page_info::PageInfoClient> page_info_client_;
  jni_zero::ScopedJavaGlobalRef<JPageInfoConnectionSecurityController>
      controller_jobject_;
};

#endif  // COMPONENTS_PAGE_INFO_ANDROID_CONNECTION_SECURITY_CONTROLLER_ANDROID_H_
