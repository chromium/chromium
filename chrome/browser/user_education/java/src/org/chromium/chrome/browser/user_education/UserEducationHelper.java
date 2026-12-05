// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.user_education;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.os.Handler;
import android.os.SystemClock;
import android.view.View;

import org.chromium.base.Callback;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightParams;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.SnoozeAction;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.TriggerDetails;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.user_education.FeaturePromoClosedReason;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Supplier;

/**
 * Class that manages requests to trigger IPH's. Customizes the IPH with text bubbles, view
 * highlights, etc. based on the configuration. Recipes for use: 1. Create an IPH bubble anchored to
 * a view: mUserEducationHelper.requestShowIph(new IphCommandBuilder(myContext.getResources(),
 * FeatureConstants.MY_FEATURE_NAME, R.string.my_feature_iph_text,
 * R.string.my_feature_iph_accessibility_text) .setAnchorView(myAnchorView)
 * .setCircleHighlight(true) .build()); 2. Create an IPH bubble that does custom logic when shown
 * and hidden mUserEducationHelper.requestShowIph(new IphCommandBuilder(myContext.getResources(),
 * FeatureConstants.MY_FEATURE_NAME, R.string.my_feature_iph_text,
 * R.string.my_feature_iph_accessibility_text) .setAnchorView(myAnchorView)
 * .setCircleHighlight(true) .setOnShowCallback( ()-> doCustomShowLogic()) .setOnDismissCallback(()
 * -> doCustomDismissLogic()) .build());
 */
@NullMarked
public class UserEducationHelper {
    // LINT.IfChange(BlueBubbleCooldownFeatures)
    private static final Set<String> BLUE_BUBBLE_COOLDOWN_FEATURES =
            Set.of(
                    FeatureConstants.BOTTOM_TOOLBAR_FEATURE,
                    FeatureConstants.CCT_MINIMIZED_FEATURE,
                    FeatureConstants.READ_LATER_APP_MENU_BOOKMARK_THIS_PAGE_FEATURE,
                    FeatureConstants.SITE_CONTROLS_FEATURE,
                    FeatureConstants.TAB_SWITCHER_BUTTON_FEATURE);
    // LINT.ThenChange(//chrome/browser/feature_engagement/android_blue_bubble_configuration_provider.cc:BlueBubbleCooldownFeatures)

    private final Activity mActivity;
    private final Handler mHandler;

    // Minimum valid request ID per feature; in-flight async requests with smaller IDs were
    // cancelled by cancelPendingIph() before showing.
    private final Map<String, Integer> mMinValidRequestIdByFeature = new HashMap<>();
    private Profile mProfile;
    private @Nullable List<IphCommand> mPendingIphCommands;
    private @Nullable TextBubble mTextBubble;
    private @Nullable Callback<Boolean> mDismissCallback;
    // Monotonically increasing ID assigned to each requestShowIph() call.
    private int mNextRequestId;
    private long mShowStartTimeMs;

    /**
     * Constructs a {@link UserEducationHelper} that is immediately available to process inbound
     * {@link IphCommand}s.
     */
    public UserEducationHelper(Activity activity, Profile profile, Handler handler) {
        assert activity != null : "Trying to show an IPH for a null activity.";
        assert profile != null : "Trying to show an IPH with a null profile";

        mActivity = activity;
        mHandler = handler;

        setProfile(profile);
    }

    /**
     * Constructs a {@link UserEducationHelper} that will wait for a {@link Profile} to become
     * available before processing inbound {@link IphCommand}s.
     *
     * <p>Caveat, this will only observe the first available Profile from the supplier and will keep
     * a reference to the {@link Profile#getOriginalProfile()}.
     */
    public UserEducationHelper(
            Activity activity, Supplier<@Nullable Profile> profileSupplier, Handler handler) {
        mActivity = activity;
        mHandler = handler;

        SupplierUtils.waitForAll(
                () -> setProfile(assertNonNull(profileSupplier.get())), profileSupplier);
    }

    @Initializer
    private void setProfile(Profile profile) {
        assert profile != null;
        mProfile = profile.getOriginalProfile();

        if (mPendingIphCommands != null) {
            for (IphCommand iphCommand : mPendingIphCommands) {
                requestShowIph(iphCommand);
            }
            mPendingIphCommands = null;
        }
    }

