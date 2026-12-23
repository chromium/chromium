// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/**
 * The lifecycle for the save card bottom sheet. Notifies the caller when a tab or layout changes
 * (e.g., going into the "tab overview"), so the bottom sheet can be dismissed. Ignores page
 * navigation.
 */
@NullMarked
/*package*/ class AutofillSaveCardBottomSheetLifecycle
        implements BottomSheetObserver, TabModelObserver, LayoutStateProvider.LayoutStateObserver {
    /** Controller callbacks from the save card bottom sheet. */
    interface ControllerDelegate {
        void onCanceled();

        void onIgnored();
    }

    private final AutofillSheetUiController mUiController;
    private final LayoutStateProvider mLayoutStateProvider;
    private final TabModel mTabModel;
    private final BottomSheetContent mContent;
    private ControllerDelegate mDelegate;
    // Whether `mContent` is the content currently shown by the UI controller. The controller
    // notifies onSheetClosed() for whichever content is closing, which is not necessarily
    // `mContent`: it may still be queued behind the closing sheet.
    private boolean mIsContentShowing;
    private boolean mFinished;

    /**
     * Constructs the lifecycle for the save card bottom sheet.
     *
     * @param uiController The controller to use for showing or hiding the content.
     * @param layoutStateProvider The LayoutStateProvider used to detect when the bottom sheet needs
     *     to be hidden after a change of layout (e.g. to the tab switcher).
     * @param tabModel The TabModel used to detect when the bottom sheet needs to be hidden after a
     *     tab change.
     * @param content The content whose lifecycle is tracked.
     */
    AutofillSaveCardBottomSheetLifecycle(
            AutofillSheetUiController uiController,
            LayoutStateProvider layoutStateProvider,
            TabModel tabModel,
            BottomSheetContent content) {
        mUiController = uiController;
        mLayoutStateProvider = layoutStateProvider;
        mTabModel = tabModel;
        mContent = content;
    }

    /**
     * Begins the lifecycle of the save card bottom sheet. Starts observing tab and layout changes.
     *
     * <p>Must be called before the content is requested to be shown, so that no {@link
     * #onSheetContentChanged} notification for it is missed.
     *
     * @param delegate The controller callbacks for user actions.
     */
    @Initializer
    void begin(ControllerDelegate delegate) {
        mDelegate = delegate;

        mUiController.addObserver(this);
        mLayoutStateProvider.addObserver(this);
        mTabModel.addObserver(this);
    }

    /** Ends the lifecycle of the save card bottom sheet. Stops observing tab and layout changes. */
    void end() {
        mTabModel.removeObserver(this);
        mLayoutStateProvider.removeObserver(this);
        mUiController.removeObserver(this);
    }

    // Overrides BottomSheetObserver onSheetContentChanged method for BottomSheetController.
    @Override
    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
        mIsContentShowing = newContent == mContent;
    }

    // Overrides BottomSheetObserver onSheetClosed method for BottomSheetController.
    @Override
    public void onSheetClosed(@StateChangeReason int reason) {
        // Another sheet closing (e.g. one that `mContent` superseded) is not a decision on this
        // prompt. Treating it as one would report the prompt as ignored, or mark it as finished,
        // before the user ever saw it.
        // TODO(crbug.com/599715604): This misses a sheet that hides itself without animation from
        // its own onSheetClosed(): the controller then shows `mContent` while that close is still
        // being dispatched, so it arrives here after the content change.
        if (!mIsContentShowing) return;
        switch (reason) {
            case StateChangeReason.BACK_PRESS:
            case StateChangeReason.SWIPE:
            case StateChangeReason.TAP_SCRIM:
                finish(mDelegate::onCanceled);
                break;
            case StateChangeReason.INTERACTION_COMPLETE:
                // Expecting AutofillSaveCardBottomSheetCoordinator to set up the appropriate
                // callbacks to native on button presses in this case.
                mFinished = true;
                break;
            default:
                finish(mDelegate::onIgnored);
                break;
        }
    }

    // Implements LayoutStateObserver for LayoutStateProvider.
    @Override
    public void onStartedShowing(int layoutType) {
        if (layoutType != LayoutType.BROWSING) {
            finish(mDelegate::onIgnored);
        }
    }

    // Implements TabModelObserver for TabModel.
    @Override
    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
        if (lastId != tab.getId()) {
            finish(mDelegate::onIgnored);
        }
    }

    void finish(Runnable callback) {
        if (!mFinished) {
            mFinished = true;
            callback.run();
        }
    }
}
