// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.toolbar;

import org.chromium.base.test.transit.ViewElement;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.test.transit.page.CtaPageStation;

/**
 * The browsing toolbar with the URL bar shown in it.
 *
 * <p>The default toolbar of pages that show the URL bar in the toolbar, like {@code
 * IncognitoNewTabPageStation}. Web pages show it too, while the regular NTP on phones shows the
 * fake search box instead.
 */
@NullMarked
public class ToolbarWithUrlBarFacility extends ToolbarFacility {
    public final ViewElement<UrlBar> urlBarElement;

    public ToolbarWithUrlBarFacility() {
        urlBarElement = declareView(CtaPageStation.URL_BAR);
    }
}
