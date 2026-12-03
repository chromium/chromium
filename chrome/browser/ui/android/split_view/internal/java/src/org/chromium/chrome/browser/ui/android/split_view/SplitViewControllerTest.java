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
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.List;

/** Instrumentation tests for {@link SplitViewController}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
@Batch(Batch.PER_CLASS)
public class SplitViewControllerTest {
    private static final String TEST_PATH_1 = "/chrome/test/data/android/ok.txt";
    private static final String TEST_PATH_2 = "/chrome/test/data/android/simple.html";

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private String mTestUrl1;
    private String mTestUrl2;
    private WebPageStation mInitialPageStation;
    private TabModel mTabModel;
    private SplitViewController mController;

    @Before
    public void setUp() {
        mInitialPageStation = mActivityTestRule.startOnBlankPage();
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();

        mTestUrl1 = mActivityTestRule.getTestServer().getURL(TEST_PATH_1);
        mTestUrl2 = mActivityTestRule.getTestServer().getURL(TEST_PATH_2);
        mTabModel = activity.getTabModelSelector().getModel(/* incognito= */ false);
        mController = new SplitViewController(activity);
    }

    @Test
    @MediumTest
    public void testOpenUrlInSplitView_CreatesNewSplit() {
        // Open a URL in Split View from an unsplit source tab.
        Tab sourceTab = mInitialPageStation.getTab();
        assertTrue(openUrlInSplitView(sourceTab, mTabModel, mTestUrl1));

        // Verify that a new tab was paired with sourceTab using the default layout and ratio.
        SplitTabId splitId = ThreadUtils.runOnUiThreadBlocking(sourceTab::getSplitTabId);
        assertNotNull(splitId);
        SplitTabData splitData =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModel.getSplitTabData(splitId));
        assertNotNull(splitData);
        assertEquals(2, splitData.tabs.size());
        assertEquals(sourceTab, splitData.tabs.get(0));
        Tab newTab = splitData.tabs.get(1);
        assertEquals(splitId, ThreadUtils.runOnUiThreadBlocking(newTab::getSplitTabId));
        int expectedLayout = ThreadUtils.runOnUiThreadBlocking(mController::computeDefaultLayout);
        assertEquals(
                new SplitTabVisualData(expectedLayout, SplitTabVisualData.DEFAULT_SPLIT_RATIO),
                splitData.visualData);
        CriteriaHelper.pollUiThread(
                () -> mTestUrl1.equals(newTab.getUrl().getSpec()),
                "New split tab did not navigate to the requested URL.");
    }

    @Test
    @MediumTest
    public void testOpenUrlInSplitView_AlreadyInSplit_NavigatesPartner() {
        // First enter Split View with sourceTab and a newly created partner tab.
        Tab sourceTab = mInitialPageStation.getTab();
        assertTrue(openUrlInSplitView(sourceTab, mTabModel, mTestUrl1));
        SplitTabId splitId = ThreadUtils.runOnUiThreadBlocking(sourceTab::getSplitTabId);
        assertNotNull(splitId);
        SplitTabData splitData =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModel.getSplitTabData(splitId));
        assertNotNull(splitData);
        Tab partnerTab = splitData.tabs.get(1);

        // Open a second URL in Split View from the already-split source tab.
        assertTrue(openUrlInSplitView(sourceTab, mTabModel, mTestUrl2));

        // Verify that the existing partner navigates in-place without creating another tab or
        // split.
        assertEquals(2, (int) ThreadUtils.runOnUiThreadBlocking(mTabModel::getCount));
        assertEquals(splitId, ThreadUtils.runOnUiThreadBlocking(sourceTab::getSplitTabId));
        SplitTabData updatedSplitData =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModel.getSplitTabData(splitId));
        assertNotNull(updatedSplitData);
        assertEquals(List.of(sourceTab, partnerTab), updatedSplitData.tabs);
        CriteriaHelper.pollUiThread(
                () -> mTestUrl2.equals(partnerTab.getUrl().getSpec()),
                "Existing split partner did not navigate to the second URL.");
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testOpenUrlInSplitView_CreateSplitFails_ClosesNewTabAndReturnsFocus() {
        // Attempt to open a URL in Split View while TabModel#createSplit returns null.
        Tab sourceTab = mInitialPageStation.getTab();
        assertFalse(openUrlInSplitView(sourceTab, mTabModel, mTestUrl1));

        // Verify that the transiently created tab was closed without undo and focus stayed on
        // sourceTab.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mTabModel.getCount());
                    assertEquals(1, mTabModel.getComprehensiveModel().getCount());
                    assertNull(sourceTab.getSplitTabId());
                    assertEquals(sourceTab, mTabModel.getCurrentTabSupplier().get());
                });
    }

    @Test
    @MediumTest
    public void testOpenUrlInSplitView_ClosingSourceTab_ReturnsFalse() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create a second tab and mark it pending closure so isClosing() is true.
                    Tab closingTab =
                            mTabModel
                                    .getTabCreator()
                                    .createNewTab(
                                            new LoadUrlParams("about:blank"),
                                            TabLaunchType.FROM_CHROME_UI,
                                            /* parent= */ null);
                    mTabModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(closingTab).allowUndo(true).build(),
                                    /* allowDialog= */ false);
                    try {
                        assertTrue(closingTab.isClosing());

                        // Verify that a closing source tab is rejected without creating a new tab.
                        assertFalse(
                                mController.openUrlInSplitView(
                                        closingTab, mTabModel, new LoadUrlParams(mTestUrl1)));
                        assertEquals(1, mTabModel.getCount());
                    } finally {
                        mTabModel.commitTabClosure(closingTab.getId());
                    }
                });
    }

    @Test
    @MediumTest
    public void testOpenUrlInSplitView_SourceTabNotInModel_ReturnsFalse() {
        // Open an Incognito tab that does not belong to the regular TabModel.
        IncognitoNewTabPageStation incognitoPage =
                mInitialPageStation.openNewIncognitoTabOrWindowFast();
        Tab incognitoTab = ThreadUtils.runOnUiThreadBlocking(incognitoPage::getTab);

        // Verify that passing a source tab absent from the target TabModel is rejected.
        assertFalse(openUrlInSplitView(incognitoTab, mTabModel, mTestUrl1));
        assertEquals(1, (int) ThreadUtils.runOnUiThreadBlocking(mTabModel::getCount));
    }

    private boolean openUrlInSplitView(Tab sourceTab, TabModel tabModel, String url) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mController.openUrlInSplitView(sourceTab, tabModel, new LoadUrlParams(url)));
    }
}
