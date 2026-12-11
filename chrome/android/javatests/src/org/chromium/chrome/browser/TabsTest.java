// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.content.pm.ActivityInfo;
import android.graphics.Point;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.view.View;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarController;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabClosingCondition;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.javascript_dialogs.JavascriptTabModalDialog;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.content_public.browser.test.util.UiUtils;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.io.File;
import java.util.Locale;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/** General Tab tests. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DisableFeatures({ContentFeatures.ANDROID_DESKTOP_ZOOM_SCALING})
@Batch(Batch.PER_CLASS)
public class TabsTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private static final String TEST_FILE_PATH =
            "/chrome/test/data/android/tabstest/tabs_test.html";
    private static final String TEST_PAGE_FILE_PATH = "/chrome/test/data/google/google.html";

    private boolean mNotifyChangedCalled;

    private static final long WAIT_RESIZE_TIMEOUT_MS = 3000;

    private static final String INITIAL_SIZE_TEST_URL =
            UrlUtils.encodeHtmlDataUri(
                    "<html><head><meta name=\"viewport\" content=\"width=device-width\">"
                            + "<script>"
                            + "  document.writeln(window.innerWidth + ',' + window.innerHeight);"
                            + "</script></head>"
                            + "<body>"
                            + "</body></html>");

    private static final String RESIZE_TEST_URL =
            UrlUtils.encodeHtmlDataUri(
                    "<html><head><script>"
                            + "  var resizeHappened = false;"
                            + "  function onResize() {"
                            + "    resizeHappened = true;"
                            + "    document.getElementById('test').textContent ="
                            + "       window.innerWidth + 'x' + window.innerHeight;"
                            + "  }"
                            + "</script></head>"
                            + "<body onresize=\"onResize()\">"
                            + "  <div id=\"test\">No resize event has been received yet.</div>"
                            + "</body></html>");

    @Before
    public void setUp() throws InterruptedException {
        CompositorAnimationHandler.setTestingMode(true);
    }

    @After
    public void tearDown() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        if (activity != null && !activity.isActivityFinishingOrDestroyed()) {
            activity.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
        }
    }

    private String getUrl(String filePath) {
        return mActivityTestRule.getTestServer().getURL(filePath);
    }

    /** Verify that spawning a popup from a background tab in a different model works properly. */
    @Test
    @LargeTest
    @Feature({"Navigation"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_POPUP_BLOCKING)
    // TODO(crbug.com/457847264): Change to @Restriction(DeviceFormFactor.PHONE) after launch
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testSpawnPopupOnBackgroundTab() {
        WebPageStation page = mActivityTestRule.startOnTestServerUrl(TEST_FILE_PATH);
        final Tab tab = page.getTab();

        page.openNewIncognitoTabFast();

        runOnUiThreadBlocking(
                () ->
                        tab.getWebContents()
                                .evaluateJavaScriptForTests(
                                        "(function() {"
                                                + "  window.open('www.google.com');"
                                                + "})()",
                                        null));

        CriteriaHelper.pollUiThread(
                () -> {
                    int tabCount =
                            mActivityTestRule
                                    .getActivity()
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getCount();
                    Criteria.checkThat(tabCount, Matchers.is(2));
                });
    }

    @Test
    @MediumTest
    // TODO(crbug.com/457847264): Change to @Restriction(DeviceFormFactor.PHONE) after launch
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testAlertDialogDoesNotChangeActiveModel() {
        final Tab tab =
                mActivityTestRule
                        .startOnBlankPage()
                        .openNewIncognitoTabFast()
                        .loadWebPageProgrammatically(getUrl(TEST_FILE_PATH))
                        .getTab();
        runOnUiThreadBlocking(
                () ->
                        tab.getWebContents()
                                .evaluateJavaScriptForTests(
                                        "(function() {" + "  alert('hi');" + "})()", null));

        final AtomicReference<JavascriptTabModalDialog> dialog = new AtomicReference<>();

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    dialog.set(getCurrentAlertDialog());
                    Criteria.checkThat(dialog.get(), Matchers.notNullValue());
                });

        onView(withId(R.id.positive_button)).perform(click());

        dialog.set(null);

        CriteriaHelper.pollInstrumentationThread(
                () -> Criteria.checkThat(getCurrentAlertDialog(), Matchers.nullValue()));

        assertTrue(
                "Incognito model was not selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
    }

    /** Verify New Tab Open and Close Event not from the context menu. */
    @Test
    @LargeTest
    @Feature({"Android-TabSwitcher"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testOpenAndCloseNewTabButton() {
        WebPageStation page = mActivityTestRule.startOnTestServerUrl(TEST_FILE_PATH);
        Tab tab0 =
                runOnUiThreadBlocking(
                        () -> {
                            return mActivityTestRule.getActivity().getCurrentTabModel().getTabAt(0);
                        });
        assertEquals("Data file for TabsTest", ChromeTabUtils.getTitleOnUiThread(tab0));
        final int originalTabCount =
                runOnUiThreadBlocking(
                        () -> {
                            return mActivityTestRule.getActivity().getCurrentTabModel().getCount();
                        });
        RegularNewTabPageStation ntp = page.openRegularTabSwitcher().openNewTab();

        int currentTabCount =
                runOnUiThreadBlocking(
                        () -> {
                            return mActivityTestRule.getActivity().getCurrentTabModel().getCount();
                        });
        assertEquals("The tab count should increase by one", originalTabCount + 1, currentTabCount);

        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab1 = mActivityTestRule.getActivity().getCurrentTabModel().getTabAt(1);
                    String title = tab1.getTitle().toLowerCase(Locale.US);
                    String expectedTitle = "new tab";
                    Criteria.checkThat(title, Matchers.startsWith(expectedTitle));
                });

        ntp.closeCurrentTabFast(WebPageStation.newBuilder());
        currentTabCount =
                runOnUiThreadBlocking(
                        () -> {
                            return mActivityTestRule.getActivity().getCurrentTabModel().getCount();
                        });
        assertEquals("The tab count should be same as original", originalTabCount, currentTabCount);
    }

    private void assertWaitForKeyboardStatus(final boolean show) {
        CriteriaHelper.pollUiThread(
                () -> {
                    boolean isKeyboardShowing =
                            mActivityTestRule
                                    .getKeyboardDelegate()
                                    .isKeyboardObscuring(
                                            mActivityTestRule
                                                    .getActivity()
                                                    .getTabsViewForTesting());
                    Criteria.checkThat(isKeyboardShowing, Matchers.is(show));
                });
    }

    /**
     * Verify that opening a new tab, switching to an existing tab and closing current tab hide
     * keyboard.
     */
    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"Android-TabSwitcher"})
    @DisabledTest(message = "crbug.com/353910783")
    public void testHideKeyboard() throws Exception {
        // Open a new tab(The 1st tab) and click node.
        mActivityTestRule.loadUrlInNewTab(getUrl(TEST_FILE_PATH), false);
        assertEquals(
                "Failed to click node.",
                true,
                DOMUtils.clickNode(mActivityTestRule.getWebContents(), "input_text"));
        assertWaitForKeyboardStatus(true);

        // Open a new tab(the 2nd tab).
        mActivityTestRule.loadUrlInNewTab(getUrl(TEST_FILE_PATH), false);
        assertWaitForKeyboardStatus(false);

        // Click node in the 2nd tab.
        DOMUtils.clickNode(mActivityTestRule.getWebContents(), "input_text");
        assertWaitForKeyboardStatus(true);

        // Switch to the 1st tab.
        ChromeTriggers.selectTabProgrammatically(mActivityTestRule.getActivity(), 1);
        assertWaitForKeyboardStatus(false);

        // Click node in the 1st tab.
        DOMUtils.clickNode(mActivityTestRule.getWebContents(), "input_text");
        assertWaitForKeyboardStatus(true);

        // Close current tab(the 1st tab).
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        ChromeTriggers.closeCurrentTabTo(activity)
                .waitFor(new TabClosingCondition(activity::getCurrentTabModel));
        assertWaitForKeyboardStatus(false);
    }

    /** Verify that opening a new window hides keyboard. */
    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    @DisabledTest(message = "https://crbug.com/329064612")
    public void testHideKeyboardWhenOpeningWindow() throws Exception {
        // Open a new tab and click an editable node.
        mActivityTestRule.startOnBlankPage().openWebPageInNewTab(getUrl(TEST_FILE_PATH));
        assertEquals(
                "Failed to click textarea.",
                true,
                DOMUtils.clickNode(mActivityTestRule.getWebContents(), "textarea"));
        assertWaitForKeyboardStatus(true);

        // Click the button to open a new window.
        assertEquals(
                "Failed to click button.",
                true,
                DOMUtils.clickNode(mActivityTestRule.getWebContents(), "button"));
        assertWaitForKeyboardStatus(false);
    }

    private void assertWaitForSelectedText(final String text) {
        CriteriaHelper.pollUiThread(
                () -> {
                    WebContents webContents = mActivityTestRule.getWebContents();
                    SelectionPopupController controller =
                            SelectionPopupController.fromWebContents(webContents);
                    final String actualText = controller.getSelectedText();
                    Criteria.checkThat(actualText, Matchers.is(text));
                });
    }

    /**
     * Generate a fling sequence from the given start/end X,Y percentages, for the given steps.
     * Works in either landscape or portrait orientation.
     */
    private void fling(float startX, float startY, float endX, float endY, int stepCount) {
        Point size = new Point();
        mActivityTestRule.getActivity().getWindowManager().getDefaultDisplay().getSize(size);
        float dragStartX = size.x * startX;
        float dragEndX = size.x * endX;
        float dragStartY = size.y * startY;
        float dragEndY = size.y * endY;
        TouchCommon.performDrag(
                mActivityTestRule.getActivity(),
                dragStartX,
                dragEndX,
                dragStartY,
                dragEndY,
                stepCount,
                250);
    }

    private void scrollDown() {
        fling(0.f, 0.9f, 0.f, 0.1f, 100);
    }

    /**
     * Verify that the selection is collapsed when switching to the tab-switcher mode then switching
     * back. https://crbug.com/40508949
     */
    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @Feature({"Android-TabSwitcher"})
    @DisabledTest(message = "https://crbug.com/424433654")
    public void testTabSwitcherCollapseSelection() throws Exception {
        mActivityTestRule.loadUrlInNewTab(getUrl(TEST_FILE_PATH), false);
        DOMUtils.longPressNode(mActivityTestRule.getWebContents(), "textarea");
        assertWaitForSelectedText("helloworld");

        // Switch to tab-switcher mode, switch back, and scroll page.
        showOverviewWithNoAnimation();
        hideOverviewWithNoAnimation();
        scrollDown();
        assertWaitForSelectedText("");
    }

    /**
     * Verify that opening a new tab and navigating immediately sets a size on the newly created
     * renderer. https://crbug.com/41143678.
     */
    @Test
    @SmallTest
    public void testNewTabSetsContentViewSize() throws TimeoutException {
        Tab tab =
                mActivityTestRule
                        .startOnBlankPage()
                        .openNewTabFast()
                        .loadWebPageProgrammatically(INITIAL_SIZE_TEST_URL)
                        .getTab();

        final WebContents webContents = tab.getWebContents();
        String innerText =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                webContents, "document.body.innerText")
                        .replace("\"", "");

        DisplayMetrics metrics = mActivityTestRule.getActivity().getResources().getDisplayMetrics();
        float dipScale =
                mActivityTestRule.getActivity().getWindowAndroid().getDisplay().getDipScale();

        // For non-integer pixel ratios like the N7v1 (1.333...), the layout system will actually
        // ceil the width.
        int expectedWidth = (int) Math.ceil(metrics.widthPixels / dipScale);

        String[] nums = innerText.split(",");
        assertTrue(nums.length == 2);
        int innerWidth = Integer.parseInt(nums[0]);
        int innerHeight = Integer.parseInt(nums[1]);

        // On non-integer device pixel ratio devices, there is rounding that
        // occurs in the computation of width and height in CSS pixels, so
        // allow a difference of at most 1 here.
        assertEquals(expectedWidth, innerWidth, 1);

        // Height can be affected by browser controls so just make sure it's non-0.
        assertTrue("innerHeight was not set by page load time", innerHeight > 0);
    }

    /** Enters the tab switcher without animation. */
    private void showOverviewWithNoAnimation() {
        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivityTestRule.getActivity().getLayoutManager(), LayoutType.HUB, false);
    }

    /** Exits the tab switcher without animation. */
    private void hideOverviewWithNoAnimation() {
        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivityTestRule.getActivity().getLayoutManager(), LayoutType.BROWSING, false);
    }

    /** Test that we can safely close a tab during a fling (http://b/issue?id=5364043) */
    @Test
    @SmallTest
    @Feature({"Android-TabSwitcher"})
    public void testCloseTabDuringFling() {
        WebPageStation page =
                mActivityTestRule
                        .startOnBlankPage()
                        .openFakeLinkToWebPage(
                                getUrl("/chrome/test/data/android/tabstest/text_page.html"));
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            WebContents webContents = mActivityTestRule.getWebContents();
                            webContents
                                    .getEventForwarder()
                                    .startFling(
                                            SystemClock.uptimeMillis(),
                                            /* x= */ 0f,
                                            /* y= */ 0f,
                                            /* rawX= */ 0f,
                                            /* rawY= */ 0f,
                                            0,
                                            -2000,
                                            /* syntheticScroll= */ false,
                                            /* preventBoosting= */ true,
                                            /* isTouchpadEvent= */ false,
                                            /* targetViewport= */ true);
                        });
        page.closeCurrentTabFast(WebPageStation.newBuilder());
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @DisabledTest(message = "https://crbug.com/40854790")
    public void testQuickSwitchBetweenTabAndSwitcherMode() {
        final String[] urls = {
            getUrl("/chrome/test/data/android/navigate/one.html"),
            getUrl("/chrome/test/data/android/navigate/two.html"),
            getUrl("/chrome/test/data/android/navigate/three.html")
        };

        WebPageStation page = mActivityTestRule.startOnBlankPage();
        for (String url : urls) {
            page = page.openWebPageInNewTab(url);
        }

        final int lastUrlIndex = urls.length - 1;
        for (int i = 0; i < 15; i++) {
            // Wait for UI to show so the back press will apply to the switcher not the tab.
            RegularTabSwitcherStation tabSwitcher = page.openRegularTabSwitcher();

            // Switch back to the tab view from the tab-switcher mode.
            page = tabSwitcher.leaveHubToPreviousTabViaBack(WebPageStation.newBuilder());

            assertEquals(
                    "URL mismatch after switching back to the tab from tab-switch mode",
                    urls[lastUrlIndex],
                    ChromeTabUtils.getUrlStringOnUiThread(page.getTab()));
        }
    }

    /** Open an incognito tab from menu and verify its property. */
    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    public void testOpenIncognitoTab() {
        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabOrWindowFast();
        assertTrue(
                "Current Tab should be an incognito tab.",
                ThreadUtils.runOnUiThreadBlocking(incognitoNtp::getTab).isIncognitoBranded());
    }

    /** Test that orientation changes cause the live tab reflow. */
    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511287759
    public void testOrientationChangeCausesLiveTabReflowInNormalView()
            throws InterruptedException, TimeoutException {
        mActivityTestRule
                .getActivity()
                .setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
        WebPageStation page =
                mActivityTestRule.startOnBlankPage().openWebPageInNewTab(RESIZE_TEST_URL);
        final WebContents webContents = page.getTab().getWebContents();

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mActivityTestRule.getWebContents(), "resizeHappened = false;");
        mActivityTestRule
                .getActivity()
                .setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());
        assertEquals(
                "onresize event wasn't received by the tab (normal view)",
                "true",
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        webContents,
                        "resizeHappened",
                        WAIT_RESIZE_TIMEOUT_MS,
                        TimeUnit.MILLISECONDS));
    }

    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testLastClosedUndoableTabGetsHidden() {
        final TabModel model =
                mActivityTestRule.getActivity().getTabModelSelector().getCurrentModel();
        final Tab tab = mActivityTestRule.getActivityTab();

        assertEquals("Too many tabs at startup", 1, getTabCountOnUiThread(model));

        runOnUiThreadBlocking(
                (Runnable)
                        () ->
                                model.getTabRemover()
                                        .closeTabs(
                                                TabClosureParams.closeTab(tab)
                                                        .tabClosingSource(
                                                                TabClosingSource.GRID_TAB_SWITCHER)
                                                        .build(),
                                                /* allowDialog= */ false));

        runOnUiThreadBlocking(
                () -> {
                    assertTrue("Tab close is not undoable", model.isClosurePending(tab.getId()));
                    assertTrue("Tab was not hidden", tab.isHidden());
                });
    }

    private static class FocusListener implements View.OnFocusChangeListener {
        private final View mView;
        private int mTimesFocused;
        private int mTimesUnfocused;

        FocusListener(View view) {
            mView = view;
        }

        @Override
        public void onFocusChange(View v, boolean hasFocus) {
            if (v != mView) return;

            if (hasFocus) {
                mTimesFocused++;
            } else {
                mTimesUnfocused++;
            }
        }

        int getTimesFocused() {
            return mTimesFocused;
        }

        int getTimesUnfocused() {
            return mTimesUnfocused;
        }

        boolean hasFocus() {
            return runOnUiThreadBlocking(
                    () -> {
                        return mView.hasFocus();
                    });
        }
    }

    // Regression test for https://crbug.com/40881554.
    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @Feature({"Android-TabSwitcher"})
    @DisabledTest(message = "https://crbug.com/373446108")
    public void testRequestFocusOnCloseTab() throws Exception {
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        final View urlBar = page.urlBarElement.value();
        final TabModel model = page.getTabModel();
        final Tab oldTab = page.getTab();

        assertNotNull("Tab should have a view", oldTab.getView());

        final FocusListener focusListener = new FocusListener(oldTab.getView());
        runOnUiThreadBlocking(
                () -> {
                    oldTab.getView().setOnFocusChangeListener(focusListener);
                });
        assertEquals("oldTab should not have been focused.", 0, focusListener.getTimesFocused());
        assertEquals(
                "oldTab should not have been unfocused.", 0, focusListener.getTimesUnfocused());
        assertTrue("oldTab should have focus.", focusListener.hasFocus());

        final Tab newTab = page.openWebPageInNewTab("about:blank").getTab();

        assertEquals("oldTab should not have been focused.", 0, focusListener.getTimesFocused());
        assertEquals("oldTab should have been unfocused.", 1, focusListener.getTimesUnfocused());
        assertFalse("oldTab should not have focus", focusListener.hasFocus());

        runOnUiThreadBlocking(
                () -> {
                    model.getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(newTab).build(),
                                    /* allowDialog= */ false);
                });

        assertEquals("oldTab should have been focused.", 1, focusListener.getTimesFocused());
        assertEquals(
                "oldTab should not have been unfocused again.",
                1,
                focusListener.getTimesUnfocused());
        assertTrue("oldTab should have focus.", focusListener.hasFocus());

        // Focus on the URL bar.
        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> urlBar.requestFocus());
        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());

        assertEquals(
                "oldTab should not have been focused again.", 1, focusListener.getTimesFocused());
        assertEquals(
                "oldTab should have been unfocused by url bar.",
                2,
                focusListener.getTimesUnfocused());
        assertFalse("oldTab should not have focus.", focusListener.hasFocus());
        CriteriaHelper.pollUiThread(
                () -> {
                    boolean keyboardVisible =
                            mActivityTestRule.getKeyboardDelegate().isKeyboardObscuring(urlBar);
                    Criteria.checkThat(keyboardVisible, Matchers.is(true));
                });

        // Check refocus doesn't happen again on the closure being finalized.
        runOnUiThreadBlocking(() -> model.commitAllTabClosures());

        assertEquals(
                "oldTab should not have been focused again after committing tab closures.",
                1,
                focusListener.getTimesFocused());
        assertEquals(
                "oldTab should not have been unfocused again after committing tab closures.",
                2,
                focusListener.getTimesUnfocused());
        assertFalse("oldTab should remain unfocused.", focusListener.hasFocus());

        CriteriaHelper.pollUiThread(
                () -> {
                    boolean keyboardVisible =
                            mActivityTestRule.getKeyboardDelegate().isKeyboardObscuring(urlBar);
                    Criteria.checkThat(keyboardVisible, Matchers.is(true));
                });

        // Ensure the keyboard is hidden so we are in a clean-slate for next test.
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> urlBar.clearFocus());
        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> oldTab.getView().requestFocus());
        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());

        CriteriaHelper.pollUiThread(
                () -> {
                    boolean keyboardVisible =
                            mActivityTestRule.getKeyboardDelegate().isKeyboardObscuring(urlBar);
                    Criteria.checkThat(keyboardVisible, Matchers.is(false));
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @Feature({"Android-TabSwitcher"})
    public void testRequestFocusOnSwitchTab() {
        WebPageStation page = mActivityTestRule.startOnBlankPage();
        final TabModel model = page.getTabModel();
        final Tab oldTab = page.getTab();

        assertNotNull("Tab should have a view", oldTab.getView());

        final FocusListener oldTabFocusListener = new FocusListener(oldTab.getView());
        runOnUiThreadBlocking(
                () -> {
                    oldTab.getView().setOnFocusChangeListener(oldTabFocusListener);
                });
        assertEquals(
                "oldTab should not have been focused.", 0, oldTabFocusListener.getTimesFocused());
        assertEquals(
                "oldTab should not have been unfocused.",
                0,
                oldTabFocusListener.getTimesUnfocused());
        assertTrue("oldTab should have focus.", oldTabFocusListener.hasFocus());

        final Tab newTab = page.openWebPageInNewTab("about:blank").getTab();
        final FocusListener newTabFocusListener = new FocusListener(newTab.getView());
        runOnUiThreadBlocking(
                () -> {
                    newTab.getView().setOnFocusChangeListener(newTabFocusListener);
                });
        assertEquals(
                "newTab should not have been focused.", 0, newTabFocusListener.getTimesFocused());
        assertEquals(
                "newTab should not have been unfocused.",
                0,
                newTabFocusListener.getTimesUnfocused());
        assertTrue("newTab should have focus.", newTabFocusListener.hasFocus());
        assertEquals(
                "oldTab should not have been focused.", 0, oldTabFocusListener.getTimesFocused());
        assertEquals(
                "oldTab should have been unfocused.", 1, oldTabFocusListener.getTimesUnfocused());
        assertFalse("oldTab should not have focus.", oldTabFocusListener.hasFocus());

        runOnUiThreadBlocking(
                () -> {
                    model.setIndex(model.indexOf(oldTab), TabSelectionType.FROM_USER);
                });

        assertEquals(
                "newTab should not have been focused.", 0, newTabFocusListener.getTimesFocused());
        assertEquals(
                "newTab should have been unfocused.", 1, newTabFocusListener.getTimesUnfocused());
        assertFalse("newTab should not have focus.", newTabFocusListener.hasFocus());
        assertEquals("oldTab should have been focused.", 1, oldTabFocusListener.getTimesFocused());
        assertEquals(
                "oldTab should not have been unfocused again.",
                1,
                oldTabFocusListener.getTimesUnfocused());
        assertTrue("oldTab should have focus.", oldTabFocusListener.hasFocus());
    }

    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    public void testLastClosedTabTriggersCurrentTabSupplierCall() {
        final TabModel model =
                mActivityTestRule.getActivity().getTabModelSelector().getCurrentModel();
        final Tab tab = mActivityTestRule.getActivityTab();
        final TabModelSelector selector = mActivityTestRule.getActivity().getTabModelSelector();
        mNotifyChangedCalled = false;

        runOnUiThreadBlocking(
                () -> {
                    selector.getCurrentTabSupplier()
                            .addSyncObserver(
                                    (t) -> {
                                        if (t == null) {
                                            mNotifyChangedCalled = true;
                                        }
                                    });
                });

        assertEquals("Too many tabs at startup", 1, getTabCountOnUiThread(model));

        runOnUiThreadBlocking(
                (Runnable)
                        () ->
                                model.getTabRemover()
                                        .closeTabs(
                                                TabClosureParams.closeTab(tab)
                                                        .tabClosingSource(
                                                                TabClosingSource.GRID_TAB_SWITCHER)
                                                        .build(),
                                                /* allowDialog= */ false));

        assertTrue("getCurrentTabSupplier() was not called with null", mNotifyChangedCalled);
    }

    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    @RequiresRestart("Destroys Activity to test model destruction")
    public void testTabsAreDestroyedOnModelDestruction() throws Exception {
        final Tab tab = mActivityTestRule.getActivityTab();

        final CallbackHelper webContentsDestroyed = new CallbackHelper();

        runOnUiThreadBlocking(
                () -> {
                    @SuppressWarnings("unused") // Avoid GC of observer
                    WebContentsObserver observer =
                            new WebContentsObserver(tab.getWebContents()) {
                                @Override
                                public void webContentsDestroyed() {
                                    webContentsDestroyed.notifyCalled();
                                }
                            };

                    assertNotNull("No initial tab at startup", tab);
                    assertNotNull("Tab does not have a web contents", tab.getWebContents());
                    assertTrue("Tab is destroyed", tab.isInitialized());
                });

        ApplicationTestUtils.finishActivity(mActivityTestRule.getActivity());

        runOnUiThreadBlocking(
                () -> {
                    assertNull("Tab still has a web contents", tab.getWebContents());
                    assertFalse("Tab was not destroyed", tab.isInitialized());
                });

        webContentsDestroyed.waitForOnly();
    }

    @Test
    @LargeTest
    @Feature({"Android-TabSwitcher"})
    @RequiresRestart("Destroys Activity to test shutdown")
    public void testTabsWithUnloadHandlerAreKeptAliveOnShutdown() throws Exception {
        final Tab tab = mActivityTestRule.getActivityTab();

        // Register an unload handler so FastShutdownIfPossible returns false.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                tab.getWebContents(),
                "window.addEventListener('unload', function(event) { "
                        + "console.log('unload'); "
                        + "});");

        final CallbackHelper webContentsDestroyed = new CallbackHelper();

        runOnUiThreadBlocking(
                () -> {
                    @SuppressWarnings("unused") // Avoid GC of observer
                    WebContentsObserver observer =
                            new WebContentsObserver(tab.getWebContents()) {
                                @Override
                                public void webContentsDestroyed() {
                                    webContentsDestroyed.notifyCalled();
                                }
                            };

                    assertNotNull("No initial tab at startup", tab);
                    assertNotNull("Tab does not have a web contents", tab.getWebContents());
                    assertTrue("Tab is destroyed", tab.isInitialized());
                });

        ApplicationTestUtils.finishActivity(mActivityTestRule.getActivity());

        // The WebContents should be kept alive by TabWebContentsDestroyer,
        // but the Tab itself should have dropped its reference.
        runOnUiThreadBlocking(
                () -> {
                    assertNull("Tab still has a web contents", tab.getWebContents());
                    assertFalse("Tab was not destroyed", tab.isInitialized());
                });

        // Ensure GracefulShutdownService was started because of the Activity finishing.
        // We can check if it's running using ForegroundServiceUtils or just checking if the service
        // intent was sent, but since we can't easily assert on Android Services in this test
        // framework, we can just wait for the WebContents to be destroyed.

        // Wait for the delayed destruction (1500-2000ms).
        webContentsDestroyed.waitForOnly();
    }

    @Test
    @MediumTest
    @Feature({"Android-TabSwitcher"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/471243722
    @RequiresRestart("Recreates Activity and mutates disk tab state")
    public void testIncognitoTabsNotRestoredAfterSwipe() throws Exception {
        mActivityTestRule.loadUrl(getUrl(TEST_PAGE_FILE_PATH));

        IncognitoNewTabPageStation incognitoNtp =
                mActivityTestRule.startOnBlankPage().openNewIncognitoTabOrWindowFast();
        // Tab states are not saved for empty NTP tabs, so navigate to any page to trigger a file
        // to be saved.
        WebPageStation incognitoWebPage =
                incognitoNtp.loadWebPageProgrammatically(getUrl(TEST_PAGE_FILE_PATH));

        File tabStateDir = TabStateDirectory.getOrCreateTabbedModeStateDirectory();
        TabModel normalModel =
                mActivityTestRule.getActivity().getTabModelSelector().getModel(false);
        TabModel incognitoModel = incognitoWebPage.getTabModel();
        File normalTabFile =
                new File(
                        tabStateDir,
                        TabStateFileManager.getTabStateFilename(
                                runOnUiThreadBlocking(
                                                () ->
                                                        normalModel.getTabAt(
                                                                normalModel.getCount() - 1))
                                        .getId(),
                                false,
                                /* isFlatBuffer= */ true));
        File incognitoTabFile =
                new File(
                        tabStateDir,
                        TabStateFileManager.getTabStateFilename(
                                runOnUiThreadBlocking(() -> incognitoModel.getTabAt(0)).getId(),
                                true,
                                /* isFlatBuffer= */ true));
        try {
            assertFileExists(normalTabFile, true);
            assertFileExists(incognitoTabFile, true);

            // Although we're destroying the activity, the Application will still live on
            // because it is in the same process as this test.
            ApplicationTestUtils.finishActivity(mActivityTestRule.getActivity());
            if (incognitoWebPage.getActivity().isIncognitoWindow()) {
                ApplicationTestUtils.finishActivity(incognitoWebPage.getActivity());
            }

            // Activity will be started without a savedInstanceState.
            mActivityTestRule.getActivityTestRule().startMainActivityOnBlankPage();
            assertFileExists(normalTabFile, true);
            assertFileExists(incognitoTabFile, false);
        } finally {
            if (normalTabFile.exists()) {
                normalTabFile.delete();
            }
            if (incognitoTabFile.exists()) {
                incognitoTabFile.delete();
            }
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testTabModelSelectorCloseTabInUndoableState() {
        Tab tab = mActivityTestRule.startOnBlankPage().openNewTabFast().getTab();
        TabModelSelectorImpl selector =
                (TabModelSelectorImpl) mActivityTestRule.getActivity().getTabModelSelector();

        // Start undoable tab closure.
        runOnUiThreadBlocking(
                () -> {
                    assertFalse(tab.isClosing());
                    assertFalse(tab.isDestroyed());

                    selector.getModel(/* incognito= */ false)
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tab).allowUndo(true).build(),
                                    /* allowDialog= */ false);
                    assertTrue(tab.isClosing());
                    assertFalse(tab.isDestroyed());
                });

        // Later something calls `TabModelSelector#closeTab`.
        runOnUiThreadBlocking(
                () -> {
                    assertTrue(tab.isClosing());
                    assertFalse(tab.isDestroyed());

                    // Prior to fixing crbug.com/40067160 this would assert as the tab could not be
                    // found in any model as it was in the undoable tab closure state.
                    selector.closeTab(
                            TabClosureParams.closeTab(tab)
                                    .allowUndo(/* allowUndo= */ false)
                                    .build());
                    assertTrue(tab.isClosing());
                    assertTrue(tab.isDestroyed());
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testTabIsActivated() {
        CtaPageStation page0 = mActivityTestRule.startOnBlankPage();

        TabModel regularModel =
                mActivityTestRule.getActivity().getTabModelSelector().getModel(false);
        int tabCount = runOnUiThreadBlocking(() -> regularModel.getCount());
        assertEquals(1, tabCount);
        Tab tab0 = runOnUiThreadBlocking(() -> regularModel.getTabAt(0));
        assertTrue(runOnUiThreadBlocking(() -> tab0.isActivated()));

        page0.openNewTabFast();
        tabCount = runOnUiThreadBlocking(() -> regularModel.getCount());
        assertEquals(2, tabCount);
        Tab tab1 = runOnUiThreadBlocking(() -> regularModel.getTabAt(1));
        assertFalse(runOnUiThreadBlocking(() -> tab0.isActivated()));
        assertTrue(runOnUiThreadBlocking(() -> tab1.isActivated()));

        runOnUiThreadBlocking(
                () -> {
                    regularModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tab1).build(),
                                    /* allowDialog= */ false);
                    assertFalse(tab0.isClosing());
                    assertTrue(tab0.isActivated());
                    assertTrue(tab1.isClosing());
                    assertFalse(tab1.isActivated());
                    regularModel.cancelTabClosure(tab1.getId());
                    regularModel.setIndex(1, TabSelectionType.FROM_USER);
                    assertFalse(tab0.isClosing());
                    assertFalse(tab0.isActivated());
                    assertFalse(tab1.isClosing());
                    assertTrue(tab1.isActivated());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testTabIsActivated_Rework() {
        mActivityTestRule.startOnBlankPage();

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModel regularModel = activity.getTabModelSelector().getModel(false);
        assertEquals(1, (int) runOnUiThreadBlocking(regularModel::getCount));
        Tab tab0 = runOnUiThreadBlocking(() -> regularModel.getTabAt(0));
        assertTrue(runOnUiThreadBlocking(tab0::isActivated));

        Tab tab1 = mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_FILE_PATH));
        assertEquals(2, (int) runOnUiThreadBlocking(regularModel::getCount));
        assertFalse(runOnUiThreadBlocking(tab0::isActivated));
        assertTrue(runOnUiThreadBlocking(tab1::isActivated));

        runOnUiThreadBlocking(
                () -> {
                    regularModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tab1).build(),
                                    /* allowDialog= */ false);
                    assertFalse(tab0.isClosing());
                    assertTrue(tab0.isActivated());
                    assertTrue(tab1.isClosing());
                    assertFalse(tab1.isActivated());
                });

        SnackbarManager snackbarManager = activity.getSnackbarManager();
        CriteriaHelper.pollUiThread(
                () -> {
                    Snackbar current = snackbarManager.getCurrentSnackbarForTesting();
                    if (current == null
                            || !(current.getController() instanceof UndoBarController)) {
                        return false;
                    }
                    snackbarManager.onClick(activity.findViewById(R.id.snackbar_button));
                    return true;
                },
                "Undo snackbar did not appear.");

        runOnUiThreadBlocking(
                () -> {
                    assertEquals(2, regularModel.getCount());
                    Tab restoredTab1 = regularModel.getTabAt(1);
                    assertFalse(tab0.isClosing());
                    assertFalse(tab0.isActivated());
                    assertFalse(restoredTab1.isClosing());
                    assertTrue(restoredTab1.isActivated());
                });
    }

    private void assertFileExists(final File fileToCheck, final boolean expected) {
        CriteriaHelper.pollInstrumentationThread(
                () -> Criteria.checkThat(fileToCheck.exists(), Matchers.is(expected)));
    }

    private JavascriptTabModalDialog getCurrentAlertDialog() {
        return (JavascriptTabModalDialog)
                runOnUiThreadBlocking(
                        () -> {
                            PropertyModel dialogModel =
                                    mActivityTestRule
                                            .getActivity()
                                            .getModalDialogManager()
                                            .getCurrentDialogForTest();
                            return dialogModel != null
                                    ? dialogModel.get(ModalDialogProperties.CONTROLLER)
                                    : null;
                        });
    }
}