    /**
     * Requests display of the in-product help (IPH) data in @param iphCommand.
     *
     * @see IphCommand for a breakdown of this data. Display will only occur if the feature
     *     engagement tracker for the current profile says it should.
     */
    public void requestShowIph(IphCommand iphCommand) {
        if (iphCommand == null) return;

        if (mProfile == null) {
            if (mPendingIphCommands == null) mPendingIphCommands = new ArrayList<>();
            mPendingIphCommands.add(iphCommand);
            return;
        }

        try (TraceEvent te = TraceEvent.scoped("UserEducationHelper::requestShowIph")) {
            final int requestId = mNextRequestId++;
            final boolean wasAttached =
                    iphCommand.anchorView != null && iphCommand.anchorView.isAttachedToWindow();
            final Tracker tracker = TrackerFactory.getTrackerForProfile(mProfile);
            tracker.addOnInitializedCallback(
                    success -> showIph(tracker, iphCommand, requestId, wasAttached));
        }
    }

    private void showIph(
            Tracker tracker, IphCommand iphCommand, int requestId, boolean wasAttached) {
        // Don't show IPH or consume a trigger if:

        // 1) Request was canceled
        String featureName = iphCommand.featureName;
        Integer minValidRequestId =
                featureName != null ? mMinValidRequestIdByFeature.get(featureName) : null;
        View anchorView = iphCommand.anchorView;
        if ((minValidRequestId != null && requestId < minValidRequestId)
                // 2) Activity was destroyed
                || mActivity == null
                || mActivity.isFinishing()
                || mActivity.isDestroyed()
                // 3) Anchor view is missing or an attached anchor view detached
                || anchorView == null
                || (wasAttached && !anchorView.isAttachedToWindow())) {
            iphCommand.onBlockedCallback.run();
            return;
        }

        assert (featureName != null);

        ViewRectProvider viewRectProvider = iphCommand.viewRectProvider;
        RectProvider rectProvider =
                iphCommand.anchorRect != null ? new RectProvider(iphCommand.anchorRect) : null;
        if (viewRectProvider == null && rectProvider == null) {
            viewRectProvider = new ViewRectProvider(anchorView);
        }

        HighlightParams highlightParams = iphCommand.highlightParams;
        mTextBubble = null;
        final boolean shouldTrigger;
        if (BLUE_BUBBLE_COOLDOWN_FEATURES.contains(featureName)) {
            FeatureProperties featureProperties = new FeatureProperties(UiFormat.BLUE_BUBBLE);
            shouldTrigger = tracker.shouldTriggerHelpUi(featureName, featureProperties);
        } else {
            shouldTrigger = tracker.shouldTriggerHelpUi(featureName);
        }
        TriggerDetails triggerDetails =
                new TriggerDetails(shouldTrigger, /* shouldShowSnooze= */ false);

        assert (triggerDetails != null);
        if (!triggerDetails.shouldTriggerIph) {
            iphCommand.onBlockedCallback.run();
            return;
        }

        // iphCommand would have been built lazily, and we would have to fetch the data that is
        // needed from this point on.
        iphCommand.fetchFromResources();

        if (iphCommand.showTextBubble) {
            String contentString = assumeNonNull(iphCommand.contentString);
            String accessibilityString = assumeNonNull(iphCommand.accessibilityText);
            assert !contentString.isEmpty();
            assert !accessibilityString.isEmpty();

            mShowStartTimeMs = SystemClock.uptimeMillis();

            mTextBubble =
                    new TextBubble.Builder(
                                    mActivity,
                                    anchorView,
                                    viewRectProvider != null
                                            ? viewRectProvider
                                            : assumeNonNull(rectProvider),
                                    contentString,
                                    accessibilityString)
                            .setShowArrow(!iphCommand.removeArrow)
                            .build();
            mTextBubble.setPreferredVerticalOrientation(iphCommand.preferredVerticalOrientation);
            mTextBubble.setPreferredHorizontalOrientation(
                    iphCommand.preferredHorizontalOrientation);
            mTextBubble.setHorizontalOverlapAnchor(iphCommand.horizontalOverlapAnchor);
            mTextBubble.setDismissOnTouchInteraction(iphCommand.dismissOnTouch);
            mDismissCallback =
                    (dismissedProgrammatically) -> {
                        long elapsed = SystemClock.uptimeMillis() - mShowStartTimeMs;
                        final int closedReason;
                        if (dismissedProgrammatically) {
                            closedReason = FeaturePromoClosedReason.ABORT_PROMO;
                        } else if (iphCommand.autoDismissTimeout > 0
                                && elapsed >= iphCommand.autoDismissTimeout) {
                            closedReason = FeaturePromoClosedReason.TIMEOUT;
                        } else if (mTextBubble != null && mTextBubble.wasDismissedByInsideTouch()) {
                            closedReason = FeaturePromoClosedReason.DISMISS;
                        } else {
                            closedReason = FeaturePromoClosedReason.CANCEL;
                        }

                        mHandler.postDelayed(
                                () -> {
                                    if (featureName != null) {
                                        RecordHistogram.recordEnumeratedHistogram(
                                                "UserEducation.MessageAction." + featureName,
                                                closedReason,
                                                FeaturePromoClosedReason.MAX_VALUE + 1);

                                        if (iphCommand.enableSnoozeMode) {
                                            final int snoozeAction =
                                                    (closedReason
                                                                    == FeaturePromoClosedReason
                                                                            .DISMISS)
                                                            ? SnoozeAction.DISMISSED
                                                            : SnoozeAction.SNOOZED;
                                            tracker.dismissedWithSnooze(featureName, snoozeAction);
                                        } else {
                                            tracker.dismissed(featureName);
                                        }
                                    }
                                    iphCommand.onDismissCallback.run();
                                    if (highlightParams != null) {
                                        ViewHighlighter.turnOffHighlight(anchorView);
                                    }
                                    mTextBubble = null;
                                },
                                ViewHighlighter.IPH_MIN_DELAY_BETWEEN_TWO_HIGHLIGHTS);
                    };
            mTextBubble.addOnDismissListener(
                    () -> handleDismissal(/* dismissedProgrammatically= */ false));
            mTextBubble.setAutoDismissTimeout(iphCommand.autoDismissTimeout);
            if (iphCommand.dismissOnTouchTimeout != TextBubble.NO_TIMEOUT) {
                TextBubble textBubbleForLambda = mTextBubble;
                mHandler.postDelayed(
                        () -> textBubbleForLambda.setDismissOnTouchInteraction(true),
                        iphCommand.dismissOnTouchTimeout);
            }

            mTextBubble.show();
        }

        if (highlightParams != null) {
            ViewHighlighter.turnOnHighlight(anchorView, highlightParams);
        }

        if (viewRectProvider != null) {
            viewRectProvider.setInsetPx(assumeNonNull(iphCommand.insetRect));
        }

        iphCommand.onShowCallback.run();
    }

