// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import android.graphics.RectF;
import android.os.SystemClock;

import org.hamcrest.Matchers;
import org.junit.Assert;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.test.util.TouchCommon;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** Utility methods for testing the {@link BrowserControlsManager}. */
public class FullscreenManagerTestUtils {
    private static final long DRAG_DURATION_MS = 500;
    private static final int DRAG_DISPATCH_INTERVAL_MS = 16;

    // Slower debug and emulator builds can exceed CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL while
    // browser controls animate to their target position.
    private static final long WAIT_FOR_POSITION_TIMEOUT_MS = 5000L;

    private static RectF getVisibleViewportScreenBounds(ChromeActivity activity) {
        CompositorViewHolder compositorViewHolder = activity.getCompositorViewHolderForTesting();
        RectF visibleViewport = new RectF();
        int[] location = new int[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    compositorViewHolder.getVisibleViewport(visibleViewport);
                    compositorViewHolder.getLocationOnScreen(location);
                });
        visibleViewport.offset(location[0], location[1]);
        return visibleViewport;
    }

    /**
     * Performs a vertical wall-clock drag inside the visible web-content viewport.
     *
     * <p>Coordinates are derived from {@link CompositorViewHolder#getVisibleViewport(RectF)} so the
     * drag stays below the status bar, display cutout, and shown top controls, and above bottom
     * controls and system navigation bars.
     *
     * @param activity The ChromeActivity to drag in.
     * @param dragDown True to drag downward (top to bottom); false to drag upward (bottom to top).
     */
    public static void dragVerticallyInVisibleViewport(ChromeActivity activity, boolean dragDown) {
        RectF visibleViewport = getVisibleViewportScreenBounds(activity);
        float x = visibleViewport.centerX();
        float margin = visibleViewport.height() * 0.1f;
        float topY = visibleViewport.top + margin;
        float bottomY = visibleViewport.bottom - margin;
        float fromY = dragDown ? topY : bottomY;
        float toY = dragDown ? bottomY : topY;
        // Drag in real wall-clock time so renderer scroll resampling and DidOverscroll callbacks
        // process incremental MOVE events instead of coalescing simulated-time bursts.
        TouchCommon.performWallClockDrag(
                activity,
                x,
                x,
                fromY,
                toY,
                DRAG_DURATION_MS,
                DRAG_DISPATCH_INTERVAL_MS,
                /* preventFling= */ true);
    }

    /**
     * Scrolls the underlying web page to show or hide the browser controls.
     *
     * @param activity The ChromeActivity.
     * @param show Whether the browser controls should be shown.
     */
    public static void scrollBrowserControls(ChromeActivity activity, boolean show) {
        BrowserControlsStateProvider browserControlsStateProvider =
                activity.getBrowserControlsManager();
        int browserControlsHeight =
                ThreadUtils.runOnUiThreadBlocking(
                        browserControlsStateProvider::getTopControlsHeight);

        waitForPageToBeScrollable(
                ThreadUtils.runOnUiThreadBlocking(() -> activity.getActivityTab()));

        RectF visibleViewport = getVisibleViewportScreenBounds(activity);
        float margin = Math.min(50f, visibleViewport.height() * 0.1f);
        float safeTopY = visibleViewport.top + margin;
        float safeBottomY = visibleViewport.bottom - margin;
        float dragX = visibleViewport.centerX();
        float dragDistance = Math.min(safeBottomY - safeTopY, browserControlsHeight * 2f);
        float midY = (safeTopY + safeBottomY) / 2f;
        // Use a larger scroll range than the height of the browser controls to ensure we overcome
        // the delay in a scroll start being sent, and keep the drag within the visible viewport.
        float dragStartY = midY + dragDistance / 2f;
        float dragEndY = midY - dragDistance / 2f;
        int expectedPosition = -browserControlsHeight;

        // The top back button toolbar will still be shown on automotive, even in fullscreen mode.
        if (show) {
            if (!DeviceInfo.isAutomotive()) {
                expectedPosition = 0;
                float tempDragStartY = dragStartY;
                dragStartY = dragEndY;
                dragEndY = tempDragStartY;
            }
        }
        // Drag in real wall-clock time so the renderer's scroll resampler does not coalesce
        // simulated-time events or drop trailing deltas and under-scroll.
        TouchCommon.performWallClockDrag(
                activity,
                dragX,
                dragX,
                dragStartY,
                dragEndY,
                DRAG_DURATION_MS,
                DRAG_DISPATCH_INTERVAL_MS,
                /* preventFling= */ true);
        waitForBrowserControlsPosition(activity, expectedPosition);
    }

    /**
     * Waits for the browser controls to reach the specified position.
     *
     * @param activity The ChromeActivity.
     * @param position The desired top controls offset.
     */
    public static void waitForBrowserControlsPosition(ChromeActivity activity, int position) {
        CriteriaHelper.pollUiThread(
                () -> checkBrowserControlsPosition(activity, position),
                WAIT_FOR_POSITION_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static void checkBrowserControlsPosition(ChromeActivity activity, int position) {
        Criteria.checkThat(
                activity.getBrowserControlsManager().getTopControlOffset(), Matchers.is(position));
    }

    /**
     * Waits for the bottom browser controls min-height offset to match the current bottom controls
     * min height.
     *
     * @param activity The ChromeActivity.
     */
    public static void waitForBottomControlsMinHeightOffset(ChromeActivity activity) {
        CriteriaHelper.pollUiThread(() -> checkBottomControlsMinHeightOffset(activity));
    }

    private static void checkBottomControlsMinHeightOffset(ChromeActivity activity) {
        BrowserControlsStateProvider controls = activity.getBrowserControlsManager();
        Criteria.checkThat(
                controls.getBottomControlsMinHeightOffset(),
                Matchers.is(controls.getBottomControlsMinHeight()));
    }

    /**
     * Waits for the base page to be scrollable.
     *
     * @param tab The current activity tab.
     */
    public static void waitForPageToBeScrollable(final Tab tab) {
        CriteriaHelper.pollUiThread(() -> checkPageToBeScrollable(tab));
    }

    private static void checkPageToBeScrollable(final Tab tab) {
        var webContents = tab.getWebContents();
        var contentView = tab.getContentView();
        Criteria.checkThat("WebContents should exist", webContents, Matchers.notNullValue());
        Criteria.checkThat("ContentView should exist", contentView, Matchers.notNullValue());
        Criteria.checkThat(
                "ContentView height should be positive",
                contentView.getHeight(),
                Matchers.greaterThan(0));
        Criteria.checkThat(
                "Page content height should exceed ContentView height",
                RenderCoordinates.fromWebContents(webContents).getContentHeightPixInt(),
                Matchers.greaterThan(contentView.getHeight()));
    }

    /**
     * Waits until browser controls allow hiding, can shrink the viewport, are idle at offset 0 with
     * no active scroll gesture, and the active tab is scrollable.
     *
     * @param activity The ChromeActivity.
     */
    public static void waitForScrollableBrowserControlsSettled(ChromeActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab = activity.getActivityTab();
                    Criteria.checkThat("Activity tab should exist", tab, Matchers.notNullValue());
                    checkBrowserControlsPosition(activity, 0);
                    checkBottomControlsMinHeightOffset(activity);
                    checkPageToBeScrollable(tab);

                    BrowserControlsStateProvider controls = activity.getBrowserControlsManager();
                    Criteria.checkThat(
                            "Browser controls constraints should allow hiding",
                            TabBrowserControlsConstraintsHelper.getConstraints(tab),
                            Matchers.is(BrowserControlsState.BOTH));
                    Criteria.checkThat(
                            "Browser controls should shrink viewport when shown",
                            controls.getTopControlsHeight() > controls.getTopControlsMinHeight()
                                    || controls.getBottomControlsHeight()
                                            > controls.getBottomControlsMinHeight(),
                            Matchers.is(true));
                    Criteria.checkThat(
                            "Bottom control offset should be settled at 0",
                            controls.getBottomControlOffset(),
                            Matchers.is(0));
                    Criteria.checkThat(
                            "Browser controls should be idle",
                            BrowserControlsUtils.areBrowserControlsIdle(controls),
                            Matchers.is(true));
                    var compositorViewHolder = activity.getCompositorViewHolderForTesting();
                    Criteria.checkThat(
                            "CompositorViewHolder should exist",
                            compositorViewHolder,
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            "CompositorViewHolder.controlsResizeView should be true",
                            compositorViewHolder.controlsResizeView(),
                            Matchers.is(true));
                    var gestureManager =
                            GestureListenerManager.fromWebContents(tab.getWebContents());
                    Criteria.checkThat(
                            "GestureListenerManager should exist",
                            gestureManager,
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            "No scroll gesture should be in progress",
                            gestureManager.isScrollInProgress(),
                            Matchers.is(false));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /**
     * Waits for the browser controls to be moveable by user gesture.
     *
     * <p>This function requires the browser controls to start fully visible. Then it ensures that
     * at some point the controls can be moved by user gesture. It will then fully cycle the top
     * controls to entirely hidden and back to fully shown.
     *
     * @param activity The ChromeActivity.
     */
    public static void waitForBrowserControlsToBeMoveable(ChromeActivity activity) {
        waitForBrowserControlsToBeMoveable(activity, /* showControls= */ true);
    }

    /**
     * Waits for the browser controls to be moveable by user gesture.
     *
     * <p>This function requires the browser controls to start fully visible. Then it ensures that
     * at some point the controls can be moved by user gesture. If {@code showControls} is true, it
     * will restore the controls to show fully.
     *
     * @param activity The ChromeActivity.
     * @param showControls Whether to keep the controls shown at the end.
     */
    public static void waitForBrowserControlsToBeMoveable(
            ChromeActivity activity, boolean showControls) {
        final BrowserControlsStateProvider browserControlsStateProvider =
                activity.getBrowserControlsManager();
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab = activity.getActivityTab();
                    Criteria.checkThat("Activity tab should exist", tab, Matchers.notNullValue());
                    checkBrowserControlsPosition(activity, 0);
                    Criteria.checkThat(
                            "Bottom control offset should be settled at 0",
                            browserControlsStateProvider.getBottomControlOffset(),
                            Matchers.is(0));
                    checkPageToBeScrollable(tab);
                },
                WAIT_FOR_POSITION_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        final CallbackHelper contentMovedCallback = new CallbackHelper();
        RectF visibleViewport = getVisibleViewportScreenBounds(activity);
        float margin = Math.min(50f, visibleViewport.height() * 0.1f);
        float safeTopY = visibleViewport.top + margin;
        float safeBottomY = visibleViewport.bottom - margin;
        Assert.assertTrue(
                "No scrollable content area between top and bottom controls",
                safeBottomY > safeTopY);
        float dragX = visibleViewport.centerX();

        float[] offsetsAndDelta =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            int controlsDelta =
                                    Math.max(
                                            browserControlsStateProvider.getTopControlsHeight(),
                                            browserControlsStateProvider.getBottomControlsHeight());
                            return new float[] {
                                controlsDelta,
                                browserControlsStateProvider.getTopVisibleContentOffset(),
                                browserControlsStateProvider.getBottomControlOffset()
                            };
                        });
        float controlsDelta = offsetsAndDelta[0];
        float initialTopVisibleContentOffset = offsetsAndDelta[1];
        float initialBottomOffset = offsetsAndDelta[2];
        float probeDelta = Math.min(safeBottomY - safeTopY, controlsDelta * 1.5f);

        BrowserControlsStateProvider.Observer observer =
                new BrowserControlsStateProvider.Observer() {
                    @Override
                    public void onControlsOffsetChanged(
                            int topOffset,
                            int topControlsMinHeightOffset,
                            boolean topControlsMinHeightChanged,
                            int bottomOffset,
                            int bottomControlsMinHeightOffset,
                            boolean bottomControlsMinHeightChanged,
                            boolean requestNewFrame,
                            boolean isVisibilityForced) {
                        if (browserControlsStateProvider.getTopVisibleContentOffset()
                                        != initialTopVisibleContentOffset
                                || browserControlsStateProvider.getBottomControlOffset()
                                        != initialBottomOffset) {
                            contentMovedCallback.notifyCalled();
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> browserControlsStateProvider.addObserver(observer));

        float dragStartY = safeBottomY;
        float dragEndY = safeBottomY - probeDelta;
        try {
            for (int i = 0; i < 10; i++) {
                // Avoid fling so that the next drag has the chance to start with non-moving
                // content.
                TouchCommon.performWallClockDrag(
                        activity,
                        dragX,
                        dragX,
                        dragStartY,
                        dragEndY,
                        DRAG_DURATION_MS,
                        DRAG_DISPATCH_INTERVAL_MS,
                        /* preventFling= */ true);

                try {
                    contentMovedCallback.waitForCallback(0, 1, 500, TimeUnit.MILLISECONDS);
                    scrollBrowserControls(activity, false);
                    if (showControls) {
                        scrollBrowserControls(activity, true);
                    }
                    return;
                } catch (TimeoutException e) {
                    // Renderer may not have processed BrowserControlsState.BOTH yet.
                }
            }
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> browserControlsStateProvider.removeObserver(observer));
        }

        Assert.fail("Visible content never moved as expected.");
    }

    /** Disable any browser visibility overrides for testing. */
    public static void disableBrowserOverrides() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> BrowserStateBrowserControlsVisibilityDelegate.disableForTesting());
    }

    public static void fling(ChromeActivity activity, final int vx, final int vy) {
        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    activity.getActivityTab()
                            .getWebContents()
                            .getEventForwarder()
                            .startFling(
                                    SystemClock.uptimeMillis(),
                                    /* x= */ 0f,
                                    /* y= */ 0f,
                                    /* rawX= */ 0f,
                                    /* rawY= */ 0f,
                                    vx,
                                    vy,
                                    /* syntheticScroll= */ false,
                                    /* preventBoosting= */ false,
                                    /* isTouchpadEvent= */ false,
                                    /* targetViewport= */ true);
                });
    }
}
