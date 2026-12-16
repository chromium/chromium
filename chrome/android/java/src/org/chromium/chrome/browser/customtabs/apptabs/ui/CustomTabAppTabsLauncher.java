// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Intent;
import android.os.Bundle;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.ui.base.WindowAndroid;

import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * Coordinates launching {@link CustomTabAppTabsActivity} from a Custom Tab and handling its result
 * across toolbar opens, switcher-only launches, and embedder {@code onNewIntent} switcher requests.
 */
@NullMarked
public class CustomTabAppTabsLauncher {
    @VisibleForTesting
    static final String KEY_SWITCHER_LAUNCHED =
            "org.chromium.chrome.browser.customtabs.apptabs.SWITCHER_LAUNCHED";

    private final BaseCustomTabActivity mActivity;
    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final Supplier<@Nullable CustomTabAppTabModelOrchestrator> mOrchestratorSupplier;
    private final BooleanSupplier mIsInNightModeSupplier;

    private boolean mIsTabSwitcherOpen;
    private boolean mSwitcherLaunchedOnStartup;
    private boolean mLaunchedFromEmbedder;
    private boolean mMoveTaskToBackOnCancel;

    /**
     * @param activity The host Custom Tab activity.
     * @param intentDataProvider The initial intent's data provider.
     * @param orchestratorSupplier Supplies this activity's app-scoped tab model orchestrator.
     * @param isInNightModeSupplier Supplies whether the host Custom Tab is in night mode.
     */
    public CustomTabAppTabsLauncher(
            BaseCustomTabActivity activity,
            BrowserServicesIntentDataProvider intentDataProvider,
            Supplier<@Nullable CustomTabAppTabModelOrchestrator> orchestratorSupplier,
            BooleanSupplier isInNightModeSupplier) {
        mActivity = activity;
        mIntentDataProvider = intentDataProvider;
        mOrchestratorSupplier = orchestratorSupplier;
        mIsInNightModeSupplier = isInNightModeSupplier;
    }

    /** Restores startup switcher-launch state across activity recreation. */
    public void restoreInstanceState(@Nullable Bundle savedInstanceState) {
        if (savedInstanceState != null) {
            mSwitcherLaunchedOnStartup = savedInstanceState.getBoolean(KEY_SWITCHER_LAUNCHED);
        }
    }

    /** Saves startup switcher-launch state across activity recreation. */
    public void onSaveInstanceState(Bundle outState) {
        if (mSwitcherLaunchedOnStartup) {
            outState.putBoolean(KEY_SWITCHER_LAUNCHED, true);
        }
    }

    /**
     * Opens the Tab Switcher automatically on a switcher-only launch once tab state is initialized.
     * Does nothing if the switcher was already launched before recreation (see {@link
     * #onResumeWithNative()}).
     */
    public void maybeOpenOnLaunch() {
        if (mSwitcherLaunchedOnStartup || !mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()) {
            return;
        }
        runWhenTabStateInitialized(
                () -> {
                    if (mSwitcherLaunchedOnStartup
                            || !AppTabsPlaceholder.is(mActivity.getActivityTab())) {
                        return;
                    }
                    mSwitcherLaunchedOnStartup = true;
                    openTabSwitcher(/* launchedFromEmbedder= */ true);
                    finishIfPlaceholderWithoutSwitcher();
                });
    }

    /**
     * Finishes the Custom Tab if it resumes with only the placeholder of a switcher-only launch
     * after its startup Tab Switcher was launched. Normally the switcher's result replaces or
     * finishes the placeholder first. If the activity was recreated while the switcher was open,
     * that result is dropped (crbug.com/586467407), and the blank placeholder would stay on screen.
     */
    public void onResumeWithNative() {
        if (!mSwitcherLaunchedOnStartup) return;
        runWhenTabStateInitialized(this::finishIfPlaceholderWithoutSwitcher);
    }

