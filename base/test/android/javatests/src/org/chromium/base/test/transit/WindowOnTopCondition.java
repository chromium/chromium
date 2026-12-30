// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import android.accessibilityservice.AccessibilityServiceInfo;
import android.app.UiAutomation;
import android.graphics.Rect;
import android.os.Build;
import android.util.SparseArray;
import android.view.Display;
import android.view.View;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityWindowInfo;

import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.Configurator;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.UiAutomationUtils;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;
import java.util.function.Supplier;

/**
 * Waits until a window is present in WindowManagerService interactive accessibility windows ({@link
 * UiAutomation#getWindows()}) and unoccluded by higher-layer {@code TYPE_APPLICATION} windows.
 *
 * <p>On desktop freeform multi-window, {@link View#hasWindowFocus()} can turn {@code true} after
 * {@code moveTaskToFront()} before WindowManagerService updates the interactive window z-order,
 * causing subsequent taps to hit the previously top overlapping window. Note that this does not
 * wait for the SurfaceFlinger-to-{@code InputDispatcher} input-window commit; callers dispatching
 * input events immediately after may also need {@link UiAutomationUtils#syncInputTransactions()}.
 */
@NullMarked
public class WindowOnTopCondition extends InstrumentationThreadCondition {
    // AccessibilityWindowInfo.UNDEFINED_WINDOW_ID is @hide in the Android SDK.
    @VisibleForTesting static final int UNDEFINED_WINDOW_ID = -1;

    private static final class TargetInfo {
        final int mWindowId;
        final int mDisplayId;
        final Rect mSystemBarInsets;

        TargetInfo(int windowId, int displayId, Rect systemBarInsets) {
            mWindowId = windowId;
            mDisplayId = displayId;
            mSystemBarInsets = systemBarInsets;
        }
    }

    @VisibleForTesting
    static final class WindowInfo {
        final int mId;
        final int mType;
        final int mLayer;
        final int mParentId;
        final boolean mIsInPictureInPictureMode;
        final Rect mBoundsInScreen;

        WindowInfo(
                int id,
                int type,
                int layer,
                int parentId,
                boolean isInPictureInPictureMode,
                Rect boundsInScreen) {
            mId = id;
            mType = type;
            mLayer = layer;
            mParentId = parentId;
            mIsInPictureInPictureMode = isInPictureInPictureMode;
            mBoundsInScreen = boundsInScreen;
        }
    }

    private final Supplier<@Nullable View> mDecorViewSupplier;
    private final @Nullable UiAutomation mUiAutomation;

    /**
     * Runs {@code action} with a {@link WindowOnTopCondition}, enabling {@link
     * AccessibilityServiceInfo#FLAG_RETRIEVE_INTERACTIVE_WINDOWS} for the duration of the wait and
     * restoring it on exit (including on timeout or exception).
     */
    static void runWithCondition(
            Supplier<@Nullable View> decorViewSupplier, Consumer<WindowOnTopCondition> action) {
        if (BuildConfig.IS_ROBOLECTRIC) {
            action.accept(new WindowOnTopCondition(decorViewSupplier, /* uiAutomation= */ null));
            return;
        }

        UiAutomation uiAutomation =
                InstrumentationRegistry.getInstrumentation()
                        .getUiAutomation(Configurator.getInstance().getUiAutomationFlags());
        assert uiAutomation != null : "UiAutomation is null";
        AccessibilityServiceInfo serviceInfo = uiAutomation.getServiceInfo();
        assert serviceInfo != null : "UiAutomation AccessibilityServiceInfo is null";

        boolean addedFlag =
                (serviceInfo.flags & AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS)
                        == 0;
        if (addedFlag) {
            serviceInfo.flags |= AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;
            uiAutomation.setServiceInfo(serviceInfo);
        }
        try {
            action.accept(new WindowOnTopCondition(decorViewSupplier, uiAutomation));
        } finally {
            if (addedFlag) {
                AccessibilityServiceInfo restored = uiAutomation.getServiceInfo();
                if (restored != null) {
                    restored.flags &= ~AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;
                    uiAutomation.setServiceInfo(restored);
                }
            }
        }
    }

