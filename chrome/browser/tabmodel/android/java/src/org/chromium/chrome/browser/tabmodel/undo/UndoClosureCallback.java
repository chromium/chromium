// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.undo;

import android.util.SparseIntArray;

import org.chromium.build.annotations.NullMarked;

/** Callback invoked when a tab closure is undone. */
@FunctionalInterface
@NullMarked
public interface UndoClosureCallback {
    /**
     * Called after the closed tabs are restored on undo.
     *
     * @param oldToNewTabIds Mapping from pre-close {@code @TabId} to restored {@code @TabId} for
     *     each restored tab; tabs that were not restored (those whose restored ID was {@code
     *     Tab.INVALID_TAB_ID}) are omitted.
     */
    void onUndo(SparseIntArray oldToNewTabIds);
}
