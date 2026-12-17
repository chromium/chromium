// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SPLIT_TABS_SPLIT_UPDATE_TYPE_H_
#define COMPONENTS_SPLIT_TABS_SPLIT_UPDATE_TYPE_H_

namespace split_tabs {

// Specifies how to update an existing Split View with another tab.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.split_tabs
enum class SplitUpdateType {
  // Replaces a tab in the Split View with another tab and closes the replaced
  // tab without undo.
  kReplace,

  // Exchanges the positions, group membership, and pinned state of a tab in the
  // Split View and another tab, keeping both tabs open.
  kSwap,
};

}  // namespace split_tabs

#endif  // COMPONENTS_SPLIT_TABS_SPLIT_UPDATE_TYPE_H_