    /**
     * Opens the Tab Switcher in response to an embedder switcher request (e.g. via {@code
     * onNewIntent} or cross-task reuse), waiting for tab state initialization if needed. If the
     * switcher is already open, reuses the existing switcher instance as-is and updates its cancel
     * behavior so canceling returns to the client app.
     *
     * @param moveTaskToBackOnCancel Whether canceling the switcher moves this task to the back (for
     *     cross-task reuse, keeping this Custom Tab alive) instead of finishing this Custom Tab
     *     (for same-task launches).
     */
    public void openTabSwitcherForEmbedder(boolean moveTaskToBackOnCancel) {
        if (mIsTabSwitcherOpen) {
            // Already open from the toolbar: closing it now returns to the client app too.
            // TODO(crbug.com/586467407): Refresh the open switcher's tab snapshot and clear its
            // active-tab highlight instead of keeping the existing instance as-is.
            mLaunchedFromEmbedder = true;
            mMoveTaskToBackOnCancel = moveTaskToBackOnCancel;
            return;
        }
        runWhenTabStateInitialized(
                () -> {
                    if (mIsTabSwitcherOpen) {
                        mLaunchedFromEmbedder = true;
                        mMoveTaskToBackOnCancel = moveTaskToBackOnCancel;
                        return;
                    }
                    openTabSwitcher(/* launchedFromEmbedder= */ true, moveTaskToBackOnCancel);
                    finishIfPlaceholderWithoutSwitcher();
                });
    }

    /**
     * Launches {@link CustomTabAppTabsActivity} if the host Custom Tab is ready and no switcher is
     * already open.
     *
     * @param launchedFromEmbedder Whether the switcher was opened directly from the client app
     *     rather than from the Custom Tab toolbar or menu. Embedder launches omit active-tab
     *     highlighting and return to the client app on cancel.
     */
    public void openTabSwitcher(boolean launchedFromEmbedder) {
        openTabSwitcher(launchedFromEmbedder, /* moveTaskToBackOnCancel= */ false);
    }

