// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.accessibility;

import static com.google.common.truth.Truth.assertThat;

import android.accessibilityservice.AccessibilityServiceInfo;
import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.provider.Settings;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;

import com.google.common.collect.ImmutableSet;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.MockitoAnnotations;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowAccessibilityManager;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSettings;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.ui.accessibility.AccessibilityStateJUnitTestHelper.BuilderForTests;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {AccessibilityStateJUnitTestHelper.ShadowAccessibilityServiceInfo.class})
public class AccessibilityStateTest {
    private static final String EVENT_TYPE_MASK_ERROR =
            "Conversion of event masks to event types not correct.";

    private static final int MOCK_EVENT_TYPE_MASK =
            AccessibilityEvent.TYPE_VIEW_CLICKED
                    | AccessibilityEvent.TYPE_VIEW_FOCUSED
                    | AccessibilityEvent.TYPE_VIEW_TEXT_CHANGED
                    | AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED;

    private static final int MOCK_FLAG_TYPE_MASK =
            AccessibilityServiceInfo.DEFAULT
                    | AccessibilityServiceInfo.FLAG_REQUEST_TOUCH_EXPLORATION_MODE
                    | AccessibilityServiceInfo.FLAG_REQUEST_ENHANCED_WEB_ACCESSIBILITY
                    | AccessibilityServiceInfo.FLAG_REPORT_VIEW_IDS
                    | AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;

    private static final int MOCK_CAPABILITY_TYPE_MASK =
            AccessibilityServiceInfo.CAPABILITY_CAN_RETRIEVE_WINDOW_CONTENT;

    private Context mContext;
    private AccessibilityStateDelegateImpl mDelegate;
    @Mock private AccessibilityState.Natives mAccessibilityStateNatives;
    private AutoCloseable mCloseableMocks;

    @Before
    public void setUp() {
        mCloseableMocks = MockitoAnnotations.openMocks(this);
        AccessibilityStateJni.setInstanceForTesting(mAccessibilityStateNatives);
        mContext = RuntimeEnvironment.getApplication();
        mDelegate = (AccessibilityStateDelegateImpl) AccessibilityState.getDelegate();

        // Reset all flags to empty/default state.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, new ArrayList<>());
        mDelegate.updateAccessibilityServices();
        Mockito.clearInvocations(mAccessibilityStateNatives);
    }

