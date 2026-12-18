// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.scrollTo;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.glic.R.id.glic_fre_accept_button;
import static org.chromium.chrome.browser.glic.R.id.glic_fre_close_button;
import static org.chromium.chrome.browser.glic.R.id.glic_fre_root;

import android.graphics.Rect;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

import androidx.test.espresso.NoMatchingViewException;
import androidx.test.espresso.ViewInteraction;
import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.By;
import androidx.test.uiautomator.UiDevice;
import androidx.test.uiautomator.UiObject2;
import androidx.test.uiautomator.Until;

import org.hamcrest.Matcher;
import org.jni_zero.JniPtr;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChrome;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTab;
import org.chromium.chrome.browser.contextmenu.ContextMenuCoordinator;
import org.chromium.chrome.browser.contextmenu.ContextMenuHelper;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskTrackerFactory;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.chrome.browser.ui.side_panel.SidePanelContainerCoordinator;
import org.chromium.chrome.browser.ui.side_ui.SideUiContainer;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/**
 * End-to-end integration tests for "Ask Gemini" web contents, text selection, and tab strip entry
 * points across Java UI, JNI, Native FRE, and the Glic Mojo WebClient.
 */
@DoNotBatch(reason = "Runs full C++ environment.")
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    // Glic guest page runs in an isolated storage partition which blocks cleartext
    // HTTP traffic by default on Android (ERR_CLEARTEXT_NOT_PERMITTED). The test
    // environment runs an HTTPS server instead; ignore cert errors for this local
    // test server.
    "ignore-certificate-errors"
})
// GlicTestEnvironment initializes native FeatureList before ChromeLauncherActivity startup.
@EnableFeatures(ChromeFeatureList.AVOID_TASK_TRAMPOLINES)
public class GlicEntryPointsIntegrationTest {
    private static final long MOJO_TIMEOUT_MS = 10000L;
    private static final long POLL_INTERVAL_MS = 100L;
    // Matches private GlicMetrics.WebContentsContextMenuResult.EXECUTED.
    private static final int CONTEXT_MENU_EXECUTED = 1;
    private static final int MAX_SELECTED_TEXT_LENGTH = 50;
    private static final String TEST_PAGE_PATH =
            "/chrome/test/data/android/glic_entry_points_test.html";
    private static final String EXPECTED_CAPPED_PROMPT =
            "AskGeminiIntegrationTestSelectedTextSampleExceedin\u2026";

    private static final class InvocationResult {
        final int mInvocationSource;
        final List<String> mPrompts;

        InvocationResult(int invocationSource, List<String> prompts) {
            mInvocationSource = invocationSource;
            mPrompts = prompts;
        }
    }

    @Rule
    public ChromeTabbedActivityTestRule mActivityTestRule = new ChromeTabbedActivityTestRule();