    private void openTabSwitcher(boolean launchedFromEmbedder, boolean moveTaskToBackOnCancel) {
        // The orchestrator only exists when Tabbed Custom Tabs is enabled.
        CustomTabAppTabModelOrchestrator orchestrator = mOrchestratorSupplier.get();
        WindowAndroid windowAndroid = mActivity.getWindowAndroid();
        if (mIsTabSwitcherOpen
                || mActivity.isFinishing()
                || mActivity.isDestroyed()
                || windowAndroid == null
                || orchestrator == null
                || !mActivity.areTabModelsInitialized()
                || !mActivity.getTabModelSelector().isTabStateInitialized()) {
            return;
        }
        Tab currentTab = mActivity.getActivityTab();
        boolean isPlaceholder = AppTabsPlaceholder.is(currentTab);
        @TabId int currentTabId = Tab.INVALID_TAB_ID;
        if (currentTab != null
                && !currentTab.isClosing()
                && !currentTab.isDestroyed()
                && !isPlaceholder) {
            if (!launchedFromEmbedder) {
                currentTabId = currentTab.getId();
            }
            // Refresh the current tab's thumbnail so its card in the switcher is up to date.
            // TODO(crbug.com/590128796): The switcher's own TabContentManager doesn't wait for
            // this capture, so the card can be blank or stale on the first open.
            mActivity
                    .getTabContentManager()
                    .cacheTabThumbnail(currentTab, /* deferUntilNextFrame= */ false);
        }
        Intent intent =
                CustomTabAppTabsActivity.createIntent(
                        mActivity,
                        assertNonNull(
                                mActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getProfile()),
                        orchestrator.getClientPackageName(),
                        orchestrator.getAccountId(),
                        currentTabId,
                        // TODO(crbug.com/586467407): Use the client app's theme once it passes
                        // one.
                        mIsInNightModeSupplier.getAsBoolean());
        if (isPlaceholder || launchedFromEmbedder) {
            // Cover the blank placeholder or underlying page right away rather than animating over
            // it.
            intent.addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION);
        }
        // TODO(crbug.com/586467407): The result callback is kept in memory only, so a pick is
        // dropped if this activity is recreated while the switcher is open.
        mIsTabSwitcherOpen =
                windowAndroid.showIntent(intent, this::onTabSwitcherResult, /* errorId= */ null);
        if (mIsTabSwitcherOpen) {
            mLaunchedFromEmbedder = launchedFromEmbedder;
            mMoveTaskToBackOnCancel = launchedFromEmbedder && moveTaskToBackOnCancel;
        }
    }

    private void onTabSwitcherResult(int resultCode, @Nullable Intent data) {
        mIsTabSwitcherOpen = false;
        boolean launchedFromEmbedder = mLaunchedFromEmbedder;
        boolean moveTaskToBackOnCancel = mMoveTaskToBackOnCancel;
        mLaunchedFromEmbedder = false;
        mMoveTaskToBackOnCancel = false;

        @TabId int tabId = CustomTabAppTabsActivity.getSelectedTabId(resultCode, data);
        CustomTabAppTabModelOrchestrator orchestrator = mOrchestratorSupplier.get();
        if (orchestrator != null && orchestrator.switchToTab(mActivity, tabId)) {
            return;
        }
        if (orchestrator != null) {
            // Free the closed-tab state loaded for the switcher.
            orchestrator.clearPersistedTabsCache();
        }
        if (mActivity.isFinishing() || mActivity.isDestroyed()) {
            return;
        }
        if (AppTabsPlaceholder.is(mActivity.getActivityTab())) {
            // There is no page to return to, so finish back to the client app.
            @FinishReason
            int finishReason =
                    tabId == Tab.INVALID_TAB_ID ? FinishReason.USER_NAVIGATION : FinishReason.OTHER;
            mActivity.getCustomTabActivityNavigationController().finish(finishReason);
        } else if (launchedFromEmbedder && tabId == Tab.INVALID_TAB_ID) {
            if (moveTaskToBackOnCancel) {
                // Reused from another task: return to the client app while keeping this Custom Tab
                // alive in the background.
                mActivity.moveTaskToBack(/* nonRoot= */ true);
            } else {
                // Opened directly from the client app onto an already-open Custom Tab in the same
                // task: finish back to the client app (retaining tabs) instead of revealing the old
                // page underneath or backgrounding the client app's task with moveTaskToBack().
                mActivity
                        .getCustomTabActivityNavigationController()
                        .finish(FinishReason.USER_NAVIGATION);
            }
        }
    }

    private void finishIfPlaceholderWithoutSwitcher() {
        if (!mIsTabSwitcherOpen && AppTabsPlaceholder.is(mActivity.getActivityTab())) {
            // Without the Tab Switcher there is nothing to show.
            mActivity.getCustomTabActivityNavigationController().finish(FinishReason.OTHER);
        }
    }

    private void runWhenTabStateInitialized(Runnable action) {
        if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
        if (mActivity.areTabModelsInitialized()) {
            runWhenSelectorInitialized(mActivity.getTabModelSelector(), action);
            return;
        }
        Callback<TabModelSelector> selectorObserver =
                new Callback<>() {
                    @Override
                    public void onResult(TabModelSelector selector) {
                        mActivity.getTabModelSelectorSupplier().removeObserver(this);
                        if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
                        runWhenSelectorInitialized(selector, action);
                    }
                };
        mActivity.getTabModelSelectorSupplier().addSyncObserverAndPostIfNonNull(selectorObserver);
    }

    private void runWhenSelectorInitialized(TabModelSelector selector, Runnable action) {
        TabModelUtils.runOnTabStateInitialized(
                selector,
                unused -> {
                    if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
                    action.run();
                });
    }
}
