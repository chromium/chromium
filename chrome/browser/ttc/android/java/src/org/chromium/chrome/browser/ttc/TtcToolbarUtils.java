// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;

/** TTC's state in the toolbar. */
@NullMarked
public final class TtcToolbarUtils {
    private TtcToolbarUtils() {}

    /**
     * Returns whether TTC is pinned to the toolbar. There's no separate pin: TTC is pinned when the
     * user chooses it as the toolbar shortcut.
     */
    public static boolean isPinnedToToolbar() {
        return AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled()
                && AdaptiveToolbarPrefs.getCustomizationSetting()
                        == AdaptiveToolbarButtonVariant.TTC;
    }
}
