// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import android.content.Context;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.CancelableRunnable;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.NavigationHandle;

/** Manages the lifespan of the {@link ReaderModeBottomSheetCoordinator}. */
@NullMarked
public class ReaderModeBottomSheetManager implements Destroyable {
    // Delay before the bottom sheet automatically peeks on initial load.
    private static int sBottomSheetPeekDelay = 1500;

    static void setBottomSheetPeekDelayForTesting(int delayMs) {
        int oldValue = sBottomSheetPeekDelay;
        sBottomSheetPeekDelay = delayMs;
        ResettersForTesting.register(() -> sBottomSheetPeekDelay = oldValue);
    }

    private final TabObserver mTabObserver =
            new TabObserver() {
                @Override
                public void onDidFinishNavigationInPrimaryMainFrame(
                        Tab tab, NavigationHandle navigationHandle) {
                    if (navigationHandle.hasCommitted()
                            && navigationHandle.isInPrimaryMainFrame()) {
                        handleNewTabOrUrl();
                    }
                }

                @Override
                public void onClosingStateChanged(Tab tab, boolean closing) {
                    if (closing && tab == mActiveTab) {
                        hide();
                    }
                }
            };

    private final BrowserControlsStateProvider.Observer mBrowserControlsObserver =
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
                    handleBrowserControlsOffsetChange(
                            mBrowserControlsVisibilityManager.getBrowserControlHiddenRatio());
                }
            };

    private final CallbackController mCallbackController = new CallbackController();
    private final Context mContext;
    private final BottomSheetController mBottomSheetController;
    private final NullableObservableSupplier<Tab> mTabSupplier;
    private final BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    private final ThemeColorProvider mThemeColorProvider;
    private final Callback<@Nullable Tab> mActivityTabTabObserver = this::onActivityTabChanged;

    private @Nullable ReaderModeBottomSheetCoordinator mCoordinator;
    private @Nullable Tab mActiveTab;
    // Active task for the delayed bottom sheet peek.
    private @Nullable CancelableRunnable mDelayBottomSheetPeekTask;

    /**
     * @param context The {@link Context} for the manager.
     * @param bottomSheetController The {@link BottomSheetController} for the manager.
     * @param tabSupplier The {@link NullableObservableSupplier} for the active tab.
     * @param browserControlsVisibilityManager The {@link BrowserControlsVisibilityManager} for the
     *     manager.
     * @param themeColorProvider The {@link ThemeColorProvider} for the manager.
     */
    public ReaderModeBottomSheetManager(
            Context context,
            BottomSheetController bottomSheetController,
            NullableObservableSupplier<Tab> tabSupplier,
            BrowserControlsVisibilityManager browserControlsVisibilityManager,
            ThemeColorProvider themeColorProvider) {
        mContext = context;
        mBottomSheetController = bottomSheetController;
        mTabSupplier = tabSupplier;
        mBrowserControlsVisibilityManager = browserControlsVisibilityManager;
        mBrowserControlsVisibilityManager.addObserver(mBrowserControlsObserver);
        mThemeColorProvider = themeColorProvider;
        mTabSupplier.addSyncObserverAndPostIfNonNull(mActivityTabTabObserver);
        mActivityTabTabObserver.onResult(mTabSupplier.get());
    }

    // Destroyable implementation.

    @Override
    public void destroy() {
        mCallbackController.destroy();
        mBrowserControlsVisibilityManager.removeObserver(mBrowserControlsObserver);
        mTabSupplier.removeObserver(mActivityTabTabObserver);
        removeTabObservers();
        mActiveTab = null;
        cancelDelayedBottomSheetPeekTask();
        destroyCoordinator();
    }

    private void onActivityTabChanged(@Nullable Tab tab) {
        // Remove the tab observers for the previous tab before continuing.
        removeTabObservers();
        mActiveTab = tab;

        if (mCoordinator != null
                && (mActiveTab == null || mActiveTab.getProfile() != mCoordinator.getProfile())) {
            destroyCoordinator();
        }

        if (mActiveTab != null) {
            addTabObservers();
            handleNewTabOrUrl();
        } else {
            hide();
        }
    }

    private void addTabObservers() {
        if (mActiveTab != null) {
            mActiveTab.addObserver(mTabObserver);
        }
    }

    private void removeTabObservers() {
        if (mActiveTab != null) {
            mActiveTab.removeObserver(mTabObserver);
        }
    }

    private void handleBrowserControlsOffsetChange(float browserControlHiddenRatio) {
        Tab activeTab = mActiveTab;
        if (!shouldShowBottomSheet(activeTab)) return;

        // If the browser controls are fully shown, then show the bottom sheet.
        // Set a static threshold for the browser controls to be considered hidden enough to hide
        // the bottom sheet. This is to prevent jumpy behavior when the user scrolls up and down
        // slightly.
        if (browserControlHiddenRatio == 0) {
            cancelDelayedBottomSheetPeekTask();
            assert activeTab != null;
            show(activeTab, /* isShowOnScroll= */ true);
        } else if (browserControlHiddenRatio >= 0.5f) {
            hide();
        }
    }

    private void handleNewTabOrUrl() {
        cancelDelayedBottomSheetPeekTask();
        Tab activeTab = mActiveTab;
        if (shouldShowBottomSheet(activeTab)) {
            if (!ChromeFeatureList.sReaderModeDelayBottomSheetPeek.isEnabled()
                    || sBottomSheetPeekDelay == 0) {
                assert activeTab != null;
                show(activeTab, /* isShowOnScroll= */ false);
                return;
            }
            mDelayBottomSheetPeekTask =
                    new CancelableRunnable(
                            () -> {
                                Tab tab = mActiveTab;
                                if (shouldShowBottomSheet(tab)) {
                                    assert tab != null;
                                    show(tab, /* isShowOnScroll= */ false);
                                }
                                mDelayBottomSheetPeekTask = null;
                            });
            PostTask.postDelayedTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(mDelayBottomSheetPeekTask),
                    sBottomSheetPeekDelay);
        } else {
            hide();
        }
    }

    private boolean shouldShowBottomSheet(@Nullable Tab tab) {
        return tab != null
                && tab.getWebContents() != null
                && WebDistillerUrlUtils.isDistilledPage(tab.getUrl());
    }

    // Aborts the pending delayed peek by setting the task to null.
    private void cancelDelayedBottomSheetPeekTask() {
        if (mDelayBottomSheetPeekTask != null) {
            mDelayBottomSheetPeekTask.cancel();
            mDelayBottomSheetPeekTask = null;
        }
    }

    // Creates and shows the reader mode bottom sheet.
    private void show(Tab tab, boolean isShowOnScroll) {
        if (isShowOnScroll) {
            BottomSheetContent currentContent = mBottomSheetController.getCurrentSheetContent();
            if (currentContent != null
                    && currentContent.getPriority()
                            == BottomSheetContent.ContentPriority.COBROWSE) {
                return;
            }
        }
        if (mCoordinator != null && mCoordinator.getProfile() != tab.getProfile()) {
            destroyCoordinator();
        }
        if (mCoordinator == null) {
            mCoordinator =
                    new ReaderModeBottomSheetCoordinator(
                            mContext,
                            tab.getProfile(),
                            mBottomSheetController,
                            mThemeColorProvider);
        }
        mCoordinator.show(tab);
    }

    // Hides the reader mode bottom sheet.
    private void hide() {
        cancelDelayedBottomSheetPeekTask();
        if (mCoordinator != null) {
            mCoordinator.hide();
        }
    }

    // Hides and destroys the reader mode bottom sheet coordinator.
    private void destroyCoordinator() {
        if (mCoordinator != null) {
            mCoordinator.hide();
            mCoordinator.destroy();
            mCoordinator = null;
        }
    }

    public ThemeColorProvider getThemeColorProviderForTesting() {
        return mThemeColorProvider;
    }
}
