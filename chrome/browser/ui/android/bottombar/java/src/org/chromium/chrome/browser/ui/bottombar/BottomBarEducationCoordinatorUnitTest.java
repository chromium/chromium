// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.bottombar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.os.SystemClock;
import android.text.SpannableString;
import android.text.style.ClickableSpan;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils.DefaultPinState;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.EducationOnboardingEvent;
import org.chromium.chrome.browser.ui.bottombar.BottomBarMetrics.IphEvent;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.accessibility.FakeAccessibilityStateDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.ChromePopupWindow;
import org.chromium.ui.widget.UiWidgetFactory;

import java.time.Duration;
import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link BottomBarEducationCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR + ":education_enabled/true"})
public class BottomBarEducationCoordinatorUnitTest {

    private static final int BAR_LEFT = 0;
    private static final int BAR_TOP = 1800;
    private static final int BAR_RIGHT = 1080;
    private static final int BAR_BOTTOM = 2000;

    private static final int BUBBLE_LEFT = 0;
    private static final int BUBBLE_TOP = 0;
    private static final int BUBBLE_RIGHT = 100;
    private static final int BUBBLE_BOTTOM = 100;

    private static final int TAP_X = 500;
    private static final int RAW_Y_IN_BAR = 1900;
    private static final int RAW_Y_SCRIM = 500;
    private static final int UP_EVENT_DELAY_MS = 100;

    private static final int MOVE_EVENT_DELAY_MS = 50;
    private static final int INSIDE_BUBBLE_X = 10;
    private static final int INSIDE_BUBBLE_Y = 10;
    private static final int OUTSIDE_BUBBLE_X = 1000;
    private static final int OUTSIDE_BUBBLE_Y = 1000;
    private static final FeatureProperties GLIC_TOOLTIP_PROPERTIES =
            new FeatureProperties(UiFormat.BLUE_BUBBLE);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private ScrimManager mScrimManager;
    @Mock private BrowserControlsVisibilityManager mVisibilityManager;
    private BrowserStateBrowserControlsVisibilityDelegate mVisibilityDelegate;
    @Mock private Profile mProfile;
    @Mock private Tab mTab;

    private final PrefService mPrefService = PrefService.createForTesting();
    private final SettableNullableObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createNullable();
    @Mock private Tracker mTracker;

    private Activity mActivity;
    private Context mContext;
    private BottomBarView mBottomBarView;
    private View mControlContainer;
    private BottomBarButtonContainer mGlicBtn;
    private BottomBarEducationCoordinator mCoordinator;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;

    @Captor private ArgumentCaptor<Callback<Boolean>> mInitializedCallbackCaptor;

    @Before
    public void setUp() {
        BottomBarEducationCoordinator.resetEducationShownThisSessionAfterTestForTesting();
        // Registered default of prefs::kBottomBarGlicButtonEnabled.
        mPrefService.setBoolean(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED, true);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        mContext = mActivity;

        TrackerFactory.setTrackerForTests(mTracker);
        when(mTracker.isInitialized()).thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(true);

        mVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        ObservableSuppliers.alwaysFalse());
        when(mVisibilityManager.getBrowserVisibilityDelegate()).thenReturn(mVisibilityDelegate);
        when(mVisibilityManager.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn("Default");
        mProfileSupplier.set(mProfile);
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        TrackerFactory.setTrackerForTests(null);
        if (mProfile != null) {
            BottomBarConfigUtils.getPrefs(mProfile)
                    .removeKey(ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE);
        }
    }

    @Test
    public void testWouldShow_ReturnsTrueWhenTrackerTriggers() {
        setupForShow();
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        when(mTracker.isInitialized()).thenReturn(true);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(true);
        assertTrue(mCoordinator.wouldShow(mProfile));

        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(false);
        assertFalse(mCoordinator.wouldShow(mProfile));
    }

    @Test
    public void testEducationShownThisSession_IsFalseBeforeBubbleShows() {
        setupForShow();
        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        triggerShow();
        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        assertEquals(DefaultPinState.KEPT_ON, readPinState());
    }