    /**
     * Cancels any pending or in-flight {@link #requestShowIph} requests for {@code featureName}
     * without dismissing a showing text bubble or affecting requests for other features.
     */
    public void cancelPendingIph(String featureName) {
        mMinValidRequestIdByFeature.put(featureName, mNextRequestId);
        if (mPendingIphCommands == null) return;
        List<IphCommand> cancelled = new ArrayList<>();
        Iterator<IphCommand> it = mPendingIphCommands.iterator();
        while (it.hasNext()) {
            IphCommand iphCommand = it.next();
            if (featureName.equals(iphCommand.featureName)) {
                cancelled.add(iphCommand);
                it.remove();
            }
        }
        if (mPendingIphCommands.isEmpty()) {
            mPendingIphCommands = null;
        }
        for (IphCommand iphCommand : cancelled) {
            iphCommand.onBlockedCallback.run();
        }
    }

    /** Dismisses the currently showing text bubble, if any. */
    public void dismissTextBubble() {
        if (mTextBubble != null) {
            handleDismissal(/* dismissedProgrammatically= */ true);
            mTextBubble.dismiss();
        }
    }

    private void handleDismissal(boolean dismissedProgrammatically) {
        if (mDismissCallback == null) return;
        Callback<Boolean> callback = mDismissCallback;
        mDismissCallback = null;
        callback.onResult(dismissedProgrammatically);
    }

    public @Nullable TextBubble getTextBubbleForTesting() {
        return mTextBubble;
    }
}