    @After
    public void tearDown() throws Exception {
        mCloseableMocks.close();
        AccessibilityState.setDelegateForTesting(null);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private AccessibilityServiceInfo createPasswordManagerServiceInfoWithFlags(int flags) {
        return createPasswordManagerServiceInfoBuilderWithFlags(flags).build();
    }

    private BuilderForTests createPasswordManagerServiceInfoBuilderWithFlags(int flags) {
        return new BuilderForTests()
                .setCapabilities(
                        AccessibilityStateDelegateImpl.PASSWORD_MANAGER_CAPABILITY_TYPE_MASK)
                .setEventTypes(AccessibilityStateDelegateImpl.PASSWORD_MANAGER_EVENT_TYPE_MASK)
                .setFlags(flags);
    }

    private void initializeAccessibilityState() {
        AccessibilityState.initializeOnStartup(
                new ApplicationStatusAccessibilityStateVisibilityManager());
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void simulateActivityStateChange(
            Activity activity,
            @ActivityState int activityState,
            @ApplicationState int expectedApplicationState) {
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                activity, activityState, expectedApplicationState);
        // The activity moving to the foreground or the background triggers
        // ApplicationStateDelegateImpl background tasks. Run them.
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void simulateActivityStateChangeDontWaitForBackgroundTasks(
            Activity activity,
            @ActivityState int activityState,
            @ApplicationState int expectedApplicationState) {
        ApplicationStatus.onStateChangeForTesting(activity, activityState);
        assertThat(ApplicationStatus.getStateForApplication()).isEqualTo(expectedApplicationState);
    }

    private void setOsFontWeightAdjustment(int newFontWeightAdjustment) {
        Configuration configDelta = new Configuration();
        configDelta.fontWeightAdjustment = newFontWeightAdjustment;
        Configuration config = mContext.getResources().getConfiguration();
        config.updateFrom(configDelta);
    }

    @Test
    public void testSimpleString() {
        String inputString = "placeholder";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(1, response.size());
        Assert.assertEquals("placeholder", response.get(0));
    }

    @Test
    public void testBadInput() {
        String inputString = "placeholder:::";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(1, response.size());
        Assert.assertEquals("placeholder", response.get(0));
    }

    @Test
    public void testComplexString() {
        String inputString = "com.google.placeholder.test/com.test.google";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(1, response.size());
        Assert.assertEquals("com.google.placeholder.test/com.test.google", response.get(0));
    }

    @Test
    public void testMultipleSimpleStrings() {
        String inputString = "placeholder:foo:bar";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(3, response.size());
        Assert.assertEquals("placeholder", response.get(0));
        Assert.assertEquals("foo", response.get(1));
        Assert.assertEquals("bar", response.get(2));
    }

    @Test
    public void testMulitpleComplexStrings() {
        String inputString =
                "com.google.placeholder.test/com.test.google:"
                        + "placeholder:com.google.test/.classname:com.google.test/test.google";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(4, response.size());
        Assert.assertEquals("com.google.placeholder.test/com.test.google", response.get(0));
        Assert.assertEquals("placeholder", response.get(1));
        Assert.assertEquals("com.google.test/.classname", response.get(2));
        Assert.assertEquals("com.google.test/test.google", response.get(3));
    }

    @Test
    public void testMulitpleComplexStringsIncludingBadInput() {
        String inputString =
                "com.google.placeholder.test/com.test.google:"
                        + "placeholder::::com.google.test/.classname:::com.google.test/test.google";
        List<String> response =
                AccessibilityStateDelegateImpl.getCanonicalizedEnabledServiceNames(inputString);

        Assert.assertNotNull(response);
        Assert.assertFalse(response.isEmpty());
        Assert.assertEquals(4, response.size());
        Assert.assertEquals("com.google.placeholder.test/com.test.google", response.get(0));
        Assert.assertEquals("placeholder", response.get(1));
        Assert.assertEquals("com.google.test/.classname", response.get(2));
        Assert.assertEquals("com.google.test/test.google", response.get(3));
    }

    @Test
    public void testEnabledServices() {
        String enabledServices = "placeholder:services";
        AccessibilityServiceInfo service1 = new BuilderForTests().setId("placeholder").build();
        AccessibilityServiceInfo service2 = new BuilderForTests().setId("services").build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(service1, service2));

        Assert.assertEquals(enabledServices, mDelegate.getEnabledServiceString(mContext));
    }

    @Test
    public void testRunningServices() {
        AccessibilityServiceInfo service1 = new AccessibilityServiceInfo();
        AccessibilityServiceInfo service2 = new AccessibilityServiceInfo();
        List<AccessibilityServiceInfo> serviceInfoList = new ArrayList<>();
        serviceInfoList.add(service1);
        serviceInfoList.add(service2);
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, serviceInfoList);

        List<AccessibilityServiceInfo> runningServices = mDelegate.getRunningServiceInfoList();
        Assert.assertNotNull(runningServices);
        Assert.assertFalse(runningServices.isEmpty());
        Assert.assertEquals(2, runningServices.size());
        Assert.assertEquals(service1, runningServices.get(0));
        Assert.assertEquals(service2, runningServices.get(1));
    }

    /** Test logic for converting event type masks to a list of relevant event types. */
    @Test
    public void testMaskToEventTypeConversion() {
        // Create some event masks with known outcomes.
        int serviceEventMaskEmpty = 0;
        int serviceEventMaskFull = Integer.MAX_VALUE;
        int serviceEventMaskTest =
                AccessibilityEvent.TYPE_VIEW_CLICKED
                        | AccessibilityEvent.TYPE_VIEW_LONG_CLICKED
                        | AccessibilityEvent.TYPE_VIEW_FOCUSED
                        | AccessibilityEvent.TYPE_VIEW_SCROLLED
                        | AccessibilityEvent.TYPE_VIEW_SELECTED
                        | AccessibilityEvent.TYPE_TOUCH_EXPLORATION_GESTURE_END;

        // Convert each mask to a set of eventTypes.
        AccessibilityServiceInfo serviceEmpty =
                new BuilderForTests().setEventTypes(serviceEventMaskEmpty).build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(serviceEmpty));
        mDelegate.updateAccessibilityServices();
        Set<Integer> outcomeEmpty = AccessibilityState.relevantEventTypesForCurrentServices();

