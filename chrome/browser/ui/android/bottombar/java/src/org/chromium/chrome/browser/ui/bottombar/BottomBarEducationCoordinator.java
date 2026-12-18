// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.bottombar;

import android.annotation.SuppressLint;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewTreeObserver;

import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.CallbackUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap.ProfileSelection;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.EducationOnboardingEvent;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.EducationOnboardingType;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.IphEvent;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.IphFeature;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightParams;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.components.browser_ui.widget.textbubble.ArrowBubbleDrawable;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.TokenHolder;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/**
 * Coordinates the Bottom Bar Education IPH flow.
 *
 * <p>This flow relies on a scrim-below-bottom-controls z-order trick. When the bottom controls are
 * positioned at the bottom, we use the `control_container` (which contains the bottom omnibox) as
 * the scrim anchor view. By setting `SHOW_IN_FRONT_OF_ANCHOR_VIEW = false`, the scrim is inserted
 * before the `control_container` in the view hierarchy, leaving both the `control_container` and
 * the subsequently-drawn `bottom_app_bar_container` (containing the bottom bar) undimmed above the
 * scrim.
 *
 * <p>When the controls are positioned at the top, the `control_container` is at the top of the
 * screen. In this case, we use the `bottom_app_bar_container` directly as the anchor view, so only
 * the bottom bar remains above the scrim.
 */
