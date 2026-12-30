// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_
#define COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_

#include <cstdint>
#include <string>

#include "base/memory/raw_ptr.h"
#include "components/find_in_page/find_types.h"
#include "content/public/browser/web_contents.h"

namespace find_in_page {

class FindInPageBridge {
 public:
  explicit FindInPageBridge(content::WebContents* web_contents);

  FindInPageBridge(const FindInPageBridge&) = delete;
  FindInPageBridge& operator=(const FindInPageBridge&) = delete;

  void StartFinding(std::u16string&& search_string,
                    bool forward_direction,
                    bool case_sensitive);

  void StopFinding(SelectionAction selection_action);

  std::u16string GetPreviousFindText();

  void RequestFindMatchRects(int32_t current_version);

  void ActivateNearestFindResult(float x, float y);

  void ActivateFindInPageResultForAccessibility();

 private:
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace find_in_page

#endif  // COMPONENTS_FIND_IN_PAGE_ANDROID_FIND_IN_PAGE_BRIDGE_H_
