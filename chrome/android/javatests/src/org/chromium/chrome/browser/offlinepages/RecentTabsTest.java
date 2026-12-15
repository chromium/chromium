// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.offlinepages;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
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
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.net.NetworkChangeNotifier;

/** Integration tests for the Last 1 feature of Offline Pages. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class RecentTabsTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private static final String TEST_PAGE = "/chrome/test/data/android/about.html";

    private String mTestPage;

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Ensure we start in an offline state.
                    NetworkChangeNotifier.forceConnectivityState(false);
                    if (!NetworkChangeNotifier.isInitialized()) {
                        NetworkChangeNotifier.init();
                    }
                });

        mTestPage = mActivityTestRule.getTestServer().getURL(TEST_PAGE);
        mActivityTestRule.startOnBlankPage();
    }

    @Test
    @CommandLineFlags.Add("short-offline-page-snapshot-delay-for-test")
    @MediumTest
    public void testLastNPageSavedWhenTabSwitched() throws Exception {
        // The tab of interest.
        Tab tab = mActivityTestRule.loadUrlInNewTab(mTestPage);

        final ClientId firstTabClientId =
                new ClientId(OfflinePageBridge.LAST_N_NAMESPACE, Integer.toString(tab.getId()));

        // The tab should be foreground and so no snapshot should exist.
        Assert.assertNull(OfflineTestUtil.getPageByClientId(firstTabClientId));

        // Note, that switching to a new tab must occur after the SnapshotController believes the
        // page quality is good enough.  With the debug flag, the delay after DomContentLoaded is 0
        // so we can definitely snapshot after onload (which is what |loadUrlInNewTab| waits for).

        // Switch to a new tab to cause the WebContents hidden event.
        mActivityTestRule.loadUrlInNewTab("about:blank");

        waitForPageWithClientId(firstTabClientId);
    }

    /**
     * Note: this test relies on a sleeping period because some of the taking actions are
     * complicated to track otherwise, so there is the possibility of flakiness. I chose 100ms from
     * local testing and I expect it to be "safe" but it flakiness is detected it might have to be
     * further increased.
     */
    @Test
    @CommandLineFlags.Add("short-offline-page-snapshot-delay-for-test")
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testLastNClosingTabIsNotSaved() throws Exception {
        // Create the tab of interest.
        final Tab tab = mActivityTestRule.loadUrlInNewTab(mTestPage);
        final ClientId firstTabClientId =
                new ClientId(OfflinePageBridge.LAST_N_NAMESPACE, Integer.toString(tab.getId()));

        // The tab should be foreground and so no snapshot should exist.
        TabModelSelector tabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();
        Assert.assertEquals(
                ThreadUtils.runOnUiThreadBlocking(() -> tabModelSelector.getCurrentTab()), tab);
        Assert.assertFalse(tab.isHidden());
        Assert.assertNull(OfflineTestUtil.getPageByClientId(firstTabClientId));

        // The tab model is expected to support pending closures.
        final TabModel tabModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabModelSelector.getModelForTabId(tab.getId()));
        Assert.assertTrue(
                ThreadUtils.runOnUiThreadBlocking(() -> tabModel.supportsPendingClosures()));

        // Requests closing of the tab allowing for closure undo and checks it's actually closing.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabModel.getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab).build(),
                                        /* allowDialog= */ false));
        Assert.assertTrue(tab.isHidden());
        Assert.assertTrue(tab.isClosing());

        // Wait a bit and checks that no snapshot was created.
        Thread.sleep(100); // Note: Flakiness potential here.
        Assert.assertNull(OfflineTestUtil.getPageByClientId(firstTabClientId));

        // Undo the closure and make sure the tab is again the current one on foreground.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModel.cancelTabClosure(tab.getId());
                    TabModelUtils.setIndex(tabModel, tabModel.indexOf(tab));
                });
        Assert.assertFalse(tab.isHidden());
        Assert.assertFalse(tab.isClosing());
        Assert.assertEquals(
                ThreadUtils.runOnUiThreadBlocking(() -> tabModelSelector.getCurrentTab()), tab);

        // Finally switch to a new tab and check that a snapshot is created.
        Tab newTab = mActivityTestRule.loadUrlInNewTab("about:blank");
        Assert.assertEquals(
                ThreadUtils.runOnUiThreadBlocking(() -> tabModelSelector.getCurrentTab()), newTab);
        Assert.assertTrue(tab.isHidden());
        waitForPageWithClientId(firstTabClientId);
    }

    @Test
    @CommandLineFlags.Add("short-offline-page-snapshot-delay-for-test")
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testLastNClosingTabIsNotSaved_Rework() throws Exception {
        // 1. Closing a foreground tab with undo enabled does not trigger a Last N snapshot.
        final Tab tab = mActivityTestRule.loadUrlInNewTab(mTestPage);
        final ClientId firstTabClientId =
                new ClientId(OfflinePageBridge.LAST_N_NAMESPACE, Integer.toString(tab.getId()));
        TabModelSelector tabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();
        Assert.assertEquals(
                ThreadUtils.runOnUiThreadBlocking(() -> tabModelSelector.getCurrentTab()), tab);
        Assert.assertNull(OfflineTestUtil.getPageByClientId(firstTabClientId));

        final TabModel tabModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabModelSelector.getModelForTabId(tab.getId()));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabModel.getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab).build(),
                                        /* allowDialog= */ false));
        Assert.assertTrue(ThreadUtils.runOnUiThreadBlocking(tab::isDestroyed));

        Assert.assertNull(OfflineTestUtil.getPageByClientId(firstTabClientId));

        // 2. Closing a background tab that already has a Last N snapshot deletes it immediately.
        final Tab secondTab = mActivityTestRule.loadUrlInNewTab(mTestPage);
        final ClientId secondTabClientId =
                new ClientId(
                        OfflinePageBridge.LAST_N_NAMESPACE, Integer.toString(secondTab.getId()));
        mActivityTestRule.loadUrlInNewTab("about:blank");
        waitForPageWithClientId(secondTabClientId);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabModel.getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(secondTab).build(),
                                        /* allowDialog= */ false));
        CriteriaHelper.pollInstrumentationThread(
                () -> OfflineTestUtil.getPageByClientId(secondTabClientId) == null);
    }

    private void waitForPageWithClientId(final ClientId clientId) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    return OfflineTestUtil.getPageByClientId(clientId) != null;
                });
    }
}