@NullMarked
public class BottomBarEducationCoordinator
        implements BrowserControlsStateProvider.Observer, ComponentCallbacks {

    private static final int NO_TOOLTIP_STEP = -1;
    private static final TooltipStep[] TOUR_TOOLTIP_STEPS = {
        new TooltipStep(
                ActionId.GLIC,
                R.string.bottom_bar_education_tooltip_gemini,
                EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN),
        new TooltipStep(
                ActionId.NEW_TAB,
                R.string.bottom_bar_education_tooltip_new_tab,
                /* shownEvent= */ null),
        new TooltipStep(
                ActionId.TAB_SWITCHER,
                R.string.bottom_bar_education_tooltip_tab_switcher,
                /* shownEvent= */ null),
    };
    private static final TooltipStep[] STANDALONE_GLIC_TOOLTIP_STEPS = {
        new TooltipStep(
                ActionId.GLIC,
                R.string.bottom_bar_education_tooltip_gemini_standalone,
                /* shownEvent= */ null),
    };
    private static final int TOOLTIP_AUTO_DISMISS_TIMEOUT_MS = (int) TimeUnit.SECONDS.toMillis(5);
    private static final ProfileKeyedMap<Boolean> sEducationShownThisSession =
            new ProfileKeyedMap<>(
                    ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private static boolean sSkipTooltipShowCheckForTesting;

    private final Context mContext;
    private final ScrimManager mScrimManager;
    private final BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    private final @Nullable View mControlContainer;
    private final @Nullable View mBottomAppBarContainer;
    private final BottomBarView mBottomBarView;
    private final NullableObservableSupplier<Profile> mProfileSupplier;
    private final Callback<@Nullable Profile> mProfileObserver =
            profile -> mCurrentProfile = profile;
    private final Supplier<@Nullable Tab> mTabSupplier;
    private final PendingTrackerInit mPendingBubbleInit = new PendingTrackerInit();
    private final PendingTrackerInit mPendingGlicTooltipInit = new PendingTrackerInit();

    private @Nullable Profile mCurrentProfile;
    private @Nullable AnchoredPopupWindow mPopupWindow;
    private @Nullable RectProvider mBubbleRectProvider;
    private View.@Nullable OnTouchListener mTouchInterceptor;
    private boolean mPendingOutsideTap;
    private @Nullable PropertyModel mScrimModel;
    private int mBrowserControlsToken = TokenHolder.INVALID_TOKEN;
    private ViewTreeObserver.@Nullable OnGlobalLayoutListener mGlobalLayoutListener;
    private @Nullable Profile mActiveProfile;
    private @Nullable Tracker mActiveTracker;
    private @Nullable String mActiveFeature;
    private @State int mState = State.IDLE;
    private int mLastOrientation = Configuration.ORIENTATION_UNDEFINED;
    private @Nullable TextBubble mCurrentTooltip;
    private @Nullable View mCurrentHighlightView;
    private TooltipStep[] mActiveTooltipSteps = TOUR_TOOLTIP_STEPS;
    private int mTooltipStep;
    private @Nullable @EducationOnboardingType String mActiveBubbleOnboardingType;
    private int mLastShownTooltipStep = NO_TOOLTIP_STEP;

    @IntDef({State.IDLE, State.SHOWING_BUBBLE, State.SHOWING_TOOLTIPS, State.DONE})
    @Retention(RetentionPolicy.SOURCE)
    @interface State {
        int IDLE = 0;
        int SHOWING_BUBBLE = 1;
        int SHOWING_TOOLTIPS = 2;
        int DONE = 3;
    }

    private static final class TooltipStep {
        final @ActionId int mActionId;
        final @StringRes int mStringId;
        final @Nullable String mShownEvent;

        TooltipStep(@ActionId int actionId, @StringRes int stringId, @Nullable String shownEvent) {
            mActionId = actionId;
            mStringId = stringId;
            mShownEvent = shownEvent;
        }
    }

    /** Tracks at most one cancelable {@link Tracker#addOnInitializedCallback} request. */
    private static final class PendingTrackerInit {
        private @Nullable CallbackController mController;
        private @Nullable Profile mProfile;

        void runWhenInitialized(Tracker tracker, Profile profile, Runnable onInitialized) {
            if (tracker.isInitialized()) {
                cancel();
                onInitialized.run();
                return;
            }
            waitFor(tracker, profile, onInitialized);
        }

        void waitFor(Tracker tracker, Profile profile, Runnable onInitialized) {
            if (mProfile == profile) return;
            cancel();
            mProfile = profile;
            CallbackController controller = new CallbackController();
            mController = controller;
            tracker.addOnInitializedCallback(
                    controller.makeCancelable(
                            success -> {
                                cancel();
                                if (success && !profile.shutdownStarted()) {
                                    onInitialized.run();
                                }
                            }));
        }

        void cancel() {
            mProfile = null;
            if (mController != null) {
                mController.destroy();
                mController = null;
            }
        }
    }

    /**
     * Constructs the BottomBarEducationCoordinator.
     *
     * @param scrimManager The {@link ScrimManager} used to show the dark scrim.
     * @param browserControlsVisibilityManager The manager for browser controls.
     * @param controlContainer The top control container view.
     * @param bottomAppBarContainer The bottom app bar container view.
     * @param bottomBarView The bottom bar view itself.
     * @param profileSupplier Supplier for the current Profile.
     * @param tabSupplier Supplier for the current Tab.
     */
    public BottomBarEducationCoordinator(
            ScrimManager scrimManager,
            BrowserControlsVisibilityManager browserControlsVisibilityManager,
            @Nullable View controlContainer,
            @Nullable View bottomAppBarContainer,
            BottomBarView bottomBarView,
            NullableObservableSupplier<Profile> profileSupplier,
            Supplier<@Nullable Tab> tabSupplier) {
        mContext = bottomBarView.getContext();
        mScrimManager = scrimManager;
        mBrowserControlsVisibilityManager = browserControlsVisibilityManager;
        mControlContainer = controlContainer;
        mBottomAppBarContainer = bottomAppBarContainer;
        mBottomBarView = bottomBarView;
        mProfileSupplier = profileSupplier;
        mCurrentProfile = mProfileSupplier.addSyncObserver(mProfileObserver);
        mTabSupplier = tabSupplier;
    }

    /**
     * Destroys the coordinator, removing any active layout listeners and dismissing any shown UI.
     */
    public void destroy() {
        mProfileSupplier.removeObserver(mProfileObserver);
        mCurrentProfile = null;
        mPendingBubbleInit.cancel();
        mPendingGlicTooltipInit.cancel();
        removeLayoutListeners();
        dismiss();
        mState = State.DONE;
    }

    /**
     * Called when the bottom bar is hidden, e.g. for the tab switcher or while the omnibox is
     * focused. Dismisses the bubble, cancels pending layout or tracker callbacks, and keeps a
     * running tooltip tour paused so that it resumes once the bar is visible again.
     */
    public void onBottomBarHidden() {
        if (mState == State.SHOWING_TOOLTIPS) return;
        mPendingBubbleInit.cancel();
        mPendingGlicTooltipInit.cancel();
        removeLayoutListeners();
        dismiss();
    }

    /**
     * Returns whether Feature Engagement would trigger the tooltip tour. It becomes eligible once
     * the user accepts the opt-in dialog.
     */
    boolean wouldShowTooltips(@Nullable Profile profile) {
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(profile);
        if (originalProfile == null) return false;
        Tracker tracker = TrackerFactory.getTrackerForProfile(originalProfile);
        return tracker != null
                && tracker.isInitialized()
                && tracker.wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS);
    }

    /**
     * Returns whether the education IPH would be shown if requested.
     *
     * <p>Once the Tracker is initialized, this resolves a pending pin first. That can turn
     * education off for this run, so a user whose default is about to change does not claim the
     * startup promo slot. {@link #maybeShow()} does not repeat the check: it only runs after this
     * returned true, or for the opt-in tooltips.
     *
     * @param profile The current Profile.
     */
    public boolean wouldShow(Profile profile) {
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(profile);
        if (originalProfile == null) return false;
        if (!BottomBarConfigUtils.isEducationEnabled(originalProfile)) return false;
        Tracker tracker = TrackerFactory.getTrackerForProfile(originalProfile);
        if (!tracker.isInitialized()) return false;
        if (tracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS)) {
            return true;
        }
        // Resolve a pending pin first. A release that would flip the bar turns education off for
        // this run.
        // TODO(crbug.com/582747594): Remove once AndroidBottomBar is enabled by default.
        BottomBarEducationUtils.maybeBackfillEducationSeen(originalProfile);
        if (!BottomBarConfigUtils.isEducationEnabled(originalProfile)) return false;
        return tracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    /** Attempts to show the education bubble if the conditions are met. */
    public void maybeShow() {
        if (mState != State.IDLE) return;
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(mCurrentProfile);
        if (originalProfile == null) return;
        if (!BottomBarConfigUtils.isEducationEnabled(originalProfile)) return;

        if (!mBottomBarView.isLaidOut() || !mBottomBarView.isShown()) {
            waitForLayout(this::maybeShow);
            return;
        }

        Tracker tracker = TrackerFactory.getTrackerForProfile(originalProfile);
        if (!tracker.isInitialized()) {
            mPendingBubbleInit.waitFor(
                    tracker,
                    originalProfile,
                    () -> {
                        if (mState == State.IDLE) {
                            maybeShow();
                        }
                    });
            return;
        }

        mPendingBubbleInit.cancel();
        if (maybeShowTooltipsAfterOptIn(originalProfile, tracker)) return;

        View controlContainer = mControlContainer;
        View anchorView =
                selectScrimAnchor(
                        mBrowserControlsVisibilityManager.getControlsPosition(),
                        controlContainer,
                        mBottomAppBarContainer);
        if (anchorView == null) return;

        if (!tracker.shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION)) {
            return;
        }

        // Record session state and the kept default as soon as Feature Engagement triggers, since
        // Feature Engagement already counts the education as shown at this point.
        BottomBarConfigUtils.recordEducationShown(originalProfile);
        activate(
                originalProfile,
                State.SHOWING_BUBBLE,
                tracker,
                FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        showScrim(anchorView);
        showBubble();
    }

    /**
     * Attempts to show a standalone tooltip pointing at the Gemini button when it appears after the
     * user has already seen bottom bar onboarding without Gemini.
     */
    public void maybeShowGlicTooltip() {
        if (mState != State.IDLE) return;
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(mCurrentProfile);
        if (originalProfile == null) return;
        if (getEligibleGlicAnchor(originalProfile) == null) return;

        Tracker tracker = TrackerFactory.getTrackerForProfile(originalProfile);
        mPendingGlicTooltipInit.runWhenInitialized(
                tracker,
                originalProfile,
                () -> maybeShowGlicTooltipWithTracker(originalProfile, tracker));
    }

    private void maybeShowGlicTooltipWithTracker(Profile originalProfile, Tracker tracker) {
        if (originalProfile.shutdownStarted()) return;
        if (BottomBarEducationUtils.getAliveOriginalProfile(mCurrentProfile) != originalProfile) {
            return;
        }
        View glicAnchor = getEligibleGlicAnchor(originalProfile);
        if (glicAnchor == null) return;

        // Skip while the opt-in tooltip tour is still eligible so it runs before this tooltip.
        if (tracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS)) {
            return;
        }

        FeatureProperties featureProperties = new FeatureProperties(UiFormat.BLUE_BUBBLE);
        if (!tracker.wouldTriggerHelpUi(
                FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE, featureProperties)) {
            return;
        }

        if (!mBottomBarView.isLaidOut()
                || !mBottomBarView.isShown()
                || !glicAnchor.isLaidOut()
                || glicAnchor.getWidth() <= 0) {
            waitForLayout(() -> maybeShowGlicTooltipWithTracker(originalProfile, tracker));
            return;
        }

        if (!tracker.shouldTriggerHelpUi(
                FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE, featureProperties)) {
            return;
        }

        activate(
                originalProfile,
                State.SHOWING_TOOLTIPS,
                tracker,
                FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE);
        startTooltips(STANDALONE_GLIC_TOOLTIP_STEPS);
    }

    private @Nullable View getEligibleGlicAnchor(Profile originalProfile) {
        if (mState != State.IDLE) return null;
        if (!BottomBarConfigUtils.isEducationEnabled(originalProfile)) return null;
        Tab currentTab = mTabSupplier.get();
        if (currentTab == null || currentTab.isOffTheRecord()) return null;
        BottomBarButtonContainer glicContainer =
                mBottomBarView.getContainerForAction(ActionId.GLIC);
        if (glicContainer == null
                || glicContainer.getVisibility() != View.VISIBLE
                || !glicContainer.hasTargetView()) {
            return null;
        }
        View glicAnchor = glicContainer.getTargetView();
        return glicAnchor.getVisibility() == View.VISIBLE ? glicAnchor : null;
    }

    /**
     * Starts the flow in {@code state} for {@code feature}: records session state, registers
     * observers, and keeps the browser controls shown until {@link #dismiss()}.
     */
    private void activate(
            Profile originalProfile, @State int state, Tracker tracker, String feature) {
        setEducationShownThisSession(originalProfile);
        mActiveProfile = originalProfile;
        mActiveTracker = tracker;
        mActiveFeature = feature;
        mState = state;
        // Record the orientation the flow is first shown in; only later changes re-show it.
        mLastOrientation = mContext.getResources().getConfiguration().orientation;
        mContext.registerComponentCallbacks(this);
        mBrowserControlsVisibilityManager.addObserver(this);
        mBrowserControlsToken =
                mBrowserControlsVisibilityManager
                        .getBrowserVisibilityDelegate()
                        .showControlsPersistent();
    }

    /** Dismisses the education bubble and hides the scrim. */
    public void dismiss() {
        if (mState != State.SHOWING_BUBBLE && mState != State.SHOWING_TOOLTIPS) return;
        mState = State.DONE;
        unregisterObservers();
        removeLayoutListeners();

        dismissBubblePopup();
        if (mActiveBubbleOnboardingType != null) {
            BottomBarMetrics.recordEducationOnboardingEvent(
                    mActiveBubbleOnboardingType, EducationOnboardingEvent.DISMISSED_OTHER);
            mActiveBubbleOnboardingType = null;
        }

        if (mLastShownTooltipStep == mTooltipStep && mTooltipStep < mActiveTooltipSteps.length) {
            BottomBarMetrics.recordIphEvent(
                    IphEvent.DISMISSED,
                    getTooltipTypeForAction(mActiveTooltipSteps[mTooltipStep].mActionId));
        }
        mLastShownTooltipStep = NO_TOOLTIP_STEP;

        if (mCurrentTooltip != null) {
            TextBubble tooltip = mCurrentTooltip;
            mCurrentTooltip = null;
            tooltip.dismiss();
        }
        if (mCurrentHighlightView != null) {
            ViewHighlighter.turnOffHighlight(mCurrentHighlightView);
            mCurrentHighlightView = null;
        }

        Tracker activeTracker = getActiveTrackerIfAlive();
        if (activeTracker != null && mActiveFeature != null) {
            activeTracker.dismissed(mActiveFeature);
        }
        mActiveProfile = null;
        mActiveTracker = null;
        mActiveFeature = null;

        hideScrim();
        if (mBrowserControlsToken != TokenHolder.INVALID_TOKEN) {
            mBrowserControlsVisibilityManager
                    .getBrowserVisibilityDelegate()
                    .releasePersistentShowingToken(mBrowserControlsToken);
            mBrowserControlsToken = TokenHolder.INVALID_TOKEN;
        }
    }

    private void dismissBubblePopup() {
        AnchoredPopupWindow popupWindow = mPopupWindow;
        mPopupWindow = null;
        RectProvider rectProvider = mBubbleRectProvider;
        mBubbleRectProvider = null;
        mPendingOutsideTap = false;
        if (rectProvider != null) rectProvider.stopObserving();
        if (popupWindow != null) popupWindow.dismiss();
    }

    static boolean shouldUseGeminiVariant(boolean geminiFocusedParam, @Nullable View glicButton) {
        return geminiFocusedParam
                && glicButton != null
                && glicButton.isShown()
                && glicButton.getWidth() > 0;
    }

    /**
     * Returns the window y-coordinate that the education bubble should sit above. With the omnibox
     * at the bottom, the toolbar in {@code controlContainer} is stacked directly above the bottom
     * bar and is also kept above the scrim, so the bubble has to clear it as well.
     */
    static int computeBubbleAnchorTop(
            @ControlsPosition int controlsPosition,
            View bottomBarView,
            @Nullable View controlContainer) {
        int[] location = new int[2];
        bottomBarView.getLocationInWindow(location);
        int top = location[1];
        if (controlsPosition == ControlsPosition.BOTTOM && controlContainer != null) {
            controlContainer.getLocationInWindow(location);
            top = Math.min(top, location[1]);
        }
        return top;
    }

    static int computeArrowOffset(
            int anchorCenterX, int popupX, int popupWidth, int leftSpacing, int rightSpacing) {
        int offset = anchorCenterX - popupX;
        offset = Math.max(leftSpacing, offset);
        offset = Math.min(popupWidth - rightSpacing, offset);
        return offset;
    }

    static @Nullable View selectAnchorTarget(
            boolean geminiFocused, @Nullable View glicButton, @Nullable View bottomBarView) {
        if (geminiFocused && glicButton != null) {
            return glicButton;
        }
        return bottomBarView;
    }

    private static @Nullable View selectScrimAnchor(
            @ControlsPosition int controlsPosition,
            @Nullable View controlContainer,
            @Nullable View bottomAppBarContainer) {
        return controlsPosition == ControlsPosition.BOTTOM
                ? controlContainer
                : bottomAppBarContainer;
    }

    private void showScrim(View anchorView) {
        mScrimModel =
                new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                        .with(ScrimProperties.ANCHOR_VIEW, anchorView)
                        .with(ScrimProperties.SHOW_IN_FRONT_OF_ANCHOR_VIEW, false)
                        .with(ScrimProperties.AFFECTS_STATUS_BAR, true)
                        .with(ScrimProperties.AFFECTS_NAVIGATION_BAR, false)
                        .with(
                                ScrimProperties.BACKGROUND_COLOR,
                                mContext.getColor(R.color.default_scrim_color))
                        .with(
                                ScrimProperties.BOTTOM_MARGIN,
                                mBrowserControlsVisibilityManager.getBottomControlsHeight())
                        .with(ScrimProperties.CLICK_DELEGATE, CallbackUtils.emptyRunnable())
                        .build();

        mScrimManager.showScrim(mScrimModel);
    }

    // ClickableViewAccessibility is suppressed because setTouchInterceptor only consumes touches
    // outside the popup bounds to keep the bubble modal without triggering a click action.
    @SuppressLint("ClickableViewAccessibility")
    private void showBubble() {
        if (mActiveProfile != null && mActiveProfile.shutdownStarted()) {
            dismiss();
            return;
        }
        boolean glicFocusedParam =
                mActiveProfile != null
                        && BottomBarEducationUtils.shouldUseGlicVariant(mActiveProfile);
        View glicButton = mBottomBarView.getContainerForAction(ActionId.GLIC);
        boolean geminiFocused = shouldUseGeminiVariant(glicFocusedParam, glicButton);

        Runnable openSettingsAndDismiss =
                () -> {
                    String onboardingType = mActiveBubbleOnboardingType;
                    mActiveBubbleOnboardingType = null;
                    if (onboardingType != null) {
                        BottomBarMetrics.recordEducationOnboardingEvent(
                                onboardingType, EducationOnboardingEvent.SETTINGS_CLICKED);
                    }
                    SettingsNavigationFactory.createSettingsNavigation()
                            .startSettings(
                                    mContext, SettingsNavigation.SettingsFragment.APPEARANCE);
                    dismiss();
                };

        Runnable dismissAndTurnOffBottomBar =
                () -> {
                    String onboardingType = mActiveBubbleOnboardingType;
                    mActiveBubbleOnboardingType = null;
                    if (onboardingType != null) {
                        BottomBarMetrics.recordEducationOnboardingEvent(
                                onboardingType, EducationOnboardingEvent.DECLINED);
                    }
                    // Dismiss before writing the pref: pref listeners are notified synchronously,
                    // and ChromeTabbedActivity recreates itself without the bottom bar in response.
                    Profile activeProfile = mActiveProfile;
                    dismiss();
                    if (activeProfile != null && !activeProfile.shutdownStarted()) {
                        BottomBarConfigUtils.setBottomBarUserEnabled(
                                activeProfile, /* enabled= */ false);
                    }
                };

        Runnable onPositiveClicked =
                () -> {
                    String onboardingType = mActiveBubbleOnboardingType;
                    mActiveBubbleOnboardingType = null;
                    if (onboardingType != null) {
                        BottomBarMetrics.recordEducationOnboardingEvent(
                                onboardingType, EducationOnboardingEvent.ACCEPTED);
                    }
                    Tracker activeTracker = getActiveTrackerIfAlive();
                    if (activeTracker != null) {
                        activeTracker.notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_USED);
                    }
                    mState = State.SHOWING_TOOLTIPS;
                    hideScrim();
                    dismissBubblePopup();
                    startTooltips(TOUR_TOOLTIP_STEPS);
                };

        View bubbleView =
                BottomBarEducationUtils.createContentView(
                        mContext,
                        BottomBarEducationUtils.createBubbleContentModel(
                                mContext,
                                geminiFocused,
                                /* onSettingsClicked= */ openSettingsAndDismiss,
                                /* onPositiveClicked= */ onPositiveClicked,
                                /* onNegativeClicked= */ dismissAndTurnOffBottomBar));

        // Determine the horizontal anchor target. For the default variant, the bubble and its
        // arrow point to the center of the bottom bar. For the Gemini-focused variant, they
        // point to the Gemini (GLIC) button.
        View arrowTarget = selectAnchorTarget(geminiFocused, glicButton, mBottomBarView);
        RectProvider rectProvider = createBubbleRectProvider(bubbleView, arrowTarget);

        ArrowBubbleDrawable arrow = new ArrowBubbleDrawable(mContext, /* isRoundBubble= */ false);
        arrow.setShowArrow(true);
        arrow.setCornerRadiusPx(ViewUtils.dpToPx(mContext, 16));
        arrow.setBubbleColor(SemanticColorUtils.getMenuBgColor(mContext));

        View rootView = mBottomBarView.getRootView();
        mTouchInterceptor =
                (v, event) -> {
                    int action = event.getActionMasked();
                    if (action == MotionEvent.ACTION_DOWN) {
                        float x = event.getX();
                        float y = event.getY();
                        mPendingOutsideTap =
                                x < 0 || y < 0 || x >= v.getWidth() || y >= v.getHeight();
                        // Wait for finger up: a system back swipe also starts with a DOWN here,
                        // but it ends in CANCEL.
                        return mPendingOutsideTap;
                    }
                    if (!mPendingOutsideTap) return false;
                    if (action == MotionEvent.ACTION_UP) {
                        mPendingOutsideTap = false;
                        int[] location = new int[2];
                        mBottomBarView.getLocationOnScreen(location);
                        Rect barRect =
                                new Rect(
                                        location[0],
                                        location[1],
                                        location[0] + mBottomBarView.getWidth(),
                                        location[1] + mBottomBarView.getHeight());
                        boolean tappedBottomBar =
                                barRect.contains((int) event.getRawX(), (int) event.getRawY());
                        String onboardingType = mActiveBubbleOnboardingType;
                        mActiveBubbleOnboardingType = null;
                        if (onboardingType != null) {
                            BottomBarMetrics.recordEducationOnboardingEvent(
                                    onboardingType,
                                    tappedBottomBar
                                            ? EducationOnboardingEvent.TAPPED_BOTTOM_BAR
                                            : EducationOnboardingEvent.TAPPED_SCRIM);
                        }
                        dismiss();
                    } else if (action == MotionEvent.ACTION_CANCEL) {
                        mPendingOutsideTap = false;
                    }
                    return true;
                };

        mBubbleRectProvider = rectProvider;
        mPopupWindow =
                new AnchoredPopupWindow.Builder(
                                mContext, rootView, arrow, () -> bubbleView, rectProvider)
                        .setPreferredHorizontalOrientation(
                                AnchoredPopupWindow.HorizontalOrientation.CENTER)
                        .setPreferredVerticalOrientation(
                                AnchoredPopupWindow.VerticalOrientation.ABOVE)
                        .setLayoutObserver(
                                (positionBelow, x, y, width, height, anchorRect) -> {
                                    int arrowOffset =
                                            computeArrowOffset(
                                                    anchorRect.centerX(),
                                                    x,
                                                    width,
                                                    arrow.getArrowLeftSpacing(),
                                                    arrow.getArrowRightSpacing());
                                    arrow.setPositionProperties(arrowOffset, positionBelow);
                                })
                        .setFocusable(true)
                        .setTouchModal(true)
                        .setDismissOnTouchInteraction(false)
                        .setTouchInterceptor(mTouchInterceptor)
                        .addOnDismissListener(this::onPopupDismissed)
                        .setMargin(
                                mContext.getResources()
                                        .getDimensionPixelSize(
                                                R.dimen.bottom_bar_education_bubble_side_margin))
                        .setDesiredContentWidth(
                                rootView.getWidth() > 0
                                        ? rootView.getWidth()
                                        : mContext.getResources().getDisplayMetrics().widthPixels)
                        .build();
        mPopupWindow.show();
        if (!mPopupWindow.isShowing() || !isPopupAttachedToWindowManager(bubbleView)) {
            dismiss();
            return;
        }

        if (mActiveBubbleOnboardingType == null) {
            mActiveBubbleOnboardingType =
                    geminiFocused
                            ? EducationOnboardingType.GEMINI_BUBBLE
                            : EducationOnboardingType.DEFAULT_BUBBLE;
            BottomBarMetrics.recordEducationOnboardingEvent(
                    mActiveBubbleOnboardingType, EducationOnboardingEvent.SHOWN);
            if (geminiFocused) {
                Tracker activeTracker = getActiveTrackerIfAlive();
                if (activeTracker != null) {
                    activeTracker.notifyEvent(
                            EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
                }
            }
        }
    }

    /**
     * Returns whether {@code bubbleView}'s popup decor view is attached to {@code WindowManager}.
     * Android assigns the decor view's {@code ViewRootImpl} parent after {@code WindowManager}
     * accepts the window and clears it on removal, so a null parent catches a swallowed {@code
     * BadTokenException} without waiting for the first layout pass.
     */
    private static boolean isPopupAttachedToWindowManager(View bubbleView) {
        return bubbleView.getRootView().getParent() != null;
    }

    /**
     * Returns a {@link RectProvider} that tracks anchor layout changes for the education bubble.
     */
    private RectProvider createBubbleRectProvider(View bubbleView, @Nullable View arrowTarget) {
        int anchorGapPx =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.bottom_bar_education_bubble_anchor_gap);
        return new BubbleRectProvider(bubbleView, arrowTarget, anchorGapPx);
    }

    /**
     * Tracks anchor layout changes for the education bubble while its popup decor view is attached
     * to {@code WindowManager}.
     */
    // TODO(crbug.com/592623940): Move the BadTokenException teardown, observer cleanup on failed
    // show/dismiss, and unattached-popup update guard into AnchoredPopupWindow and
    // ChromePopupWindow, then drop this workaround and mBubbleRectProvider.
    private class BubbleRectProvider extends RectProvider implements View.OnLayoutChangeListener {
        private final View mBubbleView;
        private final @Nullable View mArrowTarget;
        private final int mAnchorGapPx;

        BubbleRectProvider(View bubbleView, @Nullable View arrowTarget, int anchorGapPx) {
            mBubbleView = bubbleView;
            mArrowTarget = arrowTarget;
            mAnchorGapPx = anchorGapPx;
        }

        @Override
        public void startObserving(Observer observer) {
            super.startObserving(observer);
            if (mControlContainer != null) {
                mControlContainer.addOnLayoutChangeListener(this);
            }
            mBottomBarView.addOnLayoutChangeListener(this);
        }

        @Override
        public void stopObserving() {
            if (mControlContainer != null) {
                mControlContainer.removeOnLayoutChangeListener(this);
            }
            mBottomBarView.removeOnLayoutChangeListener(this);
            super.stopObserving();
        }

        @Override
        public void onLayoutChange(
                View view,
                int left,
                int top,
                int right,
                int bottom,
                int oldLeft,
                int oldTop,
                int oldRight,
                int oldBottom) {
            if (!isPopupAttachedToWindowManager(mBubbleView)) {
                stopObserving();
                PostTask.postTask(
                        TaskTraits.UI_DEFAULT,
                        () -> {
                            if (mBubbleRectProvider == this) dismiss();
                        });
                return;
            }
            notifyRectChanged();
        }

        @Override
        public Rect getRect() {
            int[] bottomLoc = new int[2];
            mBottomBarView.getLocationInWindow(bottomLoc);
            int bottom = bottomLoc[1] + mBottomBarView.getHeight();
            int top =
                    computeBubbleAnchorTop(
                            mBrowserControlsVisibilityManager.getControlsPosition(),
                            mBottomBarView,
                            mControlContainer);

            int[] targetLoc = new int[2];
            if (mArrowTarget != null) {
                mArrowTarget.getLocationInWindow(targetLoc);
            }
            int targetCenterX =
                    mArrowTarget != null ? targetLoc[0] + mArrowTarget.getWidth() / 2 : 0;
            return new Rect(targetCenterX, top - mAnchorGapPx, targetCenterX, bottom);
        }
    }

    private static @IphFeature String getTooltipTypeForAction(@ActionId int actionId) {
        switch (actionId) {
            case ActionId.GLIC:
                return IphFeature.GLIC;
            case ActionId.NEW_TAB:
                return IphFeature.NEW_TAB;
            case ActionId.TAB_SWITCHER:
                return IphFeature.TAB_SWITCHER;
            default:
                throw new IllegalStateException("No IPH feature for tooltip action " + actionId);
        }
    }

    private boolean maybeShowTooltipsAfterOptIn(Profile originalProfile, Tracker tracker) {
        if (tracker.shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS)) {
            // Set at approval time like FET; if UI fails, tip is deferred.
            activate(
                    originalProfile,
                    State.SHOWING_TOOLTIPS,
                    tracker,
                    FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS);
            startTooltips(TOUR_TOOLTIP_STEPS);
            return true;
        }
        return false;
    }

    private @Nullable Tracker getActiveTrackerIfAlive() {
        if (mActiveTracker == null || mActiveProfile == null || mActiveProfile.shutdownStarted()) {
            return null;
        }
        return mActiveTracker;
    }

    private void startTooltips(TooltipStep[] steps) {
        mActiveTooltipSteps = steps;
        mTooltipStep = 0;
        mLastShownTooltipStep = NO_TOOLTIP_STEP;
        showCurrentTooltip();
    }

    private void showCurrentTooltip() {
        if (mState != State.SHOWING_TOOLTIPS) return;
        if (mActiveProfile != null && mActiveProfile.shutdownStarted()) {
            dismiss();
            return;
        }

        // The bar is temporarily hidden, e.g. by the tab switcher, so resume instead of skipping.
        // TODO(crbug.com/577706671): Resume only once the tab switcher has finished hiding.
        // The bar shows first, so the tooltip briefly draws over the tab switcher.
        if (!mBottomBarView.isLaidOut() || !mBottomBarView.isShown()) {
            waitForLayout(this::showCurrentTooltip);
            return;
        }

        while (mTooltipStep < mActiveTooltipSteps.length) {
            int actionId = mActiveTooltipSteps[mTooltipStep].mActionId;
            BottomBarButtonContainer container = mBottomBarView.getContainerForAction(actionId);
            if (container != null
                    && container.isShown()
                    && container.hasTargetView()
                    && container.getTargetView().isShown()) {
                break;
            }
            mTooltipStep++;
        }

        if (mTooltipStep >= mActiveTooltipSteps.length) {
            dismiss();
            return;
        }

        TooltipStep step = mActiveTooltipSteps[mTooltipStep];
        int actionId = step.mActionId;
        int stringId = step.mStringId;
        BottomBarButtonContainer container = mBottomBarView.getContainerForAction(actionId);
        assert container != null;
        View anchor = container.getTargetView();

        mCurrentHighlightView = anchor;
        HighlightParams highlightParams =
                BottomBarUtils.createButtonHighlightParams(
                        mContext,
                        actionId == ActionId.NEW_TAB && mBottomBarView.isNewTabBackgroundVisible());
        ViewHighlighter.turnOnHighlight(mCurrentHighlightView, highlightParams);

        View rootView = mBottomBarView.getRootView();
        mCurrentTooltip =
                new TextBubble.Builder(
                                mContext,
                                rootView,
                                new ViewRectProvider(anchor),
                                stringId,
                                stringId)
                        .build();
        mCurrentTooltip.setAutoDismissTimeout(
                AccessibilityState.getRecommendedTimeoutMillis(
                        TOOLTIP_AUTO_DISMISS_TIMEOUT_MS, TOOLTIP_AUTO_DISMISS_TIMEOUT_MS));
        mCurrentTooltip.setDismissOnTouchInteraction(true);
        TextBubble tooltip = mCurrentTooltip;
        mCurrentTooltip.addOnDismissListener(
                () -> {
                    if (mCurrentTooltip != tooltip) return;

                    mCurrentTooltip = null;
                    if (mCurrentHighlightView != null) {
                        ViewHighlighter.turnOffHighlight(mCurrentHighlightView);
                        mCurrentHighlightView = null;
                    }

                    if (!mBottomBarView.isShown()) {
                        waitForLayout(this::showCurrentTooltip);
                        return;
                    }

                    BottomBarMetrics.recordIphEvent(
                            IphEvent.DISMISSED, getTooltipTypeForAction(actionId));
                    mTooltipStep++;
                    PostTask.postTask(
                            TaskTraits.UI_DEFAULT,
                            () -> {
                                if (mState == State.SHOWING_TOOLTIPS) showCurrentTooltip();
                            });
                });
        mCurrentTooltip.show();
        if (!sSkipTooltipShowCheckForTesting && !mCurrentTooltip.isShowing()) {
            dismiss();
            return;
        }

        if (mLastShownTooltipStep != mTooltipStep) {
            mLastShownTooltipStep = mTooltipStep;
            BottomBarMetrics.recordIphEvent(IphEvent.SHOWN, getTooltipTypeForAction(actionId));
            if (step.mShownEvent != null) {
                Tracker activeTracker = getActiveTrackerIfAlive();
                if (activeTracker != null) {
                    activeTracker.notifyEvent(step.mShownEvent);
                }
            }
        }
    }

    /**
     * Skips the post-show isShowing() check; Robolectric measures short tooltips below the popup's
     * minimum size.
     */
    static void setSkipTooltipShowCheckForTesting(boolean skip) {
        boolean previous = sSkipTooltipShowCheckForTesting;
        sSkipTooltipShowCheckForTesting = skip;
        ResettersForTesting.register(() -> sSkipTooltipShowCheckForTesting = previous);
    }

    /**
     * Runs {@code action} once the bottom bar is laid out and shown. Uses a one-shot {@link
     * ViewTreeObserver.OnGlobalLayoutListener} because {@link ViewTreeObserver} dispatches global
     * layout callbacks both after layout passes and when an ancestor changes visibility between
     * {@link View#INVISIBLE} and {@link View#VISIBLE} without re-laying out the bar.
     */
    // TODO(crbug.com/567168121): Replace OnGlobalLayoutListener with explicit bottom controls
    // Android view visibility signaling in next refactor.
    private void waitForLayout(Runnable action) {
        if (mGlobalLayoutListener != null) return;
        mGlobalLayoutListener =
                new ViewTreeObserver.OnGlobalLayoutListener() {
                    @Override
                    public void onGlobalLayout() {
                        if (!mBottomBarView.isLaidOut() || !mBottomBarView.isShown()) return;
                        removeLayoutListeners();
                        action.run();
                    }
                };
        mBottomBarView.getViewTreeObserver().addOnGlobalLayoutListener(mGlobalLayoutListener);
    }

    private void unregisterObservers() {
        mContext.unregisterComponentCallbacks(this);
        mBrowserControlsVisibilityManager.removeObserver(this);
    }

    private void removeLayoutListeners() {
        if (mGlobalLayoutListener != null) {
            mBottomBarView
                    .getViewTreeObserver()
                    .removeOnGlobalLayoutListener(mGlobalLayoutListener);
            mGlobalLayoutListener = null;
        }
    }

    private void hideScrim() {
        if (mScrimModel != null) {
            mScrimManager.hideScrim(mScrimModel, /* animate= */ false);
            mScrimModel = null;
        }
    }

    private void onPopupDismissed() {
        if (mPopupWindow != null && mState == State.SHOWING_BUBBLE) {
            // The popup only dismisses itself on back, which reaches it when it has window focus
            // (otherwise back goes to the activity).
            String onboardingType = mActiveBubbleOnboardingType;
            mActiveBubbleOnboardingType = null;
            if (onboardingType != null) {
                BottomBarMetrics.recordEducationOnboardingEvent(
                        onboardingType, EducationOnboardingEvent.BACK_PRESSED);
            }
            dismiss();
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        if (newConfig.orientation == mLastOrientation) return;
        mLastOrientation = newConfig.orientation;
        recreate();
    }

    /** Re-anchors the currently shown UI after an orientation change, keeping the flow active. */
    private void recreate() {
        if (mState == State.SHOWING_BUBBLE) {
            if (mPopupWindow == null) return;
            dismissBubblePopup();
            waitForLayout(this::showBubble);
        } else if (mState == State.SHOWING_TOOLTIPS) {
            if (mCurrentTooltip == null) return;
            TextBubble tooltip = mCurrentTooltip;
            mCurrentTooltip = null;
            tooltip.dismiss(); // listener ignores it: mCurrentTooltip != tooltip
            if (mCurrentHighlightView != null) {
                ViewHighlighter.turnOffHighlight(mCurrentHighlightView);
                mCurrentHighlightView = null;
            }
            waitForLayout(this::showCurrentTooltip); // same mTooltipStep -> same tooltip
        }
    }

    @Override
    public void onLowMemory() {}

    @Override
    public void onControlsPositionChanged(@ControlsPosition int controlsPosition) {
        dismiss();
    }

    @Nullable View getBubbleViewForTesting() {
        return mPopupWindow != null ? mPopupWindow.getContentView() : null;
    }

    @Nullable AnchoredPopupWindow getPopupWindowForTesting() {
        return mPopupWindow;
    }

    @Nullable TextBubble getCurrentTooltipForTesting() {
        return mCurrentTooltip;
    }

    View.@Nullable OnTouchListener getTouchInterceptorForTesting() {
        return mTouchInterceptor;
    }

    /**
     * Records that bottom bar education has shown this session for {@code profile}, deferring the
     * NTP theme tip until a later session. {@link ProfileKeyedMap} removes the entry when {@code
     * profile} shuts down.
     */
    static void setEducationShownThisSession(Profile profile) {
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(profile);
        if (originalProfile == null) return;
        sEducationShownThisSession.getForProfile(originalProfile, p -> Boolean.TRUE);
    }

    /**
     * Returns whether bottom bar education has shown this session for {@code profile}.
     *
     * @param profile The current user profile.
     * @return True if bottom bar education has shown this session for {@code profile}.
     */
    public static boolean hasEducationShownThisSession(@Nullable Profile profile) {
        Profile originalProfile = BottomBarEducationUtils.getAliveOriginalProfile(profile);
        return originalProfile != null
                && sEducationShownThisSession.getForProfile(originalProfile) != null;
    }

    /**
     * Marks bottom bar education as shown this session for {@code profile}. Reset after each test.
     */
    public static void setEducationShownThisSessionForTesting(Profile profile) {
        ThreadUtils.runOnUiThreadBlocking(() -> setEducationShownThisSession(profile));
        resetEducationShownThisSessionAfterTestForTesting(); // IN-TEST
    }

    /**
     * Clears per-profile education-shown session state after the current test, for tests that run
     * production bottom bar education flows.
     */
    public static void resetEducationShownThisSessionAfterTestForTesting() {
        ResettersForTesting.register(sEducationShownThisSession::destroy);
    }
}
