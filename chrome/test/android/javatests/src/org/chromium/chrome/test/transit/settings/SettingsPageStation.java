// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.build.NullUtil.assertNonNull;

import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.settings.SettingsPage;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.NativePageCondition;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

/** A {@link CtaPageStation} showing a {@link SettingsPage} in a tab. */
@NullMarked
public class SettingsPageStation extends CtaPageStation {
    public final ViewElement<UrlBar> urlBarElement;
    public final Element<SettingsPage> nativePageElement;

    protected SettingsPageStation(Config config) {
        super(config.withIncognito(false));
        urlBarElement = declareView(URL_BAR, ViewElement.unscopedOption());
        nativePageElement =
                declareEnterConditionAsElement(
                        new NativePageCondition<>(SettingsPage.class, loadedTabElement));
        // Wait for the settings tab navigation to commit. TabImpl attaches SettingsPage
        // synchronously in loadUrl(), and handleDidFinishNavigation() later calls
        // SettingsPage.updateForUrl(), which exits search if opened before commit.
        declareEnterCondition(
                SimpleConditions.uiThreadCondition(
                        "Committed Settings URL",
                        loadedTabElement,
                        tab -> {
                            WebContents webContents = assertNonNull(tab).getWebContents();
                            GURL url =
                                    webContents != null ? webContents.getLastCommittedUrl() : null;
                            return whether(
                                    url != null
                                            && UrlUtilities.isChromeScheme(url)
                                            && UrlConstants.SETTINGS_HOST.equals(url.getHost()),
                                    "Committed URL: \"%s\"",
                                    url != null ? url.getSpec() : "null");
                        }));
    }

    @Override
    protected TripBuilder clickUrlBarOrSearchBarTo() {
        return urlBarElement.clickTo();
    }

    public static Builder<SettingsPageStation> newBuilder() {
        return new Builder<>(SettingsPageStation::new);
    }
}
