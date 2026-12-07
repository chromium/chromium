// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import org.chromium.build.annotations.NullMarked;

/** Shared Custom Tabs {@link android.content.Intent} extra constants and helpers. */
@NullMarked
public final class CustomTabsIntentUtils {
    /**
     * Extra that indicates the type of UI the Custom Tab should use (see {@code
     * BrowserServicesIntentDataProvider.CustomTabsUiType}).
     */
    public static final String EXTRA_UI_TYPE =
            "org.chromium.chrome.browser.customtabs.EXTRA_UI_TYPE";

    private CustomTabsIntentUtils() {}
}
