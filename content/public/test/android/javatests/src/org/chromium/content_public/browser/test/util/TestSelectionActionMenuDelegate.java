// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.util;

import android.content.pm.ResolveInfo;

import org.chromium.build.annotations.NullMarked;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionMenuItem;

import java.util.ArrayList;
import java.util.List;

/** A placeholder {@link SelectionActionMenuDelegate} to be used with tests. */
@NullMarked
public class TestSelectionActionMenuDelegate implements SelectionActionMenuDelegate {

    @Override
    public List<SelectionMenuItem> getAdditionalMenuItems(
            int menuType,
            boolean isSelectionPassword,
            boolean isSelectionReadOnly,
            String selectedText) {
        return new ArrayList<>();
    }

    @Override
    public List<ResolveInfo> filterTextProcessingActivities(
            int menuType, List<ResolveInfo> activities) {
        return activities;
    }

    @Override
    public boolean canReuseCachedSelectionMenu(int menuType) {
        return true;
    }
}
