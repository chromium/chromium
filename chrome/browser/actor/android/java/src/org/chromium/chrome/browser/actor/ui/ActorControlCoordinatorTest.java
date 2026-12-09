// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicInstanceHelper;
import org.chromium.chrome.browser.glic.GlicInstanceHelperJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseComponentProvider.TabSelectionDelegate;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetPeekProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Tests for {@link ActorControlCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION})
public class ActorControlCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final int TASK_ID = 123;
    private static final int TAB_ID = 456;
    private static final String CONVERSATION_ID_1 = "conversation_1";
    private static final String CONVERSATION_ID_2 = "conversation_2";
    private static final String TASK_TITLE = "Test Task Title";
    private static final String CONVERSATION_TITLE_1 = "Test Conversation Title 1";
    private static final String CONVERSATION_TITLE_2 = "Test Conversation Title 2";

    @Mock private TabBottomSheetManager mTabBottomSheetManager;
    @Mock private Profile mProfile;
    @Mock private Profile mSecondaryProfile;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private ActorKeyedService mSecondaryActorKeyedService;
    @Mock private GlicInstanceHelper mGlicInstanceHelper;
    @Mock private GlicInstanceHelper mSecondaryGlicInstanceHelper;
    @Mock private GlicInstanceHelper.Natives mGlicInstanceHelperNatives;
    @Mock private Tab mTab;
    @Mock private Tab mSecondaryTab;
    @Mock private ActorTask mActorTask;
    @Mock private ActorTask mSecondaryActorTask;
    @Mock private TabSelectionDelegate mTabSelectionDelegate;
    @Mock private ActorControlStateTracker.Observer mStateObserver;

    private Activity mActivity;
    private ActorControlStateTracker mStateTracker;
    private ActorControlCoordinator mCoordinator;
    private PropertyModel mModel;
    private ActorControlMediator mMediator;
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private SettableNullableObservableSupplier<Tab> mTabSupplier;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        GlicInstanceHelperJni.setInstanceForTesting(mGlicInstanceHelperNatives);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mGlicInstanceHelperNatives.getForTab(mTab)).thenReturn(mGlicInstanceHelper);
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(true);
        when(mTabBottomSheetManager.isInPeekMode()).thenReturn(true);

        mProfileSupplier = ObservableSuppliers.createMonotonic();
        mTabSupplier = ObservableSuppliers.createNullable();

        mStateTracker = new ActorControlStateTracker(mProfileSupplier, mTabSupplier);
        mCoordinator =
                new ActorControlCoordinator(
                        mTabBottomSheetManager, mStateTracker, mTabSelectionDelegate);

        mModel = mCoordinator.getModel();
        mMediator = mCoordinator.getMediatorForTesting();

        ShadowLooper.idleMainLooper();
    }

    private void expectValidProfile() {
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(false);
    }

    private void expectValidGlicInstance1() {
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_1);
        when(mGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_1);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
    }

    private void expectValidGlicInstance2() {
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);
        when(mGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_2);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
    }

    private void expectValidActorTask() {
        when(mActorTask.getId()).thenReturn(TASK_ID);
        when(mActorTask.getTitle()).thenReturn(TASK_TITLE);
        when(mActorTask.getCurrentActionName()).thenReturn("");
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mActorTask.getLastActedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(mActorTask);
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(mActorTask));
        when(mGlicInstanceHelper.getTaskId()).thenReturn(TASK_ID);
    }

    private void setUpProfileSupplier() {
        expectValidProfile();
        expectValidGlicInstance1();
        mTabSupplier.set(mTab);
        mProfileSupplier.set(mProfile);
        ShadowLooper.idleMainLooper();
    }

    private void setUpProfileSupplierWithRunningTask() {
        expectValidProfile();
        expectValidGlicInstance1();
        mTabSupplier.set(mTab);
        expectValidActorTask();
        mProfileSupplier.set(mProfile);
        ShadowLooper.idleMainLooper();
    }

    private void assertModelPropertiesMatchState(PeekViewUiState state) {
        assertEquals(
                R.drawable.ic_spark_4c_16dp, mModel.get(TabBottomSheetPeekProperties.PEEK_ICON_ID));
        assertEquals(
                R.style.TextAppearance_TextAccentMediumThick_Primary,
                mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT_APPEARANCE_ID));
        assertEquals(
                state.descriptionResId,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT_ID));
        assertEquals(
                state.descriptionVisibility,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_VISIBILITY));
        assertEquals(
                state.buttonTextResId,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_TEXT_ID));
        assertEquals(
                state.buttonVisibility,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_VISIBILITY));
        assertEquals(
                state.buttonIconResId,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_ICON_ID));
        assertEquals(
                state.buttonBackgroundResId,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_BACKGROUND_TINT_ID));
        assertEquals(
                state.iconTintResId,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_ICON_TINT_ID));
        assertEquals(
                state.buttonHorizontalPaddingResId,
                mModel.get(TabBottomSheetPeekProperties.ACTION_BUTTON_HORIZONTAL_PADDING_ID));
    }

    private void performActorControlClick() {
        mModel.get(TabBottomSheetPeekProperties.ON_ACTION_BUTTON_CLICKED).run();
    }

    private void performPeekViewClick() {
        mModel.get(TabBottomSheetPeekProperties.ON_PEEK_VIEW_CLICKED).run();
    }

    private void performCloseClick() {
        mModel.get(TabBottomSheetPeekProperties.ON_CLOSE_CLICKED).run();
    }

    @Test
    public void testInitialization() {
        assertNotNull(mModel);
        assertNotNull(mModel.get(TabBottomSheetPeekProperties.ON_ACTION_BUTTON_CLICKED));
        assertNotNull(mModel.get(TabBottomSheetPeekProperties.ON_CLOSE_CLICKED));
    }

    @Test
    public void testSetContent_ActingState() {
        expectValidProfile();
        expectValidActorTask();
        mProfileSupplier.set(mProfile);

        String expectedDesc =
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        TASK_TITLE,
                        PeekViewUiState.ACTING,
                        /* customDescription= */ null);
        mMediator.setContent(TASK_TITLE, PeekViewUiState.ACTING);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertModelPropertiesMatchState(PeekViewUiState.ACTING);
        assertEquals(
                expectedDesc,
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));
    }

    @Test
    public void testSetContent_PausedState() {
        expectValidProfile();
        expectValidActorTask();
        mProfileSupplier.set(mProfile);

        String expectedDesc =
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        TASK_TITLE,
                        PeekViewUiState.PAUSED,
                        /* customDescription= */ null);
        mMediator.setContent(TASK_TITLE, PeekViewUiState.PAUSED);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertModelPropertiesMatchState(PeekViewUiState.PAUSED);
        assertEquals(
                expectedDesc,
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));
    }

    @Test
    public void testSetContent_WaitingState() {
        expectValidProfile();
        expectValidActorTask();
        mProfileSupplier.set(mProfile);

        String expectedDesc =
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        TASK_TITLE,
                        PeekViewUiState.WAITING,
                        /* customDescription= */ null);
        mMediator.setContent(TASK_TITLE, PeekViewUiState.WAITING);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertModelPropertiesMatchState(PeekViewUiState.WAITING);
        assertEquals(
                expectedDesc,
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));
    }

    @Test
    public void testSetContent_DefaultState() {
        expectValidProfile();
        expectValidActorTask();
        mProfileSupplier.set(mProfile);

        String expectedDesc =
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        TASK_TITLE,
                        PeekViewUiState.DEFAULT,
                        /* customDescription= */ null);
        mMediator.setContent(TASK_TITLE, PeekViewUiState.DEFAULT);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertModelPropertiesMatchState(PeekViewUiState.DEFAULT);
        assertEquals(
                expectedDesc,
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));
    }

    @Test
    public void testCalculateContentDescription() {
        // Both title and description exist
        assertEquals(
                mActivity.getString(
                        R.string.peek_state_accessible_label, "Ask Gemini, Needs your attention"),
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        "Ask Gemini",
                        PeekViewUiState.WAITING,
                        /* customDescription= */ null));

        // Title only (Description visibility GONE / empty)
        assertEquals(
                mActivity.getString(R.string.peek_state_accessible_label, "Ask Gemini"),
                ActorControlMediator.calculateContentDescription(
                        mActivity,
                        "Ask Gemini",
                        PeekViewUiState.DEFAULT,
                        /* customDescription= */ null));

        // Description only (Title empty)
        assertEquals(
                mActivity.getString(R.string.peek_state_accessible_label, "Needs your attention"),
                ActorControlMediator.calculateContentDescription(
                        mActivity, "", PeekViewUiState.WAITING, /* customDescription= */ null));

        // Neither exist
        assertEquals(
                null,
                ActorControlMediator.calculateContentDescription(
                        mActivity, "", PeekViewUiState.DEFAULT, /* customDescription= */ null));
    }

    @Test
    public void testTabChanged_observesGlicInstanceHelper() {
        expectValidProfile();
        expectValidGlicInstance1();
        mProfileSupplier.set(mProfile);

        mTabSupplier.set(mTab);

        verify(mGlicInstanceHelper).addObserver(mStateTracker);
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnInstanceChanged_updatesTitle() {
        expectValidProfile();
        expectValidGlicInstance1();
        mProfileSupplier.set(mProfile);
        mTabSupplier.set(mTab);

        ArgumentCaptor<GlicInstanceHelper.Observer> captor =
                ArgumentCaptor.forClass(GlicInstanceHelper.Observer.class);
        verify(mGlicInstanceHelper).addObserver(captor.capture());
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);

        captor.getValue().onInstanceChanged();

        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testNewChat_showsNewChatTitle_updatesWhenGenerated_andRecreatesAfterDestroy() {
        expectValidProfile();
        // Start with empty conversation title ("New chat").
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn("");
        when(mGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_1);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
        mProfileSupplier.set(mProfile);
        mTabSupplier.set(mTab);

        ArgumentCaptor<GlicInstanceHelper.Observer> captor =
                ArgumentCaptor.forClass(GlicInstanceHelper.Observer.class);
        verify(mGlicInstanceHelper).addObserver(captor.capture());

        // When conversation title is empty, peek view displays "New chat".
        String newChatString = mActivity.getString(R.string.peek_state_new_chat);
        assertEquals(newChatString, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        // When conversation title is generated after turn 1, title updates from "New chat".
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_1);
        captor.getValue().onInstanceChanged();
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        // Sheet is torn down / closed: coordinator is destroyed.
        mCoordinator.destroy();

        // Second conversation starts with a new title.
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);
        when(mGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_2);
        captor.getValue().onInstanceChanged();

        // Destroyed coordinator unregistered from state tracker and must not receive updates.
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        // Fresh coordinator is created on subsequent sheet show (post-b/559305257 lifecycle).
        ActorControlCoordinator newCoordinator =
                new ActorControlCoordinator(
                        mTabBottomSheetManager, mStateTracker, mTabSelectionDelegate);
        assertEquals(
                CONVERSATION_TITLE_2,
                newCoordinator.getModel().get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testTabChanged_toNull_clearsContent() {
        expectValidProfile();
        expectValidGlicInstance1();
        mProfileSupplier.set(mProfile);

        mTabSupplier.set(mTab);
        verify(mGlicInstanceHelper).addObserver(mStateTracker);

        mTabSupplier.set(null);
        verify(mGlicInstanceHelper).removeObserver(mStateTracker);
        assertEquals("", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnProfileAdded_invalidProfile() {
        when(mProfile.isNativeInitialized()).thenReturn(false);
        mProfileSupplier.set(mProfile);

        verify(mActorKeyedService, never()).addObserver(any());
        assertEquals("", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnProfileAdded_withRunningTask() {
        expectValidProfile();
        expectValidGlicInstance1();
        mTabSupplier.set(mTab);
        expectValidActorTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.ACTING);

        mProfileSupplier.set(mProfile);
        ShadowLooper.idleMainLooper();

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnProfileAdded_withoutRunningTask() {
        expectValidProfile();

        mProfileSupplier.set(mProfile);

        assertEquals("", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    private void setUpForOnTaskStateChanged() {
        setUpProfileSupplier();
        expectValidActorTask();
    }

    private void finishActiveTask() {
        completeActiveTask(ActorTaskState.FINISHED);
    }

    private void completeActiveTask(@ActorTaskState int terminalState) {
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(null);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
        mStateTracker.onTaskStateChanged(TASK_ID, terminalState);
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_acting() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_pausedByUser() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.PAUSED_BY_USER);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.PAUSED, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_pausedByActor() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.PAUSED_BY_ACTOR);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_waitingOnUser() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_cancelled() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.CANCELLED);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_reflecting() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.REFLECTING);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_created() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.CREATED);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_finished() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_finished_autoOpensBottomSheet_whenClosedAndOnActingTab() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_finished_doesNotAutoOpen_whenInPeekMode() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(true);
        when(mTabBottomSheetManager.isInPeekMode()).thenReturn(true);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mTabBottomSheetManager, never()).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_finished_doesNotAutoOpen_whenAlreadyExpanded() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(true);
        when(mTabBottomSheetManager.isInPeekMode()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mTabBottomSheetManager, never()).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_finished_doesNotAutoOpen_whenOnDifferentTab() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(999);
        GlicInstanceHelper helper2 = mock(GlicInstanceHelper.class);
        when(helper2.getConversationId()).thenReturn(CONVERSATION_ID_1);
        when(helper2.getTaskId()).thenReturn(TASK_ID);
        when(mGlicInstanceHelperNatives.getForTab(tab2)).thenReturn(helper2);

        // Switch active tab to tab2 (id 999) while acting tab is TAB_ID (456).
        mTabSupplier.set(tab2);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mTabBottomSheetManager, never()).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_waitingOnUser_doesNotAutoOpenAgain_whenAlreadyAutoExpanded() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);
        verify(mTabBottomSheetManager).setSheetExpanded(true);

        // Simulate user dismissing the sheet and state re-emitting for the same task.
        clearInvocations(mTabBottomSheetManager);
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);
        verify(mTabBottomSheetManager, never()).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_finished_autoOpensAgain_afterTaskResumes() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        verify(mTabBottomSheetManager).setSheetExpanded(true);

        // Transition back to ACTING.
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        // Transition to FINISHED again; it should auto-open again.
        clearInvocations(mTabBottomSheetManager);
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_nullTask_notFinished_defaultsBackToConversationPeekView() {
        setUpProfileSupplier();
        expectValidGlicInstance1();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_nullTask_finished_keepsTitle() {
        setUpProfileSupplier();
        expectValidActorTask();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_nullTask_cancelled_clearsContent() {
        setUpProfileSupplier();
        expectValidActorTask();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.CANCELLED);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnConversationTitleChanged_updatesTitle() {
        setUpProfileSupplier();
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_1);
        mStateTracker.onInstanceChanged();
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnConversationTitleChanged_emptyTitle_showsNewChat() {
        setUpProfileSupplier();
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn("");
        mStateTracker.onInstanceChanged();
        assertEquals("New chat", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnActorControlClick_taskActing_pauses() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.ACTING);

        performActorControlClick();

        verify(mActorTask).pause();
        verify(mActorTask, never()).resume();
    }

    @Test
    public void testOnActorControlClick_taskPaused_resumes() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);

        performActorControlClick();

        verify(mActorTask, never()).pause();
        verify(mActorTask).resume();
    }

    @Test
    public void testOnActorControlClick_taskReflecting_pauses() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.REFLECTING);

        performActorControlClick();

        verify(mActorTask).pause();
        verify(mActorTask, never()).resume();
    }

    @Test
    public void testOnActorControlClick_taskUnhandledState() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.CREATED);

        performActorControlClick();

        verify(mActorTask, never()).pause();
        verify(mActorTask, never()).resume();
    }

    @Test
    public void testOnActorControlClick_taskWaitingOnUser_opensBottomSheet() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);

        performActorControlClick();

        verify(mActorTask, never()).pause();
        verify(mActorTask, never()).resume();
        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnActorControlClick_taskPausedByActor_opensBottomSheet() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_ACTOR);

        performActorControlClick();

        verify(mActorTask, never()).pause();
        verify(mActorTask, never()).resume();
        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnActorControlClick_noActiveTask_waitingState_hidesPeekView() {
        setUpProfileSupplier();
        mCoordinator.setPeekViewContentForTesting(TASK_TITLE, PeekViewUiState.WAITING);
        mModel.set(TabBottomSheetPeekProperties.TITLE_TEXT, TASK_TITLE);

        performActorControlClick();

        verify(mTabBottomSheetManager).setSheetExpanded(true);
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnActorControlClick_noActiveTask_waitingState_triggersCallback() {
        setUpProfileSupplier();
        expectValidActorTask();

        Set<Integer> tabIds = new HashSet<>();
        tabIds.add(TAB_ID);
        when(mActorTask.getLastActedTabs()).thenReturn(tabIds);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.emptyList());
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(null);
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        performActorControlClick();

        verify(mTabSelectionDelegate).switchToTab(TAB_ID);
    }

    @Test
    public void testOnActorControlClick_noTabs_doesNotTriggerCallback() {
        setUpProfileSupplierWithRunningTask();

        when(mActorTask.getLastActedTabs()).thenReturn(new HashSet<>());
        when(mActorTask.getTabs()).thenReturn(new HashSet<>());
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.emptyList());
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(null);
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        performActorControlClick();

        verify(mTabSelectionDelegate, never()).switchToTab(anyInt());
    }

    @Test
    public void testOnActorControlClick_noActiveTask_notInWaitingState_clearsContent() {
        setUpProfileSupplier();
        mCoordinator.setPeekViewContentForTesting(TASK_TITLE, PeekViewUiState.ACTING);
        mModel.set(TabBottomSheetPeekProperties.TITLE_TEXT, TASK_TITLE);

        performActorControlClick();

        assertEquals("", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnCloseClick_sheetInitialized_closesBottomSheet() {
        when(mTabBottomSheetManager.isSheetInitialized()).thenReturn(true);

        performCloseClick();

        verify(mTabBottomSheetManager).tryToCloseBottomSheet(/* animate= */ true);
    }

    @Test
    public void testOnCloseClick_recordsMetric() {
        when(mTabBottomSheetManager.isSheetInitialized()).thenReturn(true);
        UserActionTester userActionTester = new UserActionTester();
        try {
            performCloseClick();
            assertEquals(1, userActionTester.getActionCount("Glic.Instance.Close.PeekView"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnCloseClick_inWaitingState_clearsWaitingState() {
        when(mTabBottomSheetManager.isSheetInitialized()).thenReturn(true);
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());

        performCloseClick();

        verify(mTabBottomSheetManager).tryToCloseBottomSheet(/* animate= */ true);
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnPeekViewClick_expandsBottomSheet() {
        setUpProfileSupplier();

        performPeekViewClick();

        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnTaskStateChanged_matchingConversationId() {
        setUpProfileSupplier();
        expectValidGlicInstance1();
        mStateTracker.onInstanceChanged();

        expectValidActorTask();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_nonMatchingConversationId() {
        setUpProfileSupplier();
        expectValidGlicInstance1();
        mStateTracker.onInstanceChanged();

        expectValidActorTask();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());

        // Change active instance ID
        expectValidGlicInstance2();
        mStateTracker.onInstanceChanged();

        // State changes for task 1
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);

        // Content should not be updated to WAITING
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnActiveInstanceChanged_matchingConversationId_updatesContent() {
        setUpProfileSupplierWithRunningTask();
        when(mActorTask.getState()).thenReturn(ActorTaskState.ACTING);
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());

        // Switch to non-matching instance
        expectValidGlicInstance2();
        mStateTracker.onInstanceChanged();

        // Should switch to non-matching instance content
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        // Switch back to matching instance
        expectValidGlicInstance1();
        when(mGlicInstanceHelper.getTaskId()).thenReturn(TASK_ID);
        mStateTracker.onInstanceChanged();

        // Should update to ACTING again
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testTabChanged_betweenValidTabs_updatesObserverAndContent() {
        expectValidProfile();
        mProfileSupplier.set(mProfile);

        GlicInstanceHelper helper1 = mGlicInstanceHelper;
        expectValidGlicInstance1();

        mTabSupplier.set(mTab);
        verify(helper1).addObserver(mStateTracker);
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        Tab tab2 = mock(Tab.class);

        GlicInstanceHelper helper2 = mock(GlicInstanceHelper.class);
        when(helper2.getConversationId()).thenReturn(CONVERSATION_ID_2);
        when(helper2.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);
        when(mGlicInstanceHelperNatives.getForTab(tab2)).thenReturn(helper2);

        mTabSupplier.set(tab2);

        verify(helper1).removeObserver(mStateTracker);
        verify(helper2).addObserver(mStateTracker);

        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testTabChanged_initialTabIncognito_doesNotObserveAndClearsContent() {
        expectValidProfile();
        mProfileSupplier.set(mProfile);

        Tab incognitoTab = mock(Tab.class);
        when(incognitoTab.isOffTheRecord()).thenReturn(true);

        mTabSupplier.set(incognitoTab);

        verify(mGlicInstanceHelperNatives, never()).getForTab(incognitoTab);

        assertEquals("", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testPerConversationTaskTracking() {
        setUpProfileSupplier(); // Sets up Tab 1 with Conversation 1 (CONVERSATION_ID_1)
        when(mGlicInstanceHelper.getTaskId()).thenReturn(101);

        // Task 1 on Conversation 1
        ActorTask task1 = mock(ActorTask.class);
        when(task1.getId()).thenReturn(101);
        when(task1.getTitle()).thenReturn("Task 1");
        when(task1.getState()).thenReturn(ActorTaskState.ACTING);

        // Task 2 on Conversation 2
        ActorTask task2 = mock(ActorTask.class);
        when(task2.getId()).thenReturn(102);
        when(task2.getTitle()).thenReturn("Task 2");
        when(task2.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);

        // Mock active tasks list
        List<ActorTask> activeTasks = new ArrayList<>();
        activeTasks.add(task1);
        activeTasks.add(task2);
        when(mActorKeyedService.getActiveTasks()).thenReturn(activeTasks);
        when(mActorKeyedService.getTask(101)).thenReturn(task1);
        when(mActorKeyedService.getTask(102)).thenReturn(task2);

        // 1. We are on Tab 1 (Conversation 1).
        // Simulate Task 1 starting. This should register the mapping 101 -> Conversation 1.
        mStateTracker.onTaskStateChanged(101, ActorTaskState.CREATED);
        mStateTracker.onTaskStateChanged(101, ActorTaskState.ACTING);

        assertEquals("Task 1", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());

        // 2. Switch to Tab 2 (Conversation 2)
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        GlicInstanceHelper helper2 = mock(GlicInstanceHelper.class);
        when(helper2.getConversationId()).thenReturn(CONVERSATION_ID_2);
        when(helper2.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);
        when(helper2.getTaskId()).thenReturn(102);
        when(mGlicInstanceHelperNatives.getForTab(tab2)).thenReturn(helper2);

        mTabSupplier.set(tab2); // Triggers onInstanceChanged -> mActiveGlicConversationId =
        // CONVERSATION_ID_2

        // Simulate Task 2 starting on Conversation 2.
        mStateTracker.onTaskStateChanged(102, ActorTaskState.CREATED);
        mStateTracker.onTaskStateChanged(102, ActorTaskState.PAUSED_BY_USER);

        assertEquals("Task 2", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.PAUSED, mCoordinator.getPeekViewUiStateForTesting());

        // 3. Switch back to Tab 1 (Conversation 1) -> should show Task 1 again (matching from map)
        mTabSupplier.set(mTab);
        assertEquals("Task 1", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());

        // 4. Open Tab 3 and switch to Conversation 1 -> should also show Task 1
        Tab tab3 = mock(Tab.class);
        when(tab3.getId()).thenReturn(3);
        // We reuse helper1 (mGlicInstanceHelper) which has CONVERSATION_ID_1
        when(mGlicInstanceHelperNatives.getForTab(tab3)).thenReturn(mGlicInstanceHelper);

        mTabSupplier.set(tab3);
        assertEquals("Task 1", mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStepProgressUpdated_acting_updatesDescriptionAndAccessibility() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        assertNull(mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));

        String stepProgress = "Clicking checkout button";
        when(mActorTask.getCurrentActionName()).thenReturn(stepProgress);
        mStateTracker.onTaskStepProgressUpdated(TASK_ID, stepProgress);

        assertEquals(stepProgress, mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(
                R.string.peek_state_acting,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT_ID));
        assertEquals(
                mActivity.getString(
                        R.string.peek_state_accessible_label, TASK_TITLE + ", " + stepProgress),
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));

        when(mActorTask.getCurrentActionName()).thenReturn("");
        mStateTracker.onTaskStepProgressUpdated(TASK_ID, "");

        assertNull(mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(
                mActivity.getString(
                        R.string.peek_state_accessible_label,
                        TASK_TITLE + ", " + mActivity.getString(R.string.peek_state_acting)),
                mModel.get(TabBottomSheetPeekProperties.CONTENT_DESCRIPTION_A11Y).get(mActivity));
    }

    @Test
    public void testOnTaskStateChanged_reflecting_keepsStepProgress() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        String stepProgress = "Clicking checkout button";
        when(mActorTask.getCurrentActionName()).thenReturn(stepProgress);
        mStateTracker.onTaskStepProgressUpdated(TASK_ID, stepProgress);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.REFLECTING);

        assertEquals(stepProgress, mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_showsStepOnlyInRunningStates() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        when(mActorTask.getCurrentActionName()).thenReturn("Filling shipping address");
        mStateTracker.onTaskStepProgressUpdated(TASK_ID, "Filling shipping address");
        assertEquals(
                "Filling shipping address",
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.PAUSED_BY_USER);
        assertNull(mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(
                R.string.peek_state_paused,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT_ID));

        // Native keeps the last step across a pause, so resuming shows it again.
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        assertEquals(
                "Filling shipping address",
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        assertNull(mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(
                R.string.peek_state_waiting,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT_ID));
    }

    @Test
    public void testOnTaskStepProgressUpdated_ignoresUnassociatedTask() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        mStateTracker.addObserver(mStateObserver);
        clearInvocations(mStateObserver);

        mStateTracker.onTaskStepProgressUpdated(999, "Background task step");

        verify(mStateObserver, never()).onStateChanged();
    }

    @Test
    public void testOnTaskStepProgressUpdated_waitingOnUser_doesNotNotifyObservers() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);
        mStateTracker.addObserver(mStateObserver);
        clearInvocations(mStateObserver);

        mStateTracker.onTaskStepProgressUpdated(TASK_ID, "Searching flights");

        verify(mStateObserver, never()).onStateChanged();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testOnTaskStepProgressUpdated_featureDisabled_showsNoStep() {
        setUpForOnTaskStateChanged();
        when(mActorTask.getCurrentActionName()).thenReturn("Clicking checkout button");
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        mStateTracker.addObserver(mStateObserver);
        clearInvocations(mStateObserver);

        mStateTracker.onTaskStepProgressUpdated(TASK_ID, "Clicking checkout button");

        verify(mStateObserver, never()).onStateChanged();
        assertNull(mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT));
        assertEquals(
                R.string.peek_state_acting,
                mModel.get(TabBottomSheetPeekProperties.DESCRIPTION_TEXT_ID));
    }

    @Test
    public void testOnInstanceChanged_finishedTask_preservesWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnInstanceChanged_failedTask_preservesWaitingState() {
        setUpForOnTaskStateChanged();
        completeActiveTask(ActorTaskState.FAILED);

        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnInstanceChanged_emptyTitle_usesConversationTitle() {
        setUpForOnTaskStateChanged();
        when(mActorTask.getTitle()).thenReturn("");
        finishActiveTask();

        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnTaskStateChanged_waitingOnUser_emptyTitles_usesNewChat() {
        setUpForOnTaskStateChanged();
        when(mActorTask.getTitle()).thenReturn("");
        when(mGlicInstanceHelper.getConversationTitle()).thenReturn("");

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(
                mActivity.getString(R.string.peek_state_new_chat),
                mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnPeekViewClick_finishedTask_clearsWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();
        clearInvocations(mTabBottomSheetManager);

        performPeekViewClick();

        verify(mTabBottomSheetManager).setSheetExpanded(true);
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnPeekViewClick_waitingOnUser_keepsWaitingState() {
        setUpForOnTaskStateChanged();
        when(mActorTask.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.WAITING_ON_USER);
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        clearInvocations(mTabBottomSheetManager);

        performPeekViewClick();

        verify(mTabBottomSheetManager).setSheetExpanded(true);
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnActorControlClick_waitingState_synchronousTabSwitch_acknowledgesTask() {
        setUpForOnTaskStateChanged();
        finishActiveTask();
        clearInvocations(mTabBottomSheetManager);
        when(mSecondaryTab.getId()).thenReturn(999);
        when(mGlicInstanceHelperNatives.getForTab(mSecondaryTab)).thenReturn(null);
        doAnswer(
                        invocation -> {
                            mTabSupplier.set(mSecondaryTab);
                            return null;
                        })
                .when(mTabSelectionDelegate)
                .switchToTab(TAB_ID);

        performActorControlClick();

        verify(mActorKeyedService).acknowledgeCompletedTask(TASK_ID);
        verify(mTabSelectionDelegate).switchToTab(TAB_ID);
        verify(mTabBottomSheetManager).setSheetExpanded(true);
    }

    @Test
    public void testOnInstanceChanged_cancelledTask_resetsToConversationTitle() {
        setUpForOnTaskStateChanged();
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(null);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.CANCELLED);

        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnInstanceChanged_differentConversation_resetsWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        expectValidGlicInstance2();
        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testTabChanged_differentHelperEmptyConversationId_resetsWaitingState() {
        setUpForOnTaskStateChanged();
        when(mGlicInstanceHelper.getConversationId()).thenReturn("");
        finishActiveTask();

        when(mSecondaryTab.getId()).thenReturn(999);
        when(mSecondaryGlicInstanceHelper.getConversationId()).thenReturn("");
        when(mSecondaryGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_2);
        when(mSecondaryGlicInstanceHelper.getTaskId()).thenReturn(0);
        when(mGlicInstanceHelperNatives.getForTab(mSecondaryTab))
                .thenReturn(mSecondaryGlicInstanceHelper);

        mTabSupplier.set(mSecondaryTab);

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnInstanceChanged_latchesConversationId_resetsOnSwitch() {
        setUpForOnTaskStateChanged();
        when(mGlicInstanceHelper.getConversationId()).thenReturn("");
        finishActiveTask();

        when(mGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_1);
        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(TASK_TITLE, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));

        expectValidGlicInstance2();
        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_2, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnInstanceChanged_clearedConversationId_resetsWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        when(mGlicInstanceHelper.getConversationId()).thenReturn("");
        mStateTracker.onInstanceChanged();

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnProfileAdded_offTheRecordProfileAfterFinishedTask_resetsWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        when(mSecondaryProfile.isNativeInitialized()).thenReturn(true);
        when(mSecondaryProfile.isOffTheRecord()).thenReturn(true);
        mProfileSupplier.set(mSecondaryProfile);

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testOnProfileAdded_differentValidProfileAfterFinishedTask_resetsWaitingState() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        when(mSecondaryProfile.isNativeInitialized()).thenReturn(true);
        when(mSecondaryProfile.isOffTheRecord()).thenReturn(false);
        ActorKeyedServiceFactory.setForTesting(mSecondaryActorKeyedService);
        mProfileSupplier.set(mSecondaryProfile);

        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(CONVERSATION_TITLE_1, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testFollowUpTaskStarted_afterFinishedTask_tracksNewTask() {
        setUpForOnTaskStateChanged();
        finishActiveTask();

        int followUpTaskId = TASK_ID + 1;
        String followUpTitle = "Follow-up Task Title";
        when(mSecondaryActorTask.getTitle()).thenReturn(followUpTitle);
        when(mSecondaryActorTask.getCurrentActionName()).thenReturn("");
        when(mSecondaryActorTask.getLastActedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getTask(followUpTaskId)).thenReturn(mSecondaryActorTask);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(followUpTaskId);

        mStateTracker.onTaskStateChanged(followUpTaskId, ActorTaskState.ACTING);

        assertEquals(PeekViewUiState.ACTING, mCoordinator.getPeekViewUiStateForTesting());
        assertEquals(followUpTitle, mModel.get(TabBottomSheetPeekProperties.TITLE_TEXT));
    }

    @Test
    public void testMultiTab_acknowledgeOnTabA_clearsWaitingOnTabB() {
        ActorKeyedService sharedService = spy(ActorKeyedService.createForTesting());
        ActorKeyedServiceFactory.setForTesting(sharedService);
        expectValidProfile();
        expectValidGlicInstance1();

        when(mActorTask.getId()).thenReturn(TASK_ID);
        when(mActorTask.getTitle()).thenReturn(TASK_TITLE);
        when(mActorTask.getCurrentActionName()).thenReturn("");
        when(mActorTask.getLastActedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(sharedService.getTask(TASK_ID)).thenReturn(mActorTask);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(TASK_ID);

        int tabBId = 999;
        when(mSecondaryTab.getId()).thenReturn(tabBId);
        when(mSecondaryGlicInstanceHelper.getConversationTitle()).thenReturn(CONVERSATION_TITLE_1);
        when(mSecondaryGlicInstanceHelper.getConversationId()).thenReturn(CONVERSATION_ID_1);
        when(mSecondaryGlicInstanceHelper.getTaskId()).thenReturn(TASK_ID);
        when(mGlicInstanceHelperNatives.getForTab(mSecondaryTab))
                .thenReturn(mSecondaryGlicInstanceHelper);

        SettableMonotonicObservableSupplier<Profile> profileSupplierA =
                ObservableSuppliers.createMonotonic();
        SettableNullableObservableSupplier<Tab> tabSupplierA = ObservableSuppliers.createNullable();
        ActorControlStateTracker trackerA =
                new ActorControlStateTracker(profileSupplierA, tabSupplierA);
        ActorControlCoordinator coordinatorA =
                new ActorControlCoordinator(
                        mTabBottomSheetManager, trackerA, mTabSelectionDelegate);
        tabSupplierA.set(mTab);
        profileSupplierA.set(mProfile);

        SettableMonotonicObservableSupplier<Profile> profileSupplierB =
                ObservableSuppliers.createMonotonic();
        SettableNullableObservableSupplier<Tab> tabSupplierB = ObservableSuppliers.createNullable();
        ActorControlStateTracker trackerB =
                new ActorControlStateTracker(profileSupplierB, tabSupplierB);
        ActorControlCoordinator coordinatorB =
                new ActorControlCoordinator(
                        mTabBottomSheetManager, trackerB, mTabSelectionDelegate);
        tabSupplierB.set(mSecondaryTab);
        profileSupplierB.set(mProfile);
        ShadowLooper.idleMainLooper();

        trackerA.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);
        trackerB.onTaskStateChanged(TASK_ID, ActorTaskState.ACTING);

        when(sharedService.getTask(TASK_ID)).thenReturn(null);
        when(mGlicInstanceHelper.getTaskId()).thenReturn(0);
        when(mSecondaryGlicInstanceHelper.getTaskId()).thenReturn(0);
        trackerA.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);
        trackerB.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        assertEquals(PeekViewUiState.WAITING, coordinatorA.getPeekViewUiStateForTesting());
        assertEquals(PeekViewUiState.WAITING, coordinatorB.getPeekViewUiStateForTesting());

        coordinatorA.getModel().get(TabBottomSheetPeekProperties.ON_ACTION_BUTTON_CLICKED).run();

        assertTrue(sharedService.isCompletedTaskAcknowledged(TASK_ID));
        assertEquals(PeekViewUiState.DEFAULT, coordinatorA.getPeekViewUiStateForTesting());
        assertEquals(PeekViewUiState.DEFAULT, coordinatorB.getPeekViewUiStateForTesting());

        trackerB.onInstanceChanged();

        assertEquals(PeekViewUiState.DEFAULT, coordinatorB.getPeekViewUiStateForTesting());
        assertEquals(
                CONVERSATION_TITLE_1,
                coordinatorB.getModel().get(TabBottomSheetPeekProperties.TITLE_TEXT));

        coordinatorA.destroy();
        trackerA.destroy();
        coordinatorB.destroy();
        trackerB.destroy();
    }

    @Test
    public void testOnTaskStateChanged_finished_alreadyExpanded_clearsWaitingState() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isInPeekMode()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mActorKeyedService).acknowledgeCompletedTask(TASK_ID);
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_failed_inPeekMode_keepsWaitingState() {
        setUpForOnTaskStateChanged();

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FAILED);

        verify(mActorKeyedService, never()).acknowledgeCompletedTask(TASK_ID);
        assertEquals(PeekViewUiState.WAITING, mCoordinator.getPeekViewUiStateForTesting());
    }

    @Test
    public void testOnTaskStateChanged_finished_autoExpand_clearsWaitingState() {
        setUpForOnTaskStateChanged();
        when(mTabBottomSheetManager.isSheetShowing()).thenReturn(false);

        mStateTracker.onTaskStateChanged(TASK_ID, ActorTaskState.FINISHED);

        verify(mTabBottomSheetManager).setSheetExpanded(true);
        verify(mActorKeyedService).acknowledgeCompletedTask(TASK_ID);
        assertEquals(PeekViewUiState.DEFAULT, mCoordinator.getPeekViewUiStateForTesting());
    }
}
