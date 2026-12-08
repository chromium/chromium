// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Coordinator for the Shared Tab Group Notice Bottom Sheet. */
@NullMarked
public class TabGroupShareNoticeBottomSheetCoordinator {

    private @MonotonicNonNull TabGroupShareNoticeBottomSheetView mView;

    interface TabGroupShareNoticeBottomSheetCoordinatorDelegate {
        /**
         * Requests to show the bottom sheet content.
         *
         * @return A {@link ShowContentResult} describing the outcome.
         */
        @ShowContentResult
        int requestShowContent();

        /** Hides the bottom sheet. */
        void hide(@StateChangeReason int hideReason);

        /** To be run on closing the bottom sheet. */
        void onSheetClosed();
    }

    private final BottomSheetController mBottomSheetController;
    private final Context mContext;
    private final Tracker mTracker;

    /**
     * @param bottomSheetController The controller for the bottom sheet.
     * @param context The {@link Context} to attach the bottom sheet to.
     * @param profile The current user profile.
     */
    public TabGroupShareNoticeBottomSheetCoordinator(
            BottomSheetController bottomSheetController, Context context, Profile profile) {
        mBottomSheetController = bottomSheetController;
        mContext = context;
        mTracker = TrackerFactory.getTrackerForProfile(profile);
    }

    /** Initializes the delegate. */
    @VisibleForTesting
    TabGroupShareNoticeBottomSheetCoordinatorDelegate initDelegate() {
        assumeNonNull(mView);
        return new TabGroupShareNoticeBottomSheetCoordinatorDelegate() {
            @Override
            public @ShowContentResult int requestShowContent() {
                @ShowContentResult
                int result =
                        mBottomSheetController.requestShowContentWithResult(
                                mView, /* animate= */ true);
                if (result == ShowContentResult.SHOWN && !shouldDisplayNotice()) {
                    // Roll back immediately if triggering is declined (e.g. tracking-only configs);
                    // BottomSheetController has no dry-run query to avoid brief show side effects.
                    mBottomSheetController.hideContent(
                            mView, /* animate= */ false, StateChangeReason.NONE);
                    return ShowContentResult.FAILED;
                }
                return result;
            }

            @Override
            public void hide(@StateChangeReason int hideReason) {
                mBottomSheetController.hideContent(mView, /* animate= */ true, hideReason);
            }

            @Override
            public void onSheetClosed() {
                mTracker.notifyEvent("tab_group_share_notice_dismissed");
                mTracker.dismissed(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
            }
        };
    }

    /** Requests to show the bottom sheet content. */
    public void requestShowContent() {
        // Skip requesting the notice while another sheet is active: avoids inflating the view
        // unnecessarily and prevents starting a content swap that hideContent() cannot cancel if
        // shouldDisplayNotice() later declines.
        if (mBottomSheetController.getCurrentSheetContent() != null || !wouldDisplayNotice()) {
            return;
        }
        mView = new TabGroupShareNoticeBottomSheetView(mContext);

        TabGroupShareNoticeBottomSheetCoordinatorDelegate delegate = initDelegate();
        TabGroupShareNoticeBottomSheetMediator mediator =
                new TabGroupShareNoticeBottomSheetMediator(mBottomSheetController, delegate);

        PropertyModelChangeProcessor.create(
                mediator.getModel(), mView, TabGroupShareNoticeBottomSheetViewBinder::bind);
        mediator.requestShowContent();
    }

    /** Returns whether the notice would be eligible to display without consuming the trigger. */
    private boolean wouldDisplayNotice() {
        return mTracker.wouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
    }

    /** Triggers the IPH and returns whether the notice should be displayed. */
    private boolean shouldDisplayNotice() {
        return mTracker.shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
    }
}
