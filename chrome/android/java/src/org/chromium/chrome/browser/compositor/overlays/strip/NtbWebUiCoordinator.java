// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.content.Context;
import android.util.DisplayMetrics;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStructure;
import android.view.accessibility.AccessibilityNodeProvider;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.TraceEvent;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UnownedUserDataKey;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;

/**
 * Hosts chrome://tabstrip-ntb.top-chrome/ in a {@link WebContents} whose compositor layer is placed
 * inside the tab strip scene in place of the native new tab button.
 *
 * <p>The WebContents and TabStripService are owned by the native TabStripNtbWebUiHost. A
 * transparent {@link ContentView} sized to the new tab button rect is added on top of the tab strip
 * so that touch, mouse and hover events in that area are routed to the WebUI; everything else falls
 * through to the native strip.
 */
@JNINamespace("android")
@NullMarked
public class NtbWebUiCoordinator
        implements AccessibilityState.Listener, WindowAndroid.ActivityStateObserver {
    @JniType("::android::TabStripNtbWebUiHost")
    public interface NativeTabStripNtbWebUiHost extends JniTypeToken {}

    private static final UnownedUserDataKey<NtbWebUiCoordinator> KEY = new UnownedUserDataKey<>();

    // ContentView that suppresses accessibility and virtual structure hooks. Accessibility for the
    // new tab button is provided by the native strip for now (see `updateInputViewVisibility()`),
    // and this view never hosts autofill forms. Allowing framework scans (e.g. Autofill or Assist)
    // to query `getAccessibilityNodeProvider()` or virtual structures would lazily initialize
    // `WebContentsAccessibilityImpl` without `AccessibilityTabHelper` (leaving auto-disable off)
    // and enable `ui::kAXModeBasic` on the NTB `WebContents` for the lifetime of the activity.
    // TODO(crbug.com/565326385): Remove once the WebUI exposes its own accessibility tree.
    private static class NtbInputContentView extends ContentView {
        NtbInputContentView(Context context, WebContents webContents) {
            super(context, webContents);
            setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
            setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        }

        @Override
        @SuppressWarnings("NullAway")
        public @Nullable AccessibilityNodeProvider getAccessibilityNodeProvider() {
            return null;
        }

        @Override
        public void onProvideVirtualStructure(ViewStructure structure) {}

        @Override
        public void onProvideAutofillVirtualStructure(ViewStructure structure, int flags) {}
    }

    private final WindowAndroid mWindowAndroid;
    private final Profile mProfile;
    // The WebContents' ContentView. It draws nothing (the WebUI is drawn by the tab strip scene
    // layer) and only routes touch, mouse and hover events in the WebUI region to the WebContents.
    private final @Nullable ContentView mInputView;
    private final @Nullable EventForwarder mEventForwarder;
    private @Nullable ControlContainer mControlContainer;
    private @Nullable JniUniquePtr<NativeTabStripNtbWebUiHost> mNativePtr;
    private int mWidthPx;
    private int mHeightPx;
    private boolean mBoundsInitialized;
    private boolean mStripInteractive = true;
    private boolean mButtonVisible = true;
    // The SystemClock.uptimeMillis() timestamp of the most recent input event forwarded from the
    // WebUI new tab button, consumed when the resulting tab is added to record
    // interaction-to-new-tab latency.
    private @Nullable Long mLastInteractionTimeMs;

    /**
     * Returns whether the tab strip should use the WebUI new tab button. Must be called after
     * native is initialized.
     */
    public static boolean isEnabled() {
        // Restricted to incognito-as-window so that each window hosts a single profile.
        return IncognitoUtils.shouldOpenIncognitoAsWindow()
                && ChromeFeatureList.isEnabled(
                        ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI);
    }

    /**
     * Prewarms an {@link NtbWebUiCoordinator} (and its native {@code WebContents} and top-chrome
     * navigation) for {@code windowAndroid} and {@code profile} before the tab strip is
     * constructed.
     */
    public static void prewarm(
            WindowAndroid windowAndroid, Profile profile, long activityCreationUptimeMs) {
        UnownedUserDataHost host = windowAndroid.getUnownedUserDataHost();
        if (KEY.isAttachedToHost(host)) {
            // Already prewarmed.
            return;
        }
        NtbWebUiCoordinator coordinator =
                new NtbWebUiCoordinator(windowAndroid, profile, activityCreationUptimeMs);
        if (coordinator.getNativePtr() == null) return;
        KEY.attachToHost(host, coordinator);
    }

    /**
     * Claims a matching prewarmed {@link NtbWebUiCoordinator} if available, or creates a new one,
     * and attaches it to {@code tabModel} and {@code controlContainer}.
     *
     * @param windowAndroid The {@link WindowAndroid} of the activity hosting the tab strip.
     * @param tabModel The {@link TabModel} of the window.
     * @param controlContainer The control container, which sits on top of the tab strip.
     * @param activityCreationUptimeMs The {@code SystemClock.uptimeMillis()} timestamp when the
     *     hosting activity was created, or 0 if unavailable.
     */
    public static NtbWebUiCoordinator create(
            WindowAndroid windowAndroid,
            TabModel tabModel,
            ControlContainer controlContainer,
            long activityCreationUptimeMs) {
        try (TraceEvent e = TraceEvent.scoped("NtbWebUiCoordinator.create")) {
            Profile profile = assertNonNull(tabModel.getProfile());
            UnownedUserDataHost host = windowAndroid.getUnownedUserDataHost();
            NtbWebUiCoordinator coordinator = KEY.retrieveDataFromHost(host);
            // In an incognito window, a prewarmed OTR profile can be destroyed before the
            // TabModel is initialized (e.g. if another incognito window closes its last tab),
            // causing the TabModel to create a new OTR profile.
            if (coordinator != null
                    && (coordinator.mProfile != profile
                            || coordinator.mProfile.shutdownStarted())) {
                coordinator.destroy();
                coordinator = null;
            }
            if (coordinator == null) {
                coordinator =
                        new NtbWebUiCoordinator(windowAndroid, profile, activityCreationUptimeMs);
                if (coordinator.getNativePtr() != null) {
                    KEY.attachToHost(host, coordinator);
                }
            }
            coordinator.attach(tabModel, controlContainer);
            return coordinator;
        }
    }

    private NtbWebUiCoordinator(
            WindowAndroid windowAndroid, Profile profile, long activityCreationUptimeMs) {
        try (TraceEvent e = TraceEvent.scoped("NtbWebUiCoordinator.<init>")) {
            // The coordinator is created and owned by the activity's tab strip, so the activity
            // is alive at this point.
            Activity activity = assertNonNull(windowAndroid.getActivity().get());
            mWindowAndroid = windowAndroid;
            mProfile = profile;

            // Native creates and owns the WebContents. The WebUI is loaded below, once the
            // WebContents is attached to the window, so that the first load uses the window's
            // ColorProvider.
            mNativePtr = NtbWebUiCoordinatorJni.get().init(this, profile, activityCreationUptimeMs);
            if (mNativePtr == null) {
                mInputView = null;
                mEventForwarder = null;
                return;
            }
            WebContents webContents = NtbWebUiCoordinatorJni.get().getWebContents(mNativePtr);
            mInputView = new NtbInputContentView(activity, webContents);
            webContents.setDelegates(
                    VersionInfo.getProductVersion(),
                    ViewAndroidDelegate.createBasicDelegate(mInputView),
                    mInputView,
                    windowAndroid,
                    WebContents.createDefaultInternalsHolder());
            mEventForwarder = webContents.getEventForwarder();

            // The view is only used for input; the content is drawn by the tab strip scene layer.
            mInputView.setAlpha(0f);
            mInputView.setFocusable(false);
            mInputView.setVisibility(View.GONE);
            AccessibilityState.addListener(this);
            mWindowAndroid.addActivityStateObserver(this);

            // Pre-size the WebContents to the default button touch target so Blink can layout and
            // produce its first compositor frame before strip layout runs.
            int defaultSizePx =
                    ViewUtils.dpToPx(
                            activity, StripLayoutUtils.getButtonTouchTargetSizeDp(activity));
            mWidthPx = defaultSizePx;
            mHeightPx = defaultSizePx;
            NtbWebUiCoordinatorJni.get().resize(mNativePtr, defaultSizePx, defaultSizePx);

            // Load the WebUI now that the WebContents is attached to the window and sized.
            NtbWebUiCoordinatorJni.get().startLoad(mNativePtr);
        }
    }

    private void attach(TabModel tabModel, ControlContainer controlContainer) {
        if (mNativePtr == null) return;
        mControlContainer = controlContainer;
        int sessionId = assertNonNull(tabModel.getNativeSessionId());
        NtbWebUiCoordinatorJni.get().setTabModel(mNativePtr, sessionId);
        // Adds the view on top of the tab strip.
        mControlContainer.setTabStripInputView(mInputView);
    }

    /** Returns the pointer to the native TabStripNtbWebUiHost, or null if disabled or destroyed. */
    public @Nullable JniPtr<NativeTabStripNtbWebUiHost> getNativePtr() {
        return mNativePtr;
    }

    @CalledByNative
    @VisibleForTesting
    void onInputInteraction(long eventTimeUptimeMs) {
        mLastInteractionTimeMs = eventTimeUptimeMs;
    }

    @Nullable Long takeLastInteractionTimeMs() {
        Long time = mLastInteractionTimeMs;
        mLastInteractionTimeMs = null;
        return time;
    }

    /**
     * Updates the bounds of the WebUI new tab button (and its input view) within the parent view.
     *
     * @param xDp The x position relative to the parent view, in dp.
     * @param yDp The y position relative to the parent view, in dp.
     * @param widthDp The width, in dp.
     * @param heightDp The height, in dp.
     * @param stripHeightDp The total height of the tab strip in dp, used to clamp the bottom edge
     *     of the input view so it does not overlap the toolbar below.
     */
    public void updateBounds(
            float xDp, float yDp, float widthDp, float heightDp, float stripHeightDp) {
        if (mNativePtr == null) return;
        assert mInputView != null && mEventForwarder != null;
        DisplayMetrics metrics = mInputView.getResources().getDisplayMetrics();
        int widthPx = ViewUtils.dpToPx(metrics, widthDp);
        int heightPx = ViewUtils.dpToPx(metrics, heightDp);
        int xPx = ViewUtils.dpToPx(metrics, xDp);
        int yPx = ViewUtils.dpToPx(metrics, yDp);
        int stripHeightPx = ViewUtils.dpToPx(metrics, stripHeightDp);
        // Clamp the input view's bottom edge to the tab strip height so it does not intercept
        // touches on the toolbar below, while keeping the WebContents sized to the full touch
        // target so the button remains centered.
        int inputHeightPx = Math.max(0, Math.min(heightPx, stripHeightPx - yPx));
        mInputView.setTranslationX(xPx);
        mInputView.setTranslationY(yPx);
        ViewGroup.LayoutParams params = mInputView.getLayoutParams();
        if (params.width != widthPx || params.height != inputHeightPx) {
            params.width = widthPx;
            params.height = inputHeightPx;
            mInputView.setLayoutParams(params);
        }
        // The parent view is aligned with the compositor surface. Touch sequences transferred to
        // Viz are in compositor surface coordinates, so Viz needs the input view's origin.
        mEventForwarder.setContainerViewOriginInCompositorSurface(xPx, yPx);
        if (widthPx != mWidthPx || heightPx != mHeightPx) {
            mWidthPx = widthPx;
            mHeightPx = heightPx;
            if (widthPx > 0 && heightPx > 0) {
                NtbWebUiCoordinatorJni.get().resize(mNativePtr, widthPx, heightPx);
            }
        }
        mBoundsInitialized = true;
        updateInputViewVisibility();
    }

    /**
     * Sets whether the tab strip currently accepts input. This mirrors the native strip's own event
     * area: while the strip is hidden or animating its height (e.g. the toolbar sliding up into the
     * strip area), the input view must not intercept events meant for other UI.
     *
     * @param interactive Whether the tab strip is visible and accepts input.
     */
    public void setStripInteractive(boolean interactive) {
        if (mStripInteractive == interactive) return;
        mStripInteractive = interactive;
        updateInputViewVisibility();
    }

    /**
     * Sets whether the new tab button is visible (e.g. faded out during tab strip reorder mode).
     */
    public void setButtonVisible(boolean visible) {
        if (mNativePtr == null || mButtonVisible == visible) return;
        mButtonVisible = visible;
        NtbWebUiCoordinatorJni.get().setButtonVisible(mNativePtr, visible);
    }

    /** Destroys the WebUI and removes the input view. */
    public void destroy() {
        KEY.detachFromAllHosts(this);
        if (mNativePtr == null) return;
        mWindowAndroid.removeActivityStateObserver(this);
        AccessibilityState.removeListener(this);
        if (mControlContainer != null) {
            mControlContainer.setTabStripInputView(null);
            mControlContainer = null;
        }
        mNativePtr.destroy();
        mNativePtr = null;
    }

    // WindowAndroid.ActivityStateObserver:
    @Override
    public void onActivityDestroyed() {
        destroy();
    }

    // AccessibilityState.Listener:
    @Override
    public void onAccessibilityStateChanged(
            AccessibilityState.State oldAccessibilityState,
            AccessibilityState.State newAccessibilityState) {
        updateInputViewVisibility();
    }

    private void updateInputViewVisibility() {
        if (mNativePtr == null) return;
        assert mInputView != null;
        // Accessibility for the new tab button is currently provided by the native strip, not by
        // the WebUI: StripLayoutHelper still exposes the (undrawn) native new tab button as a
        // VirtualView through CompositorViewHolder's accessibility node provider. TalkBack's
        // explore-by-touch is driven by hover events, which would otherwise be swallowed by this
        // input view since it sits above the CompositorViewHolder. Hide the input view while touch
        // exploration is enabled so that those events reach the native VirtualView. The WebUI keeps
        // rendering the button through the scene layer either way.
        // TODO(crbug.com/565326385): Expose the WebUI's own accessibility tree and keyboard focus.
        boolean showInputView =
                mBoundsInitialized
                        && mStripInteractive
                        && !AccessibilityState.isTouchExplorationEnabled();
        mInputView.setVisibility(showInputView ? View.VISIBLE : View.GONE);
    }

    @NativeMethods
    interface Natives {
        @Nullable JniUniquePtr<NativeTabStripNtbWebUiHost> init(
                NtbWebUiCoordinator caller,
                @JniType("Profile*") Profile profile,
                long activityCreationUptimeMs);

        void setTabModel(JniPtr<NativeTabStripNtbWebUiHost> host, int sessionId);

        void startLoad(JniPtr<NativeTabStripNtbWebUiHost> self);

        @JniType("content::WebContents*")
        WebContents getWebContents(JniPtr<NativeTabStripNtbWebUiHost> self);

        void resize(JniPtr<NativeTabStripNtbWebUiHost> self, int widthPx, int heightPx);

        void setButtonVisible(JniPtr<NativeTabStripNtbWebUiHost> self, boolean visible);
    }
}
