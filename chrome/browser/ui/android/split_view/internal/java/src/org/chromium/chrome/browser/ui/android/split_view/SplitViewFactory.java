// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Flag-guarded factory for creating Android Split View Feature Layer coordinators. */
@NullMarked
public final class SplitViewFactory {
    private SplitViewFactory() {}

    /**
     * Creates a {@link SplitViewWebContentsContextMenuCoordinator} if Android Split View is
     * enabled.
     *
     * @param activity The hosting {@link Activity}.
     * @return The newly created coordinator, or {@code null} if Split View is disabled.
     */
    public static @Nullable SplitViewWebContentsContextMenuCoordinator
            createWebContentsContextMenuCoordinator(Activity activity) {
        if (!SplitViewEnabledFn.isEnabled()) {
            return null;
        }
        return new SplitViewWebContentsContextMenuCoordinatorImpl(
                new SplitViewController(activity));
    }
}
