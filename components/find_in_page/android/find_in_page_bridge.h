// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_
#define COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_

#include <jni.h>

#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "components/find_in_page/find_types.h"
#include "content/public/browser/web_contents.h"

namespace find_in_page {

class FindInPageBridge {
 public:
  explicit FindInPageBridge(
      const base::android::JavaRef<jobject>& j_web_contents);

  FindInPageBridge(const FindInPageBridge&) = delete;
  FindInPageBridge& operator=(const FindInPageBridge&) = delete;

  void StartFinding(JNIEnv* env,
                    const base::android::JavaRef<jstring>& search_string,
                    bool forward_direction,
                    bool case_sensitive);

  void StopFinding(JNIEnv* env, SelectionAction selection_action);

  base::android::ScopedJavaLocalRef<jstring> GetPreviousFindText(JNIEnv* env);

  void RequestFindMatchRects(JNIEnv* env, int32_t current_version);

  void ActivateNearestFindResult(JNIEnv* env, float x, float y);

  void ActivateFindInPageResultForAccessibility(JNIEnv* env);

 private:
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace find_in_page

#endif  // COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_
