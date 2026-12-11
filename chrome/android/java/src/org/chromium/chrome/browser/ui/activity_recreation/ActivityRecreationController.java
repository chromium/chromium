// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.activity_recreation;

import static org.chromium.build.NullUtil.assertNonNull;

import android.os.Bundle;
import android.os.Handler;
import android.os.PersistableBundle;
import android.view.View;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.ui.KeyboardVisibilityDelegate;

import java.util.function.Supplier;

/**
 * A utility class to handle saving and restoring the UI state across fold transitions, density
 * change or UI mode type change.
 */
@NullMarked
public class ActivityRecreationController {
    public static final String TAG_PERSIST_ACROSS_REBOOTS = "PersistAcrossReboots";

    static final String URL_BAR_EDIT_TEXT = "URL_BAR_EDIT_TEXT";
    static final String IS_TAB_SWITCHER_SHOWN = "IS_TAB_SWITCHER_SHOWN";
    static final String ACTIVITY_RECREATION_UI_STATE = "activity_recreation_ui_state";

    private final OneshotSupplier<ToolbarManager> mToolbarManagerSupplier;
    private final MonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier;
    private final ActivityTabProvider mActivityTabProvider;
    private final Handler mLayoutStateHandler;
    private @Nullable ActivityRecreationUiState mRetainedUiState;
    private @Nullable final ExclusiveAccessManager mExclusiveAccessManager;
    private final Supplier<@Nullable View> mSidePanelContentViewSupplier;

    /**
     * Construct a {@link ActivityRecreationController} instance.
     *
     * @param toolbarManagerSupplier The {@link ToolbarManager} instance supplier.
     * @param layoutManagerSupplier The {@link LayoutManager} instance supplier.
     * @param activityTabProvider The current activity tab provider.
     * @param layoutStateHandler The {@link Handler} to post UI state restoration.
     * @param exclusiveAccessManager The {@link ExclusiveAccessManager} instance.
     * @param sidePanelContentViewSupplier Supplies the content {@link View} currently shown in the
     *     side panel, if any.
     */
    public ActivityRecreationController(
            OneshotSupplierImpl<ToolbarManager> toolbarManagerSupplier,
            MonotonicObservableSupplier<LayoutManager> layoutManagerSupplier,
            ActivityTabProvider activityTabProvider,
            Handler layoutStateHandler,
            @Nullable ExclusiveAccessManager exclusiveAccessManager,
            Supplier<@Nullable View> sidePanelContentViewSupplier) {
        mToolbarManagerSupplier = toolbarManagerSupplier;
        mLayoutManagerSupplier = layoutManagerSupplier;
        mActivityTabProvider = activityTabProvider;
        mLayoutStateHandler = layoutStateHandler;
        mExclusiveAccessManager = exclusiveAccessManager;
        mSidePanelContentViewSupplier = sidePanelContentViewSupplier;
    }

    /**
     * Saves the relevant UI state to {@link ActivityRecreationUiState} before the activity is
     * recreated. This preserves the actual UI state that could change before {@code
     * Activity#onSaveInstanceState()} is called (e.g. URL bar focus or side panel focus being
     * cleared before {@code Activity#onSaveInstanceState()}).
     */
    public void prepareUiState() {
        mRetainedUiState = new ActivityRecreationUiState();
        var toolbarManager = mToolbarManagerSupplier.get();
        if (toolbarManager != null && toolbarManager.isUrlBarFocused()) {
            mRetainedUiState.mIsUrlBarFocused = true;
            mRetainedUiState.mUrlBarEditText = toolbarManager.getUrlBarTextWithoutAutocomplete();
        }

        if (getKeyboardVisibilityState()) {
            mRetainedUiState.mIsKeyboardShown = true;
        }

        var layoutManager = mLayoutManagerSupplier.get();
        if (layoutManager != null && layoutManager.isLayoutVisible(LayoutType.HUB)) {
            mRetainedUiState.mIsTabSwitcherShown = true;
        }

        if (mExclusiveAccessManager != null) {
            mRetainedUiState.mIsPointerLocked = mExclusiveAccessManager.isPointerLocked();
            mRetainedUiState.mIsKeyboardLocked = mExclusiveAccessManager.isKeyboardLocked();
        }

        View sidePanelContentView = mSidePanelContentViewSupplier.get();
        mRetainedUiState.mIsSidePanelFocused =
                sidePanelContentView != null && sidePanelContentView.hasFocus();
    }

