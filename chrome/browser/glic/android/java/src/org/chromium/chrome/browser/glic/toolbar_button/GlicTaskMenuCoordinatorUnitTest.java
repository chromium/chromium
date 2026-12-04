// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.View.OnClickListener;
import android.widget.ImageView;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.TextView;

import androidx.core.widget.ImageViewCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.glic.toolbar_button.GlicTaskMenuCoordinator.ButtonSource;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.RectProvider;

import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link GlicTaskMenuCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicTaskMenuCoordinatorUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private GlicButtonDelegate mToggleGlicCallback;

    private Context mContext;
    private GlicTaskMenuCoordinator mCoordinator;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mCoordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TOOLBAR);
    }

    @Test
    public void testBuildModelList_WithActiveTasks() {
        ActorTask task1 = mock(ActorTask.class);
        doReturn("Task One").when(task1).getTitle();
        ActorTask task2 = mock(ActorTask.class);
        doReturn("Task Two").when(task2).getTitle();
        ModelList modelList = mCoordinator.buildModelList(Arrays.asList(task1, task2));

        // 2 tasks + 1 divider + 1 Open Chat = 4 items total
        assertEquals(4, modelList.size());

        ListItem item1 = modelList.get(0);
        assertEquals("Task One", item1.model.get(ListMenuItemProperties.TITLE));
        assertNull(item1.model.get(ListMenuItemProperties.SUBTITLE));
        assertEquals(0, item1.model.get(ListMenuItemProperties.VERTICAL_PADDING));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultTextAppearanceStyle(),
                item1.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                Resources.ID_NULL,
                item1.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));

        ListItem item2 = modelList.get(1);
        assertEquals("Task Two", item2.model.get(ListMenuItemProperties.TITLE));
        assertNull(item2.model.get(ListMenuItemProperties.SUBTITLE));
    }

    @Test
    public void testBuildModelList_TabStripSource() {
        ActorTask task1 = mock(ActorTask.class);
        doReturn("Task One").when(task1).getTitle();
        doReturn(true).when(task1).isCompleted();
        ActorTask task2 = mock(ActorTask.class);
        doReturn("Task Two").when(task2).getTitle();
        doReturn(true).when(task2).isCompleted();

        GlicTaskMenuCoordinator tabStripCoordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);
        ModelList modelList = tabStripCoordinator.buildModelList(Arrays.asList(task1, task2));

        // 2 tasks = 2 items total (Open Chat hidden)
        assertEquals(2, modelList.size());

        ListItem item1 = modelList.get(0);
        assertEquals("Task One", item1.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                mContext.getString(R.string.actor_task_list_bubble_row_tab_closed_subtitle),
                item1.model.get(ListMenuItemProperties.SUBTITLE));
        assertEquals(
                R.drawable.glic_menu_end_icon_standard,
                item1.model.get(ListMenuItemProperties.END_ICON_ID));
        int expectedTabStripVerticalPadding =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.glic_task_menu_item_vertical_padding);
        assertEquals(
                expectedTabStripVerticalPadding,
                item1.model.get(ListMenuItemProperties.VERTICAL_PADDING));
        assertEquals(
                R.style.TextAppearance_TextLarge_Primary,
                item1.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Secondary,
                item1.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(item1.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));

        ListItem item2 = modelList.get(1);
        assertEquals("Task Two", item2.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                mContext.getString(R.string.actor_task_list_bubble_row_tab_closed_subtitle),
                item2.model.get(ListMenuItemProperties.SUBTITLE));
        assertEquals(
                R.drawable.glic_menu_end_icon_standard,
                item2.model.get(ListMenuItemProperties.END_ICON_ID));
    }

    @Test
    public void testBuildModelList_TabStripSource_NeedsReview() {
        ActorTask reviewTask = mock(ActorTask.class);
        doReturn("Review Task").when(reviewTask).getTitle();
        doReturn(ActorTaskState.WAITING_ON_USER).when(reviewTask).getState();

        GlicTaskMenuCoordinator tabStripCoordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);
        ModelList modelList =
                tabStripCoordinator.buildModelList(Collections.singletonList(reviewTask));

        assertEquals(1, modelList.size());
        ListItem item = modelList.get(0);
        assertEquals("Review Task", item.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                R.drawable.glic_menu_end_icon_needs_review,
                item.model.get(ListMenuItemProperties.END_ICON_ID));
    }

    @Test
    public void testClickOpenChat_TriggersCallbackWithFalse() {
        ModelList modelList = mCoordinator.buildModelList(Collections.emptyList());
        // Index 0 is divider, Index 1 is Open Chat
        ListItem openChatItem = modelList.get(1);

        OnClickListener clickListener =
                openChatItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ false, GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testClickActorTask_TriggersTabSwitchAndCallbackWithTrue() {
        ActorTask task = mock(ActorTask.class);
        doReturn("Task Title").when(task).getTitle();
        Set<Integer> tabIds = new HashSet<>(Arrays.asList(123));
        doReturn(tabIds).when(task).getLastActedTabs();

        ModelList modelList = mCoordinator.buildModelList(Arrays.asList(task));
        ListItem taskItem = modelList.get(0);

        OnClickListener clickListener = taskItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ true, GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testClickActorTask_EmptyTabs_DoesNotOpenNewTab() {
        ActorTask task = mock(ActorTask.class);
        doReturn("Task Title").when(task).getTitle();
        doReturn(Collections.emptySet()).when(task).getLastActedTabs();

        ModelList modelList = mCoordinator.buildModelList(Arrays.asList(task));
        ListItem taskItem = modelList.get(0);

        OnClickListener clickListener = taskItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ true, GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testClickActorTask_CompletedTaskClosedTab_OpensNewTab() {
        ActorTask task = mock(ActorTask.class);
        doReturn("Task Title").when(task).getTitle();
        doReturn(Collections.emptySet()).when(task).getLastActedTabs();
        doReturn(true).when(task).isCompleted();

        ModelList modelList = mCoordinator.buildModelList(Arrays.asList(task));
        ListItem taskItem = modelList.get(0);

        OnClickListener clickListener = taskItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(mTabModelSelector)
                .openNewTab(any(), eq(TabLaunchType.FROM_CHROME_UI), eq(null), eq(false));
    }

    @Test
    public void testClickOpenChat_UsesConfiguredInvocationSource() {
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        GlicInvocationSource.TOOLBAR_BUTTON,
                        ButtonSource.TOOLBAR);
        ModelList modelList = coordinator.buildModelList(Collections.emptyList());
        ListItem openChatItem = modelList.get(1);

        OnClickListener clickListener =
                openChatItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ false, GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testBuildModelListFromRowData_ClickCallsBridge() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTask(
                        /* taskId= */ 42,
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        /* tabId= */ 123);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        ListItem item = modelList.get(0);

        OnClickListener clickListener = item.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onTaskRowClicked(42);
        verifyNoInteractions(mToggleGlicCallback, mTabModelSelector);
    }

    @Test
    public void testBuildModelListFromRowData_TaskClickWithBridgeAndInvalidTab_InvokesToggleGlic() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTask(
                        /* taskId= */ 42,
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ false,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        Tab.INVALID_TAB_ID);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        OnClickListener clickListener =
                modelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onTaskRowClicked(42);
        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ true, GlicInvocationSource.TOP_CHROME_BUTTON);
        verifyNoInteractions(mTabModelSelector);
    }

    @Test
    public void testBuildModelListFromRowData_TaskWithEmptyConversationId_CallsTaskRowClicked() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTaskWithConversationIdForTesting(
                        /* taskId= */ 42,
                        /* conversationId= */ "",
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        /* tabId= */ 123);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        OnClickListener clickListener =
                modelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onTaskRowClicked(42);
        verify(bridge, never()).onConversationRowClicked(any());
        verifyNoInteractions(mToggleGlicCallback, mTabModelSelector);
    }

    @Test
    public void testBuildModelListFromRowData_TaskWithConversationId_CallsTaskRowClicked() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTaskWithConversationIdForTesting(
                        /* taskId= */ 42,
                        /* conversationId= */ "conv-1",
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        /* tabId= */ 123);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        OnClickListener clickListener =
                modelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onTaskRowClicked(42);
        verify(bridge, never()).onConversationRowClicked(any());
        verifyNoInteractions(mToggleGlicCallback, mTabModelSelector);
    }

    @Test
    public void
            testBuildModelListFromRowData_TaskWithConversationIdAndInvalidTab_CallsBridgeOnly() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTaskWithConversationIdForTesting(
                        /* taskId= */ 42,
                        /* conversationId= */ "conv-1",
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.HOURGLASS,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ true,
                        /* isHighlighted= */ true,
                        Tab.INVALID_TAB_ID);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        OnClickListener clickListener =
                modelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onTaskRowClicked(42);
        verify(bridge, never()).onConversationRowClicked(any());
        verifyNoInteractions(mToggleGlicCallback, mTabModelSelector);
    }

    @Test
    public void testBuildModelListFromRowData_TaskClickWithoutBridge_UsesFallback() {
        Tab tab = mock(Tab.class);
        TabModel tabModel = mock(TabModel.class);
        doReturn(tab).when(tabModel).getTabById(123);
        doReturn(0).when(tabModel).indexOf(tab);
        doReturn(tabModel).when(mTabModelSelector).getModelForTabId(123);

        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        /* delegateBridge= */ null,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData row =
                GlicActivityRowData.forTask(
                        /* taskId= */ 42,
                        "Task",
                        "Subtitle",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        /* tabId= */ 123);

        ModelList modelList = coordinator.buildModelListFromRowData(Collections.singletonList(row));
        OnClickListener clickListener =
                modelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(tabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mToggleGlicCallback)
                .onClick(/* preventClose= */ true, GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testBuildModelListFromRowData_ConversationClickCallsBridgeOnly() {
        GlicSplitButtonDelegateBridge bridge = mock(GlicSplitButtonDelegateBridge.class);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        bridge,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        GlicActivityRowData conversationRow =
                GlicActivityRowData.forConversation(
                        "conv-1",
                        "Research chat",
                        "Response ready",
                        GlicActivityIcon.TASK_SPARK,
                        /* isHighlighted= */ true);

        ModelList modelList =
                coordinator.buildModelListFromRowData(Collections.singletonList(conversationRow));
        ListItem item = modelList.get(0);

        OnClickListener clickListener = item.model.get(ListMenuItemProperties.CLICK_LISTENER);
        clickListener.onClick(null);

        verify(bridge).onConversationRowClicked("conv-1");
        verifyNoInteractions(mToggleGlicCallback, mTabModelSelector);
    }

    @Test
    public void testBuildModelListFromRowData_MixedActivityHubRows() {
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        mock(GlicSplitButtonDelegateBridge.class),
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        List<GlicActivityRowData> rows =
                Arrays.asList(
                        GlicActivityRowData.forConversation(
                                "conv-ready",
                                "Research chat",
                                "Response ready",
                                GlicActivityIcon.TASK_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forConversation(
                                "conv-working",
                                "Working chat",
                                "Working…",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forConversation(
                                "conv-idle",
                                "Idle chat",
                                "",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 1,
                                "Needs review task",
                                "Waiting for your help",
                                GlicActivityIcon.HOURGLASS,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ true,
                                /* isHighlighted= */ true,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 2,
                                "Seen review task",
                                "Waiting for your help",
                                GlicActivityIcon.HOURGLASS,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ true,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 3,
                                "Done task",
                                "Done",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 4,
                                "Active task",
                                "Working on your task…",
                                GlicActivityIcon.CURSOR_SPARK,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 5,
                                "Closed task",
                                "Tab closed",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ false,
                                /* hasTab= */ false,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 6,
                                "Active no-tab task",
                                "Working on your task…",
                                GlicActivityIcon.AUTO_BROWSE,
                                /* isEnabled= */ true,
                                /* hasTab= */ false,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID));

        ModelList modelList = coordinator.buildModelListFromRowData(rows);
        assertEquals(9, modelList.size());

        // 0: Unread completed conversation ("Response ready").
        ListItem readyConv = modelList.get(0);
        assertEquals(
                R.drawable.task_spark_24dp,
                readyConv.model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.color.default_icon_color_accent1_tint_list,
                readyConv.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.style.TextAppearance_TextLarge_Primary,
                readyConv.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Accent1,
                readyConv.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(readyConv.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertEquals(
                R.drawable.glic_menu_end_icon_standard,
                readyConv.model.get(ListMenuItemProperties.END_ICON_ID));
        assertFalse(readyConv.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 1: Unread active/needs-input conversation using chat spark.
        ListItem workingConv = modelList.get(1);
        assertEquals(
                R.drawable.ic_chat_spark_24dp,
                workingConv.model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.color.default_icon_color_accent1_tint_list,
                workingConv.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Accent1,
                workingConv.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(workingConv.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertFalse(workingConv.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 2: Viewed/idle single-line conversation (no subtitle).
        ListItem idleConv = modelList.get(2);
        assertEquals(
                R.drawable.ic_chat_spark_24dp,
                idleConv.model.get(ListMenuItemProperties.START_ICON_ID));
        assertNull(idleConv.model.get(ListMenuItemProperties.SUBTITLE));
        assertEquals(
                R.style.TextAppearance_TextLarge_Primary,
                idleConv.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                Resources.ID_NULL,
                idleConv.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertFalse(idleConv.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultIconTintColorStateListId(),
                idleConv.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.drawable.glic_menu_end_icon_standard,
                idleConv.model.get(ListMenuItemProperties.END_ICON_ID));
        assertTrue(idleConv.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 3: Unseen actor task needing review.
        ListItem unseenReviewTask = modelList.get(3);
        assertEquals(
                R.drawable.ic_hourglass_empty_24dp,
                unseenReviewTask.model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.color.default_icon_color_accent1_tint_list,
                unseenReviewTask.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Accent1,
                unseenReviewTask.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(
                unseenReviewTask.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertEquals(
                R.drawable.glic_menu_end_icon_needs_review,
                unseenReviewTask.model.get(ListMenuItemProperties.END_ICON_ID));
        assertFalse(unseenReviewTask.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 4: Viewed actor task needing review (neutral styling, keeps dot/hover end icon).
        ListItem seenReviewTask = modelList.get(4);
        assertEquals(
                R.drawable.ic_hourglass_empty_24dp,
                seenReviewTask.model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultIconTintColorStateListId(),
                seenReviewTask.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Secondary,
                seenReviewTask.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(seenReviewTask.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertEquals(
                R.drawable.glic_menu_end_icon_needs_review,
                seenReviewTask.model.get(ListMenuItemProperties.END_ICON_ID));
        assertFalse(seenReviewTask.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 5: Completed task with neutral task spark icon.
        ListItem doneTask = modelList.get(5);
        assertEquals(
                R.drawable.task_spark_24dp,
                doneTask.model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultIconTintColorStateListId(),
                doneTask.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Secondary,
                doneTask.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(doneTask.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertTrue(doneTask.model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON));

        // 6: Active working task with cursor spark icon.
        ListItem activeTask = modelList.get(6);
        assertEquals(
                R.drawable.ic_arrow_selector_spark_24dp,
                activeTask.model.get(ListMenuItemProperties.START_ICON_ID));
        assertTrue(activeTask.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));

        // 7: Disabled closed-tab task (no end icon, disabled text styles, null click listener).
        ListItem disabledTask = modelList.get(7);
        assertFalse(disabledTask.model.get(ListMenuItemProperties.ENABLED));
        assertEquals(Resources.ID_NULL, disabledTask.model.get(ListMenuItemProperties.END_ICON_ID));
        assertEquals(
                R.style.TextAppearance_TextLarge_Disabled,
                disabledTask.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Disabled,
                disabledTask.model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(disabledTask.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
        assertNull(disabledTask.model.get(ListMenuItemProperties.CLICK_LISTENER));

        // 8: Enabled task without an associated tab hides the open-tab end icon.
        ListItem activeNoTabTask = modelList.get(8);
        assertEquals(
                R.drawable.ic_arrow_selector_spark_24dp,
                activeNoTabTask.model.get(ListMenuItemProperties.START_ICON_ID));
        assertTrue(activeNoTabTask.model.get(ListMenuItemProperties.ENABLED));
        assertEquals(
                Resources.ID_NULL, activeNoTabTask.model.get(ListMenuItemProperties.END_ICON_ID));
        assertNotNull(activeNoTabTask.model.get(ListMenuItemProperties.CLICK_LISTENER));
    }

    @Test
    public void testCreateContentView_ActivityHubRows_BindsViewsAndRecycles() {
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        mContext,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        mock(GlicSplitButtonDelegateBridge.class),
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        List<GlicActivityRowData> rows =
                Arrays.asList(
                        GlicActivityRowData.forConversation(
                                "conv-ready",
                                "Research chat",
                                "Response ready",
                                GlicActivityIcon.TASK_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 1,
                                "Review task",
                                "Waiting for your help",
                                GlicActivityIcon.HOURGLASS,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ true,
                                /* isHighlighted= */ true,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 2,
                                "Done task",
                                "Done",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID),
                        GlicActivityRowData.forConversation(
                                "conv-idle",
                                "Idle chat",
                                "",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 3,
                                "Closed task",
                                "Tab closed",
                                GlicActivityIcon.TASK_SPARK,
                                /* isEnabled= */ false,
                                /* hasTab= */ false,
                                /* needsReview= */ false,
                                /* isHighlighted= */ false,
                                Tab.INVALID_TAB_ID));

        View contentView =
                coordinator.createContentView(coordinator.buildModelListFromRowData(rows));
        ListView listView = contentView.findViewById(R.id.menu_list);
        ListAdapter adapter = listView.getAdapter();
        assertEquals(5, adapter.getCount());

        // 0: 2-line highlighted conversation (untinted end icon, single-line ellipsized subtitle).
        View convView = adapter.getView(0, null, listView);
        TextView convSubtitle = convView.findViewById(R.id.menu_item_subtitle);
        ImageView convEndIcon = convView.findViewById(R.id.menu_item_end_icon);
        assertTrue(convView.isEnabled());
        assertEquals(View.VISIBLE, convSubtitle.getVisibility());
        assertEquals(1, convSubtitle.getMaxLines());
        assertEquals(View.VISIBLE, convEndIcon.getVisibility());
        assertNull(ImageViewCompat.getImageTintList(convEndIcon));

        // 1: 2-line highlighted review task (untinted review end icon).
        View reviewView = adapter.getView(1, null, listView);
        TextView reviewSubtitle = reviewView.findViewById(R.id.menu_item_subtitle);
        ImageView reviewEndIcon = reviewView.findViewById(R.id.menu_item_end_icon);
        assertTrue(reviewView.isEnabled());
        assertEquals(View.VISIBLE, reviewSubtitle.getVisibility());
        assertEquals(1, reviewSubtitle.getMaxLines());
        assertEquals(View.VISIBLE, reviewEndIcon.getVisibility());
        assertNull(ImageViewCompat.getImageTintList(reviewEndIcon));

        // 2: 2-line neutral task (tinted standard end icon).
        View doneView = adapter.getView(2, null, listView);
        TextView doneSubtitle = doneView.findViewById(R.id.menu_item_subtitle);
        ImageView doneEndIcon = doneView.findViewById(R.id.menu_item_end_icon);
        assertTrue(doneView.isEnabled());
        assertEquals(View.VISIBLE, doneSubtitle.getVisibility());
        assertEquals(1, doneSubtitle.getMaxLines());
        assertEquals(View.VISIBLE, doneEndIcon.getVisibility());
        assertNotNull(ImageViewCompat.getImageTintList(doneEndIcon));

        // 3: 1-line idle conversation (subtitle hidden, tinted standard end icon).
        View idleView = adapter.getView(3, null, listView);
        TextView idleSubtitle = idleView.findViewById(R.id.menu_item_subtitle);
        ImageView idleEndIcon = idleView.findViewById(R.id.menu_item_end_icon);
        assertTrue(idleView.isEnabled());
        assertEquals(View.GONE, idleSubtitle.getVisibility());
        assertEquals(View.VISIBLE, idleEndIcon.getVisibility());
        assertNotNull(ImageViewCompat.getImageTintList(idleEndIcon));

        // 4: Disabled closed-tab task (view disabled, no end icon).
        View disabledView = adapter.getView(4, null, listView);
        TextView disabledSubtitle = disabledView.findViewById(R.id.menu_item_subtitle);
        ImageView disabledEndIcon = disabledView.findViewById(R.id.menu_item_end_icon);
        assertFalse(disabledView.isEnabled());
        assertEquals(View.VISIBLE, disabledSubtitle.getVisibility());
        assertEquals(View.GONE, disabledEndIcon.getVisibility());

        // Recycling the 2-line accented row into the 1-line idle row clears subtitle and restores
        // end-icon tinting.
        View recycled = adapter.getView(3, convView, listView);
        assertSame(convView, recycled);
        TextView recycledSubtitle = recycled.findViewById(R.id.menu_item_subtitle);
        ImageView recycledEndIcon = recycled.findViewById(R.id.menu_item_end_icon);
        assertEquals(View.GONE, recycledSubtitle.getVisibility());
        assertEquals(View.VISIBLE, recycledEndIcon.getVisibility());
        assertNotNull(ImageViewCompat.getImageTintList(recycledEndIcon));
    }

    @Test
    public void testShowFromRowDataAndDismiss_IsShowingAndReentrantDismissSafe() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        GlicTaskMenuCoordinator coordinator =
                new GlicTaskMenuCoordinator(
                        activity,
                        () -> mTabModelSelector,
                        mToggleGlicCallback,
                        GlicInvocationSource.TOP_CHROME_BUTTON,
                        ButtonSource.TAB_STRIP);

        AtomicInteger dismissCount = new AtomicInteger();
        coordinator.setOnDismiss(
                () -> {
                    dismissCount.incrementAndGet();
                    assertFalse(coordinator.isShowing());
                    coordinator.dismiss();
                });

        List<GlicActivityRowData> rows =
                Collections.singletonList(
                        GlicActivityRowData.forConversation(
                                "conv-1",
                                "Chat",
                                "Subtitle",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false));
        coordinator.showFromRowData(
                new RectProvider(new Rect(0, 0, 100, 100)),
                activity.getWindow().getDecorView(),
                rows);
        assertTrue(coordinator.isShowing());

        coordinator.dismiss();

        assertEquals(1, dismissCount.get());
        assertFalse(coordinator.isShowing());
    }
}
