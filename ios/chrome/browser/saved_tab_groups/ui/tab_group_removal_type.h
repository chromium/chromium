// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_TAB_GROUP_REMOVAL_TYPE_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_TAB_GROUP_REMOVAL_TYPE_H_

// The ways a tab group can be removed.
enum class TabGroupRemovalType {
  kUngroup,
  kDelete,
  kLeaveShared,
  kDeleteShared,
};

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_TAB_GROUP_REMOVAL_TYPE_H_
