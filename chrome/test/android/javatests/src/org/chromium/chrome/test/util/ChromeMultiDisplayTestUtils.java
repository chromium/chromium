// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util;

import android.app.Activity;
import android.app.ActivityOptions;
import android.content.Context;
import android.graphics.Rect;
import android.graphics.RectF;
import android.hardware.display.DisplayManager;
import android.hardware.display.DisplayTopology;
import android.os.Build;
import android.util.Pair;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.ui.browser_window.BrowserWindowType;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroidManager;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils;

/**
 * Chrome's {@link SimulatedDisplayTestUtils.WindowLauncher}: opens new Chrome windows for {@link
 * SimulatedDisplayTestUtils#launchOnDisplay} through Chrome's own production window creators.
 *
 * <p>It supports {@link BrowserWindowType#NORMAL}, and throws for any other type. It is registered
 * with {@code @ServiceImpl}, so tests in an APK that includes it don't need to wire anything up.
 *
 * <p>When Chrome's display topology is on, the launcher first waits until Chrome has received the
 * target display from the OS topology. Chrome learns about displays asynchronously, and a display
 * the rule has just added may not have reached it yet.
 */
@NullMarked
@ServiceImpl(SimulatedDisplayTestUtils.WindowLauncher.class)
public class ChromeMultiDisplayTestUtils implements SimulatedDisplayTestUtils.WindowLauncher {
    /** Unscaled timeout for Chrome to learn about a display. */
    private static final long WAIT_TIMEOUT_MS = 15000;

    private static final long CHECK_INTERVAL_MS = 50;

    /** Public no-argument constructor, as {@code ServiceLoader} requires. */
    public ChromeMultiDisplayTestUtils() {}

    @Override
    public void launchWindow(int windowType, Activity sourceActivity, int displayId, Rect bounds) {
        if (windowType != BrowserWindowType.NORMAL) {
            throw new IllegalArgumentException(
                    "launchOnDisplay supports BrowserWindowType.NORMAL, not " + windowType);
        }
        launchNormalWindow(sourceActivity, displayId, bounds);
    }

    /**
     * Opens a normal window with {@code MultiInstanceOrchestrator#createNewWindow}, which builds
     * the intent and passes our activity options unchanged to {@code startActivity}.
     */
    private static void launchNormalWindow(Activity sourceActivity, int displayId, Rect bounds) {
        if (isDisplayTopologyAvailable()) {
            waitForChromeToResolve(getDisplayGlobalDipBounds(displayId), displayId);
        }
        ActivityOptions options =
                ActivityOptions.makeBasic().setLaunchDisplayId(displayId).setLaunchBounds(bounds);
        boolean started =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                MultiInstanceOrchestratorFactory.getInstance()
                                        .createNewWindow(
                                                sourceActivity,
                                                /* profile= */ null,
                                                /* additionalIntentExtras= */ null,
                                                options.toBundle(),
                                                NewWindowAppSource.UNKNOWN));
        if (!started) {
            throw new AssertionError(
                    "MultiInstanceOrchestrator.createNewWindow did not start a window on display "
                            + displayId);
        }
    }

    private static boolean isDisplayTopologyAvailable() {
        return ThreadUtils.runOnUiThreadBlocking(DisplayAndroidManager::isDisplayTopologyAvailable);
    }

    /**
     * Waits until Chrome maps {@code globalDip} to {@code displayId}, which means Chrome has
     * received the display and its place in the topology. The check only reads Chrome's state.
     */
    private static void waitForChromeToResolve(Rect globalDip, int displayId) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Pair<DisplayAndroid, Rect> resolved =
                            DisplayUtil.convertGlobalDipToLocalPxCoordinates(globalDip);
                    @Nullable Integer resolvedId =
                            resolved == null ? null : resolved.first.getDisplayId();
                    if (resolvedId == null || resolvedId != displayId) {
                        throw new CriteriaNotSatisfiedException(
                                "Chrome maps "
                                        + globalDip
                                        + " (global dp) to display "
                                        + resolvedId
                                        + ", not to the new display "
                                        + displayId);
                    }
                },
                WAIT_TIMEOUT_MS,
                CHECK_INTERVAL_MS);
    }

    private static Rect getDisplayGlobalDipBounds(int displayId) {
        RectF bounds = getDisplayTopologyBounds(displayId);
        return new Rect(
                Math.round(bounds.left),
                Math.round(bounds.top),
                Math.round(bounds.right),
                Math.round(bounds.bottom));
    }

    /** Returns the display's bounds in the OS topology, in global dp. */
    private static RectF getDisplayTopologyBounds(int displayId) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            throw new IllegalStateException("The display topology needs Android 17");
        }
        Context context = ContextUtils.getApplicationContext();
        DisplayTopology topology =
                context.getSystemService(DisplayManager.class).getDisplayTopology();
        RectF bounds = topology == null ? null : topology.getAbsoluteBounds().get(displayId);
        if (bounds == null) {
            throw new IllegalStateException(
                    "Display " + displayId + " is not in the OS topology: " + topology);
        }
        return bounds;
    }
}