    /**
     * Saves the relevant UI from {@link ActivityRecreationUiState} to {@link Bundle} when the
     * activity is recreated on a device fold transition, density change or UI mode type change.
     * Expected to be invoked during {@code Activity#onSaveInstanceState()}.
     *
     * @param savedInstanceState The {@link Bundle} where the UI state will be saved.
     */
    public void saveUiState(Bundle savedInstanceState) {
        if (savedInstanceState == null) return;

        if (mRetainedUiState == null || !mRetainedUiState.shouldRetainState()) return;
        savedInstanceState.putParcelable(ACTIVITY_RECREATION_UI_STATE, mRetainedUiState);
    }

    /**
     * Saves the relevant UI state to {@link PersistableBundle} when the activity state is persisted
     * across reboots or app updates. Expected to be invoked during {@code
     * Activity#onSaveInstanceState(Bundle, PersistableBundle)}.
     *
     * @param outPersistentState The {@link PersistableBundle} where the UI state will be saved.
     */
    public void savePersistentState(PersistableBundle outPersistentState) {
        var toolbarManager = mToolbarManagerSupplier.get();
        if (toolbarManager != null && toolbarManager.isUrlBarFocused()) {
            outPersistentState.putString(
                    URL_BAR_EDIT_TEXT, toolbarManager.getUrlBarTextWithoutAutocomplete());
        }
        var layoutManager = mLayoutManagerSupplier.get();
        if (layoutManager != null) {
            outPersistentState.putBoolean(
                    IS_TAB_SWITCHER_SHOWN, layoutManager.isLayoutVisible(LayoutType.HUB));
        }
    }

    /**
     * Clears any saved tab switcher state from the recreation bundles so the Hub is not restored
     * over a newly created initial tab.
     *
     * @param savedInstanceState The {@link Bundle} used for activity recreation, or {@code null}.
     * @param persistentState The {@link PersistableBundle} persisted across reboots/updates, or
     *     {@code null}.
     */
    public static void clearSavedTabSwitcherState(
            @Nullable Bundle savedInstanceState, @Nullable PersistableBundle persistentState) {
        if (savedInstanceState != null) {
            ActivityRecreationUiState uiState =
                    IntentUtils.safeGetParcelable(savedInstanceState, ACTIVITY_RECREATION_UI_STATE);
            if (uiState != null) {
                uiState.mIsTabSwitcherShown = false;
                savedInstanceState.putParcelable(ACTIVITY_RECREATION_UI_STATE, uiState);
            }
        }
        if (persistentState != null) {
            persistentState.remove(IS_TAB_SWITCHER_SHOWN);
        }
    }

    /**
     * Restores the relevant UI state when the activity is recreated on a device fold transition,
     * density change or UI mode type change.
     *
     * @param savedInstanceState The {@link Bundle} that is used to restore the UI state.
     */
    public void restoreUiState(@Nullable Bundle savedInstanceState) {
        LayoutManager layoutManager = mLayoutManagerSupplier.get();
        if (savedInstanceState == null || layoutManager == null) {
            return;
        }

        ActivityRecreationUiState uiState =
                IntentUtils.safeGetParcelable(savedInstanceState, ACTIVITY_RECREATION_UI_STATE);
        if (uiState == null) {
            return;
        }
        ToolbarManager toolbarManager = assertNonNull(mToolbarManagerSupplier.get());
        if (uiState.mIsUrlBarFocused && toolbarManager != null) {
            restoreOmniboxState(
                    toolbarManager,
                    mActivityTabProvider,
                    layoutManager,
                    mLayoutStateHandler,
                    uiState.mUrlBarEditText);
        }
        restoreKeyboardState(uiState, mActivityTabProvider, layoutManager, mLayoutStateHandler);
        restoreTabSwitcherState(uiState.mIsTabSwitcherShown, layoutManager);
        restoreExclusiveAccessState(uiState, mExclusiveAccessManager, mActivityTabProvider);
        if (uiState.mIsSidePanelFocused) {
            restoreSidePanelFocus(
                    layoutManager, mLayoutStateHandler, mSidePanelContentViewSupplier);
        }
    }

