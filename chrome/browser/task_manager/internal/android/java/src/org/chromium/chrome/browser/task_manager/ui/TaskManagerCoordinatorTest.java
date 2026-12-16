// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.task_manager.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.ALL_COLUMN_KEYS;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.COLUMNS;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.CPU;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.HEADER_PROPERTY_KEYS;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.IS_SELECTED;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.MEMORY_FOOTPRINT;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.NETWORK_USAGE;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.PROCESS_ID;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.SELECTED_CATEGORY;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.SORT_DESCRIPTOR;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.TASK_ICON;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.TASK_ID;
import static org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.TASK_NAME;

import android.app.Activity;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.core.view.ViewCompat;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.Category;
import org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.RowType;
import org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.SortDescriptor;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.ui.base.BytesFormatting;
import org.chromium.ui.base.BytesFormattingJni;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuCheckItemProperties;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.List;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TASK_MANAGER_TOOLBAR)
public class TaskManagerCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private BytesFormatting.Natives mBytesFormattingJni;
    @Mock private TaskManagerMediator mMediator;

    Activity mActivity;
    PropertyModel mHeaderModel;
    ModelList mTasksModel;

    LinearLayout mHeaderView;
    RecyclerView mRecyclerView;
    TextView mEmptyView;

    TaskManagerCoordinator mCoordinator;

    PropertyKey[] mTaskModelKeys;

    @Before
    public void setUp() {
        BytesFormattingJni.setInstanceForTesting(mBytesFormattingJni);

        mActivity = Robolectric.buildActivity(Activity.class).setup().visible().get();
        mActivity.setTheme(R.style.Theme_Chromium_Activity);

        mActivity.setContentView(R.layout.task_manager_activity);
        View taskManagerView = mActivity.findViewById(android.R.id.content);

        mHeaderModel = new PropertyModel(HEADER_PROPERTY_KEYS);
        mTasksModel = new ModelList();

        mCoordinator =
                new TaskManagerCoordinator(taskManagerView, mHeaderModel, mTasksModel, mMediator);

        mHeaderView = mActivity.findViewById(R.id.header_linear_layout);
        mRecyclerView = mActivity.findViewById(R.id.tasks_view);
        mEmptyView = mActivity.findViewById(R.id.empty_view);

        assertTrue(mHeaderView.isShown());
        assertTrue(mEmptyView.isShown());
        assertFalse(mRecyclerView.isShown());

        PropertyKey[] columnKeys =
                new PropertyKey[] {TASK_NAME, MEMORY_FOOTPRINT, CPU, NETWORK_USAGE, PROCESS_ID};
        mTaskModelKeys =
                PropertyModel.concatKeys(
                        columnKeys, new PropertyKey[] {TASK_ID, IS_SELECTED, TASK_ICON});

        mHeaderModel.set(COLUMNS, columnKeys);
    }

    @Test
    public void testTaskProperties() {
        doReturn("100 MB").when(mBytesFormattingJni).formatBytes(100L * 1024L * 1024L);

        PropertyModel task =
                new PropertyModel.Builder(mTaskModelKeys)
                        .with(TASK_ID, 1)
                        .with(TASK_NAME, "foo")
                        .with(MEMORY_FOOTPRINT, 100L * 1024L * 1024L)
                        .with(CPU, 10F)
                        .with(NETWORK_USAGE, 0)
                        .with(PROCESS_ID, 1234)
                        .with(IS_SELECTED, false)
                        .build();
        mTasksModel.add(new ListItem(RowType.TASK, task));

        mRecyclerView.layout(0, 0, 1024, 640); // let the items render

        assertNotNull(mHeaderView.findViewById(R.id.task_name));

        View taskView = mRecyclerView.findViewHolderForAdapterPosition(0).itemView;

        TextView taskName = taskView.findViewById(R.id.task_name);
        TextView memoryFootprint = taskView.findViewById(R.id.memory_footprint);
        TextView cpu = taskView.findViewById(R.id.cpu);
        TextView networkUsage = taskView.findViewById(R.id.network_usage);
        TextView processId = taskView.findViewById(R.id.process_id);

        assertEquals("foo", taskName.getText().toString());
        assertEquals("100 MB", memoryFootprint.getText().toString());
        assertEquals("10.0", cpu.getText().toString());
        assertEquals("0", networkUsage.getText().toString());
        assertEquals("1234", processId.getText().toString());

        task.set(MEMORY_FOOTPRINT, -1);
        task.set(CPU, Float.NaN);

        assertEquals("–", memoryFootprint.getText().toString());
        assertEquals("–", cpu.getText().toString());
    }

    @Test
    public void testSelectedRowColor() {
        mTasksModel.add(
                new ListItem(
                        RowType.TASK,
                        new PropertyModel.Builder(mTaskModelKeys)
                                .with(IS_SELECTED, false)
                                .build()));

        mRecyclerView.layout(0, 0, 1024, 640);

        View itemView = mRecyclerView.findViewHolderForAdapterPosition(0).itemView;
        TextView taskName = itemView.findViewById(R.id.task_name);
        assertNotNull(itemView.getBackground());
        assertFalse(itemView.isSelected());
        Drawable unselectedIcon = taskName.getCompoundDrawablesRelative()[0];
        assertNotNull(unselectedIcon);

        ColorDrawable unselectedDrawable = (ColorDrawable) itemView.getBackground().getCurrent();
        assertEquals(
                SemanticColorUtils.getColorSurfaceContainer(mActivity),
                unselectedDrawable.getColor());

        mTasksModel.get(0).model.set(IS_SELECTED, true);

        assertTrue(itemView.isSelected());
        Drawable selectedIcon = taskName.getCompoundDrawablesRelative()[0];
        assertNotNull(selectedIcon);
        assertNotEquals(unselectedIcon, selectedIcon);
        ColorDrawable selectedDrawable = (ColorDrawable) itemView.getBackground().getCurrent();
        assertEquals(
                SemanticColorUtils.getColorSecondaryContainer(mActivity),
                selectedDrawable.getColor());
    }

    @Test
    public void testHeaderDividers() {
        assertEquals(LinearLayout.SHOW_DIVIDER_MIDDLE, mHeaderView.getShowDividers());
        assertNotNull(mHeaderView.getDividerDrawable());
    }

    @Test
    public void testSortIndicator() {
        ViewGroup taskNameColumn = mHeaderView.findViewById(R.id.task_name);
        TextView taskNameHeader = (TextView) taskNameColumn.getChildAt(0);
        String defaultText = taskNameHeader.getText().toString();

        assertEquals(ViewGroup.LayoutParams.WRAP_CONTENT, taskNameHeader.getLayoutParams().width);
        assertNotEquals("", defaultText);
        assertNull(taskNameHeader.getCompoundDrawablesRelative()[2]);
        assertFalse(taskNameColumn.isSelected());
        assertNull(ViewCompat.getStateDescription(taskNameColumn));

        mHeaderModel.set(SORT_DESCRIPTOR, new SortDescriptor(TASK_NAME, false));
        assertTrue(taskNameColumn.isSelected());
        assertEquals(
                mActivity.getString(R.string.task_manager_sorted_descending),
                ViewCompat.getStateDescription(taskNameColumn));
        assertEquals(defaultText, taskNameHeader.getText().toString());
        Drawable downArrow = taskNameHeader.getCompoundDrawablesRelative()[2];
        assertNotNull(downArrow);
        assertEquals(R.drawable.ic_sort_arrow_down, shadowOf(downArrow).getCreatedFromResId());

        mHeaderModel.set(SORT_DESCRIPTOR, new SortDescriptor(TASK_NAME, true));
        assertTrue(taskNameColumn.isSelected());
        assertEquals(
                mActivity.getString(R.string.task_manager_sorted_ascending),
                ViewCompat.getStateDescription(taskNameColumn));
        assertEquals(defaultText, taskNameHeader.getText().toString());
        Drawable upArrow = taskNameHeader.getCompoundDrawablesRelative()[2];
        assertNotNull(upArrow);
        assertEquals(R.drawable.ic_sort_arrow_up, shadowOf(upArrow).getCreatedFromResId());
        assertEquals(downArrow.getIntrinsicWidth(), upArrow.getIntrinsicWidth());
        assertEquals(downArrow.getIntrinsicHeight(), upArrow.getIntrinsicHeight());

        mHeaderModel.set(SORT_DESCRIPTOR, null);
        assertFalse(taskNameColumn.isSelected());
        assertNull(ViewCompat.getStateDescription(taskNameColumn));
        assertNull(taskNameHeader.getCompoundDrawablesRelative()[2]);
    }

    @Test
    public void testContextMenuModelList() {
        mHeaderModel.set(COLUMNS, new PropertyKey[] {TASK_NAME, CPU});

        ModelList menuItems = mCoordinator.buildContextMenuModelList();

        assertEquals(ALL_COLUMN_KEYS.length, menuItems.size());

        ListItem taskNameItem = menuItems.get(List.of(ALL_COLUMN_KEYS).indexOf(TASK_NAME));
        assertEquals(ListItemType.MENU_ITEM_WITH_CHECKBOX, taskNameItem.type);
        assertNotEquals("", taskNameItem.model.get(ListMenuItemProperties.TITLE));
        assertTrue(taskNameItem.model.get(ListMenuCheckItemProperties.CHECKED));

        ListItem processIdItem = menuItems.get(List.of(ALL_COLUMN_KEYS).indexOf(PROCESS_ID));
        assertEquals(ListItemType.MENU_ITEM_WITH_CHECKBOX, processIdItem.type);
        assertFalse(processIdItem.model.get(ListMenuCheckItemProperties.CHECKED));
    }

    @Test
    public void testShowContextMenu() {
        assertNull(mCoordinator.getContextMenuPopupForTesting());

        mCoordinator.showContextMenu(mHeaderView, new ViewRectProvider(mHeaderView));
        assertNotNull(mCoordinator.getContextMenuPopupForTesting());
        assertTrue(mCoordinator.getContextMenuPopupForTesting().isShowing());

        View contentView = mCoordinator.getContextMenuPopupForTesting().getContentView();
        ListView listView = contentView.findViewById(org.chromium.ui.R.id.menu_list);
        assertNotNull(listView);

        doReturn(true).when(mMediator).toggleColumnFiltering(TASK_NAME);
        View firstItemView = listView.getAdapter().getView(0, null, listView);
        firstItemView.performClick();
        verify(mMediator).toggleColumnFiltering(TASK_NAME);

        mCoordinator.getContextMenuPopupForTesting().dismiss();
        assertNull(mCoordinator.getContextMenuPopupForTesting());
    }

    @Test
    public void testCategoryChips_click() {
        ChipView tabsChip = mActivity.findViewById(R.id.category_chip_tabs);
        ChipView browserChip = mActivity.findViewById(R.id.category_chip_browser);
        ChipView allChip = mActivity.findViewById(R.id.category_chip_all);

        assertNotNull(tabsChip);
        assertNotNull(browserChip);
        assertNotNull(allChip);

        tabsChip.performClick();
        verify(mMediator).setSelectedCategory(Category.TABS_AND_EXTENSIONS);

        browserChip.performClick();
        verify(mMediator).setSelectedCategory(Category.BROWSER);

        allChip.performClick();
        verify(mMediator).setSelectedCategory(Category.ALL_TASKS);
    }

    @Test
    public void testCategoryChips_selectionChange() {
        ChipView tabsChip = mActivity.findViewById(R.id.category_chip_tabs);
        ChipView browserChip = mActivity.findViewById(R.id.category_chip_browser);
        ChipView allChip = mActivity.findViewById(R.id.category_chip_all);

        mHeaderModel.set(SELECTED_CATEGORY, Category.TABS_AND_EXTENSIONS);
        assertTrue(tabsChip.isSelected());
        assertFalse(browserChip.isSelected());
        assertFalse(allChip.isSelected());

        mHeaderModel.set(SELECTED_CATEGORY, Category.BROWSER);
        assertFalse(tabsChip.isSelected());
        assertTrue(browserChip.isSelected());
        assertFalse(allChip.isSelected());

        mHeaderModel.set(SELECTED_CATEGORY, Category.ALL_TASKS);
        assertFalse(tabsChip.isSelected());
        assertFalse(browserChip.isSelected());
        assertTrue(allChip.isSelected());
    }

    @Test
    public void testToolbarMaxWidth() {
        View toolbar = mActivity.findViewById(R.id.task_manager_toolbar);
        assertNotNull(toolbar);

        @Px
        int maxWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.task_manager_toolbar_max_width);
        @Px int parentWidth = maxWidth + 500;
        toolbar.measure(
                View.MeasureSpec.makeMeasureSpec(parentWidth, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));

        assertEquals(maxWidth, toolbar.getMeasuredWidth());
    }

    @Test
    public void testRightClickOnRecyclerViewShowsContextMenu() {
        assertNull(mCoordinator.getContextMenuPopupForTesting());

        PropertyModel task =
                new PropertyModel.Builder(mTaskModelKeys)
                        .with(TASK_ID, 1)
                        .with(TASK_NAME, "foo")
                        .build();
        mTasksModel.add(new ListItem(RowType.TASK, task));

        long now = SystemClock.uptimeMillis();
        MotionEvent rightClickDown =
                MotionEvent.obtain(
                        now,
                        now,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 10f,
                        /* y= */ 10f,
                        /* metaState= */ 0);
        rightClickDown.setButtonState(MotionEvent.BUTTON_SECONDARY);

        mRecyclerView.dispatchTouchEvent(rightClickDown);

        assertNotNull(mCoordinator.getContextMenuPopupForTesting());
        assertTrue(mCoordinator.getContextMenuPopupForTesting().isShowing());

        mCoordinator.getContextMenuPopupForTesting().dismiss();
    }

    @Test
    public void testRightClickOnEmptyViewShowsNoContextMenu() {
        assertNull(mCoordinator.getContextMenuPopupForTesting());

        long now = SystemClock.uptimeMillis();
        MotionEvent rightClickDown =
                MotionEvent.obtain(
                        now,
                        now,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 10f,
                        /* y= */ 10f,
                        /* metaState= */ 0);
        rightClickDown.setButtonState(MotionEvent.BUTTON_SECONDARY);

        mEmptyView.dispatchTouchEvent(rightClickDown);

        assertNull(mCoordinator.getContextMenuPopupForTesting());
    }

    @Test
    public void testEmptyView() {
        assertTrue(mEmptyView.isShown());
        assertFalse(mRecyclerView.isShown());
        assertEquals("No tasks", mEmptyView.getText().toString());

        PropertyModel task =
                new PropertyModel.Builder(mTaskModelKeys)
                        .with(TASK_ID, 1)
                        .with(TASK_NAME, "foo")
                        .build();
        mTasksModel.add(new ListItem(RowType.TASK, task));

        assertFalse(mEmptyView.isShown());
        assertTrue(mRecyclerView.isShown());

        mTasksModel.removeAt(0);

        assertTrue(mEmptyView.isShown());
        assertFalse(mRecyclerView.isShown());
    }

    @Test
    @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void testTaskNameTooltipWhenEllipsized() {
        String shortName = "Short";
        String longName = "Very long task name that will definitely be ellipsized in a narrow view";
        PropertyModel task =
                new PropertyModel.Builder(mTaskModelKeys)
                        .with(TASK_ID, 1)
                        .with(TASK_NAME, shortName)
                        .with(IS_SELECTED, false)
                        .build();
        mTasksModel.add(new ListItem(RowType.TASK, task));

        mRecyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(1024, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(640, View.MeasureSpec.EXACTLY));
        mRecyclerView.layout(0, 0, 1024, 640);

        View taskView = mRecyclerView.findViewHolderForAdapterPosition(0).itemView;
        TextView taskName = taskView.findViewById(R.id.task_name);
        assertNull(taskName.getTooltipText());

        task.set(TASK_NAME, longName);
        assertEquals(longName, taskName.getTooltipText().toString());

        task.set(TASK_NAME, shortName);
        assertNull(taskName.getTooltipText());
    }
}
