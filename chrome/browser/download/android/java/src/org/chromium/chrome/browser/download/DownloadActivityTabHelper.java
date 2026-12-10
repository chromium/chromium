// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;

/** Queries tabbed-activity state from modular download utilities. */
@NullMarked
public interface DownloadActivityTabHelper {
    /**
     * Returns whether {@code activity} is a tabbed Chrome activity.
     *
     * @param activity Activity to inspect.
     * @return True if {@code activity} is a tabbed Chrome activity.
     */
    boolean isTabbedActivity(Activity activity);

    /**
     * Returns the current tab of a tabbed Chrome activity, or {@code null} if unavailable.
     *
     * @param activity Tabbed Chrome activity.
     * @return The current {@link Tab}, or {@code null}.
     */
    @Nullable Tab getActivityTab(Activity activity);

    /**
     * Returns whether a tabbed Chrome activity is running in tablet mode.
     *
     * @param activity Tabbed Chrome activity.
     * @return True if {@code activity} is running in tablet mode.
     */
    boolean isTablet(Activity activity);
}
