// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.selection;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Matchers;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.browser.test.transit.HtmlElement;
import org.chromium.content_public.browser.test.transit.WebPageFacility;

import java.util.concurrent.TimeoutException;

/** Test that verifies back press will dismiss the selection popup. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    // long press triggers contextual search
    ChromeSwitches.DISABLE_CONTEXTUAL_SEARCH,
})
@Batch(Batch.PER_CLASS)
public class SelectionPopupBackPressTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final String TEST_PAGE =
            UrlUtils.encodeHtmlDataUri(
                    "<html><head>  <meta name=viewport content='width=device-width,"
                        + " initial-scale=1.0'></head><body><p id=\"selection_popup_text\">Test</p>"
                        + "</body></html>");

    private static class SelectionPopupPageFacility extends WebPageFacility {
        public final HtmlElement selectionPopupText = declareHtmlElement("#selection_popup_text");
    }

    @Test
    @MediumTest
    @Feature({"TextInput", "SmartSelection"})
    public void testBackPressClearSelection() throws TimeoutException {
        testBackPressClearSelectionInternal();
    }

    @Test
    @MediumTest
    @Feature({"TextInput", "SmartSelection"})
    public void testBackPressHandlerOnTabSwitched() {
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        final ChromeTabbedActivity activity = page.getActivity();
        final BackPressHandler selectionPopupHandler =
                activity.getBackPressManagerForTesting()
                        .getHandlersForTesting()[BackPressHandler.Type.SELECTION_POPUP];
        Assert.assertNotNull(
                "Back press handler should be initialized and registered.", selectionPopupHandler);
        Tab tab1 = mActivityTestRule.getActivityTab();
        var observers = ThreadUtils.runOnUiThreadBlocking(() -> TabTestUtils.getTabObservers(tab1));
        boolean found = find(observers, selectionPopupHandler);
        Assert.assertTrue("Tab should be observed.", found);

        mActivityTestRule.loadUrlInNewTab(TEST_PAGE);

        observers = ThreadUtils.runOnUiThreadBlocking(() -> TabTestUtils.getTabObservers(tab1));
        found = find(observers, selectionPopupHandler);
        Assert.assertFalse("Observer should be removed.", found);

        Tab currentTab = mActivityTestRule.getActivityTab();
        observers =
                ThreadUtils.runOnUiThreadBlocking(() -> TabTestUtils.getTabObservers(currentTab));
        found = find(observers, selectionPopupHandler);
        Assert.assertTrue("Tab should be observed.", found);
    }

    @Test
    @MediumTest
    @Feature({"TextInput", "SmartSelection"})
    public void testBackPressHandlerOnWebContentChanged() {
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        final ChromeTabbedActivity activity = page.getActivity();
        final SelectionPopupBackPressHandler selectionPopupHandler =
                (SelectionPopupBackPressHandler)
                        activity.getBackPressManagerForTesting()
                                .getHandlersForTesting()[BackPressHandler.Type.SELECTION_POPUP];
        Assert.assertNotNull(
                "Back press handler should be initialized and registered.", selectionPopupHandler);
        Tab tab1 = mActivityTestRule.getActivityTab();
        var observers = ThreadUtils.runOnUiThreadBlocking(() -> TabTestUtils.getTabObservers(tab1));
        boolean found = find(observers, selectionPopupHandler);
        Assert.assertTrue("Tab should be observed.", found);

        // Create a new tab such that back press handler is observing a new web content.
        mActivityTestRule.loadUrlInNewTab(TEST_PAGE);

        ThreadUtils.runOnUiThreadBlocking(() -> selectionPopupHandler.onContentChanged(tab1));

        var controller =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> SelectionPopupController.fromWebContents(tab1.getWebContents()));
        Assert.assertEquals(controller, selectionPopupHandler.getPopupControllerForTesting());
    }

    private void testBackPressClearSelectionInternal() throws TimeoutException {
        SelectionPopupPageFacility selectionFacility = new SelectionPopupPageFacility();
        mActivityTestRule.startOnPage(
                TEST_PAGE, WebPageStation.newBuilder().withFacility(selectionFacility));
        SelectionPopupController controller =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SelectionPopupController c =
                                    SelectionPopupController.fromWebContents(
                                            mActivityTestRule.getWebContents());
                            c.setSelectionClient(null);
                            return c;
                        });
        Assert.assertNotNull(controller);
        selectionFacility
                .selectionPopupText
                .longPressTo()
                .waitFor(
                        SimpleConditions.uiThreadCondition(
                                "Selection popup is showing",
                                () -> Condition.whether(controller.isSelectActionBarShowing())));
        Assert.assertTrue(
                "Selection popup should be triggered after long press.", controller.hasSelection());
        Assert.assertTrue(
                "Selection popup should be triggered after long press.",
                controller.isSelectActionBarShowingSupplier().get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BackPressManager backPressManager =
                            mActivityTestRule.getActivity().getBackPressManagerForTesting();
                    // suppress handlers of high priorities
                    if (backPressManager.has(BackPressHandler.Type.TEXT_BUBBLE)) {
                        mActivityTestRule
                                .getActivity()
                                .getBackPressManagerForTesting()
                                .removeHandler(BackPressHandler.Type.TEXT_BUBBLE);
                    }
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().getOnBackPressedDispatcher().onBackPressed());

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                "Selection popup should be dismissed after back press",
                                controller.isSelectActionBarShowing(),
                                Matchers.is(false)));
        Assert.assertFalse(
                "Selection popup should be dismissed on back press.", controller.hasSelection());
        Assert.assertFalse(
                "Selection popup should be dismissed on back press.",
                controller.isSelectActionBarShowingSupplier().get());
    }

    private boolean find(Iterable<TabObserver> observers, BackPressHandler handler) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (TabObserver observer : observers) {
                        if (observer == handler) {
                            return true;
                        }
                    }
                    return false;
                });
    }
}