    /**
     * Waits until the window hosting {@code decorViewSupplier}'s DecorView is present in
     * WindowManagerService interactive accessibility windows ({@link UiAutomation#getWindows()})
     * and unoccluded by higher-layer {@code TYPE_APPLICATION} windows.
     *
     * <p>Note: this does not wait for the SurfaceFlinger-to-{@code InputDispatcher} input-window
     * commit; callers dispatching input events immediately after may also need {@link
     * UiAutomationUtils#syncInputTransactions()}.
     */
    public static void waitForWindowOnTop(Supplier<@Nullable View> decorViewSupplier) {
        runWithCondition(decorViewSupplier, windowOnTop -> Triggers.noopTo().waitFor(windowOnTop));
    }

    private WindowOnTopCondition(
            Supplier<@Nullable View> decorViewSupplier, @Nullable UiAutomation uiAutomation) {
        mDecorViewSupplier = decorViewSupplier;
        mUiAutomation = uiAutomation;
    }

    @Override
    public String buildDescription() {
        return "Window is on top of overlapping app windows";
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        if (mUiAutomation == null) {
            assert BuildConfig.IS_ROBOLECTRIC;
            return fulfilled("Skipped on Robolectric");
        }

        TargetInfo targetInfo = readTargetInfoOnUiThread();
        if (targetInfo == null) {
            return awaiting("Decor view not attached/laid out");
        }
        if (targetInfo.mWindowId == UNDEFINED_WINDOW_ID) {
            return awaiting("Waiting for accessibility window ID");
        }

        List<AccessibilityWindowInfo> windows =
                getWindowsForDisplay(mUiAutomation, targetInfo.mDisplayId);
        if (windows == null || windows.isEmpty()) {
            return awaiting("Waiting for interactive windows");
        }

        return checkWindows(
                snapshotAndRecycle(windows), targetInfo.mWindowId, targetInfo.mSystemBarInsets);
    }

    @VisibleForTesting
    static ConditionStatus checkWindows(
            List<WindowInfo> windows, int targetWindowId, Rect systemBarInsets) {
        if (targetWindowId == UNDEFINED_WINDOW_ID) {
            return awaiting("Waiting for accessibility window ID");
        }
        WindowInfo targetWindow = findById(windows, targetWindowId);
        if (targetWindow == null) {
            return awaiting(
                    "Target window id=%d not in %d interactive windows",
                    targetWindowId, windows.size());
        }

        if (targetWindow.mBoundsInScreen.isEmpty()) {
            return awaiting("Target window id=%d has empty bounds", targetWindow.mId);
        }

        // Exclude system-bar insets (status bar, navigation bar, caption bar) from the target
        // window bounds. On Android 14/15 (including AAOS), task caption bars hosted in a
        // SurfaceControlViewHost are exposed as higher-layer TYPE_APPLICATION windows with no
        // parent covering the caption/status bar inset area.
        Rect targetContentBounds = insetBounds(targetWindow.mBoundsInScreen, systemBarInsets);

        for (WindowInfo other : windows) {
            if (other.mId == targetWindow.mId
                    || other.mType != AccessibilityWindowInfo.TYPE_APPLICATION
                    || other.mIsInPictureInPictureMode
                    || other.mBoundsInScreen.isEmpty()
                    || isDescendant(other, targetWindow.mId, windows)) {
                continue;
            }
            if (other.mLayer > targetWindow.mLayer
                    && Rect.intersects(other.mBoundsInScreen, targetContentBounds)) {
                return awaiting(
                        "Occluded by app window id=%d (layer %d > %d, bounds=%s, target=%s)",
                        other.mId,
                        other.mLayer,
                        targetWindow.mLayer,
                        other.mBoundsInScreen,
                        targetContentBounds);
            }
        }
        return fulfilled("Window id=%d layer=%d unoccluded", targetWindow.mId, targetWindow.mLayer);
    }

