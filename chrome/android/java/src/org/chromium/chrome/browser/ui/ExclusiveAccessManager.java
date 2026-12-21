// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import android.os.Bundle;
import android.view.KeyEvent;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.IntentUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeExitReason;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.WindowAndroid;

import java.util.List;

/**
 * Exclusive Access Manager class and the Exclusive Access Context interface are used for
 * synchronization of Pointer Lock, Keyboard Lock and Fullscreen features. The main responsibilities
 * of EAM are to monitor which features are currently in use and when the features exit criteria are
 * met (e.g. ESC key is pressed). The synchronization is done in the context of a single Activity.
 * This class is the Java counterpart of ExclusiveAccessManagerAndroid responsible for combining the
 * different exclusive access modes (like fullscreen and pointer lock). The Java class is
 * responsible for native object creation and destruction.
 */
@NullMarked
public class ExclusiveAccessManager
        implements Destroyable, DesktopWindowStateManager.AppHeaderObserver {
    @JniType("::ExclusiveAccessManagerAndroid")
    interface NativeExclusiveAccessManagerAndroid extends JniTypeToken {}

    @VisibleForTesting
    public static final String LATEST_FULLSCREEN_OPTIONS = "latest_fullscreen_options";

    /**
     * Bundle key saved across Activity recreation (e.g. dark mode toggle) to record that browser
     * immersive mode was active before the Activity was recreated.
     */
    @VisibleForTesting
    public static final String IS_BROWSER_IMMERSIVE_MODE = "is_browser_immersive_mode";

    /**
     * Bundle key saved across Activity recreation to remember whether exiting browser immersive
     * mode should shrink the window back to its previous floating desktop window (vs. staying
     * maximized).
     */
    @VisibleForTesting
    public static final String SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT =
            "should_restore_desktop_window_on_exit";

    private @Nullable JniUniquePtr<NativeExclusiveAccessManagerAndroid>
            mExclusiveAccessManagerAndroidNativePointer;
    private final FullscreenManager mFullscreenManager;
    private @MonotonicNonNull DesktopWindowStateManager mDesktopWindowStateManager;
    @Nullable private TabModelSelector mTabModelSelector;
    private final TabModelObserver mTabModelObserver;
    private final SettableNonNullObservableSupplier<Boolean> mExclusiveAccessState =
            ObservableSuppliers.createNonNull(false);
    // Tracks pending HTML/tab fullscreen restore across Activity recreation (not browser immersive
    // mode, which is tracked by mPendingBrowserImmersiveMode).
    private boolean mPendingFullscreen;
    // Tracks pending browser immersive mode restore across Activity recreation.
    private boolean mPendingBrowserImmersiveMode;
    private boolean mPendingShouldRestoreDesktopWindowOnExit;
    @Nullable private FullscreenOptions mLatestFullscreenOptions;
    private FullscreenManager.@Nullable Observer mDeferredFullscreenRestoreObserver;

    public ExclusiveAccessManager(
            FullscreenManager fullscreenManager,
            @Nullable DesktopWindowStateManager desktopWindowStateManager) {
        mFullscreenManager = fullscreenManager;
        if (desktopWindowStateManager != null) {
            mDesktopWindowStateManager = desktopWindowStateManager;
            mDesktopWindowStateManager.addObserver(this);
        }
        mFullscreenManager.setFullscreenManagerDelegate(
                new FullscreenManager.FullscreenManagerDelegate() {
                    @Override
                    public void onExitFullscreen(@Nullable Tab tab) {
                        if (mExclusiveAccessManagerAndroidNativePointer == null) {
                            return;
                        }
                        mLatestFullscreenOptions = null;
                        clearPendingFullscreenRestore();
                        if (tab == null) {
                            exitAllExclusiveAccess();
                        } else {
                            deactivateTab(tab);
                        }
                    }
                });
        mTabModelObserver =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        assert mExclusiveAccessManagerAndroidNativePointer != null;
                        mLatestFullscreenOptions = null;
                        clearPendingFullscreenRestore();
                        for (Tab tab : tabs) {
                            ExclusiveAccessManagerJni.get()
                                    .onTabClosing(
                                            mExclusiveAccessManagerAndroidNativePointer,
                                            tab.getWebContents());
                        }
                    }
                };
        // Exclusive Access Manager always follows the fullscreen state. We subscribe to the FS
        // state supplier in case when the fullscreen is delayed. Thanks to that EAM stat supplier
        // will update on all FS enter and exit events. Exiting fullscreen should unlock all other
        // locks.
        mFullscreenManager
                .getPersistentFullscreenModeSupplier()
                .addSyncObserverAndPostIfNonNull(mExclusiveAccessState::set);
    }

    public void initialize(
            @Nullable TabModelSelector modelSelector,
            WindowAndroid windowAndroid,
            ActivityTabProvider activityTabProvider) {
        assert modelSelector != null;
        mTabModelSelector = modelSelector;
        mExclusiveAccessManagerAndroidNativePointer =
                ExclusiveAccessManagerJni.get()
                        .init(this, windowAndroid, mFullscreenManager, activityTabProvider);

        modelSelector.addObserverToAllModels(mTabModelObserver);

        boolean isDeferredRestoreBrowserFullscreenMode = false;
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled() && mPendingBrowserImmersiveMode) {
            Tab tab = mTabModelSelector.getCurrentTab();
            if (tab != null) {
                // ActivityTabProvider has not notified ExclusiveAccessContext yet during
                // initialization, so explicitly set the active tab before restoring browser
                // immersive mode.
                ExclusiveAccessManagerJni.get()
                        .forceActiveTab(mExclusiveAccessManagerAndroidNativePointer, tab);
                if (mPendingShouldRestoreDesktopWindowOnExit) {
                    mFullscreenManager.setRestoreDesktopWindowOnExit(true);
                }
                mFullscreenManager.onEnterBrowserImmersiveMode();
                ExclusiveAccessManagerJni.get()
                        .restoreBrowserFullscreenMode(mExclusiveAccessManagerAndroidNativePointer);
                // If the tab is not yet interactable, FullscreenHtmlApiHandlerBase defers
                // entering persistent fullscreen until it becomes interactable.
                isDeferredRestoreBrowserFullscreenMode =
                        !mFullscreenManager.getPersistentFullscreenMode();
            }
            if (!isDeferredRestoreBrowserFullscreenMode) {
                mPendingBrowserImmersiveMode = false;
                mPendingShouldRestoreDesktopWindowOnExit = false;
            }
        }

        if (isDeferredRestoreBrowserFullscreenMode) {
            // Browser immersive restore was deferred (e.g. tab not yet interactable). Keep
            // mPendingBrowserImmersiveMode set until fullscreen actually enters so back-to-back
            // Activity recreations preserve it, and defer any nested HTML/tab fullscreen restore
            // until native sees IsFullscreenForBrowser() == true.
            mDeferredFullscreenRestoreObserver =
                    new FullscreenManager.Observer() {
                        @Override
                        public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
                            mPendingBrowserImmersiveMode = false;
                            mPendingShouldRestoreDesktopWindowOnExit = false;
                            clearDeferredFullscreenRestoreObserver();
                            restorePendingFullscreen();
                        }
                    };
            mFullscreenManager.addObserver(mDeferredFullscreenRestoreObserver);
        } else {
            restorePendingFullscreen();
        }
    }

    private void restorePendingFullscreen() {
        if (mPendingFullscreen) {
            if (mExclusiveAccessManagerAndroidNativePointer == null
                    || mTabModelSelector == null
                    || mLatestFullscreenOptions == null) {
                mPendingFullscreen = false;
                return;
            }
            Tab tab = mTabModelSelector.getCurrentTab();
            if (tab == null) {
                // The current tab can be missing when the Activity adds it to the tab model
                // asynchronously, e.g. an off-the-record Custom Tab defers tab creation until
                // its cookies are restored. Fullscreen is not re-entered in that case. Drop the
                // options as nothing was entered: keeping them would de-duplicate the next
                // identical request in enterFullscreenModeForTab() and save them again in
                // saveFullscreenState().
                mLatestFullscreenOptions = null;
                mPendingFullscreen = false;
                return;
            }
            final @Nullable WebContents webContents = tab.getWebContents();
            // Right now we only allow non native pages to go fullscreen via this API. This is
            // caused by the native side which always requires WebContents to be present. This
            // conditions is always true on a desktop platforms.
            if (webContents != null) {
                ExclusiveAccessManagerJni.get()
                        .forceActiveTab(mExclusiveAccessManagerAndroidNativePointer, tab);
                ExclusiveAccessManagerJni.get()
                        .enterFullscreenModeForTab(
                                mExclusiveAccessManagerAndroidNativePointer,
                                webContents.getMainFrame(),
                                mLatestFullscreenOptions.showNavigationBar,
                                mLatestFullscreenOptions.showStatusBar,
                                mLatestFullscreenOptions.displayId);
            }
            mPendingFullscreen = false;
        }
    }

    private void clearPendingFullscreenRestore() {
        mPendingFullscreen = false;
        mPendingBrowserImmersiveMode = false;
        mPendingShouldRestoreDesktopWindowOnExit = false;
        clearDeferredFullscreenRestoreObserver();
    }

    private void clearDeferredFullscreenRestoreObserver() {
        if (mDeferredFullscreenRestoreObserver != null) {
            mFullscreenManager.removeObserver(mDeferredFullscreenRestoreObserver);
            mDeferredFullscreenRestoreObserver = null;
        }
    }

    /**
     * This function should be called when the state of fullscreen is known but it cannot be entered
     * yet as native side is not initialized. The state will be used during EAM initialization.
     *
     * @param savedInstanceState fullscreen options which were used to enter full screen before
     *     Activity recreation
     */
    public void setFullscreenPendingState(@Nullable Bundle savedInstanceState) {
        if (savedInstanceState == null) {
            return;
        }
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled()
                && savedInstanceState.getBoolean(
                        IS_BROWSER_IMMERSIVE_MODE, /* defaultValue= */ false)) {
            mPendingBrowserImmersiveMode = true;
            mPendingShouldRestoreDesktopWindowOnExit =
                    savedInstanceState.getBoolean(
                            SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT, /* defaultValue= */ false);
        }
        FullscreenOptions options =
                IntentUtils.safeGetParcelable(savedInstanceState, LATEST_FULLSCREEN_OPTIONS);
        if (options != null) {
            mPendingFullscreen = true;
            mLatestFullscreenOptions = options;
        }
    }

    public NonNullObservableSupplier<Boolean> getExclusiveAccessStateSupplier() {
        return mExclusiveAccessState;
    }

    private void deactivateTab(Tab tab) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        mLatestFullscreenOptions = null;
        ExclusiveAccessManagerJni.get()
                .onTabDeactivated(
                        mExclusiveAccessManagerAndroidNativePointer, tab.getWebContents());
        ExclusiveAccessManagerJni.get()
                .onTabDetachedFromView(
                        mExclusiveAccessManagerAndroidNativePointer, tab.getWebContents());
    }

    /**
     * EAM frontend to check if a frame can enter fullscreen.
     *
     * @param renderFrameHost the render frame host asking for fullscreen
     * @return true if the frame can enter fullscreen
     */
    public boolean canEnterFullscreenModeForTab(RenderFrameHost renderFrameHost) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        return ExclusiveAccessManagerJni.get()
                .canEnterFullscreenModeForTab(
                        mExclusiveAccessManagerAndroidNativePointer, renderFrameHost);
    }

    /**
     * EAM frontend for WebContentsDelegate to enter fullscreen
     *
     * @param renderFrameHost the render frame host requesting fullscreen
     * @param options should the bars be hidden
     */
    public void enterFullscreenModeForTab(
            RenderFrameHost renderFrameHost, FullscreenOptions options) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        if (mLatestFullscreenOptions != null && mLatestFullscreenOptions.equals(options)) return;
        // FullscreenController::EnterFullscreenModeForTab() asserts this precondition. A late
        // fullscreenStateChangedForTab() callback from the renderer can reach this method after
        // the active tab has changed. Check before recording the options so they are not kept for
        // a fullscreen that was not entered (otherwise they would de-duplicate the next identical
        // request and be saved again in saveFullscreenState()).
        if (!ExclusiveAccessManagerJni.get()
                .canEnterFullscreenModeForTab(
                        mExclusiveAccessManagerAndroidNativePointer, renderFrameHost)) {
            return;
        }
        mLatestFullscreenOptions = options;
        ExclusiveAccessManagerJni.get()
                .enterFullscreenModeForTab(
                        mExclusiveAccessManagerAndroidNativePointer,
                        renderFrameHost,
                        options.showNavigationBar,
                        options.showStatusBar,
                        options.displayId);
    }

    /**
     * EAM frontend for WebContentsDelegate to exit fullscreen
     *
     * @param webContents exit requester
     */
    public void exitFullscreenModeForTab(@Nullable WebContents webContents) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        mLatestFullscreenOptions = null;
        clearPendingFullscreenRestore();
        ExclusiveAccessManagerJni.get()
                .exitFullscreenModeForTab(mExclusiveAccessManagerAndroidNativePointer, webContents);
    }

    /**
     * Toggles browser-initiated fullscreen mode (e.g. from the 3-dot app menu button or F11
     * keyboard shortcut), called on both entry and exit. Can also exit tab fullscreen mode.
     *
     * @param userInitiated whether the toggle was directly initiated by the user.
     */
    public void toggleBrowserFullscreenMode(boolean userInitiated) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        // Start tracking a Browser immersive mode session when entering Browser immersive mode;
        // when exiting, default to OTHER if no specific exit reason (e.g. KEYBOARD_SHORTCUT) was
        // already set, so the native ExitFullscreen callback does not misattribute it to
        // PRESS_AND_HOLD_ESCAPE.
        boolean isExiting = mFullscreenManager.getPersistentFullscreenMode();
        if (!isExiting) {
            mFullscreenManager.onEnterBrowserImmersiveMode();
        } else {
            mLatestFullscreenOptions = null;
            mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                    ImmersiveModeExitReason.OTHER);
        }
        ExclusiveAccessManagerJni.get()
                .toggleBrowserFullscreenMode(
                        mExclusiveAccessManagerAndroidNativePointer, userInitiated);
        if (isExiting) {
            mFullscreenManager.clearPendingBrowserImmersiveExitReason();
        }
    }

    /** Exits exclusive access in response to a back-press / back-swipe gesture. */
    void exitExclusiveAccessFromBackPress() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                ImmersiveModeExitReason.BACK_PRESS);
        exitExclusiveAccess();
    }

    /** Returns whether browser-initiated fullscreen (immersive mode) is currently active. */
    public boolean isFullscreenForBrowser() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        return ExclusiveAccessManagerJni.get()
                .isFullscreenForBrowser(mExclusiveAccessManagerAndroidNativePointer);
    }

    /** Force exit of all exclusive access controllers */
    public void exitExclusiveAccess() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        mLatestFullscreenOptions = null;
        clearPendingFullscreenRestore();
        mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                ImmersiveModeExitReason.OTHER);
        ExclusiveAccessManagerJni.get()
                .exitExclusiveAccess(mExclusiveAccessManagerAndroidNativePointer);
        mFullscreenManager.clearPendingBrowserImmersiveExitReason();
        // Re-check exclusive access state: e.g. when in nested fullscreen (tab fullscreen on top
        // of browser immersive mode), exiting once only exits tab fullscreen while
        // browser immersive mode remains active.
        mExclusiveAccessState.set(hasExclusiveAccess());
    }

    /**
     * Exits all active exclusive access modes, including both tab fullscreen and browser immersive
     * mode when in nested fullscreen (e.g. when the activity is hidden or when restoring the window
     * into desktop windowing mode).
     */
    private void exitAllExclusiveAccess() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        mLatestFullscreenOptions = null;
        clearPendingFullscreenRestore();
        // Default to OTHER if a caller (e.g. desktop windowing or activity hidden) has not already
        // set a specific exit reason (for example, TabHidingType.TAB_SWITCHER_SHOWN), so the
        // native ExitFullscreen callback does not misattribute the exit to PRESS_AND_HOLD_ESCAPE.
        mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                ImmersiveModeExitReason.OTHER);
        ExclusiveAccessManagerJni.get()
                .exitAllExclusiveAccess(mExclusiveAccessManagerAndroidNativePointer);
        mFullscreenManager.clearPendingBrowserImmersiveExitReason();
        // Unlike single-step exitExclusiveAccess() (where browser immersive mode may remain active
        // after exiting nested tab fullscreen), exitAllExclusiveAccess() tears down all exclusive
        // access layers at once, so no exclusive access remains active.
        mExclusiveAccessState.set(false);
    }

    /** Hides the fullscreen exit notice when the activity enters picture-in-picture. */
    public void hideExclusiveAccessBubble() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) return;
        ExclusiveAccessManagerJni.get()
                .hideExclusiveAccessBubble(mExclusiveAccessManagerAndroidNativePointer);
    }

    /** Checks if any of the fullscreen, keyboard lock or pointer lock is on */
    public boolean hasExclusiveAccess() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }

        return ExclusiveAccessManagerJni.get()
                .hasExclusiveAccess(mExclusiveAccessManagerAndroidNativePointer);
    }

    /**
     * EAM frontend for WebContentsDelegate to check if web contents is in fullscreen
     *
     * @param webContents the requester of check
     * @return is currently in fullscreen
     */
    public boolean isFullscreenForTabOrPending(@Nullable WebContents webContents) {
        // This check takes care after Renderers which wish to be in the fullscreen
        if (mPendingFullscreen) {
            return true;
        }
        if (webContents == null || mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        return ExclusiveAccessManagerJni.get()
                .isFullscreenForTabOrPending(
                        mExclusiveAccessManagerAndroidNativePointer, webContents);
    }

    /**
     * EAM frontend for WebContentsDelegate to pre handle the key press
     *
     * @param nativeKeyEvent the native pointer to key event, not having temporary Java object due
     *     to performance
     * @return true if the key was handled
     */
    public boolean preHandleKeyboardEvent(long nativeKeyEvent) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }

        boolean handled =
                ExclusiveAccessManagerJni.get()
                        .preHandleKeyboardEvent(
                                mExclusiveAccessManagerAndroidNativePointer, nativeKeyEvent);
        if (handled) {
            // Re-check exclusive access state when the Escape key was consumed (e.g. when in
            // nested fullscreen, pressing Esc once exits tab fullscreen back to browser immersive
            // mode, so exclusive access remains active).
            mExclusiveAccessState.set(hasExclusiveAccess());
        }
        return handled;
    }

    /**
     * Pre-handles an Android Escape {@link KeyEvent} at the window level (pre-dispatch when no
     * {@link org.chromium.components.embedder_support.view.ContentView} is focused and pre-handle
     * under unified shortcuts), forwarding events to native {@code ExclusiveAccessManagerAndroid}.
     *
     * @param event The Android key event to inspect.
     * @return {@code true} if the event was consumed.
     */
    public boolean preHandleEscapeKeyEvent(KeyEvent event) {
        if (event.getKeyCode() != KeyEvent.KEYCODE_ESCAPE
                || mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        boolean unifiedShortcutsEnabled =
                UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled();
        if (!ChromeFeatureList.sAndroidZoomImmersive.isEnabled() && !unifiedShortcutsEnabled) {
            return false;
        }
        int action = event.getAction();
        // Since this method only handles the Esc key, we only care about key up and down.
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) {
            return false;
        }
        boolean isKeyDown = action == KeyEvent.ACTION_DOWN;
        // Skip key-down when no exclusive access mode is active so non-fullscreen Esc presses
        // (e.g. on NTP/omnibox) do not cross JNI or start hold timers. Key-up is still forwarded
        // so any running timer is stopped if exclusive access exited mid-hold.
        // Under sAndroidUnifiedKeyboardShortcuts, the cached fast-path is bypassed because
        // mExclusiveAccessState misses IsFullscreenWithinTab; native guards idle key-down presses
        // and unpaired key-up events against live state.
        if (isKeyDown && !mExclusiveAccessState.get() && !unifiedShortcutsEnabled) {
            return false;
        }
        // Skip auto-repeat key-down events: native starts the long-press timer on the initial
        // key-down and stops it on key-up.
        if (isKeyDown && event.getRepeatCount() > 0) {
            return false;
        }
        boolean handled =
                ExclusiveAccessManagerJni.get()
                        .preHandleEscapeKeyEvent(
                                mExclusiveAccessManagerAndroidNativePointer,
                                /* isKeyDown= */ isKeyDown,
                                /* metaState= */ event.getMetaState());
        if (handled) {
            mExclusiveAccessState.set(hasExclusiveAccess());
        }
        return handled;
    }

    /**
     * EAM frontend for WebContentsDelegate to request keyboard lock
     *
     * @param webContents the WebContents that requested keyboard load
     * @param escKeyLocked whether the escape key is to be locked.
     */
    public void requestKeyboardLock(WebContents webContents, boolean escKeyLocked) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }

        ExclusiveAccessManagerJni.get()
                .requestKeyboardLock(
                        mExclusiveAccessManagerAndroidNativePointer, webContents, escKeyLocked);
        // Checking internal state of the controllers in case lock was not set
        mExclusiveAccessState.set(hasExclusiveAccess());
    }

    /**
     * EAM frontend for WebContentsDelegate to cancel keyboard lock
     *
     * @param webContents the WebContents cancelling keyboard lock
     */
    public void cancelKeyboardLockRequest(WebContents webContents) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }

        ExclusiveAccessManagerJni.get()
                .cancelKeyboardLockRequest(
                        mExclusiveAccessManagerAndroidNativePointer, webContents);
        // Checking internal state of the controllers in case other locks are on
        mExclusiveAccessState.set(hasExclusiveAccess());
    }

    /**
     * EAM frontend for ActivityRecreationController to check if keyboard lock is active
     *
     * @return true if native side is initialized and keyboard lock is active
     */
    public boolean isKeyboardLocked() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        return ExclusiveAccessManagerJni.get()
                .isKeyboardLocked(mExclusiveAccessManagerAndroidNativePointer);
    }

    /**
     * EAM frontend for WebContentsDelegate to request pointer lock
     *
     * @param webContents the WebContents that requested keyboard load
     * @param userGesture whether the lock was triggered by the user gesture
     * @param lastUnlockedByTarget whether the last lock was removed by site
     */
    public void requestPointerLock(
            WebContents webContents, boolean userGesture, boolean lastUnlockedByTarget) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }

        ExclusiveAccessManagerJni.get()
                .requestPointerLock(
                        mExclusiveAccessManagerAndroidNativePointer,
                        webContents,
                        userGesture,
                        lastUnlockedByTarget);
        // Checking internal state of the controllers in case lock was not set
        mExclusiveAccessState.set(hasExclusiveAccess());
    }

    /** EAM frontend for WebContentsDelegate to inform that pointer lock was lost */
    public void lostPointerLock() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }
        ExclusiveAccessManagerJni.get()
                .lostPointerLock(mExclusiveAccessManagerAndroidNativePointer);
        // Checking internal state of the controllers in case other locks are on
        mExclusiveAccessState.set(hasExclusiveAccess());
    }

    /**
     * EAM frontend for ActivityRecreationController to check if pointer lock is active
     *
     * @return true if native side is initialized and pointer lock is active
     */
    public boolean isPointerLocked() {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return false;
        }
        return ExclusiveAccessManagerJni.get()
                .isPointerLocked(mExclusiveAccessManagerAndroidNativePointer);
    }

    /**
     * Saves Exclusive Access Manager state to bundle that will be used to restore the EAM state
     * after the activity is recreated. This is expected to be invoked in {@code
     * RootUICoordinator#onSaveInstanceState(Bundle)}.
     *
     * @param outState The {@link Bundle} that is used to save state information.
     */
    public void saveFullscreenState(@Nullable Bundle outState) {
        if (outState == null) return;
        if (mLatestFullscreenOptions != null) {
            outState.putParcelable(LATEST_FULLSCREEN_OPTIONS, mLatestFullscreenOptions);
        }
        // Also preserve mPendingBrowserImmersiveMode so a back-to-back Activity recreation
        // (before EAM#initialize() runs or while deferred restore is waiting for the tab to become
        // interactable, when isFullscreenForBrowser() is still false) does not drop browser
        // immersive mode or the desktop-window restore flag.
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled()
                && (isFullscreenForBrowser() || mPendingBrowserImmersiveMode)) {
            outState.putBoolean(IS_BROWSER_IMMERSIVE_MODE, true);
            outState.putBoolean(
                    SHOULD_RESTORE_DESKTOP_WINDOW_ON_EXIT,
                    mPendingBrowserImmersiveMode
                            ? mPendingShouldRestoreDesktopWindowOnExit
                            : mFullscreenManager.shouldRestoreDesktopWindowOnExit());
        }
    }

    @Override
    public void onDesktopWindowingModeChanged(boolean isInDesktopWindow) {
        if (mExclusiveAccessManagerAndroidNativePointer == null) {
            return;
        }

        if (isInDesktopWindow && mFullscreenManager.getPersistentFullscreenMode()) {
            // When the window transitions into desktop windowing mode, exit all fullscreen layers
            // (both tab fullscreen and browser immersive mode) so browser immersive mode does not
            // remain active inside a desktop window.
            mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                    ImmersiveModeExitReason.DESKTOP_WINDOWING_MODE_CHANGED);
            exitAllExclusiveAccess();
        }
    }

    /** Cleanup function which should be called when owning object is destroyed. */
    @Override
    public void destroy() {
        clearPendingFullscreenRestore();
        if (mTabModelSelector != null) {
            mTabModelSelector.removeObserverFromAllModels(mTabModelObserver);
            mTabModelSelector = null;
        }
        if (mDesktopWindowStateManager != null) mDesktopWindowStateManager.removeObserver(this);
        if (mExclusiveAccessManagerAndroidNativePointer != null) {
            mExclusiveAccessManagerAndroidNativePointer.destroy();
            mExclusiveAccessManagerAndroidNativePointer = null;
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeExclusiveAccessManagerAndroid> init(
                ExclusiveAccessManager caller,
                WindowAndroid windowAndroid,
                FullscreenManager fullscreenManager,
                ActivityTabProvider activityTabProvider);

        boolean canEnterFullscreenModeForTab(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, RenderFrameHost renderFrameHost);

        void enterFullscreenModeForTab(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                RenderFrameHost renderFrameHost,
                boolean showNavigationBar,
                boolean showStatusBar,
                long displayId);

        void exitFullscreenModeForTab(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                @Nullable WebContents webContents);

        void toggleBrowserFullscreenMode(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, boolean userInitiated);

        void restoreBrowserFullscreenMode(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        boolean isFullscreenForBrowser(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        boolean isFullscreenForTabOrPending(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, WebContents webContents);

        boolean preHandleKeyboardEvent(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, long nativeKeyEvent);

        boolean preHandleEscapeKeyEvent(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, boolean isKeyDown, int metaState);

        void requestKeyboardLock(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                WebContents webContents,
                boolean escKeyLocked);

        void cancelKeyboardLockRequest(
                JniPtr<NativeExclusiveAccessManagerAndroid> self, WebContents webContents);

        boolean isKeyboardLocked(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        void requestPointerLock(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                WebContents webContents,
                boolean userGesture,
                boolean lastUnlockedByTarget);

        void lostPointerLock(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        boolean isPointerLocked(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        void exitExclusiveAccess(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        void exitAllExclusiveAccess(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        void hideExclusiveAccessBubble(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        boolean hasExclusiveAccess(JniPtr<NativeExclusiveAccessManagerAndroid> self);

        void onTabDeactivated(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                @Nullable WebContents webContents);

        void onTabDetachedFromView(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                @Nullable WebContents webContents);

        void onTabClosing(
                JniPtr<NativeExclusiveAccessManagerAndroid> self,
                @Nullable WebContents webContents);

        void forceActiveTab(JniPtr<NativeExclusiveAccessManagerAndroid> self, Tab webContents);
    }
}