    /**
     * Restores the relevant UI state when the activity is recreated after a device reboot or app
     * update.
     *
     * @param outPersistentState The {@link PersistableBundle} that is used to restore the UI state.
     */
    public void restorePersistentState(@Nullable PersistableBundle outPersistentState) {
        LayoutManager layoutManager = mLayoutManagerSupplier.get();
        if (outPersistentState == null || layoutManager == null) return;

        boolean isTabSwitcherShown = outPersistentState.getBoolean(IS_TAB_SWITCHER_SHOWN, false);
        if (isTabSwitcherShown) {
            restoreTabSwitcherState(true, assertNonNull(mLayoutManagerSupplier.get()));
            if (ChromeFeatureList.sPersistAcrossRebootsDebugLogs.isEnabled()) {
                Log.i(TAG_PERSIST_ACROSS_REBOOTS, "Restored persistent tab switcher state");
            }
        }

        String urlBarEditText = outPersistentState.getString(URL_BAR_EDIT_TEXT, "");
        ToolbarManager toolbarManager = assertNonNull(mToolbarManagerSupplier.get());
        if (!urlBarEditText.isEmpty() && toolbarManager != null) {
            restoreOmniboxState(
                    toolbarManager,
                    mActivityTabProvider,
                    layoutManager,
                    mLayoutStateHandler,
                    urlBarEditText);
            if (ChromeFeatureList.sPersistAcrossRebootsDebugLogs.isEnabled()) {
                Log.i(TAG_PERSIST_ACROSS_REBOOTS, "Restored persistent url text.");
            }
        }
    }

    private boolean getKeyboardVisibilityState() {
        if (!shouldSaveKeyboardState(mActivityTabProvider)) {
            return false;
        }

        return isKeyboardVisible(mActivityTabProvider);
    }

    /**
     * Determines whether the keyboard state should be saved during a fold transition, density
     * change or UI mode type change. The keyboard state will be saved only if the web contents has
     * a focused editable node.
     *
     * @param activityTabProvider The current activity tab provider.
     * @return {@code true} if the keyboard state should be saved, {@code false} otherwise.
     */
    private static boolean shouldSaveKeyboardState(ActivityTabProvider activityTabProvider) {
        if (activityTabProvider.get() == null
                || activityTabProvider.get().getWebContents() == null) {
            return false;
        }
        return activityTabProvider.get().getWebContents().isFocusedElementEditable();
    }

    /**
     * Determines whether the soft keyboard is visible.
     *
     * @param activityTabProvider The current activity tab provider.
     * @return {@code true} if the keyboard is visible, {@code false} otherwise.
     */
    private static boolean isKeyboardVisible(ActivityTabProvider activityTabProvider) {
        if (activityTabProvider.get() == null
                || activityTabProvider.get().getWebContents() == null
                || activityTabProvider.get().getWebContents().getViewAndroidDelegate() == null) {
            return false;
        }

        View containerView =
                activityTabProvider
                        .get()
                        .getWebContents()
                        .getViewAndroidDelegate()
                        .getContainerView();
        if (containerView == null) {
            return false;
        }

        return KeyboardVisibilityDelegate.getInstance().isKeyboardObscuring(containerView);
    }

    private static void restoreUiStateOnLayoutDoneShowing(
            LayoutManager layoutManager,
            Handler layoutStateHandler,
            Runnable onLayoutFinishedShowing) {
        /* TODO (crbug.com/40249125): Restore the UI state directly if the invocation of {@code
         * StaticLayout#requestFocus(Tab)} in {@code StaticLayout#doneShowing()} is removed. We
         * should restore the desired UI state after the {@link StaticLayout} is done showing to
         * persist the state. If the layout is visible and done showing, it is safe to execute the
         * UI restoration runnable directly to persist the desired UI state. */
        if (layoutManager.isLayoutVisible(LayoutType.BROWSING)
                && !layoutManager.isLayoutStartingToShow(LayoutType.BROWSING)) {
            onLayoutFinishedShowing.run();
        } else {
            layoutManager.addObserver(
                    new LayoutStateObserver() {
                        @Override
                        public void onFinishedShowing(int layoutType) {
                            if (layoutType != LayoutType.BROWSING) {
                                return;
                            }
                            assert layoutManager.isLayoutVisible(LayoutType.BROWSING)
                                    : "LayoutType is "
                                            + layoutManager.getActiveLayoutType()
                                            + ", expected BROWSING type on activity start.";
                            LayoutStateObserver.super.onFinishedShowing(layoutType);
                            layoutStateHandler.post(
                                    () -> {
                                        onLayoutFinishedShowing.run();
                                        layoutManager.removeObserver(this);
                                        layoutStateHandler.removeCallbacksAndMessages(null);
                                    });
                        }
                    });
        }
    }

    private static void restoreOmniboxState(
            ToolbarManager toolbarManager,
            ActivityTabProvider activityTabProvider,
            LayoutManager layoutManager,
            Handler layoutStateHandler,
            @Nullable String urlBarEditText) {
        restoreUiStateOnLayoutDoneShowing(
                layoutManager,
                layoutStateHandler,
                () -> setUrlBarFocusAndText(toolbarManager, activityTabProvider, urlBarEditText));
    }