    private static Rect insetBounds(Rect bounds, Rect insets) {
        Rect inset =
                new Rect(
                        bounds.left + Math.max(0, insets.left),
                        bounds.top + Math.max(0, insets.top),
                        bounds.right - Math.max(0, insets.right),
                        bounds.bottom - Math.max(0, insets.bottom));
        return inset.isEmpty() ? bounds : inset;
    }

    private static @Nullable WindowInfo findById(List<WindowInfo> windows, int id) {
        for (WindowInfo window : windows) {
            if (window.mId == id) return window;
        }
        return null;
    }

    private static boolean isDescendant(
            WindowInfo candidate, int ancestorId, List<WindowInfo> windows) {
        int parentId = candidate.mParentId;
        for (int hops = 0; parentId != UNDEFINED_WINDOW_ID && hops < windows.size(); hops++) {
            if (parentId == ancestorId) return true;
            WindowInfo parent = findById(windows, parentId);
            if (parent == null) return false;
            parentId = parent.mParentId;
        }
        return false;
    }

    private static List<WindowInfo> snapshotAndRecycle(List<AccessibilityWindowInfo> windows) {
        List<WindowInfo> snapshots = new ArrayList<>(windows.size());
        try {
            for (AccessibilityWindowInfo window : windows) {
                Rect bounds = new Rect();
                window.getBoundsInScreen(bounds);
                int parentId = UNDEFINED_WINDOW_ID;
                AccessibilityWindowInfo parent = window.getParent();
                if (parent != null) {
                    parentId = parent.getId();
                    parent.recycle();
                }
                snapshots.add(
                        new WindowInfo(
                                window.getId(),
                                window.getType(),
                                window.getLayer(),
                                parentId,
                                window.isInPictureInPictureMode(),
                                bounds));
            }
        } finally {
            for (AccessibilityWindowInfo window : windows) {
                window.recycle();
            }
        }
        return snapshots;
    }

    private @Nullable TargetInfo readTargetInfoOnUiThread() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View decorView = mDecorViewSupplier.get();
                    if (decorView == null
                            || !decorView.isAttachedToWindow()
                            || decorView.getWidth() == 0
                            || decorView.getHeight() == 0) {
                        return null;
                    }
                    int windowId = UNDEFINED_WINDOW_ID;
                    AccessibilityNodeInfo node = decorView.createAccessibilityNodeInfo();
                    if (node != null) {
                        windowId = node.getWindowId();
                        node.recycle();
                    }
                    Display display = decorView.getDisplay();
                    int displayId =
                            display != null ? display.getDisplayId() : Display.DEFAULT_DISPLAY;
                    Rect systemBarInsets = new Rect();
                    WindowInsets rootInsets = decorView.getRootWindowInsets();
                    if (rootInsets != null) {
                        Insets insets =
                                WindowInsetsCompat.toWindowInsetsCompat(rootInsets, decorView)
                                        .getInsets(WindowInsetsCompat.Type.systemBars());
                        systemBarInsets.set(insets.left, insets.top, insets.right, insets.bottom);
                    }
                    return new TargetInfo(windowId, displayId, systemBarInsets);
                });
    }

    private static @Nullable List<AccessibilityWindowInfo> getWindowsForDisplay(
            UiAutomation uiAutomation, int displayId) {
        if (displayId != Display.DEFAULT_DISPLAY
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            SparseArray<List<AccessibilityWindowInfo>> all = uiAutomation.getWindowsOnAllDisplays();
            if (all == null) return null;
            List<AccessibilityWindowInfo> targetWindows = null;
            for (int i = 0; i < all.size(); i++) {
                List<AccessibilityWindowInfo> displayWindows = all.valueAt(i);
                if (all.keyAt(i) == displayId) {
                    targetWindows = displayWindows;
                } else if (displayWindows != null) {
                    for (AccessibilityWindowInfo other : displayWindows) {
                        other.recycle();
                    }
                }
            }
            return targetWindows;
        }
        return uiAutomation.getWindows();
    }
}
