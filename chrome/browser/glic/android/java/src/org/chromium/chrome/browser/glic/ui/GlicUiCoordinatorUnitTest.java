// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.same;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.os.Build;
import android.view.ViewStub;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationOptInEligibility;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationEnablingMessageController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationEnablingTaskObserver;
import org.chromium.chrome.browser.actor.ui.ActorOverlayCoordinator;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandlerRegistry;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessagesFactory;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.AndroidPermissionDelegate;

import java.util.Set;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link GlicUiCoordinator} actor external-trigger snackbar notifications. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicUiCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ManagedMessageDispatcher mMessageDispatcher;

    private TestActivity mActivity;
    private ActivityWindowAndroid mWindowAndroid;
    private GlicUiCoordinator mGlicUiCoordinator;

    @Before
    public void setUp() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
                        });
        mWindowAndroid =
                new ActivityWindowAndroid(
                        mActivity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(mActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ false);
        MessagesFactory.attachMessageDispatcher(mWindowAndroid, mMessageDispatcher);
    }

    @After
    public void tearDown() {
        if (mGlicUiCoordinator != null) {
            mGlicUiCoordinator.destroy();
            mGlicUiCoordinator = null;
        }
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
        ActorKeyedServiceFactory.setForTesting(null);
        mWindowAndroid.destroy();
    }

    private GlicUiCoordinator createGlicUiCoordinator() {
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        when(tabModelSelector.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.alwaysNull());
        return new GlicUiCoordinator(
                mActivity,
                mWindowAndroid,
                ObservableSuppliers.alwaysNull(),
                ObservableSuppliers.createNonNull(tabModelSelector),
                mock(BrowserControlsVisibilityManager.class),
                mock(FloatingPillLayer.class),
                mock(TabObscuringHandler.class),
                mSnackbarManager,
                mock(BackPressHandlerRegistry.class),
                ObservableSuppliers.alwaysNull(),
                new ViewStub(mActivity),
                mock(ActivityLifecycleDispatcher.class),
                ObservableSuppliers.createNonNull(false),
                /* sideUiStateProvider= */ null);
    }

    @Test
    public void testOnPendingActorTaskTrigger_ShowsPreparingSnackbarWhenAttached() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mGlicUiCoordinator = createGlicUiCoordinator();
        assertSame(mGlicUiCoordinator, GlicUiCoordinator.from(mWindowAndroid));

        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        assertEquals(
                mActivity.getString(R.string.actor_notification_title_preparing_to_start_task),
                snackbarCaptor.getValue().getTextForTesting());
    }

    @Test
    public void testOnPendingActorTaskTrigger_AcceptRefreshesAndKeepsPreparingSnackbar() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mGlicUiCoordinator = createGlicUiCoordinator();

        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);
        verify(mSnackbarManager).showSnackbar(any());
        clearInvocations(mSnackbarManager);

        ShadowLooper.idleMainLooper(1, TimeUnit.MINUTES);
        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);

        ShadowLooper.idleMainLooper(1, TimeUnit.MINUTES);
        verify(mSnackbarManager, never()).dismissSnackbars(any());
        verify(mSnackbarManager, never()).showSnackbar(any());

        ShadowLooper.idleMainLooper(1, TimeUnit.MINUTES);
        verify(mSnackbarManager).dismissSnackbars(any());
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testOnPendingActorTaskFailed_ShowsErrorSnackbar() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mGlicUiCoordinator = createGlicUiCoordinator();

        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);
        verify(mSnackbarManager).showSnackbar(any());
        clearInvocations(mSnackbarManager);

        GlicUiCoordinator.onPendingActorTaskFailed(mWindowAndroid);

        verify(mSnackbarManager).dismissSnackbars(any());
        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        assertEquals(
                mActivity.getString(R.string.actor_task_list_bubble_row_failed_task_subtitle),
                snackbarCaptor.getValue().getTextForTesting());
        assertEquals(
                mActivity.getString(R.string.actor_snackbar_back_to_gemini),
                snackbarCaptor.getValue().getActionText());
    }

    @Test
    public void testOnPendingActorTaskFailed_NoOpWithoutPriorTrigger() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mGlicUiCoordinator = createGlicUiCoordinator();

        GlicUiCoordinator.onPendingActorTaskFailed(mWindowAndroid);

        verify(mSnackbarManager, never()).dismissSnackbars(any());
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testStaticNotifications_NoOpAfterGlicUiCoordinatorDestroyed() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);
        mGlicUiCoordinator = createGlicUiCoordinator();
        mGlicUiCoordinator.destroy();
        mGlicUiCoordinator = null;
        assertNull(GlicUiCoordinator.from(mWindowAndroid));

        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);
        GlicUiCoordinator.onPendingActorTaskFailed(mWindowAndroid);

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testStaticNotifications_NoOpWhenUnattached() {
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);

        GlicUiCoordinator.onPendingActorTaskTrigger(mWindowAndroid);
        GlicUiCoordinator.onPendingActorTaskFailed(mWindowAndroid);

        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    @EnableFeatures({
        ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE,
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
    })
    public void testNotificationEnablingObserver_TriggerDismissesMessageAndDestroy() {
        ActorKeyedService actorService = mock(ActorKeyedService.class);
        ActorNotificationEnablingTaskObserver taskObserver =
                createCoordinatorWithEligibleMessage(actorService);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                                ActorNotificationOptInEligibility.ELIGIBLE,
                                2)
                        .build();
        taskObserver.onTaskStateChanged(101, ActorTaskState.ACTING);
        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher)
                .enqueueWindowScopedMessage(messageCaptor.capture(), /* highPriority= */ eq(false));

        mGlicUiCoordinator.onPendingActorTaskTrigger();
        verify(mMessageDispatcher)
                .dismissMessage(
                        same(messageCaptor.getValue()), eq(DismissReason.DISMISSED_BY_FEATURE));

        // The pending trigger only clears the visible message, so the task it starts can still
        // prompt.
        clearInvocations(mMessageDispatcher);
        taskObserver.onTaskStateChanged(102, ActorTaskState.ACTING);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), eq(false));
        watcher.assertExpected();

        mGlicUiCoordinator.destroy();
        mGlicUiCoordinator = null;
        verify(actorService).removeObserver(taskObserver);
        assertNull(ActorNotificationEnablingMessageController.from(mWindowAndroid));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    @EnableFeatures({
        ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE,
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
    })
    public void testNotificationEnablingMessageFullyVisible_ObscuresTakeOverButton() {
        ActorNotificationEnablingTaskObserver taskObserver =
                createCoordinatorWithEligibleMessage(mock(ActorKeyedService.class));
        taskObserver.onTaskStateChanged(101, ActorTaskState.ACTING);
        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));
        ActorOverlayCoordinator overlayCoordinator =
                mGlicUiCoordinator.getActorOverlayCoordinatorForTesting();
        assertFalse(overlayCoordinator.isTakeOverTaskButtonObscuredForTesting());

        messageCaptor.getValue().get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertTrue(overlayCoordinator.isTakeOverTaskButtonObscuredForTesting());

        messageCaptor
                .getValue()
                .get(MessageBannerProperties.ON_DISMISSED)
                .onResult(DismissReason.TIMER);
        assertFalse(overlayCoordinator.isTakeOverTaskButtonObscuredForTesting());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    @EnableFeatures({
        ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE,
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
    })
    public void
            testDestroyWhileNotificationEnablingMessageVisible_DoesNotUnobscureTakeOverButton() {
        ActorNotificationEnablingTaskObserver taskObserver =
                createCoordinatorWithEligibleMessage(mock(ActorKeyedService.class));
        taskObserver.onTaskStateChanged(101, ActorTaskState.ACTING);
        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));
        messageCaptor.getValue().get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        ActorOverlayCoordinator overlayCoordinator =
                mGlicUiCoordinator.getActorOverlayCoordinatorForTesting();
        assertTrue(overlayCoordinator.isTakeOverTaskButtonObscuredForTesting());

        mGlicUiCoordinator.destroy();
        mGlicUiCoordinator = null;

        assertTrue(overlayCoordinator.isTakeOverTaskButtonObscuredForTesting());
    }

    // Creates the coordinator for a window where the opt-in message is eligible, and returns the
    // task observer it registered with {@code actorService}. Task 101 and 102 act in this window.
    private ActorNotificationEnablingTaskObserver createCoordinatorWithEligibleMessage(
            ActorKeyedService actorService) {
        Profile profile = mock(Profile.class);
        when(profile.getOriginalProfile()).thenReturn(profile);
        GlicEnabling.Natives glicEnablingJni = mock(GlicEnabling.Natives.class);
        when(glicEnablingJni.isEnabledForProfile(profile)).thenReturn(true);
        GlicEnablingJni.setInstanceForTesting(glicEnablingJni);
        AndroidPermissionDelegate permissionDelegate = mock(AndroidPermissionDelegate.class);
        when(permissionDelegate.canRequestPermission(Manifest.permission.POST_NOTIFICATIONS))
                .thenReturn(true);
        mWindowAndroid.setAndroidPermissionDelegate(permissionDelegate);
        ActorKeyedServiceFactory.setForTesting(actorService);

        ActorTask task = mock(ActorTask.class);
        when(task.isCompleted()).thenReturn(false);
        when(task.getTabs()).thenReturn(Set.of(10));
        when(actorService.getTask(101)).thenReturn(task);
        when(actorService.getTask(102)).thenReturn(task);

        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        when(tabModelSelector.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.alwaysNull());
        when(tabModelSelector.getTabById(10)).thenReturn(mock(Tab.class));

        mGlicUiCoordinator =
                new GlicUiCoordinator(
                        mActivity,
                        mWindowAndroid,
                        ObservableSuppliers.createMonotonic(profile),
                        ObservableSuppliers.createNonNull(tabModelSelector),
                        mock(BrowserControlsVisibilityManager.class),
                        mock(FloatingPillLayer.class),
                        mock(TabObscuringHandler.class),
                        mSnackbarManager,
                        mock(BackPressHandlerRegistry.class),
                        ObservableSuppliers.alwaysNull(),
                        new ViewStub(mActivity),
                        mock(ActivityLifecycleDispatcher.class),
                        ObservableSuppliers.createNonNull(false),
                        /* sideUiStateProvider= */ null);

        assertNotNull(ActorNotificationEnablingMessageController.from(mWindowAndroid));
        ArgumentCaptor<ActorKeyedService.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorKeyedService.Observer.class);
        verify(actorService, atLeastOnce()).addObserver(observerCaptor.capture());
        ActorNotificationEnablingTaskObserver taskObserver =
                observerCaptor.getAllValues().stream()
                        .filter(ActorNotificationEnablingTaskObserver.class::isInstance)
                        .map(ActorNotificationEnablingTaskObserver.class::cast)
                        .findFirst()
                        .orElseThrow();
        return taskObserver;
    }
}
