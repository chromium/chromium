// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static org.chromium.base.test.transit.Condition.awaiting;
import static org.chromium.base.test.transit.Condition.fulfilled;
import static org.chromium.base.test.transit.Condition.whether;

import org.chromium.base.TriState;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Station;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.transit.page.PageLoadedCondition;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

/**
 * The Activity hosting a Settings screen.
 *
 * <p>The Settings contents are modeled by a {@link SettingsFacility}; prefer {@link
 * SettingsFacility#showing(Class)} to enter both together.
 */
public class SettingsStation extends Station<ChromeBaseAppCompatActivity> {
    @SuppressWarnings("unchecked")
    public SettingsStation() {
        super(
                (Class<ChromeBaseAppCompatActivity>)
                        (SettingsInTab.shouldOpenSettingsInTab()
                                ? ChromeBaseAppCompatActivity.class
                                : SettingsActivity.class));
        if (SettingsInTab.shouldOpenSettingsInTab()) {
            // TODO(crbug.com/521895796): Model Settings in a tab as a page Station.
            mActivityElement.allowSubclasses();
            // Wait for the settings tab navigation to commit and finish loading. TabImpl attaches
            // SettingsPage synchronously in loadUrl(), and handleDidFinishNavigation() later calls
            // SettingsPage.updateForUrl(), which exits search if opened before commit.
            declareElementFactory(
                    mActivityElement,
                    delayedElements -> {
                        if (!(mActivityElement.value() instanceof ChromeActivity)) {
                            return;
                        }
                        Element<Tab> settingsTab =
                                delayedElements.declareEnterConditionAsElement(
                                        SimpleConditions.uiThreadConditionWithResult(
                                                "Activity tab showing SettingsPage",
                                                mActivityElement,
                                                activity -> {
                                                    ChromeActivity chromeActivity =
                                                            (ChromeActivity) activity;
                                                    Tab tab =
                                                            chromeActivity.areTabModelsInitialized()
                                                                    ? chromeActivity
                                                                            .getTabModelSelector()
                                                                            .getCurrentTab()
                                                                    : null;
                                                    return tab != null
                                                                    && tab.getNativePage()
                                                                            instanceof SettingsPage
                                                            ? fulfilled().withResult(tab)
                                                            : awaiting(
                                                                            "Waiting for"
                                                                                + " SettingsPage"
                                                                                + " tab")
                                                                    .withoutResult();
                                                }));
                        Element<Tab> loadedTab =
                                delayedElements.declareEnterConditionAsElement(
                                        new PageLoadedCondition(settingsTab, TriState.NOT_SET));
                        delayedElements.declareEnterCondition(
                                SimpleConditions.uiThreadCondition(
                                        "Committed Settings URL",
                                        loadedTab,
                                        tab -> {
                                            WebContents webContents = tab.getWebContents();
                                            GURL url =
                                                    webContents != null
                                                            ? webContents.getLastCommittedUrl()
                                                            : null;
                                            return whether(
                                                    url != null
                                                            && UrlUtilities.isChromeScheme(url)
                                                            && UrlConstants.SETTINGS_HOST.equals(
                                                                    url.getHost()),
                                                    "Committed URL: \"%s\"",
                                                    url != null ? url.getSpec() : "null");
                                        }));
                    });
        }
    }
}
