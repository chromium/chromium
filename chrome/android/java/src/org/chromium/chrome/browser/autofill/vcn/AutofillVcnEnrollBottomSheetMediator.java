// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.vcn;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** The mediator controller for the virtual card number (VCN) enrollment bottom sheet. */
@NullMarked
/*package*/ class AutofillVcnEnrollBottomSheetMediator {
    @VisibleForTesting
    static final String LOADING_SHOWN_HISTOGRAM = "Autofill.VirtualCardEnrollBubble.LoadingShown";

    @VisibleForTesting
    static final String LOADING_RESULT_HISTOGRAM = "Autofill.VirtualCardEnrollBubble.LoadingResult";

    private final AutofillVcnEnrollBottomSheetContent mContent;
    private final AutofillVcnEnrollBottomSheetCoordinator.Delegate mDelegate;
    private final AutofillVcnEnrollBottomSheetLifecycle mLifecycle;
    private final AutofillSheetUiController mUiController;
    private final PropertyModel mModel;
    private @VirtualCardEnrollmentBubbleResult int mLoadingResult;
    private boolean mDidShow;

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // Needs to stay in sync with AutofillVirtualCardEnrollBubbleResult in enums.xml.
    @IntDef({
        VirtualCardEnrollmentBubbleResult.UNKNOWN,
        VirtualCardEnrollmentBubbleResult.ACCEPTED,
        VirtualCardEnrollmentBubbleResult.CLOSED,
        VirtualCardEnrollmentBubbleResult.NOT_INTERACTED,
        VirtualCardEnrollmentBubbleResult.LOST_FOCUS,
        VirtualCardEnrollmentBubbleResult.CANCELLED,
        VirtualCardEnrollmentBubbleResult.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    @interface VirtualCardEnrollmentBubbleResult {
        int UNKNOWN = 0;
        int ACCEPTED = 1;
        int CLOSED = 2;
        int NOT_INTERACTED = 3;
        int LOST_FOCUS = 4;
        int CANCELLED = 5;
        int COUNT = 6;
    }

    /**
     * Constructs the mediator controller for the virtual card enrollment bottom sheet.
     *
     * @param content The bottom sheet content.
     * @param delegate The delegate to signal UI flow events to.
     * @param lifecycle A custom lifecycle that ignores page navigations.
     * @param uiController The controller to use for showing or hiding the content.
     * @param model The property model for the bottom sheet.
     */
    AutofillVcnEnrollBottomSheetMediator(
            AutofillVcnEnrollBottomSheetContent content,
            AutofillVcnEnrollBottomSheetCoordinator.Delegate delegate,
            AutofillVcnEnrollBottomSheetLifecycle lifecycle,
            AutofillSheetUiController uiController,
            PropertyModel model) {
        mContent = content;
        mDelegate = delegate;
        mLifecycle = lifecycle;
        mUiController = uiController;
        mModel = model;
    }

    /**
     * Requests to show the bottom sheet.
     *
     * @return True if shown.
     */
    boolean requestShowContent() {
        if (!mLifecycle.canBegin()) return false;

        @ShowContentResult
        int result = mUiController.requestShowContentWithResult(mContent, /* animate= */ true);
        if (result == ShowContentResult.SHOWN) {
            mDidShow = true;
            mLifecycle.begin(/* onEndOfLifecycle= */ this::hide);
            return true;
        }

        mDidShow = false;
        if (result == ShowContentResult.QUEUED) {
            // Retract the queued sheet because the caller tears down the bridge when not shown
            // immediately, leaving no lifecycle observer if it stayed in the queue.
            mUiController.hideContent(
                    mContent, /* animate= */ false, BottomSheetController.StateChangeReason.NONE);
        }
        return false;
    }

    /** Callback for when the user hits the [accept] button. */
    void onAccept() {
        mDelegate.onAccept();
        mModel.set(AutofillVcnEnrollBottomSheetProperties.SHOW_LOADING_STATE, true);
        mLoadingResult = VirtualCardEnrollmentBubbleResult.ACCEPTED;
        RecordHistogram.recordBooleanHistogram(LOADING_SHOWN_HISTOGRAM, true);
    }

    /** Callback for when the user hits the [cancel] button. */
    void onCancel() {
        mDelegate.onCancel();
        if (mModel.get(AutofillVcnEnrollBottomSheetProperties.SHOW_LOADING_STATE)) {
            mLoadingResult = VirtualCardEnrollmentBubbleResult.CLOSED;
        }
        hide();
    }

    /** Hides the bottom sheet, if present. */
    void hide() {
        if (mLifecycle.hasBegun()) mLifecycle.end();
        if (mDidShow) {
            mUiController.hideContent(
                    mContent,
                    /* animate= */ true,
                    BottomSheetController.StateChangeReason.INTERACTION_COMPLETE);
        }
        if (mModel.get(AutofillVcnEnrollBottomSheetProperties.SHOW_LOADING_STATE)) {
            // Reset loading state to false to prevent a race condition from recording the metric
            // twice.
            mModel.set(AutofillVcnEnrollBottomSheetProperties.SHOW_LOADING_STATE, false);
            RecordHistogram.recordEnumeratedHistogram(
                    LOADING_RESULT_HISTOGRAM,
                    mLoadingResult,
                    VirtualCardEnrollmentBubbleResult.COUNT);
        }
    }
}