    @Test
    public void testEducationShownThisSession_IsolatedAcrossProfiles() {
        TestProfile profileA = TestProfile.createRegular("Default");
        TestProfile incognitoProfileA = TestProfile.createIncognito(profileA);
        TestProfile profileB = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(profileA, mPrefService);
        UserPrefs.setPrefServiceForTesting(profileB, mPrefService);
        mProfile = profileA;
        setupForShow();

        triggerShow();

        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(profileA));
        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(incognitoProfileA));
        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(profileB));
    }

    @Test
    public void testEducationShownThisSession_ClearedOnProfileDestroyed() {
        TestProfile profileA = TestProfile.createRegular("Default");
        TestProfile profileB = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(profileA, mPrefService);
        UserPrefs.setPrefServiceForTesting(profileB, mPrefService);
        mProfile = profileA;
        setupForShow();

        triggerShow();
        BottomBarEducationCoordinator.setEducationShownThisSessionForTesting(profileB);
        ProfileManager.onProfileDestroyed(profileA);

        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(profileA));
        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(profileB));
    }

    @Test
    public void testHasEducationShownThisSession_ProfileShuttingDown_ReturnsFalse() {
        setupForShow();
        triggerShow();
        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        clearInvocations(mProfile);

        when(mProfile.shutdownStarted()).thenReturn(true);

        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        verify(mProfile, never()).getOriginalProfile();
    }

    @Test
    public void testShouldTriggerHelpUiFalse_DoesNotShow() {
        setupForShow();
        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(false);
        triggerShow();

        verify(mScrimManager, never()).showScrim(any());
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        assertNull(mCoordinator.getBubbleViewForTesting());
        assertFalse(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        assertFalse(
                BottomBarConfigUtils.getPrefs(mProfile)
                        .contains(ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE));
    }

    @Test
    public void testPendingNeverSeen_LaunchedDefaultOff_ReleasesInsteadOfShowingBubble() {
        setupForShow();
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(true);
        assertTrue(mCoordinator.wouldShow(mProfile));

        // Launched default off, no new pins, for an opt-out arm user with a pending pin who never
        // saw onboarding.
        ChromeFeatureList.sAndroidBottomBarDefaultUserEnabled.setForTesting(false);
        ChromeFeatureList.sAndroidBottomBarPinDefaultUserEnabled.setForTesting(false);
        writePinState(DefaultPinState.PENDING_ON);

        // Released before answering: the bar stays on for this run, the promo slot is not claimed
        // and the bubble does not show.
        assertFalse(mCoordinator.wouldShow(mProfile));
        assertEquals(DefaultPinState.RELEASED, readPinState());
        triggerShow();
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mScrimManager, never()).showScrim(any());
        assertNull(mCoordinator.getBubbleViewForTesting());
    }

    @Test
    public void testPendingNeverSeen_SameDefault_SettlesPinThenShowsBubble() {
        setupForShow();
        writePinState(DefaultPinState.PENDING_ON);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(true);

        // Same default: wouldShow() resolves the pending pin, then the bubble shows and keeps it.
        assertTrue(mCoordinator.wouldShow(mProfile));
        assertEquals(DefaultPinState.RELEASED, readPinState());

        triggerShow();
        verify(mScrimManager).showScrim(any());
        assertNotNull(mCoordinator.getBubbleViewForTesting());
        assertEquals(DefaultPinState.KEPT_ON, readPinState());
    }

    @Test
    public void testDestroyWhileShowingBubble() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.DISMISSED_OTHER)
                        .build();
        setupForShow();
        triggerShow();
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());
        mCoordinator.destroy();
        verify(mScrimManager).hideScrim(any(), anyBoolean());
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testSwitchBackDismissesAndTurnsOffBottomBar() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.DECLINED)
                        .build();
        SettingsNavigation settingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(settingsNavigation);

        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());

        assertFalse(
                BottomBarConfigUtils.getPrefs(mProfile)
                        .contains(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED));

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        View switchBackBtn = bubbleView.findViewById(R.id.negative_button);
        switchBackBtn.performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(
                BottomBarConfigUtils.getPrefs(mProfile)
                        .contains(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED));
        assertFalse(BottomBarConfigUtils.isBottomBarUserEnabled(mProfile));
        verifyNoInteractions(settingsNavigation);
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        assertFalse(isBubbleShowing());
        watcher.assertExpected();
    }

    @Test
    public void testDismissInIdleNeverCallsTracker() {
        setupForShow();
        // Do not trigger show, stay IDLE
        mCoordinator.dismiss();

        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testDismissNotifiesTrackerOnce() {
        setupForShow();
        triggerShow();

        mCoordinator.dismiss();
        mCoordinator.dismiss();

        verify(mTracker, times(1)).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testBarNotLaidOut_WaitsForLayout() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .build();
        setupForShow();
        mBottomBarView.setVisibility(View.INVISIBLE);
        mCoordinator.maybeShow();

        // Not shown yet
        verify(mScrimManager, never()).showScrim(any());

        // Simulate becoming visible and laid out
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 201);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        // Now shown
        verify(mScrimManager).showScrim(any());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testAncestorBecomesVisibleWithoutRelayout_Shows() {
        setupForShow();
        View bottomAppBarContainer = (View) mBottomBarView.getParent();
        bottomAppBarContainer.setVisibility(View.INVISIBLE);
        mCoordinator.maybeShow();
        verify(mScrimManager, never()).showScrim(any());

        // The bottom controls make the container visible without laying the bar out again.
        bottomAppBarContainer.setVisibility(View.VISIBLE);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mScrimManager).showScrim(any());
        assertTrue(isBubbleShowing());
    }

    @Test
    public void testDestroy_WhileWaitingForLayout_RemovesListener() {
        setupForShow();
        mBottomBarView.setVisibility(View.INVISIBLE);
        mCoordinator.maybeShow();

        // Destroy while waiting
        mCoordinator.destroy();
        mCoordinator = null;

        // Dispatch layout, should not trigger anything
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 201);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mScrimManager, never()).showScrim(any());
    }

    @Test
    public void testTrackerNotInitialized_WaitsForCallback() {
        setupForShow();
        when(mTracker.isInitialized()).thenReturn(false);
        mCoordinator.maybeShow();

        // Not shown yet
        verify(mScrimManager, never()).showScrim(any());

        // Simulate callback
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());
        when(mTracker.isInitialized()).thenReturn(true);
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mScrimManager).showScrim(any());
    }

    @Test
    public void testWouldShow_ProfileShuttingDown_ReturnsFalse() {
        setupForShow();
        when(mProfile.shutdownStarted()).thenReturn(true);

        assertFalse(mCoordinator.wouldShow(mProfile));
        assertFalse(mCoordinator.wouldShowTooltips(mProfile));
        verifyNoInteractions(mTracker);
    }

    @Test
    public void testMaybeShow_ProfileShutdownBeforeCallback_DoesNotAccessTracker() {
        setupForShow();
        boolean[] profileShuttingDown = {false};
        useShutdownAssertingProfileSupplier(profileShuttingDown);
        when(mTracker.isInitialized()).thenReturn(false);

        mCoordinator.maybeShow();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        profileShuttingDown[0] = true;
        when(mProfile.shutdownStarted()).thenReturn(true);
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker, times(1)).isInitialized();
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mTracker, never()).wouldTriggerHelpUi(any());
        verify(mScrimManager, never()).showScrim(any());
        assertNull(mCoordinator.getBubbleViewForTesting());
    }

    @Test
    public void testMaybeShow_ProfileShutdownBeforeLayoutRetry_DoesNotAccessProfileSupplier() {
        setupForShow();
        boolean[] profileShuttingDown = {false};
        useShutdownAssertingProfileSupplier(profileShuttingDown);
        mBottomBarView.setVisibility(View.INVISIBLE);

        mCoordinator.maybeShow();
        profileShuttingDown[0] = true;
        when(mProfile.shutdownStarted()).thenReturn(true);
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        verifyNoInteractions(mTracker);
        assertNull(mCoordinator.getBubbleViewForTesting());
    }

    @Test
    public void testMaybeShow_CancelsPendingTrackerInitOnHide() {
        setupForShow();
        when(mTracker.isInitialized()).thenReturn(false);

        mCoordinator.maybeShow();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        mCoordinator.onBottomBarHidden();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker, times(1)).isInitialized();
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        assertNull(mCoordinator.getBubbleViewForTesting());
    }

    @Test
    public void testMaybeShow_ProfileAlreadyShuttingDown_DoesNotQueryTracker() {
        setupForShow();
        boolean[] profileShuttingDown = {true};
        useShutdownAssertingProfileSupplier(profileShuttingDown);
        when(mProfile.shutdownStarted()).thenReturn(true);

        triggerShow();

        verifyNoInteractions(mTracker);
        verify(mScrimManager, never()).showScrim(any());
        assertNull(mCoordinator.getBubbleViewForTesting());
    }

    @Test
    public void testShowBubble_ProfileShutdownBeforeRecreateLayout_DismissesWithoutShowing() {
        setupForShow();
        boolean[] profileShuttingDown = {false};
        useShutdownAssertingProfileSupplier(profileShuttingDown);
        triggerShow();
        assertTrue(isBubbleShowing());

        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_LANDSCAPE;
        mCoordinator.onConfigurationChanged(newConfig);

        profileShuttingDown[0] = true;
        when(mProfile.shutdownStarted()).thenReturn(true);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getBubbleViewForTesting());
        verify(mScrimManager).hideScrim(any(), eq(false));
        verify(mTracker, never()).dismissed(any());
    }

    @Test
    public void testAcceptBubble_ProfileShuttingDown_DoesNotNotifyActiveTracker() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        when(mProfile.shutdownStarted()).thenReturn(true);
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker, never()).notifyEvent(any());
        assertNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testDismiss_ProfileShuttingDown_DoesNotAccessActiveTracker() {
        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());

        when(mProfile.shutdownStarted()).thenReturn(true);
        mCoordinator.destroy();

        verify(mTracker, never()).dismissed(any());
    }

    @Test
    public void testComputeArrowOffset() {
        // popup x=48, width=984, anchor center=540
        assertEquals(492, BottomBarEducationCoordinator.computeArrowOffset(540, 48, 984, 10, 20));
        assertEquals(10, BottomBarEducationCoordinator.computeArrowOffset(5, 0, 100, 10, 20));
        assertEquals(80, BottomBarEducationCoordinator.computeArrowOffset(95, 0, 100, 10, 20));
        assertEquals(40, BottomBarEducationCoordinator.computeArrowOffset(40, 0, 100, 10, 20));
    }

    @Test
    public void testSelectAnchorTarget() {
        View bar = new View(mActivity);
        View glic = new View(mActivity);

        // gemini+glic -> glic
        assertEquals(glic, BottomBarEducationCoordinator.selectAnchorTarget(true, glic, bar));

        // gemini+null -> bar
        assertEquals(bar, BottomBarEducationCoordinator.selectAnchorTarget(true, null, bar));

        // default -> bar
        assertEquals(bar, BottomBarEducationCoordinator.selectAnchorTarget(false, glic, bar));
    }

    @Test
    public void testShouldUseGeminiVariant() {
        setupForShow();
        View glic = mGlicBtn;

        assertFalse(BottomBarEducationCoordinator.shouldUseGeminiVariant(false, glic));

        assertFalse(BottomBarEducationCoordinator.shouldUseGeminiVariant(true, null));

        glic.setVisibility(View.GONE);
        assertFalse(BottomBarEducationCoordinator.shouldUseGeminiVariant(true, glic));

        glic.setVisibility(View.VISIBLE);
        glic.layout(0, 0, 0, 100);
        assertFalse(BottomBarEducationCoordinator.shouldUseGeminiVariant(true, glic));

        glic.layout(0, 0, 100, 100);
        assertTrue(BottomBarEducationCoordinator.shouldUseGeminiVariant(true, glic));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_gemini_focused/true")
    public void testGeminiParamWithoutGlicButtonShowsDefaultCopy() {
        setupForShow();
        // Hide GLIC button
        mBottomBarView.setButtonVisibility(ActionId.GLIC, false);

        triggerShow();
        assertTrue(isBubbleShowing());

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        TextView title = bubbleView.findViewById(R.id.education_title);

        // It should fall back to default copy because GLIC is hidden
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_title_ergonomics),
                title.getText().toString());
    }

    @Test
    public void testTappedBottomBar() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.TAPPED_BOTTOM_BAR)
                        .build();
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_IN_BAR, 0);
        MotionEvent up =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_UP,
                        TAP_X,
                        RAW_Y_IN_BAR,
                        0);

        int localYOutsideBar = 1700;
        down.offsetLocation(0, localYOutsideBar - RAW_Y_IN_BAR);
        up.offsetLocation(0, localYOutsideBar - RAW_Y_IN_BAR);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);
        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        assertTrue(interceptor.onTouch(bubbleView, down));
        assertTrue(isBubbleShowing()); // not dismissed yet
        assertTrue(interceptor.onTouch(bubbleView, up));

        assertFalse(isBubbleShowing());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testTappedScrim() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.TAPPED_SCRIM)
                        .build();
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_SCRIM, 0);
        MotionEvent up =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_UP,
                        TAP_X,
                        RAW_Y_SCRIM,
                        0);

        int localYInBar = 1900;
        down.offsetLocation(0, localYInBar - RAW_Y_SCRIM);
        up.offsetLocation(0, localYInBar - RAW_Y_SCRIM);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);
        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        assertTrue(interceptor.onTouch(bubbleView, down));
        assertTrue(isBubbleShowing());
        assertTrue(interceptor.onTouch(bubbleView, up));

        assertFalse(isBubbleShowing());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testTappedBottomBar_Cancel() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .build();
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_IN_BAR, 0);
        MotionEvent cancel =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_CANCEL,
                        TAP_X,
                        RAW_Y_IN_BAR,
                        0);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        assertTrue(interceptor.onTouch(bubbleView, down));
        assertTrue(interceptor.onTouch(bubbleView, cancel));

        assertTrue(isBubbleShowing()); // not dismissed
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testTappedBottomBar_DownAlone() {
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_IN_BAR, 0);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        assertTrue(interceptor.onTouch(bubbleView, down));

        assertTrue(isBubbleShowing()); // not dismissed yet
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testDrag_FromScrimToBar_DismissesAndRecordsBottomBar() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.TAPPED_BOTTOM_BAR)
                        .build();
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_SCRIM, 0);
        MotionEvent move =
                MotionEvent.obtain(
                        time,
                        time + MOVE_EVENT_DELAY_MS,
                        MotionEvent.ACTION_MOVE,
                        TAP_X,
                        RAW_Y_IN_BAR,
                        0);
        MotionEvent up =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_UP,
                        TAP_X,
                        RAW_Y_IN_BAR,
                        0);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);

        down.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_SCRIM);
        move.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_IN_BAR);
        up.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_IN_BAR);

        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        assertTrue(interceptor.onTouch(bubbleView, down));
        assertTrue(interceptor.onTouch(bubbleView, move));
        assertTrue(interceptor.onTouch(bubbleView, up));

        assertFalse(isBubbleShowing());
        watcher.assertExpected();
    }

    @Test
    public void testRotateMidGesture_ResetsPendingFlag() {
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down1 =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_SCRIM, 0);
        View bubbleView1 = mCoordinator.getBubbleViewForTesting();
        bubbleView1.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);

        down1.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_SCRIM);

        View.OnTouchListener interceptor1 = mCoordinator.getTouchInterceptorForTesting();
        assertTrue(interceptor1.onTouch(bubbleView1, down1));

        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_LANDSCAPE;
        mCoordinator.onConfigurationChanged(newConfig);

        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        time = SystemClock.uptimeMillis();
        MotionEvent up2 =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_UP,
                        INSIDE_BUBBLE_X,
                        INSIDE_BUBBLE_Y,
                        0);

        View bubbleView2 = mCoordinator.getBubbleViewForTesting();
        bubbleView2.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);

        View.OnTouchListener interceptor2 = mCoordinator.getTouchInterceptorForTesting();

        assertFalse(interceptor2.onTouch(bubbleView2, up2));

        assertTrue(isBubbleShowing());
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testTapInsideBubble_NotDismissed() {
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(
                        time, time, MotionEvent.ACTION_DOWN, INSIDE_BUBBLE_X, INSIDE_BUBBLE_Y, 0);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        // simulate tap inside bubble (coordinates within view width/height)
        bubbleView.measure(
                View.MeasureSpec.makeMeasureSpec(BUBBLE_RIGHT, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(BUBBLE_BOTTOM, View.MeasureSpec.EXACTLY));
        bubbleView.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);

        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();

        boolean consumed = interceptor.onTouch(bubbleView, down);
        assertFalse(consumed); // not consumed by interceptor, so bubble handles it
        assertTrue(isBubbleShowing());
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testBackPressed() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.BACK_PRESSED)
                        .build();
        setupForShow();
        triggerShow();

        // Simulate back pressed which causes the framework to dismiss the PopupWindow without going
        // through our dismiss() first
        mCoordinator.getPopupWindowForTesting().dismiss();

        assertFalse(isBubbleShowing());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testBackSwipe_RecordsBackPressedNotTappedScrim() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.BACK_PRESSED)
                        .build();
        setupForShow();
        triggerShow();

        mBottomBarView.layout(BAR_LEFT, BAR_TOP, BAR_RIGHT, BAR_BOTTOM);
        long time = SystemClock.uptimeMillis();
        MotionEvent down =
                MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, TAP_X, RAW_Y_SCRIM, 0);
        MotionEvent cancel =
                MotionEvent.obtain(
                        time,
                        time + UP_EVENT_DELAY_MS,
                        MotionEvent.ACTION_CANCEL,
                        TAP_X,
                        RAW_Y_SCRIM,
                        0);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.layout(BUBBLE_LEFT, BUBBLE_TOP, BUBBLE_RIGHT, BUBBLE_BOTTOM);
        down.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_SCRIM);
        cancel.offsetLocation(OUTSIDE_BUBBLE_X - TAP_X, OUTSIDE_BUBBLE_Y - RAW_Y_SCRIM);

        View.OnTouchListener interceptor = mCoordinator.getTouchInterceptorForTesting();
        assertTrue(interceptor.onTouch(bubbleView, down));
        assertTrue(interceptor.onTouch(bubbleView, cancel));

        // The popup self-dismisses (like system back callback)
        mCoordinator.getPopupWindowForTesting().dismiss();

        assertFalse(isBubbleShowing());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testSettingsLinkOpensSettings() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SETTINGS_CLICKED)
                        .build();
        SettingsNavigation settingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(settingsNavigation);
        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        TextView body = bubbleView.findViewById(R.id.education_body);

        // Find the clickable span and click it
        SpannableString spannable = (SpannableString) body.getText();
        ClickableSpan[] spans = spannable.getSpans(0, spannable.length(), ClickableSpan.class);
        assertEquals(1, spans.length);

        spans[0].onClick(body);

        verify(settingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.APPEARANCE);
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        assertFalse(isBubbleShowing());
        watcher.assertExpected();
    }

    @Test
    @Config(qualifiers = "land")
    public void testReShowOnRotation() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN,
                                EducationOnboardingEvent.DISMISSED_OTHER)
                        .build();
        setupForShow();
        triggerShow();

        // Should be called initially
        verify(mScrimManager, times(1)).showScrim(any());
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());

        View firstBubble = mCoordinator.getBubbleViewForTesting();

        // Simulate rotation to portrait
        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        mCoordinator.onConfigurationChanged(newConfig);

        assertFalse(isBubbleShowing());

        // Wait for layout changes to propagate
        mBottomBarView.layout(0, 0, 200, 200);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        // Should NOT trigger tracker dismissed
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);

        // Assert popup shown again (getBubbleViewForTesting)
        assertTrue(isBubbleShowing());
        assertNotSame(firstBubble, mCoordinator.getBubbleViewForTesting());

        // Scrim and token should NOT be requested again on re-show!
        verify(mScrimManager, times(1)).showScrim(any());
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());

        mCoordinator.dismiss();
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testIgnoredConfigChange() {
        setupForShow();
        triggerShow();

        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        mCoordinator.onConfigurationChanged(newConfig);

        // Flow shouldn't be disrupted
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        assertTrue(isBubbleShowing());
    }

    @Test
    public void testOnControlsPositionChangedDismisses() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.DISMISSED_OTHER)
                        .build();
        setupForShow();
        triggerShow();

        mCoordinator.onControlsPositionChanged(ControlsPosition.BOTTOM);

        verify(mTracker, times(1)).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testComputeBubbleAnchorTop_ClearsBottomOmnibox() {
        setupForShow();
        // Stack the omnibox directly above the bottom bar, as when the controls are at the bottom.
        mControlContainer.layout(0, 1600, 1080, 1800);
        ((View) mBottomBarView.getParent()).layout(0, 1800, 1080, 2000);
        int[] rootLocation = new int[2];
        ((View) mControlContainer.getParent()).getLocationInWindow(rootLocation);
        int omniboxTop = rootLocation[1] + 1600;
        int bottomBarTop = rootLocation[1] + 1800;

        assertEquals(
                omniboxTop,
                BottomBarEducationCoordinator.computeBubbleAnchorTop(
                        ControlsPosition.BOTTOM, mBottomBarView, mControlContainer));
        assertEquals(
                bottomBarTop,
                BottomBarEducationCoordinator.computeBubbleAnchorTop(
                        ControlsPosition.TOP, mBottomBarView, mControlContainer));
        assertEquals(
                bottomBarTop,
                BottomBarEducationCoordinator.computeBubbleAnchorTop(
                        ControlsPosition.BOTTOM, mBottomBarView, null));
    }

    @Test
    public void testObserversRegisteredOnlyWhileShowing() {
        setupForShow();
        verify(mVisibilityManager, never()).addObserver(any());

        triggerShow();
        verify(mVisibilityManager).addObserver(mCoordinator);

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        if (bubbleView != null) {
            allowTooltipsToShowInRobolectric();
            bubbleView.findViewById(R.id.positive_button).performClick();
            verify(mVisibilityManager, never()).removeObserver(any());
        }

        mCoordinator.dismiss();
        verify(mVisibilityManager).removeObserver(mCoordinator);
    }

    @Test
    public void testAccessibilityTimeout_ExtendsAutoDismiss() {
        AccessibilityState.setDelegateForTesting(
                new FakeAccessibilityStateDelegate(null) {
                    @Override
                    public int getRecommendedTimeoutMillis(int minimumTimeout, int nonA11yTimeout) {
                        return 20000;
                    }
                });
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        // Wait 5s, should NOT dismiss yet
        advanceTimeBySeconds(5);
        assertEquals(tooltip1, mCoordinator.getCurrentTooltipForTesting());

        // Wait another 15s (total 20s), should dismiss and advance
        advanceTimeBySeconds(15);

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        assertNotSame(tooltip1, tooltip2);
    }

    @Test
    public void testTooltipAdvancesOnTimeout() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.SHOWN)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .expectIntRecord("Android.BottomBar.IPH.NewTab.Event", IphEvent.SHOWN)
                        .build();

        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        advanceTimeBySeconds(4);
        assertEquals(tooltip1, mCoordinator.getCurrentTooltipForTesting());

        advanceTimeBySeconds(1);
        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        assertNotSame(tooltip1, tooltip2);

        watcher.assertExpected();
    }

    @Test
    public void testTimeoutOnLastStep_EndsTour() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.BottomBar.IPH.TabSwitcher.Event", IphEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.IPH.TabSwitcher.Event", IphEvent.DISMISSED)
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        // Skip to the last step (Tab Switcher is index 2)
        mCoordinator.getCurrentTooltipForTesting().onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();
        mCoordinator.getCurrentTooltipForTesting().onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        // Now we are on the last step (Tab Switcher).
        // Since it was shown from a callback, it might suffer from Robolectric's popup issue.
        // We can force it to be laid out to the main thread.
        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip3 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip3);

        // Now wait 5s for it to timeout
        advanceTimeBySeconds(5);

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, times(1)).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testTimeoutWhileBarHidden_PausesTour() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.SHOWN)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .expectIntRecord("Android.BottomBar.IPH.NewTab.Event", IphEvent.SHOWN)
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        // Hide bar
        mBottomBarView.setVisibility(View.GONE);
        mCoordinator.onBottomBarHidden();
        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        // Wait 5s while hidden
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();
        advanceTimeBySeconds(5);

        // Ensure no advance
        assertNull(mCoordinator.getCurrentTooltipForTesting());

        // Show bar again
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        // It's the SAME step, so if we idle 5s, it advances to next
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();
        advanceTimeBySeconds(5);

        TextBubble tooltip3 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip3);
        assertNotSame(tooltip2, tooltip3);
        watcher.assertExpected();
    }

    @Test
    public void testTooltipChain_AllButtons() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.ACCEPTED)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.SHOWN)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .expectIntRecord("Android.BottomBar.IPH.NewTab.Event", IphEvent.SHOWN)
                        .expectIntRecord("Android.BottomBar.IPH.NewTab.Event", IphEvent.DISMISSED)
                        .expectIntRecord("Android.BottomBar.IPH.TabSwitcher.Event", IphEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.IPH.TabSwitcher.Event", IphEvent.DISMISSED)
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);
        assertTrue(tooltip1.getDismissOnTouchInteractionForTesting());

        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        assertTrue(tooltip2.getDismissOnTouchInteractionForTesting());
        assertNotSame(tooltip1, tooltip2);

        tooltip2.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip3 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip3);
        assertTrue(tooltip3.getDismissOnTouchInteractionForTesting());
        assertNotSame(tooltip2, tooltip3);

        tooltip3.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testTooltipChain_SkipsHiddenButtons() {
        setupForShow();
        mBottomBarView.setButtonVisibility(ActionId.NEW_TAB, false);
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);
        assertTrue(tooltip1.getDismissOnTouchInteractionForTesting());

        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip3 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip3);
        assertTrue(tooltip3.getDismissOnTouchInteractionForTesting());
        assertNotSame(tooltip1, tooltip3);

        tooltip3.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    @Config(qualifiers = "land")
    public void testRotationDuringTooltipsReshowsCurrentTooltip() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);
        assertTrue(tooltip1.getDismissOnTouchInteractionForTesting());

        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        assertTrue(tooltip2.getDismissOnTouchInteractionForTesting());

        // Simulate a configuration change during tooltips.
        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        mCoordinator.onConfigurationChanged(newConfig);

        assertNull(mCoordinator.getCurrentTooltipForTesting());

        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble newTooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(newTooltip2);
        assertNotSame(tooltip2, newTooltip2);
        // Verify it really is the 2nd tooltip (New Tab).
        TextView msgView =
                newTooltip2.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_new_tab),
                msgView.getText().toString());

        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testDestroyWhileShowingTooltips() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.ACCEPTED)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.SHOWN)
                        .expectIntRecord("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();

        mCoordinator.destroy();

        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testWouldShow_ReturnsTrueWhenTooltipsWouldTrigger() {
        setupForShow();
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(false);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS))
                .thenReturn(true);
        assertTrue(mCoordinator.wouldShow(mProfile));
        assertTrue(mCoordinator.wouldShowTooltips(mProfile));
    }

    @Test
    public void testTooltipsTrigger_StartsTooltipChainWithoutBubble() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setTooltipsFeatureCanTrigger();

        triggerShow();

        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        TextBubble tooltip = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip);
        assertTrue(tooltip.getDismissOnTouchInteractionForTesting());
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_gemini),
                getTooltipText(tooltip));
        assertNull(mCoordinator.getBubbleViewForTesting());
        verify(mScrimManager, never()).showScrim(any());
        verify(mTracker)
                .shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS);
        verify(mVisibilityManager).addObserver(mCoordinator);
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());

        mCoordinator.dismiss();
        verify(mVisibilityManager).removeObserver(mCoordinator);
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS);
    }

    @Test
    @Config(qualifiers = "land")
    public void testTooltipsTrigger_RotationReshowsCurrentTooltip() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setTooltipsFeatureCanTrigger();
        triggerShow();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        mCoordinator.onConfigurationChanged(newConfig);
        assertNull(mCoordinator.getCurrentTooltipForTesting());

        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble newTooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(newTooltip1);
        assertNotSame(tooltip1, newTooltip1);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_gemini),
                getTooltipText(newTooltip1));
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());
    }

    @Test
    @Config(qualifiers = "land")
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_gemini_focused/true")
    public void testRotationAfterNullProfileSupplier_KeepsGeminiCopyFromActiveProfile() {
        setupForShow();
        triggerShow();
        TextView title = mCoordinator.getBubbleViewForTesting().findViewById(R.id.education_title);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_title_gemini),
                title.getText().toString());

        // The bubble is re-created on rotation after the supplier clears, reusing mActiveProfile.
        mProfileSupplier.set(null);
        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        mCoordinator.onConfigurationChanged(newConfig);
        mBottomBarView.layout(0, 0, 200, 200);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(isBubbleShowing());
        title = mCoordinator.getBubbleViewForTesting().findViewById(R.id.education_title);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_title_gemini),
                title.getText().toString());
    }

    private boolean isBubbleShowing() {
        return mCoordinator.getBubbleViewForTesting() != null;
    }

    private static String getTooltipText(TextBubble tooltip) {
        TextView msgView = tooltip.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        return msgView.getText().toString();
    }

    private void setTooltipsFeatureCanTrigger() {
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS))
                .thenReturn(true);
    }

    private void allowTooltipsToShowInRobolectric() {
        TextBubble.setSkipShowCheckForTesting(true);
        BottomBarEducationCoordinator.setSkipTooltipShowCheckForTesting(true);
    }

    private void setupForShow() {
        FrameLayout root = new FrameLayout(mContext);
        mControlContainer = new FrameLayout(mContext);
        FrameLayout bottomAppBarContainer = new FrameLayout(mContext);
        mBottomBarView =
                (BottomBarView)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.bottom_bar_layout, bottomAppBarContainer, false);
        mBottomBarView.inflateAllStubsForTesting();
        mBottomBarView.setButtonVisibility(ActionId.GLIC, true);
        mBottomBarView.setButtonVisibility(ActionId.NEW_TAB, true);
        mBottomBarView.setButtonVisibility(ActionId.TAB_SWITCHER, true);
        mBottomBarView.setNewTabBackgroundVisible(true);

        root.addView(mControlContainer, new FrameLayout.LayoutParams(1080, 200));
        root.addView(bottomAppBarContainer, new FrameLayout.LayoutParams(1080, 200));
        bottomAppBarContainer.addView(mBottomBarView, new FrameLayout.LayoutParams(1080, 200));

        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            activity.setContentView(root);
                            root.measure(
                                    View.MeasureSpec.makeMeasureSpec(
                                            1080, View.MeasureSpec.EXACTLY),
                                    View.MeasureSpec.makeMeasureSpec(
                                            2000, View.MeasureSpec.EXACTLY));
                            root.layout(0, 0, 1080, 2000);
                        });

        mGlicBtn = mBottomBarView.getContainerForAction(ActionId.GLIC);
        mProfileSupplier.set(mProfile);

        mCoordinator =
                new BottomBarEducationCoordinator(
                        mScrimManager,
                        mVisibilityManager,
                        mControlContainer,
                        bottomAppBarContainer,
                        mBottomBarView,
                        mProfileSupplier,
                        () -> mTab);
    }

    private void useShutdownAssertingProfileSupplier(boolean[] profileShuttingDown) {
        NullableObservableSupplier<Profile> assertingSupplier =
                new NullableObservableSupplier<>() {
                    @Override
                    public @Nullable Profile addObserver(
                            Callback<? super @Nullable Profile> obs, int behavior) {
                        return mProfileSupplier.addObserver(obs, behavior);
                    }

                    @Override
                    public void removeObserver(Callback<? super @Nullable Profile> obs) {
                        mProfileSupplier.removeObserver(obs);
                    }

                    @Override
                    public int getObserverCount() {
                        return mProfileSupplier.getObserverCount();
                    }

                    @Override
                    public @Nullable Profile get() {
                        assertFalse(profileShuttingDown[0]);
                        return mProfileSupplier.get();
                    }
                };
        if (mCoordinator != null) mCoordinator.destroy();
        mCoordinator =
                new BottomBarEducationCoordinator(
                        mScrimManager,
                        mVisibilityManager,
                        mControlContainer,
                        (View) mBottomBarView.getParent(),
                        mBottomBarView,
                        assertingSupplier,
                        () -> mTab);
    }

    private void triggerShow() {
        mCoordinator.maybeShow();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testTourPausesWhenBarHidden_ResumesOnVisible() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Android.BottomBar.IPH.Glic.Event",
                                IphEvent.SHOWN,
                                IphEvent.DISMISSED)
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        // System hide
        mBottomBarView.setVisibility(View.GONE);
        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);

        // Resume
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble newTooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(newTooltip1);
        TextView msgView =
                newTooltip1.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_gemini),
                msgView.getText().toString());

        // User dismiss
        newTooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        TextView msgView2 =
                tooltip2.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_new_tab),
                msgView2.getText().toString());
        watcher.assertExpected();
    }

    @Test
    public void testOnBottomBarHidden_DismissesBubble() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.SHOWN)
                        .expectIntRecord(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event",
                                EducationOnboardingEvent.DISMISSED_OTHER)
                        .build();
        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());

        mCoordinator.onBottomBarHidden();

        assertFalse(isBubbleShowing());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        watcher.assertExpected();
    }

    @Test
    public void testOnBottomBarHidden_PausesTourUntilVisible() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();
        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();
        TextBubble tooltip = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip);

        // The tab switcher hides the bar: the mediator notifies the coordinator, and the tooltip
        // is dismissed because its anchor is hidden.
        mBottomBarView.setVisibility(View.GONE);
        mCoordinator.onBottomBarHidden();
        tooltip.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never()).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        // The paused tour still counts as active, so the NTP theme tip stays deferred.

        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble resumedTooltip = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(resumedTooltip);
        TextView msgView =
                resumedTooltip.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_gemini),
                msgView.getText().toString());
    }

    @Test
    public void testUserDismissalThenBarHides_ShowsNextStepOnVisible() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip1);

        // User dismissal
        tooltip1.onDismissForTesting(false);
        // Bar hides before the posted task runs
        mBottomBarView.setVisibility(View.GONE);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());

        // Resume
        mBottomBarView.setVisibility(View.VISIBLE);
        mBottomBarView.layout(0, 0, 1080, 2000);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip2 = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip2);
        TextView msgView = tooltip2.getTextBubbleContentViewForTesting().findViewById(R.id.message);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_new_tab),
                msgView.getText().toString());
    }

    @Test
    public void testDestroyWhilePaused_RecordsDismissed() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        TextBubble tooltip1 = mCoordinator.getCurrentTooltipForTesting();

        // System hide
        mBottomBarView.setVisibility(View.GONE);
        tooltip1.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .build();

        mCoordinator.destroy();

        histogramWatcher.assertExpected();
        verify(mTracker, times(1)).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    @Config(qualifiers = "land")
    public void testRotateThenDestroy_RecordsDismissed() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        bubbleView.findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        // Simulate a configuration change during tooltips.
        Configuration newConfig = new Configuration(mContext.getResources().getConfiguration());
        newConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        mCoordinator.onConfigurationChanged(newConfig);

        assertNull(mCoordinator.getCurrentTooltipForTesting());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Android.BottomBar.IPH.Glic.Event", IphEvent.DISMISSED)
                        .build();

        mCoordinator.destroy();

        histogramWatcher.assertExpected();
    }

    private void advanceTimeBySeconds(long seconds) {
        ShadowSystemClock.advanceBy(Duration.ofSeconds(seconds));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testTooltipsTrigger_WaitsForTrackerInitialization() {
        setupForShow();
        when(mTracker.isInitialized()).thenReturn(false);
        triggerShow();

        // Not shown yet
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());
        assertNull(mCoordinator.getCurrentTooltipForTesting());
        assertFalse(isBubbleShowing());

        // Simulate callback
        when(mTracker.isInitialized()).thenReturn(true);
        setTooltipsFeatureCanTrigger();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
        assertFalse(isBubbleShowing());
    }

    @Test
    public void testBubbleLayoutChange_WhenPopupWindowAttached_UpdatesPopup() {
        int[] updateCount = {0};
        installPopupWindowUpdateCounter(updateCount);
        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());
        updateCount[0] = 0;

        mBottomBarView.layout(0, 10, 1080, 210);

        assertTrue(isBubbleShowing());
        assertEquals(1, updateCount[0]);
        verify(mScrimManager, never()).hideScrim(any(), anyBoolean());
    }

    @Test
    public void testShowBubble_WhenBadTokenExceptionOccurs_TearsDownScrimAndListeners() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Android.BottomBar.Education.Onboarding.DefaultBubble.Event")
                        .build();
        setupForShow();
        List<View.OnLayoutChangeListener> addedListeners = new ArrayList<>();
        List<View.OnLayoutChangeListener> activeListeners = new ArrayList<>();
        setCoordinatorWithTrackingControlContainer(addedListeners, activeListeners);
        installBadTokenPopupWindowFactory();

        triggerShow();

        assertFalse(isBubbleShowing());
        verify(mScrimManager).hideScrim(any(), anyBoolean());
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
        assertEquals(1, addedListeners.size());
        assertTrue(activeListeners.isEmpty());
        watcher.assertExpected();
    }

    @Test
    public void testBubbleLayoutChange_WhenPopupWindowDetached_DismissesWithoutCrash() {
        setupForShow();
        triggerShow();
        assertTrue(isBubbleShowing());

        View bubbleView = mCoordinator.getBubbleViewForTesting();
        WindowManager windowManager =
                (WindowManager) mActivity.getSystemService(Context.WINDOW_SERVICE);
        windowManager.removeViewImmediate(bubbleView.getRootView());
        assertNull(bubbleView.getRootView().getParent());

        mBottomBarView.layout(0, 10, 1080, 210);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(isBubbleShowing());
        verify(mScrimManager).hideScrim(any(), anyBoolean());
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION);
    }

    @Test
    public void testShowBubble_WhenPopupFailsToShow_RemovesLayoutListeners() {
        setupForShow();
        List<View.OnLayoutChangeListener> addedListeners = new ArrayList<>();
        List<View.OnLayoutChangeListener> activeListeners = new ArrayList<>();
        setCoordinatorWithTrackingControlContainer(addedListeners, activeListeners);
        AnchoredPopupWindow.setShowHookForTesting(() -> {});

        triggerShow();

        assertFalse(isBubbleShowing());
        assertEquals(1, addedListeners.size());
        assertTrue(activeListeners.isEmpty());
    }

    @Test
    public void testGlicTooltip_ShowsOnlyGlicTooltipAndDismisses() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Android.BottomBar.IPH.Glic.Event",
                                IphEvent.SHOWN,
                                IphEvent.DISMISSED)
                        .expectNoRecords("Android.BottomBar.IPH.NewTab.Event")
                        .build();
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setGlicTooltipCanTrigger();

        triggerShowGlicTooltip();

        assertTrue(BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile));
        TextBubble tooltip = mCoordinator.getCurrentTooltipForTesting();
        assertNotNull(tooltip);
        assertEquals(
                mContext.getString(R.string.bottom_bar_education_tooltip_gemini_standalone),
                getTooltipText(tooltip));
        assertNull(mCoordinator.getBubbleViewForTesting());
        verify(mScrimManager, never()).showScrim(any());
        assertEquals(BrowserControlsState.SHOWN, mVisibilityDelegate.get().intValue());

        tooltip.onDismissForTesting(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        assertEquals(BrowserControlsState.BOTH, mVisibilityDelegate.get().intValue());
        verify(mTracker).dismissed(FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE);
        verify(mTracker, never())
                .notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
        watcher.assertExpected();
    }

    @Test
    public void testGlicTooltip_DoesNotClaimPromoSlot() {
        setupForShow();
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION))
                .thenReturn(false);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS))
                .thenReturn(false);
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES))
                .thenReturn(true);

        assertFalse(mCoordinator.wouldShow(mProfile));
    }

    @Test
    public void testGlicTooltip_HiddenGlicButton_DoesNotShow() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        mBottomBarView.setButtonVisibility(ActionId.GLIC, false);

        triggerShowGlicTooltip();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_TrackerWouldNotTrigger_DoesNotCallShouldTrigger() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES))
                .thenReturn(false);

        triggerShowGlicTooltip();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_WaitsForGlicLayout() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setGlicTooltipCanTrigger();
        mGlicBtn.getTargetView().layout(0, 0, 0, 0);

        triggerShowGlicTooltip();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);

        mGlicBtn.getTargetView().layout(0, 0, 100, 100);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_CancelsPendingLayoutOnHide() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setGlicTooltipCanTrigger();
        mGlicBtn.getTargetView().layout(0, 0, 0, 0);

        triggerShowGlicTooltip();
        assertNull(mCoordinator.getCurrentTooltipForTesting());

        mCoordinator.onBottomBarHidden();
        mGlicBtn.getTargetView().layout(0, 0, 100, 100);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_IncognitoTabOnLayoutRetry_DoesNotShow() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setGlicTooltipCanTrigger();
        mGlicBtn.getTargetView().layout(0, 0, 0, 0);

        triggerShowGlicTooltip();

        when(mTab.isOffTheRecord()).thenReturn(true);
        mGlicBtn.getTargetView().layout(0, 0, 100, 100);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_WaitsForTrackerInitialization() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        triggerShowGlicTooltip();

        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());
        assertNull(mCoordinator.getCurrentTooltipForTesting());

        when(mTracker.isInitialized()).thenReturn(true);
        setGlicTooltipCanTrigger();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testGlicTooltip_ProfileShutdownBeforeCallback_DoesNotAccessTracker() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        when(mProfile.shutdownStarted()).thenReturn(true);
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker, never()).wouldTriggerHelpUi(any());
        verify(mTracker, never()).wouldTriggerHelpUi(any(), any());
        verify(mTracker, never()).shouldTriggerHelpUi(any(), any());
        assertNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testGlicTooltip_ProfileAlreadyShuttingDown_DoesNotQueryTracker() {
        setupForShow();
        boolean[] profileShuttingDown = {true};
        useShutdownAssertingProfileSupplier(profileShuttingDown);
        allowTooltipsToShowInRobolectric();
        when(mProfile.shutdownStarted()).thenReturn(true);

        triggerShowGlicTooltip();

        verifyNoInteractions(mTracker);
        assertNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testGlicTooltip_ProfileShutdownBeforeLayoutRetry_DoesNotShow() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES))
                .thenReturn(true);
        mGlicBtn.getTargetView().layout(0, 0, 0, 0);

        triggerShowGlicTooltip();
        clearInvocations(mTracker);

        when(mProfile.shutdownStarted()).thenReturn(true);
        mGlicBtn.getTargetView().layout(0, 0, 100, 100);
        mBottomBarView.getViewTreeObserver().dispatchOnGlobalLayout();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verifyNoInteractions(mTracker);
    }

    @Test
    public void testGlicTooltip_ProfileChangedBeforeCallback_DoesNotShowForStaleProfile() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        mProfile = TestProfile.createRegular("Profile 1");
        mProfileSupplier.set(mProfile);
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never()).wouldTriggerHelpUi(any());
        verify(mTracker, never()).wouldTriggerHelpUi(any(), any());
        verify(mTracker, never()).shouldTriggerHelpUi(any(), any());
    }

    @Test
    public void testGlicTooltip_ProfileChangedWhilePendingInit_RegistersForNewProfile() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        mProfile = TestProfile.createRegular("Profile 1");
        mProfileSupplier.set(mProfile);
        triggerShowGlicTooltip();
        verify(mTracker, times(2)).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        List<Callback<Boolean>> callbacks = mInitializedCallbackCaptor.getAllValues();
        setGlicTooltipCanTrigger();
        callbacks.get(0).onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(mCoordinator.getCurrentTooltipForTesting());

        callbacks.get(1).onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testGlicTooltip_HiddenAndReshownBeforeFirstCallback_IgnoresStaleCallback() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        mCoordinator.onBottomBarHidden();
        triggerShowGlicTooltip();
        verify(mTracker, times(2)).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        List<Callback<Boolean>> callbacks = mInitializedCallbackCaptor.getAllValues();
        setGlicTooltipCanTrigger();
        callbacks.get(0).onResult(false);
        callbacks.get(1).onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
    }

    @Test
    public void testGlicTooltip_SynchronousInitCallbackWhileUninitialized_DoesNotRecurse() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);
        setGlicTooltipCanTrigger();
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(0);
                            callback.onResult(true);
                            return null;
                        })
                .when(mTracker)
                .addOnInitializedCallback(any());

        triggerShowGlicTooltip();

        verify(mTracker).addOnInitializedCallback(any());
        assertNotNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker)
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_NullTabOnTrackerInit_DoesNotShow() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        mTab = null;
        when(mTracker.isInitialized()).thenReturn(true);
        setGlicTooltipCanTrigger();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_PendingOptInTooltipsAfterInit_DoesNotShow() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        when(mTracker.isInitialized()).thenReturn(true);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS))
                .thenReturn(true);
        setGlicTooltipCanTrigger();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_CancelsPendingTrackerInitOnHide() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        when(mTracker.isInitialized()).thenReturn(false);

        triggerShowGlicTooltip();
        verify(mTracker).addOnInitializedCallback(mInitializedCallbackCaptor.capture());

        mCoordinator.onBottomBarHidden();
        when(mTracker.isInitialized()).thenReturn(true);
        setGlicTooltipCanTrigger();
        mInitializedCallbackCaptor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    public void testGlicTooltip_IgnoredWhileBubbleShowing() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        setGlicTooltipCanTrigger();
        triggerShow();

        triggerShowGlicTooltip();

        assertTrue(isBubbleShowing());
        assertNull(mCoordinator.getCurrentTooltipForTesting());
        verify(mTracker, never())
                .wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
        verify(mTracker, never())
                .shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_gemini_focused/true")
    public void testOnboardingGeminiBubble_NotifiesGlicShownEvent() {
        setupForShow();
        triggerShow();

        verify(mTracker).notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
    }

    @Test
    public void testOnboardingErgonomicsBubble_DoesNotNotifyGlicShownEventBeforeTour() {
        setupForShow();
        triggerShow();

        verify(mTracker, never())
                .notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
    }

    @Test
    public void testTooltipTour_ShowsGlicTooltip_NotifiesGlicShownEvent() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        triggerShow();

        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker).notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
    }

    @Test
    public void testTooltipTour_GlicHidden_DoesNotNotifyGlicShownEvent() {
        setupForShow();
        allowTooltipsToShowInRobolectric();
        mBottomBarView.setButtonVisibility(ActionId.GLIC, false);
        triggerShow();

        mCoordinator.getBubbleViewForTesting().findViewById(R.id.positive_button).performClick();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTracker, never())
                .notifyEvent(EventConstants.ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN);
    }

    private void setGlicTooltipCanTrigger() {
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(
                        FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
                        GLIC_TOOLTIP_PROPERTIES))
                .thenReturn(true);
    }

    private void triggerShowGlicTooltip() {
        mCoordinator.maybeShowGlicTooltip();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void setCoordinatorWithTrackingControlContainer(
            List<View.OnLayoutChangeListener> addedListeners,
            List<View.OnLayoutChangeListener> activeListeners) {
        FrameLayout trackingControlContainer =
                new FrameLayout(mContext) {
                    @Override
                    public void addOnLayoutChangeListener(OnLayoutChangeListener listener) {
                        addedListeners.add(listener);
                        activeListeners.add(listener);
                        super.addOnLayoutChangeListener(listener);
                    }

                    @Override
                    public void removeOnLayoutChangeListener(OnLayoutChangeListener listener) {
                        activeListeners.remove(listener);
                        super.removeOnLayoutChangeListener(listener);
                    }
                };
        if (mCoordinator != null) mCoordinator.destroy();
        mCoordinator =
                new BottomBarEducationCoordinator(
                        mScrimManager,
                        mVisibilityManager,
                        trackingControlContainer,
                        (View) mBottomBarView.getParent(),
                        mBottomBarView,
                        mProfileSupplier,
                        () -> mTab);
    }

    private void installBadTokenPopupWindowFactory() {
        UiWidgetFactory originalFactory = UiWidgetFactory.getInstance();
        UiWidgetFactory.setInstance(
                new UiWidgetFactory() {
                    @Override
                    public ChromePopupWindow createPopupWindow(Context context) {
                        return new ChromePopupWindow(context) {
                            private boolean mShowing;

                            @Override
                            public void showAtLocation(View parent, int gravity, int x, int y) {
                                mShowing = true;
                                throw new WindowManager.BadTokenException("bad token");
                            }

                            @Override
                            public boolean isShowing() {
                                return mShowing;
                            }

                            @Override
                            public void dismiss() {
                                mShowing = false;
                                super.dismiss();
                            }
                        };
                    }
                });
        ResettersForTesting.register(() -> UiWidgetFactory.setInstance(originalFactory));
    }

    private void installPopupWindowUpdateCounter(int[] updateCount) {
        UiWidgetFactory originalFactory = UiWidgetFactory.getInstance();
        UiWidgetFactory.setInstance(
                new UiWidgetFactory() {
                    @Override
                    public ChromePopupWindow createPopupWindow(Context context) {
                        return new ChromePopupWindow(context) {
                            @Override
                            public void update(int x, int y, int width, int height) {
                                super.update(x, y, width, height);
                                updateCount[0]++;
                            }
                        };
                    }
                });
        ResettersForTesting.register(() -> UiWidgetFactory.setInstance(originalFactory));
    }

    private @DefaultPinState int readPinState() {
        return BottomBarConfigUtils.getPrefs(mProfile)
                .readInt(ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE, DefaultPinState.NONE);
    }

    private void writePinState(@DefaultPinState int state) {
        BottomBarConfigUtils.getPrefs(mProfile)
                .writeInt(ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE, state);
    }
}
