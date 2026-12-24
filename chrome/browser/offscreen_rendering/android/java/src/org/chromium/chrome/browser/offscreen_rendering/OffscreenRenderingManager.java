// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.offscreen_rendering;

import android.content.pm.PackageManager;
import android.os.Process;
import android.util.DisplayMetrics;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.permissions.AndroidPermissionDelegate;
import org.chromium.ui.permissions.PermissionCallback;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * UI-thread singleton that manages offscreen compositing for Android {@link WebContents}.
 *
 * <p>Callers request offscreen rendering by acquiring a scoped {@link Hold} via {@link #acquire}
 * and must call {@link Hold#close} when done. Multiple callers can hold the same {@link
 * WebContents} at once. The page stays attached until the last hold closes, and the newest active
 * hold controls the viewport size. Closing that hold restores the previous active hold's size.
 * Destroying the {@link WebContents} or owning {@link Tab} revokes all active holds for that page.
 *
 * <p>Callers pass a {@link WebContents} without checking whether a {@link Tab} owns it:
 *
 * <ul>
 *   <li><b>Tab-backed pages</b>: On the first hold, the manager calls {@link
 *       Tab#startOffscreenRendering}. When the last hold ends, it calls {@link
 *       Tab#stopOffscreenRendering} if the tab is still alive.
 *   <li><b>Standalone pages</b>: On the first hold, the manager creates a basic {@link
 *       ViewAndroidDelegate} if absent, attaches {@link #getOffscreenWindow}, and sets {@link
 *       Visibility#VISIBLE}. When the last hold ends, it clears the top-level window if it still
 *       points to the offscreen window.
 * </ul>
 *
 * <p>The native compositor initializes on the first active hold and shuts down when no active holds
 * remain. The offscreen {@link WindowAndroid} stays alive for the lifetime of the process so tab
 * builders can reuse it.
 */
@JNINamespace("offscreen_rendering")
@NullMarked
public class OffscreenRenderingManager {
    @JniType("::offscreen_rendering::OffscreenRenderingManagerAndroid")
    interface NativeOffscreenRenderingManagerAndroid extends JniTypeToken {}

    /** Scoped token keeping a {@link WebContents} attached to the shared offscreen compositor. */
    public interface Hold extends AutoCloseable {
        /** Releases this caller's offscreen rendering hold. Safe to call multiple times. */
        @Override
        void close();

        /** Returns true while this hold has not been closed or auto-revoked. */
        boolean isActive();
    }

    private final class HoldImpl implements Hold {
        @Nullable PageEntry mPageEntry;
        final int mWidth;
        final int mHeight;
        boolean mActive = true;
        final @Nullable LifetimeAssert mLifetimeAssert;

        private HoldImpl(PageEntry pageEntry, int width, int height) {
            mPageEntry = pageEntry;
            mWidth = width;
            mHeight = height;
            mLifetimeAssert = LifetimeAssert.create(this);
        }

        @Override
        public void close() {
            ThreadUtils.assertOnUiThread();
            LifetimeAssert.setSafeToGc(mLifetimeAssert, /* value= */ true);
            releaseHold(this);
        }

        @Override
        public boolean isActive() {
            ThreadUtils.assertOnUiThread();
            return mActive;
        }
    }

    /** Tracks active holds, applied viewport size, and observers for one offscreen page. */
    private static final class PageEntry {
        @Nullable WebContents mWebContents;
        @Nullable Tab mTab;
        final List<HoldImpl> mHolds = new ArrayList<>();
        int mAppliedWidth;
        int mAppliedHeight;
        @Nullable WebContentsObserver mWebContentsObserver;
        @Nullable TabObserver mTabObserver;

        PageEntry(WebContents webContents, @Nullable Tab tab) {
            mWebContents = webContents;
            mTab = tab;
        }
    }

    private static @Nullable OffscreenRenderingManager sInstance;

    private @Nullable JniUniquePtr<NativeOffscreenRenderingManagerAndroid> mNativePtr;
    private @Nullable WindowAndroid mOffscreenWindow;
    private final Map<WebContents, PageEntry> mActivePages = new HashMap<>();
    // TODO(crbug.com/560179581): Remove once callers migrate to acquire().
    private final Map<WebContents, Hold> mLegacyHolds = new HashMap<>();
    private final Map<Tab, Hold> mLegacyTabHolds = new HashMap<>();

    private OffscreenRenderingManager() {}

    /** Returns the singleton instance of OffscreenRenderingManager. */
    public static OffscreenRenderingManager getInstance() {
        ThreadUtils.assertOnUiThread();
        if (sInstance == null) {
            sInstance = new OffscreenRenderingManager();
        }
        return sInstance;
    }

    /**
     * Starts offscreen rendering for a standalone WebContents (e.g. Glic WebContents).
     *
     * @param webContents The WebContents to render offscreen.
     */
    @CalledByNative
    public static void startOffscreenRenderingForWebContents(WebContents webContents) {
        DisplayMetrics displayMetrics =
                ContextUtils.getApplicationContext().getResources().getDisplayMetrics();
        getInstance()
                .startOffscreenRenderingForWebContents(
                        webContents, displayMetrics.widthPixels, displayMetrics.heightPixels);
    }

    /**
     * Stops offscreen rendering for a standalone WebContents.
     *
     * @param webContents The WebContents to stop rendering offscreen.
     */
    @CalledByNative
    public static void stopOffscreenRenderingForWebContents(WebContents webContents) {
        getInstance().stopOffscreenRendering(webContents);
    }

    /**
     * Acquires a scoped offscreen rendering hold for {@code webContents}.
     *
     * <p>If {@code width <= 0} or {@code height <= 0}, both dimensions fall back to the current
     * display metrics (clamped to at least 1px). When multiple holds overlap on the same {@link
     * WebContents}, the newest hold's size wins and closing it restores the previous active hold's
     * size.
     *
     * @param webContents The {@link WebContents} to render offscreen.
     * @param width The desired viewport width in pixels, or {@code <= 0} for display default.
     * @param height The desired viewport height in pixels, or {@code <= 0} for display default.
     * @return A scoped {@link Hold}, or {@code null} if {@code webContents} is null, destroyed, or
     *     belongs to a destroyed or stale {@link Tab}.
     */
    public @Nullable Hold acquire(@Nullable WebContents webContents, int width, int height) {
        ThreadUtils.assertOnUiThread();
        if (webContents == null || webContents.isDestroyed()) {
            return null;
        }
        if (width <= 0 || height <= 0) {
            DisplayMetrics displayMetrics =
                    ContextUtils.getApplicationContext().getResources().getDisplayMetrics();
            width = Math.max(1, displayMetrics.widthPixels);
            height = Math.max(1, displayMetrics.heightPixels);
        }

        PageEntry entry = mActivePages.get(webContents);
        Tab tab =
                (entry == null || entry.mTab == null)
                        ? OffscreenRenderingManagerJni.get().getTabForWebContents(webContents)
                        : entry.mTab;
        if (tab != null && (tab.isDestroyed() || tab.getWebContents() != webContents)) {
            return null;
        }

        ensureNativeCompositorInitialized();
        if (mNativePtr == null) {
            return null;
        }

        boolean isPromotedToTab = entry != null && entry.mTab == null && tab != null;
        boolean isNewPage = false;
        if (entry == null) {
            isNewPage = true;
            entry = new PageEntry(webContents, tab);
        }

        HoldImpl hold = new HoldImpl(entry, width, height);
        entry.mHolds.add(hold);

        if (isNewPage) {
            attachNewPage(entry, width, height);
        } else if (isPromotedToTab && tab != null) {
            entry.mTab = tab;
            entry.mAppliedWidth = width;
            entry.mAppliedHeight = height;
            attachTabPage(entry, tab, webContents, width, height);
        } else if (entry.mAppliedWidth != width || entry.mAppliedHeight != height) {
            applySize(entry, width, height);
        }

        if (!hold.mActive) {
            return null;
        }
        return hold;
    }

    // TODO(crbug.com/560179581): Remove once callers migrate to acquire().
    @Deprecated
    public void startOffscreenRendering(Tab tab, int width, int height) {
        ThreadUtils.assertOnUiThread();
        if (tab == null || tab.isDestroyed()) return;
        startLegacyHold(mLegacyTabHolds, tab, tab.getWebContents(), width, height);
    }

    // TODO(crbug.com/560179581): Remove once callers migrate to acquire().
    @Deprecated
    public void startOffscreenRenderingForWebContents(
            WebContents webContents, int width, int height) {
        ThreadUtils.assertOnUiThread();
        startLegacyHold(mLegacyHolds, webContents, webContents, width, height);
    }

    // TODO(crbug.com/560179581): Remove once callers migrate to acquire().
    @Deprecated
    public void stopOffscreenRendering(WebContents webContents) {
        ThreadUtils.assertOnUiThread();
        stopLegacyHold(mLegacyHolds, webContents);
    }

    // TODO(crbug.com/560179581): Remove once callers migrate to acquire().
    @Deprecated
    public void stopOffscreenRendering(Tab tab) {
        ThreadUtils.assertOnUiThread();
        stopLegacyHold(mLegacyTabHolds, tab);
    }

    // TODO(crbug.com/560179581): Remove once callers migrate to acquire() / resetForTesting().
    @Deprecated
    public void destroy() {
        resetForTesting();
    }

    /**
     * Resets all active holds, native compositor, and offscreen window. For use in tests only;
     * production callers must close their own {@link Hold} tokens instead.
     */
    public void resetForTesting() {
        ThreadUtils.assertOnUiThread();
        mLegacyTabHolds.clear();
        mLegacyHolds.clear();
        for (PageEntry entry : new ArrayList<>(mActivePages.values())) {
            revokeAllHoldsForEntry(entry);
        }
        mActivePages.clear();
        shutdownNativeCompositor();
        if (mOffscreenWindow != null) {
            mOffscreenWindow.destroy();
            mOffscreenWindow = null;
        }
        sInstance = null;
    }

    public static void setInstanceForTesting(@Nullable OffscreenRenderingManager instance) {
        var oldInstance = sInstance;
        sInstance = instance;
        ResettersForTesting.register(() -> sInstance = oldInstance);
    }

    /** Returns the offscreen WindowAndroid used for rendering, initializing it if necessary. */
    public WindowAndroid getOffscreenWindow() {
        ThreadUtils.assertOnUiThread();
        ensureOffscreenWindowInitialized();
        assert mOffscreenWindow != null;
        return mOffscreenWindow;
    }

    private void ensureOffscreenWindowInitialized() {
        if (mOffscreenWindow != null) return;

        try (LifetimeAssert.@Nullable ScopedDisable ignored =
                LifetimeAssert.scopedDisable("Process-lifetime offscreen WindowAndroid")) {
            mOffscreenWindow =
                    new WindowAndroid(
                            ContextUtils.getApplicationContext(),
                            /* occlusionTrackingAllowed= */ false);
        }
        // Offscreen windows do not have an associated Activity, so they cannot support or
        // request new permissions. We query the real application-level permission status
        // for read operations (as permissions are granted per application package on Android)
        // to ensure permission state consistency across windows. Interactive prompts and
        // requests are rejected as there is no Activity to present UI.
        mOffscreenWindow.setAndroidPermissionDelegate(
                new AndroidPermissionDelegate() {
                    @Override
                    public boolean hasPermission(String permission) {
                        return ApiCompatibilityUtils.checkPermission(
                                        ContextUtils.getApplicationContext(),
                                        permission,
                                        Process.myPid(),
                                        Process.myUid())
                                == PackageManager.PERMISSION_GRANTED;
                    }

                    @Override
                    public boolean canRequestPermission(String permission) {
                        return false;
                    }

                    @Override
                    public boolean isPermissionRevokedByPolicy(String permission) {
                        return ContextUtils.getApplicationContext()
                                .getPackageManager()
                                .isPermissionRevokedByPolicy(
                                        permission,
                                        ContextUtils.getApplicationContext().getPackageName());
                    }

                    @Override
                    public void requestPermissions(
                            String[] permissions, PermissionCallback callback) {
                        int[] grantResults = new int[permissions.length];
                        Arrays.fill(grantResults, PackageManager.PERMISSION_DENIED);
                        callback.onRequestPermissionsResult(permissions, grantResults);
                    }

                    @Override
                    public boolean handlePermissionResult(
                            int requestCode, String[] permissions, int[] grantResults) {
                        return false;
                    }
                });
    }

    private void ensureNativeCompositorInitialized() {
        ensureOffscreenWindowInitialized();
        if (mNativePtr != null) return;

        assert mOffscreenWindow != null;
        // Initialize native with an arbitrary size. It doesn't need to match the tab size
        // as long as we don't do readback from the root layer.
        mNativePtr = OffscreenRenderingManagerJni.get().init(mOffscreenWindow, 1, 1);
    }

    private void shutdownNativeCompositor() {
        if (mNativePtr == null) return;
        mNativePtr.destroy();
        mNativePtr = null;
    }

    private <K> void startLegacyHold(
            Map<K, Hold> map, @Nullable K key, @Nullable WebContents wc, int width, int height) {
        if (key == null) return;
        Hold existing = map.get(key);
        if (existing != null && existing.isActive()) return;
        Hold hold = acquire(wc, width, height);
        if (hold != null) {
            map.put(key, hold);
        } else {
            map.remove(key);
        }
    }

    private static <K> void stopLegacyHold(Map<K, Hold> map, K key) {
        Hold hold = map.remove(key);
        if (hold != null) {
            hold.close();
        }
    }

    private void attachNewPage(PageEntry entry, int width, int height) {
        assert mNativePtr != null;
        WebContents webContents = entry.mWebContents;
        assert webContents != null;
        Tab tab = entry.mTab;

        entry.mAppliedWidth = width;
        entry.mAppliedHeight = height;
        mActivePages.put(webContents, entry);
        attachWebContentsObserver(entry, webContents);

        if (tab != null) {
            attachTabPage(entry, tab, webContents, width, height);
        } else {
            attachStandalonePage(entry, webContents, width, height);
        }
    }

    private void attachTabPage(
            PageEntry entry, Tab tab, WebContents webContents, int width, int height) {
        attachTabObserver(entry, tab);

        attachOrResizeWebContents(entry, webContents, width, height);
        if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        tab.startOffscreenRendering();
        if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        attachToOffscreenWindow(entry, webContents);
    }

    private void attachStandalonePage(
            PageEntry entry, WebContents webContents, int width, int height) {
        if (webContents.getViewAndroidDelegate() == null) {
            ViewGroup containerView = new FrameLayout(ContextUtils.getApplicationContext());
            webContents.setDelegates(
                    "",
                    ViewAndroidDelegate.createBasicDelegate(containerView),
                    /* accessDelegate= */ null,
                    /* windowAndroid= */ mOffscreenWindow,
                    WebContents.createDefaultInternalsHolder());
            if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        }

        attachOrResizeWebContents(entry, webContents, width, height);
        if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        attachToOffscreenWindow(entry, webContents);
        if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        webContents.updateWebContentsVisibility(Visibility.VISIBLE);
        revokeIfDestroyedOrDetached(entry, webContents);
    }

    private void attachToOffscreenWindow(PageEntry entry, WebContents webContents) {
        if (webContents.getTopLevelNativeWindow() == mOffscreenWindow) {
            webContents.setTopLevelNativeWindow(null);
            if (revokeIfDestroyedOrDetached(entry, webContents)) return;
        }
        webContents.setTopLevelNativeWindow(mOffscreenWindow);
        revokeIfDestroyedOrDetached(entry, webContents);
    }

    private void attachTabObserver(PageEntry entry, Tab tab) {
        entry.mTabObserver =
                new TabObserver() {
                    @Override
                    public void onDestroyed(Tab observedTab) {
                        revokeAllHoldsForEntry(entry);
                    }
                };
        tab.addObserver(entry.mTabObserver);
    }

    private boolean revokeIfDestroyedOrDetached(PageEntry entry, WebContents webContents) {
        if (entry.mWebContents != webContents) {
            return true;
        }
        if (webContents.isDestroyed() || (entry.mTab != null && entry.mTab.isDestroyed())) {
            revokeAllHoldsForEntry(entry);
            return true;
        }
        return false;
    }

    private void attachWebContentsObserver(PageEntry entry, WebContents webContents) {
        if (!(webContents instanceof WebContentsObserver.Observable)) {
            return;
        }
        entry.mWebContentsObserver =
                new WebContentsObserver(webContents) {
                    @Override
                    public void webContentsDestroyed() {
                        if (entry.mWebContents == webContents) {
                            revokeAllHoldsForEntry(entry);
                        }
                    }
                };
    }

    private void detachWebContentsObserver(PageEntry entry) {
        if (entry.mWebContentsObserver != null) {
            entry.mWebContentsObserver.observe(null);
            entry.mWebContentsObserver = null;
        }
    }

    private void attachOrResizeWebContents(
            PageEntry entry, WebContents webContents, int width, int height) {
        webContents.setSize(width, height);
        if (revokeIfDestroyedOrDetached(entry, webContents) || mNativePtr == null) {
            return;
        }
        OffscreenRenderingManagerJni.get()
                .startOffscreenRendering(
                        mNativePtr, webContents, entry.mAppliedWidth, entry.mAppliedHeight);
    }

    private void applySize(PageEntry entry, int width, int height) {
        WebContents webContents = entry.mWebContents;
        if (mNativePtr == null || webContents == null) {
            return;
        }
        if (webContents.isDestroyed()) {
            revokeAllHoldsForEntry(entry);
            return;
        }
        entry.mAppliedWidth = width;
        entry.mAppliedHeight = height;
        attachOrResizeWebContents(entry, webContents, width, height);
        revokeIfDestroyedOrDetached(entry, webContents);
    }

    private void deactivateHold(HoldImpl hold, boolean markLifetimeSafe) {
        hold.mActive = false;
        hold.mPageEntry = null;
        if (markLifetimeSafe) {
            LifetimeAssert.setSafeToGc(hold.mLifetimeAssert, /* value= */ true);
        }
    }

    private void releaseHold(HoldImpl hold) {
        if (!hold.mActive) {
            return;
        }
        PageEntry entry = hold.mPageEntry;
        deactivateHold(hold, /* markLifetimeSafe= */ false);
        if (entry == null) {
            return;
        }
        entry.mHolds.remove(hold);

        if (!entry.mHolds.isEmpty()) {
            HoldImpl remainingTop = entry.mHolds.get(entry.mHolds.size() - 1);
            if (entry.mAppliedWidth != remainingTop.mWidth
                    || entry.mAppliedHeight != remainingTop.mHeight) {
                applySize(entry, remainingTop.mWidth, remainingTop.mHeight);
            }
            return;
        }

        detachPage(entry);
    }

    private void revokeAllHoldsForEntry(PageEntry entry) {
        for (HoldImpl hold : new ArrayList<>(entry.mHolds)) {
            if (hold.mActive) {
                deactivateHold(hold, /* markLifetimeSafe= */ true);
            }
        }
        entry.mHolds.clear();
        detachPage(entry);
    }

    private void detachPage(PageEntry entry) {
        detachWebContentsObserver(entry);
        WebContents webContents = entry.mWebContents;
        Tab tab = entry.mTab;
        entry.mWebContents = null;
        entry.mTab = null;

        if (webContents != null) {
            mActivePages.remove(webContents, entry);
        }
        if (tab != null) {
            if (entry.mTabObserver != null) {
                tab.removeObserver(entry.mTabObserver);
                entry.mTabObserver = null;
            }
        }
        mLegacyHolds.values().removeIf(hold -> !hold.isActive());
        mLegacyTabHolds.values().removeIf(hold -> !hold.isActive());

        if (webContents != null && !webContents.isDestroyed()) {
            if (mNativePtr != null) {
                OffscreenRenderingManagerJni.get().stopOffscreenRendering(mNativePtr, webContents);
            }
            if (tab == null && webContents.getTopLevelNativeWindow() == mOffscreenWindow) {
                webContents.setTopLevelNativeWindow(null);
            }
        }
        if (tab != null && !tab.isDestroyed()) {
            tab.stopOffscreenRendering();
        }

        if (mActivePages.isEmpty()) {
            shutdownNativeCompositor();
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeOffscreenRenderingManagerAndroid> init(
                @JniType("ui::WindowAndroid*") WindowAndroid window, int width, int height);

        @JniType("TabAndroid*")
        @Nullable Tab getTabForWebContents(
                @JniType("content::WebContents*") WebContents webContents);

        void startOffscreenRendering(
                JniPtr<NativeOffscreenRenderingManagerAndroid> self,
                @JniType("content::WebContents*") WebContents webContents,
                int width,
                int height);

        void stopOffscreenRendering(
                JniPtr<NativeOffscreenRenderingManagerAndroid> self,
                @JniType("content::WebContents*") WebContents webContents);
    }
}
