// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationPermissionGrantSource;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.Set;

/** Unit tests for {@link ActorNotificationEnablingTaskObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActorNotificationEnablingTaskObserverTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final int TASK_ID = 101;
    private static final int TASK_ID_2 = 102;
    private static final int TAB_ID = 10;

    @Mock private Profile mProfile;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private ActorTask mActorTask;
    @Mock private ActorNotificationEnablingMessageController mMessageController;

    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private ActorNotificationEnablingTaskObserver mObserver;

    @Before
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(mActorTask);
        when(mActorTask.isCompleted()).thenReturn(false);
        when(mActorTask.getTabs()).thenReturn(Set.of(TAB_ID));
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);

        mProfileSupplier = ObservableSuppliers.createMonotonic(mProfile);
        mTabModelSelectorSupplier = ObservableSuppliers.createMonotonic(mTabModelSelector);
        mObserver =
                new ActorNotificationEnablingTaskObserver(
                        mProfileSupplier, mTabModelSelectorSupplier, mMessageController);
    }

    @After
    public void tearDown() {
        mObserver.destroy();
        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testTaskStart_TriggersOncePerTaskAndDismissesOnComplete() {
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.CREATED);
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.REFLECTING);

        verify(mMessageController, times(1)).maybeShowMessageForTask(TASK_ID);

        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        verify(mMessageController).dismissMessageForTask(TASK_ID);
    }

    @Test
    public void testTaskStart_OtherWindow_DoesNotTrigger() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        verify(mMessageController, never()).maybeShowMessageForTask(anyInt());
    }

    @Test
    public void testTaskStart_NonRunning_DoesNotTrigger() {
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.PAUSED_BY_USER);

        verify(mMessageController, never()).maybeShowMessageForTask(anyInt());
    }

    @Test
    public void testLateProfileArrival_RegistersObserverAndTriggers() {
        SettableMonotonicObservableSupplier<Profile> lateProfileSupplier =
                ObservableSuppliers.createMonotonic();
        ActorNotificationEnablingTaskObserver lateObserver =
                new ActorNotificationEnablingTaskObserver(
                        lateProfileSupplier, mTabModelSelectorSupplier, mMessageController);

        lateProfileSupplier.set(mProfile);
        verify(mActorKeyedService).addObserver(lateObserver);

        lateObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        verify(mMessageController).maybeShowMessageForTask(TASK_ID);

        lateObserver.destroy();
        verify(mActorKeyedService).removeObserver(lateObserver);
    }

    @Test
    public void testDifferentTaskCanReShowAfterFirstCompletes() {
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        when(mActorKeyedService.getTask(TASK_ID_2)).thenReturn(mActorTask);

        mObserver.onTaskStateChanged(TASK_ID_2, ActorTaskState.ACTING);
        verify(mMessageController).maybeShowMessageForTask(TASK_ID);
        verify(mMessageController).maybeShowMessageForTask(TASK_ID_2);
    }

    @Test
    public void testDestroy_RemovesObserver() {
        mObserver.destroy();

        verify(mActorKeyedService).removeObserver(mObserver);
    }

    @Test
    public void testConstructorAndDestroy_SetAndClearMessageObserver() {
        verify(mMessageController).setObserver(mObserver);

        mObserver.destroy();

        verify(mMessageController).removeObserver(mObserver);
    }

    @Test
    public void testPermissionGrantedDuringTask_RecordsEnablingMessageSource() {
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_GRANTED_DURING_TASK_SOURCE,
                        ActorNotificationPermissionGrantSource.ENABLING_MESSAGE);

        mObserver.onPermissionGrantedForTask(TASK_ID);

        watcher.assertExpected();
    }

    @Test
    public void testPermissionGrantedAfterTaskCompleted_DoesNotRecord() {
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        verify(mMessageController).maybeShowMessageForTask(TASK_ID);
        mObserver.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics
                                        .ACTOR_NOTIFICATION_PERMISSION_GRANTED_DURING_TASK_SOURCE)
                        .build();

        mObserver.onPermissionGrantedForTask(TASK_ID);

        watcher.assertExpected();
    }

    @Test
    public void testPermissionGrantedForUnhandledTask_DoesNotRecord() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics
                                        .ACTOR_NOTIFICATION_PERMISSION_GRANTED_DURING_TASK_SOURCE)
                        .build();

        mObserver.onPermissionGrantedForTask(TASK_ID);

        watcher.assertExpected();
    }
}
