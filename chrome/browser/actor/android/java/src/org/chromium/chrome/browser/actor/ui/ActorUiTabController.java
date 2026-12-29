// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.JniOnceCallback;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserData;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.StoppedReason;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

/** Java-side representation of the C++ ActorUiTabControllerAndroid. */
@JNINamespace("actor::ui")
@NullMarked
public class ActorUiTabController implements UserData {
    private static final Class<ActorUiTabController> USER_DATA_KEY = ActorUiTabController.class;
    private static @Nullable Boolean sActorUiSupportedForTesting;
    private static final ProfileKeyedMap<Boolean> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.OWN_INSTANCE,
                    ProfileKeyedMap.noRequiredCleanupAction());

    /** Represents visual state of the tab's actor components. */
    public static class UiTabState {
        public final @TabId int tabId;
        public final ActorOverlayState actorOverlay;
        public final HandoffButtonState handoffButton;
        public final @TabIndicatorStatus int tabIndicator;
        public final boolean borderGlowVisible;
        public final boolean isPaused;

        /**
         * Constructor for UiTabState.
         *
         * @param tabId The tab Id.
         * @param actorOverlay The overlay configuration.
         * @param handoffButton The handoff button configuration.
         * @param tabIndicator The current {@link TabIndicatorStatus}.
         * @param borderGlowVisible Whether the glow effect is active.
         * @param isPaused Whether an active actor task on this tab is paused or waiting on user.
         */
        @VisibleForTesting
        public UiTabState(
                @TabId int tabId,
                ActorOverlayState actorOverlay,
                HandoffButtonState handoffButton,
                @TabIndicatorStatus int tabIndicator,
                boolean borderGlowVisible,
                boolean isPaused) {
            this.tabId = tabId;
            this.actorOverlay = actorOverlay;
            this.handoffButton = handoffButton;
            this.tabIndicator = tabIndicator;
            this.borderGlowVisible = borderGlowVisible;
            this.isPaused = isPaused;
        }
    }

    /** Represents a tab's actor overlay state. */
    public static class ActorOverlayState {
        public final boolean isActive;
        public final boolean borderGlowVisible;
        public final boolean mouseDown;

        /**
         * Constructor for ActorOverlayState.
         *
         * @param isActive True if the overlay should be shown.
         * @param borderGlowVisible True if the boundary glow is active.
         * @param mouseDown True if a click is currently being simulated.
         */
        @VisibleForTesting
        public ActorOverlayState(boolean isActive, boolean borderGlowVisible, boolean mouseDown) {
            this.isActive = isActive;
            this.borderGlowVisible = borderGlowVisible;
            this.mouseDown = mouseDown;
        }
    }

    /** Represents a Tab-scoped state for control ownership. */
    public static class HandoffButtonState {
        /**
         * Whether or not the component is active. This member is intended to be used alongside the
         * relevant tab's visibility status to determine whether or not the handoff button should be
         * shown.
         */
        public final boolean isActive;

        /** The current controller of the tab. Values are defined in {@link ControlOwnership}. */
        public final @ControlOwnership int controller;

        /**
         * Constructor for HandoffButtonState.
         *
         * @param isActive True if the handoff button should be visible.
         * @param controller The current {@link ControlOwnership} value.
         */
        @VisibleForTesting
        public HandoffButtonState(boolean isActive, @ControlOwnership int controller) {
            this.isActive = isActive;
            this.controller = controller;
        }
    }

    /** Observer interface for tracking changes to the {@link UiTabState} of a tab. */
    @FunctionalInterface
    public interface Observer {
        void onUiTabStateChanged(UiTabState state);
    }

    private final Tab mTab;
    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private @Nullable UiTabState mCurrentState;

    /**
     * Returns the controller for a given tab, creating it if necessary.
     *
     * @param tab The tab to get the controller for.
     * @return The controller for the given tab, or null if the tab is null or destroyed, or if the
     *     tab's profile does not support actor UI.
     */
    public static @Nullable ActorUiTabController from(@Nullable Tab tab) {
        if (tab == null || tab.isDestroyed() || tab.getUserDataHost() == null) return null;

        ActorUiTabController controller = tab.getUserDataHost().getUserData(USER_DATA_KEY);
        if (controller != null) return controller;

        if (!isActorUiSupported(tab.getProfile())) return null;

        return new ActorUiTabController(tab);
    }

    private static boolean isActorUiSupported(@Nullable Profile profile) {
        if (sActorUiSupportedForTesting != null) return sActorUiSupportedForTesting;
        if (profile == null) return false;
        return sProfileMap.getForProfile(
                profile, p -> ActorUiTabControllerJni.get().isActorUiSupported(p));
    }

    public static void setActorUiSupportedForTesting(@Nullable Boolean supported) {
        sActorUiSupportedForTesting = supported;
        ResettersForTesting.register(() -> sActorUiSupportedForTesting = null);
    }

    private ActorUiTabController(Tab tab) {
        mTab = tab;
        mTab.getUserDataHost().setUserData(USER_DATA_KEY, this);
    }

    /** Allows Java UI components to listen for tab state changes. */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /** Removes an observer. */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /** Returns the most recent UI state snapshot for this tab. */
    public @Nullable UiTabState getUiTabState() {
        return mCurrentState;
    }

    @CalledByNative
    private static boolean onUiTabStateChange(
            @JniType("TabAndroid*") Tab tab,
            boolean overlayActive,
            boolean overlayGlow,
            boolean overlayClick,
            boolean handoffActive,
            @ControlOwnership int handoffOwner,
            @TabIndicatorStatus int indicator,
            boolean borderGlow,
            boolean isPaused) {
        ActorUiTabController controller = from(tab);
        if (controller == null) {
            return false;
        }

        controller.onUiTabStateChange(
                new UiTabState(
                        tab.getId(),
                        new ActorOverlayState(overlayActive, overlayGlow, overlayClick),
                        new HandoffButtonState(handoffActive, handoffOwner),
                        indicator,
                        borderGlow,
                        isPaused));
        return true;
    }

    /**
     * Updates the tab's cached visual state, manages dynamic features like soft keyboard
     * suppression based on actor ownership, and notifies all registered observers.
     *
     * @param state The new visual and control ownership state of the tab.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void onUiTabStateChange(UiTabState state) {
        mCurrentState = state;
        mTab.setFocusChangeSuppressed(state.actorOverlay.isActive);
        if (mTab.getWebContents() != null) {
            ImeAdapter imeAdapter = ImeAdapter.fromWebContents(mTab.getWebContents());
            if (imeAdapter != null) {
                boolean isSuppressed = state.handoffButton.controller == ControlOwnership.ACTOR;
                imeAdapter.setKeyboardSuppressed(isSuppressed);
            }
        }
        for (Observer observer : mObservers) {
            observer.onUiTabStateChanged(state);
        }
    }

    @Override
    public void destroy() {
        mObservers.clear();
        mTab.setFocusChangeSuppressed(false);
    }

    @CalledByNative
    @SuppressWarnings("unused")
    @VisibleForTesting
    static boolean maybeDeferNavigation(
            @JniType("TabAndroid*") Tab tab,
            @JniType("GURL") GURL url,
            JniOnceCallback<Boolean> navigationConfirmedCallback) {
        ActorUiTabController controller = from(tab);
        if (controller != null && controller.showConfirmationDialog(navigationConfirmedCallback)) {
            return true;
        }
        // Without a dialog the callback never runs, so free the native callback.
        navigationConfirmedCallback.destroy();
        return false;
    }

    /** Returns true if an Actor task is currently active on this tab. */
    public boolean isActorActive() {
        return mCurrentState != null && mCurrentState.actorOverlay.isActive;
    }

    /**
     * Shows the confirmation dialog if an Actor task is active. Triggers the callback with the
     * user's choice (true if they confirmed/aborted, false if they canceled).
     *
     * @param callback Callback to receive the user's choice.
     * @return True if the dialog was shown.
     */
    public boolean showTaskAbortConfirmationDialog(Callback<Boolean> callback) {
        if (!isActorActive()) return false;
        return showConfirmationDialog(
                (confirmed) -> {
                    if (confirmed) {
                        stopActorTask();
                    }
                    callback.onResult(confirmed);
                });
    }

    private boolean showConfirmationDialog(Callback<Boolean> callback) {
        if (mTab.getWindowAndroid() == null) return false;
        ModalDialogManager modalDialogManager = mTab.getWindowAndroid().getModalDialogManager();
        if (modalDialogManager == null) return false;
        Context context = mTab.getContext();
        if (context == null) return false;

        ActorNavigationConfirmationDialog.show(context, modalDialogManager, callback);
        return true;
    }

    void stopActorTask() {
        ActorKeyedService service = ActorKeyedServiceFactory.getForProfile(mTab.getProfile());
        if (service != null) {
            Integer taskId = service.getActiveTaskIdOnTab(mTab.getId());
            if (taskId != null) {
                service.stopTask(taskId, StoppedReason.USER_NAVIGATED_AWAY);
            }
        }
    }

    @NativeMethods
    interface Natives {
        boolean isActorUiSupported(@JniType("Profile*") Profile profile);
    }
}
