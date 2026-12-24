// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.paint_preview;

import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.accessibility.AccessibilityEvent;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.paint_preview.services.PaintPreviewTabService;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.components.paintpreview.player.PlayerManager;
import org.chromium.content_public.browser.WebContentsAccessibility;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Accessibility tests for the {@link TabbedPaintPreview} class. */
@RunWith(ChromeJUnit4ClassRunner.class)
public class TabbedPaintPreviewAccessibilityTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final String TEST_URL = "/chrome/test/data/android/about.html";

    private WebPageStation mPage;

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnTestServerUrl(TEST_URL);
        PaintPreviewTabService.setAccessibilityEnabledForTesting(true);
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.uninitializeForTesting());
    }

    /** Asserts that the player has a non-null {@link WebContentsAccessibility}. */
    @Test
    @MediumTest
    public void smokeTest() throws ExecutionException, TimeoutException {
        Tab tab = mPage.getTab();
        TabbedPaintPreview tabbedPaintPreview =
                ThreadUtils.runOnUiThreadBlocking(() -> TabbedPaintPreview.get(tab));

        // Capture paint preview.
        CallbackHelper captureSuccessCallback = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabbedPaintPreview.capture(
                                result -> {
                                    if (result) {
                                        captureSuccessCallback.notifyCalled();
                                    } else {
                                        Assert.fail("Failed to capture paint preview.");
                                    }
                                }));
        captureSuccessCallback.waitForOnly("Timeout waiting for paint preview capture.");

        // Show the captured paint preview.
        CallbackHelper viewReadyCallback = new CallbackHelper();
        PlayerManager.Listener listener =
                new TabbedPaintPreviewTest.EmptyPlayerListener() {
                    @Override
                    public void onCompositorError(int status) {
                        Assert.fail(
                                "Paint Preview should have been displayed successfully"
                                        + "with no errors.");
                    }

                    @Override
                    public void onViewReady() {
                        viewReadyCallback.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> tabbedPaintPreview.maybeShow(listener));

        // Wait until it's displayed.
        viewReadyCallback.waitForOnly("Paint preview view ready never happened.");

        // Assert accessibility support is initialized.
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        tabbedPaintPreview
                                        .getPlayerManagerForTesting()
                                        .getWebContentsAccessibilityForTesting()
                                != null,
                "PlayerManager doesn't have a valid WebContentsAccessibility.");

        // Try hit testing.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContentsAccessibility wcax =
                            tabbedPaintPreview
                                    .getPlayerManagerForTesting()
                                    .getWebContentsAccessibilityForTesting();
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
                    AccessibilityStateTestHelper.setEventMaskForTesting(
                            AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
                    long time = SystemClock.uptimeMillis();
                    MotionEvent e =
                            MotionEvent.obtain(
                                    time, time, MotionEvent.ACTION_HOVER_ENTER, 20, 20, 0);
                    wcax.onHoverEventNoRenderer(e);
                });

        // Remove the preview.
        ThreadUtils.runOnUiThreadBlocking(() -> tabbedPaintPreview.remove(true, false));
        CriteriaHelper.pollUiThread(
                () -> !tabbedPaintPreview.isAttached(), "Paint Preview not removed.");
    }

    /*
     * Test omnibox keeps focus when the paint preview is removed.
     */
    @Test
    @MediumTest
    public void testOmniboxKeepsFocus() throws ExecutionException, TimeoutException {
        // Open the omnibox and focus the URL bar.
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        ToolbarManager toolbarManager = cta.getToolbarManager();
        String urlBarText = "hello";

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        toolbarManager.beginFuseboxInput(
                                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP)
                                        .setUserText(urlBarText)
                                        .setSelection(TextSelection.SELECT_ALL)));

        // Set up a paint preview in the background.
        Tab tab = mPage.getTab();
        TabbedPaintPreview tabbedPaintPreview =
                ThreadUtils.runOnUiThreadBlocking(() -> TabbedPaintPreview.get(tab));

        // Capture paint preview.
        CallbackHelper captureSuccessCallback = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabbedPaintPreview.capture(
                                result -> {
                                    if (result) {
                                        captureSuccessCallback.notifyCalled();
                                    } else {
                                        Assert.fail("Failed to capture paint preview.");
                                    }
                                }));
        captureSuccessCallback.waitForOnly("Timeout waiting for paint preview capture.");

        // Show the captured paint preview.
        CallbackHelper viewReadyCallback = new CallbackHelper();
        PlayerManager.Listener listener =
                new TabbedPaintPreviewTest.EmptyPlayerListener() {
                    @Override
                    public void onCompositorError(int status) {
                        Assert.fail(
                                "Paint Preview should have been displayed successfully"
                                        + "with no errors.");
                    }

                    @Override
                    public void onViewReady() {
                        viewReadyCallback.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> tabbedPaintPreview.maybeShow(listener));

        // Wait until it's displayed.
        viewReadyCallback.waitForOnly("Paint preview view ready never happened.");

        // Assert accessibility support is initialized.
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        tabbedPaintPreview
                                        .getPlayerManagerForTesting()
                                        .getWebContentsAccessibilityForTesting()
                                != null,
                "PlayerManager doesn't have a valid WebContentsAccessibility.");

        // Remove the paint preview.
        ThreadUtils.runOnUiThreadBlocking(() -> tabbedPaintPreview.remove(false, false));
        CriteriaHelper.pollUiThread(
                () -> !tabbedPaintPreview.isAttached(), "Paint Preview not removed.");

        // Check that the omnibox has not lost focus.
        CriteriaHelper.pollUiThread(
                () -> {
                    boolean isOmniboxFocused = toolbarManager.isUrlBarFocused();
                    Assert.assertTrue("Omnibox focused.", isOmniboxFocused);
                },
                10000,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }
}
