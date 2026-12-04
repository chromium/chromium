// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.content_public.browser.LoadUrlParams;

/**
 * Instrumentation tests for {@link SplitViewFactory} and {@link
 * SplitViewWebContentsContextMenuCoordinatorImpl}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
@Batch(Batch.PER_CLASS)
public class SplitViewWebContentsContextMenuCoordinatorTest {
    private static final String TEST_PATH = "/chrome/test/data/android/ok.txt";

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private ChromeTabbedActivity mActivity;
    private WebPageStation mInitialPageStation;
    private TabModel mTabModel;

    @Before
    public void setUp() {
        mInitialPageStation = mActivityTestRule.startOnBlankPage();
        mActivity = mActivityTestRule.getActivity();
        mTabModel = mActivity.getTabModelSelector().getModel(/* incognito= */ false);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testCreateWebContentsContextMenuCoordinator_FeatureDisabled() {
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> SplitViewFactory.createWebContentsContextMenuCoordinator(mActivity)));
    }

    @Test
    @MediumTest
    public void testShouldShowOpenInSplitView_ChecksTabState() {
        Tab liveTab = mInitialPageStation.getTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Setup: create coordinator via factory and a second tab to close.
                    SplitViewWebContentsContextMenuCoordinator coordinator =
                            SplitViewFactory.createWebContentsContextMenuCoordinator(mActivity);
                    assertNotNull(coordinator);
                    Tab tabToClose =
                            mTabModel
                                    .getTabCreator()
                                    .createNewTab(
                                            new LoadUrlParams("about:blank"),
                                            TabLaunchType.FROM_CHROME_UI,
                                            /* parent= */ null);
                    assertNotNull(tabToClose);

                    // Act & Verify: live tab is eligible.
                    assertTrue(coordinator.shouldShowOpenInSplitView(liveTab));

                    // Act & Verify: closing tab is ineligible.
                    mTabModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tabToClose).allowUndo(true).build(),
                                    /* allowDialog= */ false);
                    try {
                        assertTrue(tabToClose.isClosing());
                        assertFalse(coordinator.shouldShowOpenInSplitView(tabToClose));
                    } finally {
                        mTabModel.commitTabClosure(tabToClose.getId());
                    }

                    // Verify: destroyed tab is ineligible.
                    assertTrue(tabToClose.isDestroyed());
                    assertFalse(coordinator.shouldShowOpenInSplitView(tabToClose));
                });
    }

    @Test
    @MediumTest
    public void testOpenInSplitView_CreatesSplit() {
        // Setup.
        String testUrl = mActivityTestRule.getTestServer().getURL(TEST_PATH);
        Tab sourceTab = mInitialPageStation.getTab();

        // Act: create coordinator via factory and open URL in Split View.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SplitViewWebContentsContextMenuCoordinator coordinator =
                            SplitViewFactory.createWebContentsContextMenuCoordinator(mActivity);
                    assertNotNull(coordinator);
                    coordinator.openInSplitView(sourceTab, mTabModel, new LoadUrlParams(testUrl));
                });

        // Verify: sourceTab is paired with a new tab navigated to the requested URL.
        SplitTabId splitId = ThreadUtils.runOnUiThreadBlocking(sourceTab::getSplitTabId);
        assertNotNull(splitId);
        SplitTabData splitData =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModel.getSplitTabData(splitId));
        assertNotNull(splitData);
        assertEquals(2, splitData.tabs.size());
        assertEquals(sourceTab, splitData.tabs.get(0));
        Tab newTab = splitData.tabs.get(1);
        CriteriaHelper.pollUiThread(
                () -> testUrl.equals(newTab.getUrl().getSpec()),
                "New split tab did not navigate to the requested URL.");
    }
}
