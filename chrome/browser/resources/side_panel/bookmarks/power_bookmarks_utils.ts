// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BookmarksTreeNode} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

export function getFolderLabel(folder: BookmarksTreeNode|undefined): string {
  if (folder && folder.id !== loadTimeData.getString('otherBookmarksId') &&
    folder.id !== loadTimeData.getString('mobileBookmarksId')) {
    return folder.title;
  } else {
    return loadTimeData.getString('allBookmarks');
  }
}