    private static void restoreKeyboardState(
            ActivityRecreationUiState uiState,
            ActivityTabProvider activityTabProvider,
            LayoutManager layoutManager,
            Handler layoutStateHandler) {
        // Restore the keyboard only if the omnibox focus was not restored, because omnibox code
        // is assumed to restore the keyboard on omnibox focus restoration.
        if (uiState.mIsUrlBarFocused || !uiState.mIsKeyboardShown) {
            return;
        }
        restoreUiStateOnLayoutDoneShowing(
                layoutManager, layoutStateHandler, () -> showSoftInput(activityTabProvider));
    }

    private static void restoreTabSwitcherState(
            boolean isTabSwitcherShown, LayoutManager layoutManager) {
        if (!isTabSwitcherShown || TabSwitcherUtils.isGridTabSwitcherDisabled()) return;
        TabSwitcherUtils.showHubLayout(
                layoutManager, /* animate= */ false, HubShowReason.ACTIVITY_RECREATION);
    }

    private static void restoreSidePanelFocus(
            LayoutManager layoutManager,
            Handler layoutStateHandler,
            Supplier<@Nullable View> sidePanelContentViewSupplier) {
        // The browsing layout requests focus for the current tab when it is done showing, so
        // restore side panel focus afterwards.
        restoreUiStateOnLayoutDoneShowing(
                layoutManager,
                layoutStateHandler,
                () -> {
                    View contentView = sidePanelContentViewSupplier.get();
                    if (contentView != null) {
                        contentView.requestFocus();
                    }
                });
    }

    private static void restoreExclusiveAccessState(
            ActivityRecreationUiState uiState,
            @Nullable ExclusiveAccessManager exclusiveAccessManager,
            ActivityTabProvider activityTabProvider) {
        // Due to renderer synchronization issues the full screen state is recreated during tab
        // restoration. UI state restoration is done after active tab restoration and as such
        // renderer will receive the window state update before this restore is done.
        if (exclusiveAccessManager == null) {
            return;
        }
        var tab = activityTabProvider.get();
        if (tab == null) {
            return;
        }
        var webContents = tab.getWebContents();
        if (webContents == null) {
            return;
        }
        if (!uiState.mIsPointerLocked && !uiState.mIsKeyboardLocked) {
            return;
        }
        if (uiState.mIsPointerLocked) {
            exclusiveAccessManager.requestPointerLock(webContents, true, true);
        }
        if (uiState.mIsKeyboardLocked) {
            exclusiveAccessManager.requestKeyboardLock(webContents, false);
        }
    }

    private static void setUrlBarFocusAndText(
            ToolbarManager toolbarManager,
            ActivityTabProvider activityTabProvider,
            @Nullable String urlBarText) {
        Tab tab = activityTabProvider.get();
        FuseboxSessionState state =
                tab != null && !tab.isDestroyed()
                        ? tab.getUserDataHost().getUserData(FuseboxSessionState.class)
                        : null;
        AutocompleteInput input =
                new AutocompleteInput(OmniboxFocusReason.ACTIVITY_RECREATION_RESTORATION);
        if (state != null && state.isSessionActive()) {
            // Copy rather than mutating the session's AutocompleteInput in place so
            // LocationBarMediator.beginInput() observes the prior display state before applying
            // changes.
            input.copyFrom(state.getAutocompleteInput());
            input.setFocusReason(OmniboxFocusReason.ACTIVITY_RECREATION_RESTORATION);
            if (input.getDisplayState() == DisplayState.DRAFTING_NO_FOCUS) {
                input.setDisplayState(DisplayState.DRAFTING);
            }
        } else {
            input.setUserText(urlBarText).setSelection(TextSelection.SELECT_ALL);
        }
        // TODO(b/509988739): use proper session suspend/resume once we have this available.
        toolbarManager.beginFuseboxInput(input);
    }

    private static void showSoftInput(ActivityTabProvider activityTabProvider) {
        var tab = activityTabProvider.get();
        if (tab == null) {
            return;
        }
        var webContents = tab.getWebContents();
        if (webContents == null || webContents.getViewAndroidDelegate() == null) {
            return;
        }

        var containerView = webContents.getViewAndroidDelegate().getContainerView();
        webContents.scrollFocusedEditableNodeIntoView();
        if (containerView != null) {
            KeyboardVisibilityDelegate.getInstance().showKeyboard(containerView);
        }
    }
}