    private GlicTestEnvironmentAndroid mTestEnv;
    private Tab mTab;

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FirstRunStatus.setFirstRunFlowComplete(true);
                    GlicEnabling.setEnabledForTesting(true, /* forwardToNative= */ true);
                    mTestEnv = new GlicTestEnvironmentAndroid();
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));
        if (mTestEnv != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.destroy());
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_link/true"
    })
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testLinkContextMenuInvokesGlicBottomSheet() throws Exception {
        startTestPage();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", CONTEXT_MENU_EXECUTED)
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .build();

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                /* activity= */ null,
                mTab,
                "testLink",
                R.id.contextmenu_ask_gemini);

        waitForGlicSheetShowing(true);
        waitForWebClientConnected();
        assertEquals(
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK,
                waitForPanelOpenInvocationSource());

        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        "GlicAndroidSidePanel",
        ChromeFeatureList.GLIC_ANDROID_TABLET,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_link/true"
    })
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testLinkContextMenuInvokesGlicSidePanel() throws Exception {
        startNonFoldableTestPage();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", CONTEXT_MENU_EXECUTED)
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .build();

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                /* activity= */ null,
                mTab,
                "testLink",
                R.id.contextmenu_ask_gemini);

        waitForSidePanelShowing();
        waitForWebClientConnected();
        assertEquals(
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK,
                waitForPanelOpenInvocationSource());

        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        "GlicAndroidSidePanel",
        ChromeFeatureList.GLIC_ANDROID_TABLET,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true"
    })
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testPageContextMenuInvokesOnSidePanel() throws Exception {
        startNonFoldableTestPage();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Page", CONTEXT_MENU_EXECUTED)
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .build();

        ContextMenuCoordinator menu = openPageContextMenuByMouseRightClick("testEmptySpace");
        assertNotNull("Expected page context menu to open on right click.", menu);
        ContextMenuUtils.selectOpenContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                /* activity= */ null,
                menu,
                R.id.contextmenu_ask_gemini);

        waitForSidePanelShowing();
        waitForWebClientConnected();
        assertEquals(
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE,
                waitForPanelOpenInvocationSource());

        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_CONTEXTUAL_SEARCH)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU
                + ":show_on_selection/true/send_selected_text/true/max_selected_text_length/"
                + MAX_SELECTED_TEXT_LENGTH
    })
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testTextSelectionSendsSanitizedPromptToMojo() throws Exception {
        startTestPage();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.WebContentsContextMenu.TextSelection", CONTEXT_MENU_EXECUTED)
                        .expectBooleanRecord("Glic.EntryPoint.SendSelectedTextSucceeded", true)
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .build();

        selectLongTextAndClickAskGemini();

        waitForGlicSheetShowing(true);
        waitForWebClientConnected();
        InvocationResult invocation = waitForInvocation();
        assertEquals(
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION,
                invocation.mInvocationSource);
        assertEquals(List.of(EXPECTED_CAPPED_PROMPT), invocation.mPrompts);
        assertEquals(1, getInvocationCount());

        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_CONTEXTUAL_SEARCH)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.GLIC_NATIVE_FRE_ANDROID,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU
                + ":show_on_selection/true/send_selected_text/true/max_selected_text_length/"
                + MAX_SELECTED_TEXT_LENGTH
    })
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        "GlicMessageFirstFre",
        "GlicActionFirstFRE"
    })
    public void testTextSelectionNativeFreAcceptDeliversDeferredPrompt() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.setFreCompletedForNewProfiles(false));
        startTestPage();

        selectLongTextAndClickAskGemini();

        waitForView(withId(glic_fre_root));
        waitForWebClientConnected();
        assertZeroMojoInvocations();

        onView(withId(glic_fre_accept_button)).perform(scrollTo(), click());

        waitForViewDoesNotExist(withId(glic_fre_root));
        InvocationResult invocation = waitForInvocation();
        assertEquals(
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION,
                invocation.mInvocationSource);
        assertEquals(List.of(EXPECTED_CAPPED_PROMPT), invocation.mPrompts);
        assertEquals(1, getInvocationCount());
        assertTrue(
                "FRE consent should be completed after accept.",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTestEnv.isProfileFreCompleted(mTab.getProfile())));
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_CONTEXTUAL_SEARCH)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.GLIC_NATIVE_FRE_ANDROID,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU
                + ":show_on_selection/true/send_selected_text/true/max_selected_text_length/"
                + MAX_SELECTED_TEXT_LENGTH
    })
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        "GlicMessageFirstFre",
        "GlicActionFirstFRE"
    })
    public void testTextSelectionNativeFreDismissCancelsInvocation() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.setFreCompletedForNewProfiles(false));
        startTestPage();

        selectLongTextAndClickAskGemini();

        waitForView(withId(glic_fre_root));
        waitForWebClientConnected();
        assertZeroMojoInvocations();

        onView(withId(glic_fre_close_button)).perform(click());

        waitForGlicSheetShowing(false);
        assertFalse(
                "FRE consent should remain incomplete after dismissal.",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTestEnv.isProfileFreCompleted(mTab.getProfile())));
        // The cancelled invocation no longer keeps the blank instance alive.
        CriteriaHelper.pollUiThread(
                () -> mTestEnv.getGuestWebContents() == null, MOJO_TIMEOUT_MS, POLL_INTERVAL_MS);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        "GlicAndroidSidePanel",
        ChromeFeatureList.GLIC_ANDROID_TABLET,
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_gemini_on_tab_strip/true"
    })
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testTabStripShareAndUnshareWithGemini() throws Exception {
        startNonFoldableTestPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> HierarchicalMenuController.setDrillDownOverrideValueForTesting(true));
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        String shareTabLabel =
                activity.getResources()
                        .getQuantityString(R.plurals.tab_cxmenu_glic_start_share, 1, 1);

        showTabStripContextMenu(mTab);
        waitForView(withText(shareTabLabel)).perform(click());
        waitForView(withText(R.string.tab_cxmenu_glic_create_new_chat)).perform(click());

        waitForSidePanelShowing();
        waitForWebClientConnected();
        assertEquals(GlicInvocationSource.TAB_CONTEXT_MENU, waitForPanelOpenInvocationSource());
        CriteriaHelper.pollUiThread(
                () -> getService().isTabPinnedToAnyInstance(List.of(mTab)),
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);

        showTabStripContextMenu(mTab);
        waitForView(withText(R.string.tab_cxmenu_glic_unshare)).perform(click());

        CriteriaHelper.pollUiThread(
                () -> !getService().isTabPinnedToAnyInstance(List.of(mTab)),
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);
    }

    private void startTestPage() throws Exception {
        mActivityTestRule.startMainActivityOnBlankPage();
        String testPageUrl = mActivityTestRule.getTestServer().getURL(TEST_PAGE_PATH);
        mActivityTestRule.loadUrl(testPageUrl);
        mTab = mActivityTestRule.getActivityTab();
    }

    // Side panel entry points stay disabled on foldables (crbug.com/519677400); override before
    // native startup so tablet side-panel tests still exercise that path on the foldable CQ AVD.
    private void startNonFoldableTestPage() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> DeviceInfo.setIsFoldableForTesting(false));
        startTestPage();
    }

    // ClickUtils#mouseContextClickView tags events with TOOL_TYPE_FINGER, which EventForwarder
    // drops on API < 34; dispatch TOOL_TYPE_MOUSE directly so MenuSourceType.MOUSE works across
    // all supported Android levels.
    private ContextMenuCoordinator openPageContextMenuByMouseRightClick(String domNodeId)
            throws Exception {
        WebContents webContents = mTab.getWebContents();
        assertNotNull(webContents);
        DOMUtils.waitForNonZeroNodeBounds(webContents, domNodeId);
        DOMUtils.scrollNodeIntoView(webContents, domNodeId);
        Rect clientRect = DOMUtils.getNodeClientRect(webContents, domNodeId);
        RenderCoordinates coords = RenderCoordinates.fromWebContents(webContents);
        double devicePixelRatio =
                Double.parseDouble(
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                webContents, "window.devicePixelRatio"));
        double cssToPix = coords.getPageScaleFactor() * devicePixelRatio;
        float clickX = (float) (clientRect.exactCenterX() * cssToPix);
        float clickY =
                (float) (clientRect.exactCenterY() * cssToPix) + coords.getContentOffsetTopPixInt();
        var viewAndroidDelegate = webContents.getViewAndroidDelegate();
        assertNotNull(viewAndroidDelegate);
        View containerView = viewAndroidDelegate.getContainerView();
        assertNotNull(containerView);

        AtomicReference<ContextMenuCoordinator> coordinatorRef = new AtomicReference<>();
        CallbackHelper shownCallback = new CallbackHelper();
        ContextMenuHelper.setMenuShownCallbackForTests(
                coordinator -> {
                    coordinatorRef.set(coordinator);
                    shownCallback.notifyCalled();
                });
        try {
            int callCount = shownCallback.getCallCount();
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        long downTime = SystemClock.uptimeMillis();
                        MotionEvent pressEvent =
                                createMouseRightClickEvent(
                                        MotionEvent.ACTION_BUTTON_PRESS, downTime, clickX, clickY);
                        MotionEvent releaseEvent =
                                createMouseRightClickEvent(
                                        MotionEvent.ACTION_BUTTON_RELEASE,
                                        downTime,
                                        clickX,
                                        clickY);
                        try {
                            containerView.dispatchGenericMotionEvent(pressEvent);
                            containerView.dispatchGenericMotionEvent(releaseEvent);
                        } finally {
                            pressEvent.recycle();
                            releaseEvent.recycle();
                        }
                    });
            shownCallback.waitForCallback(callCount);
            return coordinatorRef.get();
        } finally {
            ContextMenuHelper.setMenuShownCallbackForTests(unused -> {});
        }
    }

    private static MotionEvent createMouseRightClickEvent(
            int action, long downTime, float x, float y) {
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[1];
        coords[0] = new MotionEvent.PointerCoords();
        coords[0].x = x;
        coords[0].y = y;
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[1];
        properties[0] = new MotionEvent.PointerProperties();
        properties[0].id = 0;
        properties[0].toolType = MotionEvent.TOOL_TYPE_MOUSE;
        return MotionEvent.obtain(
                downTime,
                SystemClock.uptimeMillis(),
                action,
                1,
                properties,
                coords,
                0,
                MotionEvent.BUTTON_SECONDARY,
                0.0f,
                0.0f,
                0,
                0,
                InputDevice.SOURCE_MOUSE,
                0);
    }

    private void selectLongTextAndClickAskGemini() throws Exception {
        WebContents webContents = mTab.getWebContents();
        assertNotNull(webContents);
        DOMUtils.waitForNonZeroNodeBounds(webContents, "longText");
        DOMUtils.longPressNode(webContents, "longText");

        CriteriaHelper.pollUiThread(
                () -> {
                    SelectionPopupController controller =
                            SelectionPopupController.fromWebContents(webContents);
                    return controller.isSelectActionBarShowing()
                            && controller.hasSelection()
                            && !TextUtils.isEmpty(controller.getSelectedText());
                },
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);

        String askGeminiLabel =
                mActivityTestRule
                        .getActivity()
                        .getString(R.string.glic_button_entrypoint_ask_gemini_label);
        UiDevice device = UiDevice.getInstance(InstrumentationRegistry.getInstrumentation());
        UiObject2 askGeminiItem =
                device.wait(Until.findObject(By.text(askGeminiLabel)), MOJO_TIMEOUT_MS);
        assertNotNull("Expected floating ActionMode to show Ask Gemini.", askGeminiItem);
        askGeminiItem.click();
    }

    private void showTabStripContextMenu(Tab tab) {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        LayoutManagerChrome layoutManager = activity.getLayoutManager();
        assertNotNull("Expected LayoutManagerChrome.", layoutManager);
        StripLayoutHelperManager manager = layoutManager.getStripLayoutHelperManager();
        assertNotNull("Expected StripLayoutHelperManager.", manager);
        StripLayoutHelper strip = manager.getStripLayoutHelper(/* incognito= */ false);
        assertNotNull("Expected StripLayoutHelper.", strip);
        CriteriaHelper.pollUiThread(() -> !strip.isAnimatingForTesting());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StripLayoutTab stripTab = strip.findTabById(tab.getId());
                    assertNotNull("Expected StripLayoutTab for active tab.", stripTab);
                    float x = stripTab.getDrawX() + stripTab.getWidth() / 2;
                    float y = stripTab.getDrawY() + stripTab.getHeight() / 2;
                    manager.simulateLongPress(x, y);
                });
        waitForView(withId(R.id.tab_group_action_menu_list));
    }

    private GlicKeyedService getService() {
        return GlicKeyedServiceFactory.getForProfile(mTab.getProfile());
    }

    private void waitForWebClientConnected() {
        CriteriaHelper.pollUiThread(
                () -> mTestEnv.isWebClientConnected() && mTestEnv.getGuestWebContents() != null,
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);
    }

    private void waitForGlicSheetShowing(boolean open) {
        CriteriaHelper.pollUiThread(
                () -> {
                    TabbedRootUiCoordinator coordinator =
                            (TabbedRootUiCoordinator)
                                    mActivityTestRule
                                            .getActivity()
                                            .getRootUiCoordinatorForTesting();
                    return coordinator.getTabBottomSheetManagerForTesting().isSheetShowing()
                            == open;
                },
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);
    }

    private void waitForSidePanelShowing() {
        CriteriaHelper.pollUiThread(this::isSidePanelShowing, MOJO_TIMEOUT_MS, POLL_INTERVAL_MS);
    }

    private boolean isSidePanelShowing() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabbedRootUiCoordinator coordinator =
                (TabbedRootUiCoordinator) activity.getRootUiCoordinatorForTesting();
        if (coordinator == null) {
            return false;
        }
        var bottomSheetManager = coordinator.getTabBottomSheetManagerForTesting();
        if (bottomSheetManager != null && bottomSheetManager.isSheetShowing()) {
            return false;
        }
        SidePanelContainerCoordinator sidePanelCoordinator =
                coordinator.getSidePanelContainerCoordinatorForTesting();
        if (!(sidePanelCoordinator instanceof SideUiContainer sideUiContainer)) {
            return false;
        }
        View containerView = sideUiContainer.getView();
        if (containerView.getParent() == null || containerView.getWidth() <= 0) {
            return false;
        }
        Profile profile = mTab.getProfile();
        ChromeAndroidTask task =
                ChromeAndroidTaskTrackerFactory.getInstance().get(activity.getTaskId());
        if (task == null || profile == null) {
            return false;
        }
        JniPtr<NativeBrowserWindowInterface> browserWindow =
                task.getNativeBrowserWindow(profile, activity);
        return browserWindow != null && getService().isPanelShowingForBrowser(browserWindow);
    }

    private int waitForPanelOpenInvocationSource() throws Exception {
        WebContents guestWebContents =
                ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.getGuestWebContents());
        assertNotNull(guestWebContents);
        String jsonResult =
                JavaScriptUtils.runJavascriptWithAsyncResult(
                        guestWebContents,
                        "(async () => {"
                                + "  const invocationSource = await"
                                + " window.glicTestClient.waitForPanelOpenInvocationSource();"
                                + "  window.domAutomationController.send({invocationSource});"
                                + "})();");
        return new JSONObject(jsonResult).getInt("invocationSource");
    }

    private InvocationResult waitForInvocation() throws Exception {
        WebContents guestWebContents =
                ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.getGuestWebContents());
        assertNotNull(guestWebContents);
        String jsonResult =
                JavaScriptUtils.runJavascriptWithAsyncResult(
                        guestWebContents,
                        "(async () => {"
                                + "  const res = await window.glicTestClient.waitForInvocation();"
                                + "  window.domAutomationController.send(res);"
                                + "})();");
        JSONObject json = new JSONObject(jsonResult);
        JSONArray promptsArray = json.getJSONArray("prompts");
        List<String> prompts = new ArrayList<>(promptsArray.length());
        for (int i = 0; i < promptsArray.length(); i++) {
            prompts.add(promptsArray.getString(i));
        }
        return new InvocationResult(json.getInt("invocationSource"), prompts);
    }

    private int getInvocationCount() throws Exception {
        WebContents guestWebContents =
                ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.getGuestWebContents());
        assertNotNull("Expected guest WebContents to be alive.", guestWebContents);
        String count =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        guestWebContents, "window.glicTestClient.getInvocationCount()");
        return Integer.parseInt(count);
    }

    private void assertZeroMojoInvocations() throws Exception {
        assertEquals("Expected zero Mojo invocations.", 0, getInvocationCount());
    }

    private static ViewInteraction waitForView(Matcher<View> matcher) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        onView(matcher).check(matches(isDisplayed()));
                    } catch (NoMatchingViewException | AssertionError e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);
        return onView(matcher);
    }

    private static void waitForViewDoesNotExist(Matcher<View> matcher) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        onView(matcher).check(doesNotExist());
                    } catch (AssertionError e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                MOJO_TIMEOUT_MS,
                POLL_INTERVAL_MS);
    }
}