        AccessibilityServiceInfo serviceFull =
                new BuilderForTests().setEventTypes(serviceEventMaskFull).build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(serviceFull));
        mDelegate.updateAccessibilityServices();
        Set<Integer> outcomeFull = AccessibilityState.relevantEventTypesForCurrentServices();

        AccessibilityServiceInfo serviceTest =
                new BuilderForTests().setEventTypes(serviceEventMaskTest).build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(serviceTest));
        mDelegate.updateAccessibilityServices();
        Set<Integer> outcomeTest = AccessibilityState.relevantEventTypesForCurrentServices();

        // Verify results.
        Assert.assertNotNull(EVENT_TYPE_MASK_ERROR, outcomeEmpty);
        Assert.assertTrue(EVENT_TYPE_MASK_ERROR, outcomeEmpty.isEmpty());

        Assert.assertNotNull(EVENT_TYPE_MASK_ERROR, outcomeFull);
        Assert.assertEquals(EVENT_TYPE_MASK_ERROR, 31, outcomeFull.size());

        Set<Integer> expectedTest =
                new HashSet<>(
                        Arrays.asList(
                                AccessibilityEvent.TYPE_VIEW_CLICKED,
                                AccessibilityEvent.TYPE_VIEW_LONG_CLICKED,
                                AccessibilityEvent.TYPE_VIEW_FOCUSED,
                                AccessibilityEvent.TYPE_VIEW_SCROLLED,
                                AccessibilityEvent.TYPE_VIEW_SELECTED,
                                AccessibilityEvent.TYPE_TOUCH_EXPLORATION_GESTURE_END));

        Assert.assertNotNull(EVENT_TYPE_MASK_ERROR, outcomeTest);
        Assert.assertEquals(EVENT_TYPE_MASK_ERROR, expectedTest, outcomeTest);
    }

    @Test
    public void testAreOnlyPasswordManagerFlagsRequested_empty() {
        Assert.assertFalse(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testAreOnlyPasswordManagerFlagsRequested_true() {
        AccessibilityServiceInfo passwordManagerService =
                createPasswordManagerServiceInfoWithFlags(
                        AccessibilityStateDelegateImpl.PASSWORD_MANAGER_FLAG_TYPE_MASK);
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(passwordManagerService));
        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testAreOnlyPasswordManagerFlagsRequested_missingFlags() {
        int flagsMask =
                AccessibilityServiceInfo.DEFAULT
                        | AccessibilityServiceInfo.FLAG_INCLUDE_NOT_IMPORTANT_VIEWS
                        | AccessibilityServiceInfo.FLAG_REQUEST_TOUCH_EXPLORATION_MODE;
        // Do not add the following to make sure we don't get false negatives:
        // | AccessibilityServiceInfo.FLAG_REQUEST_ENHANCED_WEB_ACCESSIBILITY
        // | AccessibilityServiceInfo.FLAG_REPORT_VIEW_IDS
        // | AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS;

        AccessibilityServiceInfo passwordManagerService =
                createPasswordManagerServiceInfoWithFlags(flagsMask);
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(passwordManagerService));
        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testAreOnlyPasswordManagerFlagsRequested_extraFlags() {
        int flagsMask =
                AccessibilityServiceInfo.DEFAULT
                        | AccessibilityServiceInfo.FLAG_INCLUDE_NOT_IMPORTANT_VIEWS
                        | AccessibilityServiceInfo.FLAG_REQUEST_TOUCH_EXPLORATION_MODE
                        | AccessibilityServiceInfo.FLAG_REQUEST_ENHANCED_WEB_ACCESSIBILITY
                        | AccessibilityServiceInfo.FLAG_REPORT_VIEW_IDS
                        | AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS
                        // Add extra flag to make sure we don't get false positives:
                        | AccessibilityServiceInfo.FLAG_ENABLE_ACCESSIBILITY_VOLUME;

        AccessibilityServiceInfo passwordManagerService =
                createPasswordManagerServiceInfoWithFlags(flagsMask);
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(passwordManagerService));
        mDelegate.updateAccessibilityServices();

        Assert.assertFalse(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testCalculateHeuristicState_Autofill_passwordManager() {
        AccessibilityServiceInfo myService =
                createPasswordManagerServiceInfoBuilderWithFlags(
                                AccessibilityStateDelegateImpl.PASSWORD_MANAGER_FLAG_TYPE_MASK)
                        .setId(AccessibilityState.AUTOFILL_COMPAT_ACCESSIBILITY_SERVICE_ID)
                        .build();
        startTestWithService(myService);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertFalse(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testCalculateHeuristicState_notAutofill_notPasswordManager() {
        AccessibilityServiceInfo myService =
                new BuilderForTests().setEventTypes(~0).setFlags(~0).setCapabilities(~0).build();
        startTestWithService(myService);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertFalse(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testCalculateHeuristicState_notAutofill_passwordManager() {
        AccessibilityServiceInfo myService =
                new BuilderForTests()
                        .setEventTypes(
                                AccessibilityStateDelegateImpl.PASSWORD_MANAGER_EVENT_TYPE_MASK)
                        .setFlags(AccessibilityStateDelegateImpl.PASSWORD_MANAGER_FLAG_TYPE_MASK)
                        .setCapabilities(
                                AccessibilityStateDelegateImpl
                                        .PASSWORD_MANAGER_CAPABILITY_TYPE_MASK)
                        .build();
        startTestWithService(myService);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertTrue(mDelegate.areOnlyPasswordManagerMasksRequested());
    }

    @Test
    public void testTogglingMisconfiguredAccessibilityServices() {
        // This service has the same config as Microsoft Authenticator during recent P0.
        AccessibilityServiceInfo errorProneService =
                new BuilderForTests()
                        .setEventTypes(MOCK_EVENT_TYPE_MASK)
                        .setFlags(MOCK_FLAG_TYPE_MASK)
                        .setCapabilities(MOCK_CAPABILITY_TYPE_MASK)
                        .build();

        // This service has the correct config for a password manager.
        AccessibilityServiceInfo properConfigService =
                new BuilderForTests()
                        .setEventTypes(MOCK_EVENT_TYPE_MASK)
                        .setFlags(MOCK_FLAG_TYPE_MASK)
                        .setCapabilities(
                                MOCK_CAPABILITY_TYPE_MASK
                                        | AccessibilityServiceInfo
                                                .CAPABILITY_CAN_REQUEST_TOUCH_EXPLORATION)
                        .build();

        startTestWithService(errorProneService);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        // Before P0 fix, this call would have (incorrectly) returned true.
        Assert.assertFalse(AccessibilityState.isTouchExplorationEnabled());

        // Now enable the proper config, and ensure we do not enter an infinite loop and that
        // we now show touch exploration as being enabled.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(properConfigService));

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertTrue(AccessibilityState.isTouchExplorationEnabled());
    }

    @Test
    public void testRelevantEventTypesUpdatedWhenServiceRegistered() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        // Check initial state.
        Assert.assertTrue(AccessibilityState.relevantEventTypesForCurrentServices().isEmpty());

        // Register new accessibility service.
        int newServiceEventMask =
                AccessibilityEvent.TYPE_VIEW_CLICKED | AccessibilityEvent.TYPE_VIEW_FOCUSED;
        AccessibilityServiceInfo newService =
                new BuilderForTests().setEventTypes(newServiceEventMask).build();
        startTestWithService(newService);
        RobolectricUtil.runAllBackgroundAndUi();

        Set<Integer> expectedEventTypes =
                ImmutableSet.of(
                        AccessibilityEvent.TYPE_VIEW_CLICKED, AccessibilityEvent.TYPE_VIEW_FOCUSED);
        Assert.assertEquals(
                expectedEventTypes, AccessibilityState.relevantEventTypesForCurrentServices());
    }

    /**
     * Test that AccessibilityState#getAnimatorDurationScale() uses the cached value if one is
     * available.
     */
    @Test
    @Config(shadows = {CountAnimatorDurationScaleShadowSettingsSecure.class})
    public void testPrefersReducedMotionUsesCachedValue() throws Exception {
        CountAnimatorDurationScaleShadowSettingsSecure.sNumAnimatorDurationGets = 0;

        Settings.Global.putFloat(
                mContext.getContentResolver(), Settings.Global.ANIMATOR_DURATION_SCALE, 14.0f);

        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(14.0f);
        // Should use cached value for second call
        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(14.0f);
        assertThat(CountAnimatorDurationScaleShadowSettingsSecure.sNumAnimatorDurationGets)
                .isEqualTo(1);

        CountAnimatorDurationScaleShadowSettingsSecure.sNumAnimatorDurationGets = 0;
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.CINNAMON_BUN)
    public void testWarmUpAppliesExtraStateWithoutNotifyingListeners() {
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 2.5f);
        Settings.Secure.putInt(
                contentResolver, Settings.Secure.ACCESSIBILITY_DISPLAY_INVERSION_ENABLED, 1);
        Settings.Secure.putInt(contentResolver, "high_text_contrast_enabled", 1);
        Settings.Secure.putInt(contentResolver, "accessibility_text_cursor_blink_interval_ms", 750);

        AccessibilityState.warmUp();
        RobolectricUtil.runAllBackgroundAndUi();

        // Mutate settings after warmUp() completes to verify getters return the warmed-up cache.
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 0.5f);
        Settings.Secure.putInt(
                contentResolver, Settings.Secure.ACCESSIBILITY_DISPLAY_INVERSION_ENABLED, 0);
        Settings.Secure.putInt(contentResolver, "high_text_contrast_enabled", 0);
        Settings.Secure.putInt(contentResolver, "accessibility_text_cursor_blink_interval_ms", 250);

        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(2.5f);
        assertThat(AccessibilityState.isDisplayInversionEnabled()).isTrue();
        assertThat(AccessibilityState.isHighContrastEnabled()).isTrue();
        assertThat(AccessibilityState.getTextCursorBlinkInterval()).isEqualTo(750);
        Mockito.verifyNoInteractions(mAccessibilityStateNatives);
    }

    @Test
    public void testWarmUpDoesNotOverwriteSynchronousRead() {
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 2.0f);
        Settings.Secure.putInt(
                contentResolver, Settings.Secure.ACCESSIBILITY_DISPLAY_INVERSION_ENABLED, 1);

        AccessibilityState.warmUp();
        // Run background read before the UI postback so the snapshot captures the stale values.
        RobolectricUtil.runOneBackgroundTask();

        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 3.0f);
        Settings.Secure.putInt(
                contentResolver, Settings.Secure.ACCESSIBILITY_DISPLAY_INVERSION_ENABLED, 0);
        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(3.0f);

        // Drain the pending warmUp() UI postback and verify it does not clobber the sync read.
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(3.0f);
        assertThat(AccessibilityState.isDisplayInversionEnabled()).isFalse();
    }

    @Test
    public void testWarmUpOneShotIgnoredAfterUnregister() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 2.0f);

        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        simulateActivityStateChange(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);

        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 4.0f);
        AccessibilityState.warmUp();
        RobolectricUtil.runAllBackgroundAndUi();

        // Mutate settings again; if warmUp() had run after unregistration, 4.0f would be cached.
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 5.0f);
        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(5.0f);
    }

    @Test
    public void testWarmUpIgnoredWhenUnregisteredBeforeInitializationCompletes() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 2.0f);

        AccessibilityState.warmUp();
        // Run background read before unregistering so the postback is queued with stale values.
        RobolectricUtil.runOneBackgroundTask();

        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        AccessibilityState.initializeOnStartup(
                new ApplicationStatusAccessibilityStateVisibilityManager());
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);

        // Run only the queued UI tasks before onObserversRegistered() executes so
        // mExtraStateInitialized is still false and the postback hits the generation check.
        ShadowLooper.idleMainLooper();

        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 3.0f);
        assertThat(AccessibilityState.getAnimatorDurationScale()).isWithin(0.1f).of(3.0f);

        RobolectricUtil.runAllBackgroundAndUi();
    }

    /** Test that Chromium ignores accessibility state changes when its in the background. */
    @Test
    public void testApplicationStateChange() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();

        // App starts out in foreground.
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        // Verify initial call from initializeOnStartup().
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(1))
                .onAnimatorDurationScaleChanged();

        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 14.0f);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Verify call after setting scale in foreground.
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(2))
                .onAnimatorDurationScaleChanged();

        // Move app to background, state changes should be ignored.
        simulateActivityStateChange(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 10.0f);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Verify no extra calls while in background.
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(2))
                .onAnimatorDurationScaleChanged();

        // Move app to foreground, state changes should be picked up by observers.
        simulateActivityStateChange(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(3))
                .onAnimatorDurationScaleChanged();
    }

    @Test
    public void testForegroundedThenImmediatelyBackgrounded() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();

        // App starts out in foreground.
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        // Verify initial call from initializeOnStartup().
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(1))
                .onAnimatorDurationScaleChanged();

        // Move app to background, then back to foreground. Observers should be registered.
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(2))
                .onAnimatorDurationScaleChanged();

        // Check that there are registered observers by modifying ANIMATOR_DURATION_SCALE.
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 14.0f);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(3))
                .onAnimatorDurationScaleChanged();

        // Move app to foreground then to the background. Observers should not be registered.
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(4))
                .onAnimatorDurationScaleChanged();

        // Check that there aren't any registered observers by modifying ANIMATOR_DURATION_SCALE.
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 15.0f);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(4))
                .onAnimatorDurationScaleChanged();
    }

    @Test
    public void testQueryStateWhileObserversBeingRegistered() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        ContentResolver contentResolver = mContext.getContentResolver();
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 2.0f);

        // App starts out in foreground.
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();
        Assert.assertEquals(2.0f, AccessibilityState.getAnimatorDurationScale(), 0.1f);

        // Move app to background, then back to foreground.
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        simulateActivityStateChangeDontWaitForBackgroundTasks(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        Settings.Global.putFloat(contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 14.0f);

        // Querying {@code getAnimatorDurationScale()} should either return the old
        // animator-duration scale value or return the new value.
        Assert.assertEquals(2.0f, AccessibilityState.getAnimatorDurationScale(), 0.1f);

        // After all background tasks have completed, querying {@code getAnimatorDurationScale()}
        // should return an updated value.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Assert.assertEquals(14.0f, AccessibilityState.getAnimatorDurationScale(), 0.1f);
    }

    /**
     * Test that Chromium updates the font weight setting when it is changed by the user when
     * Chromium is running. The font weight setting is special in that an observer is not registered
     * to observe changes.
     */
    @Config(sdk = Build.VERSION_CODES.S)
    @Test
    public void testApplicationStateChangeFontWeightAdjustment() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();

        // Set the initial state.
        setOsFontWeightAdjustment(0);
        mDelegate.updateAccessibilityServices();

        initializeAccessibilityState();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);

        // Check initial font weight.
        assertThat(AccessibilityState.getFontWeightAdjustment()).isEqualTo(0);

        // Simulate updating the font weight in Android settings while the app is in the background.
        simulateActivityStateChange(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);
        setOsFontWeightAdjustment(300);

        // Move app to foreground.
        simulateActivityStateChange(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        assertThat(AccessibilityState.getFontWeightAdjustment()).isEqualTo(300);

        // Simulate modifying the font weight in the settings app while Android OS is in multi
        // window mode.
        simulateActivityStateChange(
                mockActivity, ActivityState.PAUSED, ApplicationState.HAS_PAUSED_ACTIVITIES);
        setOsFontWeightAdjustment(400);
        simulateActivityStateChange(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        assertThat(AccessibilityState.getFontWeightAdjustment()).isEqualTo(400);
    }

    @Test
    public void testUninitialize() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();

        initializeAccessibilityState();

        // Verify initial call from initializeOnStartup().
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(1))
                .onAnimatorDurationScaleChanged();

        // Verify observer is notified when activity is resumed.
        ApplicationStatus.onStateChangeForTesting(mockActivity, ActivityState.PAUSED);
        ApplicationStatus.onStateChangeForTesting(mockActivity, ActivityState.RESUMED);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(2))
                .onAnimatorDurationScaleChanged();

        // Verify that observer is not notified when activity is resumed after uninitialization.
        AccessibilityState.setDelegateForTesting(null);
        ApplicationStatus.onStateChangeForTesting(mockActivity, ActivityState.PAUSED);
        ApplicationStatus.onStateChangeForTesting(mockActivity, ActivityState.RESUMED);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAccessibilityStateNatives, Mockito.times(2))
                .onAnimatorDurationScaleChanged();
    }

    private void startTestWithSamsungTalkbackService() {
        AccessibilityServiceInfo samsungService =
                new BuilderForTests()
                        .setId(
                                "com.samsung.android.accessibility.talkback/"
                                        + "com.samsung.android.marvin.talkback.TalkBackService")
                        .build();
        startTestWithService(samsungService);
    }

    @Test
    public void testIsSamsungTalkBackEnabled_true() {
        initializeAccessibilityState();
        startTestWithSamsungTalkbackService();

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());
        Assert.assertTrue(AccessibilityState.isKnownScreenReaderEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_true_delegateNotInitialized() {
        startTestWithSamsungTalkbackService();

        AccessibilityState.setDelegateForTesting(null);
        mDelegate = (AccessibilityStateDelegateImpl) AccessibilityState.getDelegate();
        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());

        AccessibilityState.setDelegateForTesting(null);
        mDelegate = (AccessibilityStateDelegateImpl) AccessibilityState.getDelegate();
        Assert.assertTrue(AccessibilityState.isKnownScreenReaderEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_shortId_true() {
        AccessibilityServiceInfo samsungService =
                new BuilderForTests()
                        .setId("com.samsung.android.accessibility.talkback/.TalkBackService")
                        .build();
        startTestWithService(samsungService);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());
        Assert.assertTrue(AccessibilityState.isKnownScreenReaderEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_false() {
        AccessibilityServiceInfo googleTalkBack =
                new BuilderForTests().setId(AccessibilityState.GOOGLE_TALKBACK_SERVICE_ID).build();
        startTestWithService(googleTalkBack);

        mDelegate.updateAccessibilityServices();

        Assert.assertTrue(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());
        Assert.assertTrue(AccessibilityState.isKnownScreenReaderEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_noServices() {
        Assert.assertFalse(AccessibilityState.isAnyAccessibilityServiceEnabled());
        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());
        Assert.assertFalse(AccessibilityState.isKnownScreenReaderEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_transitions() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        AccessibilityServiceInfo samsungService =
                new BuilderForTests()
                        .setId("com.samsung.android.accessibility.talkback/.TalkBackService")
                        .build();

        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());

        // Enabling Samsung TalkBack should transition state via observer.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(samsungService));
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());

        // Disabling Samsung TalkBack should transition state via observer.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, new ArrayList<>());
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_resumedUpdatesState() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        AccessibilityServiceInfo samsungService =
                new BuilderForTests()
                        .setId("com.samsung.android.accessibility.talkback/.TalkBackService")
                        .build();

        // Start with Samsung TalkBack enabled.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(samsungService));
        mDelegate.updateAccessibilityServices();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());

        // Move app to background.
        simulateActivityStateChange(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);

        // While in background, disable Samsung TalkBack.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, new ArrayList<>());

        // Resume app. State should be updated to the current (disabled) state on resume.
        simulateActivityStateChange(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);

        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());
    }

    @Test
    public void testIsSamsungTalkBackEnabled_resumedWithPollingUpdatesState() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).setup().get();
        AccessibilityServiceInfo samsungService =
                new BuilderForTests()
                        .setId("com.samsung.android.accessibility.talkback/.TalkBackService")
                        .build();

        // Start with Samsung TalkBack enabled.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(samsungService));
        mDelegate.updateAccessibilityServices();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);
        initializeAccessibilityState();

        Assert.assertTrue(AccessibilityState.isSamsungTalkBackEnabled());

        // Move app to background.
        simulateActivityStateChange(
                mockActivity, ActivityState.STOPPED, ApplicationState.HAS_STOPPED_ACTIVITIES);

        // While in background, disable Samsung TalkBack, but set mismatched settings string so
        // polling occurs.
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, new ArrayList<>());
        Settings.Secure.putString(
                mContext.getContentResolver(),
                Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES,
                "com.samsung.android.accessibility.talkback/.TalkBackService");

        // Resume app. Polling will be scheduled because running services disagree with enabled
        // services.
        simulateActivityStateChange(
                mockActivity, ActivityState.RESUMED, ApplicationState.HAS_RUNNING_ACTIVITIES);

        // Resolve the discrepancy so the subsequent poll succeeds.
        Settings.Secure.putString(
                mContext.getContentResolver(), Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES, "");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Assert.assertFalse(AccessibilityState.isSamsungTalkBackEnabled());
    }

    @Config(sdk = Build.VERSION_CODES.S)
    @Test
    public void testPrefersBoldText_normalization() {
        // Fresh delegate with no initializeOnStartup() or updateAccessibilityServices():
        // prefersBoldText() reads live from Configuration.
        AccessibilityState.setDelegateForTesting(null);
        Configuration config = mContext.getResources().getConfiguration();

        config.fontWeightAdjustment = 0;
        assertThat(AccessibilityState.prefersBoldText()).isFalse();

        config.fontWeightAdjustment = -100;
        assertThat(AccessibilityState.prefersBoldText()).isFalse();

        config.fontWeightAdjustment = 1;
        assertThat(AccessibilityState.prefersBoldText()).isTrue();

        config.fontWeightAdjustment = 300;
        assertThat(AccessibilityState.prefersBoldText()).isTrue();

        config.fontWeightAdjustment = Configuration.FONT_WEIGHT_ADJUSTMENT_UNDEFINED;
        assertThat(AccessibilityState.prefersBoldText()).isFalse();

        config.fontWeightAdjustment = 400;
        assertThat(AccessibilityState.prefersBoldText()).isTrue();
    }

    @Config(sdk = Build.VERSION_CODES.R)
    @Test
    public void testPrefersBoldText_preAndroidS() {
        assertThat(AccessibilityState.prefersBoldText()).isFalse();
    }

    @Test
    public void testIsInitialized() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).create().get();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);

        Assert.assertFalse(AccessibilityState.isInitialized());

        initializeAccessibilityState();
        Assert.assertTrue(AccessibilityState.isInitialized());

        mDelegate.uninitializeForTesting();
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertFalse(AccessibilityState.isInitialized());
    }

    @Test
    public void testTouchExplorationEnabledObserver() {
        Activity mockActivity = Robolectric.buildActivity(Activity.class).create().get();
        simulateActivityStateChange(
                mockActivity, ActivityState.STARTED, ApplicationState.HAS_RUNNING_ACTIVITIES);

        // Start with a service that can request touch exploration, before touch exploration mode is
        // active.
        AccessibilityServiceInfo startingService =
                new BuilderForTests()
                        .setId(AccessibilityState.GOOGLE_TALKBACK_SERVICE_ID)
                        .setCapabilities(
                                AccessibilityServiceInfo.CAPABILITY_CAN_REQUEST_TOUCH_EXPLORATION)
                        .build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(startingService));
        initializeAccessibilityState();
        Assert.assertFalse(AccessibilityState.isTouchExplorationEnabled());

        // Update only ShadowAccessibilityManager (without writing ENABLED_ACCESSIBILITY_SERVICES)
        // so that only the Settings.Secure.TOUCH_EXPLORATION_ENABLED observer can trigger an
        // update.
        AccessibilityServiceInfo activeService =
                new BuilderForTests()
                        .setId(AccessibilityState.GOOGLE_TALKBACK_SERVICE_ID)
                        .setCapabilities(
                                AccessibilityServiceInfo.CAPABILITY_CAN_REQUEST_TOUCH_EXPLORATION)
                        .setFlags(AccessibilityServiceInfo.FLAG_REQUEST_TOUCH_EXPLORATION_MODE)
                        .build();
        ShadowAccessibilityManager shadowManager =
                Shadows.shadowOf(
                        (AccessibilityManager)
                                mContext.getSystemService(Context.ACCESSIBILITY_SERVICE));
        shadowManager.setEnabledAccessibilityServiceList(List.of(activeService));
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertFalse(AccessibilityState.isTouchExplorationEnabled());

        Settings.Secure.putInt(
                mContext.getContentResolver(), Settings.Secure.TOUCH_EXPLORATION_ENABLED, 1);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertTrue(AccessibilityState.isTouchExplorationEnabled());
    }

    @Test
    public void testIsEventTypeRelevant() {
        Assert.assertFalse(
                AccessibilityState.isEventTypeRelevant(AccessibilityEvent.TYPE_VIEW_HOVER_ENTER));

        AccessibilityServiceInfo clickOnlyService =
                new BuilderForTests().setEventTypes(AccessibilityEvent.TYPE_VIEW_CLICKED).build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(clickOnlyService));
        mDelegate.updateAccessibilityServices();
        Assert.assertTrue(
                AccessibilityState.isEventTypeRelevant(AccessibilityEvent.TYPE_VIEW_CLICKED));
        Assert.assertFalse(
                AccessibilityState.isEventTypeRelevant(AccessibilityEvent.TYPE_VIEW_HOVER_ENTER));

        AccessibilityServiceInfo allEventsService =
                new BuilderForTests().setEventTypes(AccessibilityEvent.TYPES_ALL_MASK).build();
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(allEventsService));
        mDelegate.updateAccessibilityServices();
        Assert.assertTrue(
                AccessibilityState.isEventTypeRelevant(AccessibilityEvent.TYPE_VIEW_HOVER_ENTER));
    }

    private void startTestWithService(AccessibilityServiceInfo newService) {
        Assert.assertNotNull(newService);
        Assert.assertFalse(AccessibilityState.isAnyAccessibilityServiceEnabled());
        AccessibilityStateJUnitTestHelper.setEnabledAccessibilityServiceList(
                mContext, List.of(newService));
    }

    @Implements(Settings.Global.class)
    public static class CountAnimatorDurationScaleShadowSettingsSecure
            extends ShadowSettings.ShadowGlobal {
        public static int sNumAnimatorDurationGets;

        @Implementation
        protected static String getString(ContentResolver cr, String name) {
            if (Settings.Global.ANIMATOR_DURATION_SCALE.equals(name)) {
                ++sNumAnimatorDurationGets;
            }
            return ShadowSettings.ShadowGlobal.getString(cr, name);
        }
    }
}
