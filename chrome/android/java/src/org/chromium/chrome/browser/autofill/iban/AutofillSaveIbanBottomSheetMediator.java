// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.iban;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.components.autofill.SaveIbanPromptOffer;
import org.chromium.components.autofill.SaveIbanPromptResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/**
 * Mediator class for the autofill IBAN save UI.
 *
 * <p>This component shows a bottom sheet to let the user choose to save a IBAN.
 *
 * <p>This mediator manages the lifecycle of the bottom sheet by observing layout and tab changes.
 * When the layout is no longer on browsing (for example the tab switcher) the bottom sheet is
 * hidden. When the selected tab changes the bottom sheet is hidden.
 *
 * <p>This mediator sends UI events (OnUiCanceled, OnUiAccepted, etc.) to the bridge.
 */
@NullMarked
/*package*/ class AutofillSaveIbanBottomSheetMediator
        implements BottomSheetObserver, TabModelObserver, LayoutStateObserver {
    @VisibleForTesting
    static final String SAVE_IBAN_PROMPT_OFFER_HISTOGRAM = "Autofill.SaveIbanPromptOffer";

    @VisibleForTesting
    static final String SAVE_IBAN_PROMPT_RESULT_FOR_SAVE_WITH_NICKNAME_HISTOGRAM =
            "Autofill.SaveIbanPromptResult";

    static final String SAVE_IBAN_PROMPT_RESULT_HISTOGRAM = "Autofill.SaveIbanPromptResult2";

    private final AutofillSaveIbanBottomSheetCoordinator.NativeDelegate mDelegate;
    private final AutofillSaveIbanBottomSheetContent mBottomSheetContent;
    private final AutofillSheetUiController mAutofillSheetUiController;
    private final LayoutStateProvider mLayoutStateProvider;
    private final TabModel mTabModel;
    private final boolean mIsServerSave;
    // Whether `mBottomSheetContent` is the content currently shown by the UI controller. The
    // controller notifies onSheetClosed() for whichever content is closing, which is not
    // necessarily `mBottomSheetContent`: it may still be queued behind the closing sheet.
    private boolean mIsContentShowing;
    private boolean mFinished;

    /**
     * Creates the mediator.
     *
     * @param delegate The delegate to signal UI flow events (OnUiCanceled, OnUiAccepted, etc.).
     * @param bottomSheetContent The bottom sheet content to be shown.
     * @param uiController The controller to use for showing or hiding the content.
     * @param layoutStateProvider The LayoutStateProvider used to detect when the bottom sheet needs
     *     to be hidden after a change of layout (e.g. to the tab switcher).
     * @param tabModel The TabModel used to detect when the bottom sheet needs to be hidden after a
     *     tab change.
     * @param isServerSave Whether or not the bottom sheet is for a server IBAN save.
     */
    AutofillSaveIbanBottomSheetMediator(
            AutofillSaveIbanBottomSheetCoordinator.NativeDelegate delegate,
            AutofillSaveIbanBottomSheetContent bottomSheetContent,
            AutofillSheetUiController uiController,
            LayoutStateProvider layoutStateProvider,
            TabModel tabModel,
            boolean isServerSave) {
        mDelegate = delegate;
        mBottomSheetContent = bottomSheetContent;
        mAutofillSheetUiController = uiController;
        mLayoutStateProvider = layoutStateProvider;
        mTabModel = tabModel;
        mIsServerSave = isServerSave;

        mAutofillSheetUiController.addObserver(this);
        mLayoutStateProvider.addObserver(this);
        mTabModel.addObserver(this);
    }

    /**
     * Requests to show the bottom sheet content.
     *
     * @return Whether the content is shown. If false, the delegate gets no UI callback: the user
     *     never saw the prompt, so this is not reported as the prompt being ignored.
     */
    boolean requestShowContent() {
        @ShowContentResult
        int showResult =
                mAutofillSheetUiController.requestShowContentWithResult(
                        mBottomSheetContent, /* animate= */ true);
        if (showResult == ShowContentResult.SHOWN) {
            logSaveIbanPromptOffer(SaveIbanPromptOffer.SHOWN, mIsServerSave);
            return true;
        }
        mFinished = true;
        if (showResult == ShowContentResult.QUEUED) {
            // Retract the queued sheet so it does not remain in the controller's queue after
            // native drops the prompt.
            mAutofillSheetUiController.hideContent(
                    mBottomSheetContent, /* animate= */ false, StateChangeReason.NONE);
        }
        removeObservers();
        logSaveIbanPromptResult(SaveIbanPromptResult.UNKNOWN, mIsServerSave);
        return false;
    }

    public void onAccepted(String userProvidedNickname) {
        hide(StateChangeReason.INTERACTION_COMPLETE);
        mDelegate.onUiAccepted(userProvidedNickname);

        RecordHistogram.recordBooleanHistogram(
                SAVE_IBAN_PROMPT_RESULT_FOR_SAVE_WITH_NICKNAME_HISTOGRAM
                        + (mIsServerSave ? ".Upload" : ".Local")
                        + ".SavedWithNickname",
                !userProvidedNickname.isEmpty());
        logSaveIbanPromptResult(SaveIbanPromptResult.ACCEPTED, mIsServerSave);
    }

    public void onCanceled() {
        hide(StateChangeReason.INTERACTION_COMPLETE);
        mDelegate.onUiCanceled();

        logSaveIbanPromptResult(SaveIbanPromptResult.CANCELLED, mIsServerSave);
    }

    public void onIgnored() {
        hide(StateChangeReason.INTERACTION_COMPLETE);
        mDelegate.onUiIgnored();
    }

    void hide(@StateChangeReason int hideReason) {
        mAutofillSheetUiController.hideContent(
                mBottomSheetContent, /* animate= */ true, hideReason);
        removeObservers();
    }

    private void removeObservers() {
        mAutofillSheetUiController.removeObserver(this);
        mLayoutStateProvider.removeObserver(this);
        mTabModel.removeObserver(this);
    }

    // Overrides BottomSheetObserver onSheetContentChanged method for BottomSheetController.
    @Override
    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
        mIsContentShowing = newContent == mBottomSheetContent;
    }

    // Overrides BottomSheetObserver onSheetClosed method for BottomSheetController.
    @Override
    public void onSheetClosed(@StateChangeReason int reason) {
        // Another sheet closing (e.g. one that `mBottomSheetContent` superseded) is not a
        // decision on this prompt. Treating it as one would report the prompt as ignored, or
        // mark it as finished, before the user ever saw it.
        // TODO(crbug.com/599715604): This misses a sheet that hides itself without animation from
        // its own onSheetClosed(): the controller then shows `mBottomSheetContent` while that
        // close is still being dispatched, so it arrives here after the content change.
        if (!mIsContentShowing) return;
        switch (reason) {
            case StateChangeReason.BACK_PRESS:
            case StateChangeReason.SWIPE:
            case StateChangeReason.TAP_SCRIM:
                finish(this::onCanceled);
                break;
            case StateChangeReason.INTERACTION_COMPLETE:
                // Expecting AutofillSaveIbanBottomSheetCoordinator to set up the appropriate
                // callbacks to native on button presses in this case.
                mFinished = true;
                break;
            default:
                finish(this::onIgnored);
                break;
        }
    }

    // TabModelObserver.
    @Override
    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
        // While the bottom sheet scrim covers the omnibox UI, a new tab can be created in other
        // ways such as by opening a link from another app. In this case we want to hide the bottom
        // sheet rather than keeping the bottom sheet open while this tab loads behind the scrim.
        // Going through finish() also reports the prompt as ignored to native: the bottom sheet
        // controller only notifies onSheetClosed() for the content currently being shown, so a
        // sheet that was still queued would otherwise leave native waiting for a decision forever.
        if (lastId != tab.getId()) {
            finish(this::onIgnored);
        }
    }

    // LayoutStateObserver.
    @Override
    public void onStartedShowing(@LayoutType int layoutType) {
        // When the browser layout changes away from browsing to say the tab switcher, then the
        // bottom sheet must be hidden.
        if (layoutType != LayoutType.BROWSING) {
            finish(this::onIgnored);
        }
    }

    void finish(Runnable callback) {
        if (!mFinished) {
            mFinished = true;
            callback.run();
        }
    }

    /**
     * Helper function to log SaveIbanPromptOffer histogram.
     *
     * @param offer The offer bucket to log.
     * @param isServerSave Whether it's a server save.
     */
    private void logSaveIbanPromptOffer(@SaveIbanPromptOffer int offer, boolean isServerSave) {
        RecordHistogram.recordEnumeratedHistogram(
                SAVE_IBAN_PROMPT_OFFER_HISTOGRAM
                        + (isServerSave ? ".Upload" : ".Local")
                        + ".FirstShow",
                offer,
                SaveIbanPromptOffer.MAX_VALUE + 1);
    }

    /**
     * Helper function to log SaveIbanPromptResult histogram.
     *
     * @param result The result bucket to log.
     * @param isServerSave Whether it's a server save.
     */
    private void logSaveIbanPromptResult(@SaveIbanPromptResult int result, boolean isServerSave) {
        RecordHistogram.recordEnumeratedHistogram(
                SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                        + (isServerSave ? ".Upload" : ".Local")
                        + ".FirstShow",
                result,
                SaveIbanPromptResult.MAX_VALUE + 1);
    }
}
