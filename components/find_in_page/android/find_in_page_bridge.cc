// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/find_in_page/android/find_in_page_bridge.h"

#include <string>
#include <utility>

#include "base/android/jni_string.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/find_in_page/find_types.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/find_in_page/android/jni_headers/FindInPageBridge_jni.h"

namespace find_in_page {

FindInPageBridge::FindInPageBridge(content::WebContents* web_contents)
    : web_contents_(web_contents) {}

void FindInPageBridge::StartFinding(std::u16string&& search_string,
                                    bool forward_direction,
                                    bool case_sensitive) {
  find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->StartFinding(std::move(search_string), forward_direction,
                     case_sensitive, /*find_match=*/true);
}

void FindInPageBridge::StopFinding(SelectionAction selection_action) {
  find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->StopFinding(selection_action);
}

std::u16string FindInPageBridge::GetPreviousFindText() {
  return find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->previous_find_text();
}

void FindInPageBridge::RequestFindMatchRects(int32_t current_version) {
  find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->RequestFindMatchRects(current_version);
}

void FindInPageBridge::ActivateNearestFindResult(float x, float y) {
  find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->ActivateNearestFindResult(x, y);
}

void FindInPageBridge::ActivateFindInPageResultForAccessibility() {
  find_in_page::FindTabHelper::FromWebContents(web_contents_)
      ->ActivateFindInPageResultForAccessibility();
}

// static
static jni_zero::JniUniquePtr<FindInPageBridge> JNI_FindInPageBridge_Init(
    content::WebContents* web_contents) {
  return jni_zero::MakeUnique<FindInPageBridge>(web_contents);
}

}  // namespace find_in_page

DEFINE_JNI(FindInPageBridge)
