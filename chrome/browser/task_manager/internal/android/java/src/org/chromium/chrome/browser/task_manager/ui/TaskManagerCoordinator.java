// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.task_manager.ui;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.text.Editable;
import android.text.Layout;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.annotation.IdRes;
import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.view.ViewCompat;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.Category;
import org.chromium.chrome.browser.task_manager.ui.TaskManagerProperties.SortDescriptor;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.DialogListItemDecoration;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuCheckItemProperties;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.ListObservable.ListObserver;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.ButtonCompat;
import org.chromium.ui.widget.RectProvider;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/** Binds the model and the view of task manager. */
@NullMarked
class TaskManagerCoordinator {
    private static final @Category int[] CATEGORIES = {
        Category.TABS_AND_EXTENSIONS, Category.BROWSER, Category.ALL_TASKS,
    };

    private final PropertyModel mHeaderModel;

    private final TaskManagerMediator mMediator;

    private final LinearLayout mHeaderView;
    private final RecyclerView mRecyclerView;
    private final TextView mEmptyView;
    private final ModelList mTasksModel;
    private final ListObserver<Void> mTasksModelObserver;
    private final SimpleRecyclerViewAdapter mAdapter;
    private final List<PropertyModelChangeProcessor<PropertyModel, View, PropertyKey>>
            mModelChangeProcessors = new ArrayList<>();

    private @Nullable AnchoredPopupWindow mContextMenuPopup;

    /** Sets up the UI in the activity, binding the activity and the model. */
    TaskManagerCoordinator(
            View taskManagerView,
            PropertyModel headerModel,
            ModelList tasksModel,
            TaskManagerMediator mediator) {
        mHeaderModel = headerModel;
        mMediator = mediator;

        mHeaderView = taskManagerView.findViewById(R.id.header_linear_layout);

        mModelChangeProcessors.add(
                PropertyModelChangeProcessor.create(
                        headerModel,
                        mHeaderView,
                        (model, view, key) -> {
                            for (PropertyKey columnKey : TaskManagerProperties.ALL_COLUMN_KEYS) {
                                view.findViewById(getTaskItemViewId(columnKey))
                                        .setOnClickListener(
                                                _ -> mMediator.cycleSortOrder(columnKey));
                            }
                            bindHeader(model, view, key);
                        }));

        mRecyclerView = taskManagerView.findViewById(R.id.tasks_view);
        mRecyclerView.setLayoutManager(
                new LinearLayoutManager(
                        mRecyclerView.getContext(), LinearLayoutManager.VERTICAL, false));
        @Px
        int itemSpacing =
                mRecyclerView.getResources().getDimensionPixelSize(R.dimen.task_item_margin_bottom);
        mRecyclerView.addItemDecoration(new DialogListItemDecoration(itemSpacing));
        mRecyclerView.addOnItemTouchListener(
                new RecyclerView.SimpleOnItemTouchListener() {
                    @Override
                    public boolean onInterceptTouchEvent(RecyclerView rv, MotionEvent e) {
                        if ((e.getButtonState() & MotionEvent.BUTTON_SECONDARY) == 0) return false;
                        if (e.getActionMasked() != MotionEvent.ACTION_DOWN) return true;
                        View child = rv.findChildViewUnder(e.getX(), e.getY());
                        int[] location = getEventLocationInWindow(rv, e);
                        showContextMenu(
                                child,
                                new RectProvider(
                                        new Rect(
                                                location[0],
                                                location[1],
                                                location[0],
                                                location[1])));
                        return true;
                    }
                });

        mTasksModel = tasksModel;
        mAdapter = new SimpleRecyclerViewAdapter(tasksModel);
        mRecyclerView.setAdapter(mAdapter);
        mEmptyView = taskManagerView.findViewById(R.id.empty_view);
        mTasksModelObserver =
                new ListObserver<Void>() {
                    @Override
                    public void onItemRangeInserted(ListObservable source, int index, int count) {
                        updateEmptyView();
                        mRecyclerView.invalidateItemDecorations();
                    }

                    @Override
                    public void onItemRangeRemoved(ListObservable source, int index, int count) {
                        updateEmptyView();
                        mRecyclerView.invalidateItemDecorations();
                    }
                };
        mTasksModel.addObserver(mTasksModelObserver);
        updateEmptyView();

        mAdapter.registerType(
                TaskManagerProperties.RowType.TASK,
                (parent) -> {
                    View view =
                            LayoutInflater.from(parent.getContext())
                                    .inflate(R.layout.task_item, parent, false);
                    TextView taskNameView =
                            view.findViewById(getTaskItemViewId(TaskManagerProperties.TASK_NAME));
                    taskNameView.addOnLayoutChangeListener(
                            (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) ->
                                    updateTaskNameTooltip(taskNameView));
                    return view;
                },
                (model, view, key) -> {
                    mModelChangeProcessors.add(
                            PropertyModelChangeProcessor.create(
                                    headerModel,
                                    view,
                                    TaskManagerCoordinator::bindHeaderModelAndTaskView));

                    view.setOnClickListener(_ -> mMediator.toggleSelection(model));
                    bindTask(model, view, key);
                });

        ButtonCompat killButton = taskManagerView.findViewById(R.id.kill_button);
        killButton.setText(R.string.task_manager_kill);
        killButton.setEnabled(false);
        killButton.setOnClickListener((view) -> mMediator.killSelectedTasks());
        mMediator.onHasKillableSelectedTaskChanged(
                (hasSelectedTask) -> killButton.setEnabled(hasSelectedTask));

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.TASK_MANAGER_TOOLBAR)) {
            initToolbar(taskManagerView, headerModel);
        }

        mMediator.startObserving();
    }

    int[] getEventLocationInWindow(View view, MotionEvent e) {
        int[] location = new int[2];
        view.getLocationInWindow(location);
        location[0] += Math.round(e.getX());
        location[1] += Math.round(e.getY());
        return location;
    }

    private void updateEmptyView() {
        boolean isEmpty = mTasksModel.isEmpty();
        mEmptyView.setVisibility(isEmpty ? View.VISIBLE : View.GONE);
        mRecyclerView.setVisibility(isEmpty ? View.GONE : View.VISIBLE);
    }

    /** Revert the bindings made in the constructor. */
    void destroy() {
        if (mContextMenuPopup != null) {
            mContextMenuPopup.dismiss();
            mContextMenuPopup = null;
        }

        mTasksModel.removeObserver(mTasksModelObserver);
        mMediator.stopObserving();

        mModelChangeProcessors.forEach(PropertyModelChangeProcessor::destroy);
        mAdapter.destroy();
    }

    @VisibleForTesting
    void showContextMenu(@Nullable View anchorView, RectProvider rectProvider) {
        if (mContextMenuPopup != null && mContextMenuPopup.isShowing()) {
            return;
        }

        View anchor =
                (anchorView != null
                                && anchorView != mHeaderView.getRootView()
                                && anchorView != mHeaderView.getParent())
                        ? anchorView
                        : mHeaderView;

        ModelList menuItems = buildContextMenuModelList();
        BasicListMenu listMenu =
                BrowserUiListMenuUtils.getBasicListMenu(
                        anchor.getContext(),
                        menuItems,
                        (itemModel, view) -> {
                            int resId = itemModel.get(ListMenuItemProperties.MENU_ITEM_ID);
                            PropertyKey columnKey = getColumnKeyForResourceId(resId);
                            if (columnKey != null && mMediator.toggleColumnFiltering(columnKey)) {
                                boolean currentChecked =
                                        itemModel.get(ListMenuCheckItemProperties.CHECKED);
                                itemModel.set(ListMenuCheckItemProperties.CHECKED, !currentChecked);
                            }
                        });

        View contentView = listMenu.getContentView();
        final int lateralPadding = contentView.getPaddingLeft() + contentView.getPaddingRight();
        int minWidth =
                anchor.getResources()
                        .getDimensionPixelSize(org.chromium.ui.R.dimen.list_menu_width);
        int desiredWidth = Math.max(minWidth, listMenu.getMaxItemWidth() + lateralPadding);

        mContextMenuPopup =
                new AnchoredPopupWindow.Builder(
                                anchor.getContext(),
                                anchor,
                                new ColorDrawable(Color.TRANSPARENT),
                                () -> contentView,
                                rectProvider)
                        .setFocusable(true)
                        .setOutsideTouchable(true)
                        .setDismissOnScreenSizeChange(true)
                        .setDesiredContentWidth(desiredWidth)
                        .setAnimateFromAnchor(true)
                        .addOnDismissListener(() -> mContextMenuPopup = null)
                        .build();

        mContextMenuPopup.show();
    }

    @VisibleForTesting
    ModelList buildContextMenuModelList() {
        Set<PropertyKey> selectedColumns = Set.of(mHeaderModel.get(TaskManagerProperties.COLUMNS));
        ModelList listItems = new ModelList();

        for (PropertyKey columnKey : TaskManagerProperties.ALL_COLUMN_KEYS) {
            boolean isChecked = selectedColumns.contains(columnKey);
            PropertyModel itemModel =
                    new PropertyModel.Builder(ListMenuCheckItemProperties.ALL_KEYS)
                            .with(
                                    ListMenuItemProperties.TITLE,
                                    mHeaderView
                                            .getContext()
                                            .getString(getColumnTextResourceId(columnKey)))
                            .with(ListMenuCheckItemProperties.CHECKED, isChecked)
                            .with(ListMenuItemProperties.ENABLED, true)
                            .with(
                                    ListMenuItemProperties.MENU_ITEM_ID,
                                    getColumnTextResourceId(columnKey))
                            .build();

            listItems.add(new ListItem(ListItemType.MENU_ITEM_WITH_CHECKBOX, itemModel));
        }

        return listItems;
    }

    @Nullable AnchoredPopupWindow getContextMenuPopupForTesting() {
        return mContextMenuPopup;
    }

    private static void bindHeader(PropertyModel model, View view, PropertyKey unused) {
        SortDescriptor descriptor = model.get(TaskManagerProperties.SORT_DESCRIPTOR);
        Set<PropertyKey> selectedKeys = Set.of(model.get(TaskManagerProperties.COLUMNS));

        for (PropertyKey columnKey : TaskManagerProperties.ALL_COLUMN_KEYS) {
            ViewGroup columnView = view.findViewById(getTaskItemViewId(columnKey));
            if (!selectedKeys.contains(columnKey)) {
                columnView.setVisibility(View.GONE);
                continue;
            }
            columnView.setVisibility(View.VISIBLE);

            TextView textView = (TextView) columnView.getChildAt(0);
            textView.setText(getColumnTextResourceId(columnKey));

            boolean isSorted = descriptor != null && descriptor.key == columnKey;
            @DrawableRes int arrowRes = 0;
            String stateDescription = null;
            if (isSorted) {
                boolean ascending = assumeNonNull(descriptor).ascending;
                arrowRes = ascending ? R.drawable.ic_sort_arrow_up : R.drawable.ic_sort_arrow_down;
                stateDescription =
                        view.getResources()
                                .getString(
                                        ascending
                                                ? R.string.task_manager_sorted_ascending
                                                : R.string.task_manager_sorted_descending);
            }
            textView.setCompoundDrawablesRelativeWithIntrinsicBounds(
                    /* start= */ 0, /* top= */ 0, arrowRes, /* bottom= */ 0);
            columnView.setSelected(isSorted);
            ViewCompat.setStateDescription(columnView, stateDescription);
        }
    }

    private void bindTask(PropertyModel model, View view, PropertyKey key) {
        if (key == TaskManagerProperties.IS_SELECTED) {
            view.setSelected(model.get(TaskManagerProperties.IS_SELECTED));
            updateTaskIcon(model, view);
            if (!mRecyclerView.isComputingLayout()) {
                mRecyclerView.invalidateItemDecorations();
            }
            return;
        } else if (key == TaskManagerProperties.TASK_ICON) {
            updateTaskIcon(model, view);
            return;
        }

        if (!List.of(TaskManagerProperties.ALL_COLUMN_KEYS).contains(key)) {
            return;
        }

        TextView textView = view.findViewById(getTaskItemViewId(key));

        if (key == TaskManagerProperties.TASK_NAME) {
            textView.setText(model.get(TaskManagerProperties.TASK_NAME));
            updateTaskNameTooltip(textView);
        } else if (key == TaskManagerProperties.MEMORY_FOOTPRINT) {
            textView.setText(
                    PropertyStringifier.getMemoryUsageText(
                            view.getContext(), model.get(TaskManagerProperties.MEMORY_FOOTPRINT)));
        } else if (key == TaskManagerProperties.CPU) {
            textView.setText(
                    PropertyStringifier.getCpuUsageText(
                            view.getContext(), model.get(TaskManagerProperties.CPU)));
        } else if (key == TaskManagerProperties.NETWORK_USAGE) {
            textView.setText(
                    PropertyStringifier.getNetworkUsageText(
                            view.getContext(), model.get(TaskManagerProperties.NETWORK_USAGE)));
        } else if (key == TaskManagerProperties.PROCESS_ID) {
            textView.setText(String.valueOf(model.get(TaskManagerProperties.PROCESS_ID)));
        } else if (key == TaskManagerProperties.GPU_MEMORY) {
            textView.setText(
                    PropertyStringifier.getMemoryUsageText(
                            view.getContext(), model.get(TaskManagerProperties.GPU_MEMORY)));
        } else {
            throw new IllegalArgumentException("column key " + key + " not supported");
        }
    }

    private static void updateTaskIcon(PropertyModel model, View view) {
        Context context = view.getContext();
        Resources res = view.getResources();
        TextView textView = view.findViewById(getTaskItemViewId(TaskManagerProperties.TASK_NAME));
        boolean isSelected = model.get(TaskManagerProperties.IS_SELECTED);
        @Nullable Bitmap bitmap = model.get(TaskManagerProperties.TASK_ICON);
        @Nullable Drawable drawable;
        if (isSelected) {
            drawable = AppCompatResources.getDrawable(context, R.drawable.checkmark_circle_24dp);
        } else if (bitmap != null) {
            drawable = new BitmapDrawable(res, bitmap);
        } else {
            drawable = AppCompatResources.getDrawable(context, R.drawable.oval_shape);
            if (drawable != null) {
                drawable = drawable.mutate();
                drawable.setTint(SemanticColorUtils.getColorOutlineVariant(context));
            }
        }

        if (drawable != null) {
            int size = res.getDimensionPixelSize(R.dimen.default_favicon_size);
            drawable = drawable.mutate();
            drawable.setBounds(0, 0, size, size);
        }
        textView.setCompoundDrawablesRelative(
                drawable, /* top= */ null, /* end= */ null, /* bottom= */ null);
        textView.setCompoundDrawablePadding(20);
    }

    private static void updateTaskNameTooltip(TextView textView) {
        Layout layout = textView.getLayout();
        if (layout == null) return;
        boolean isEllipsized = layout.getLineCount() > 0 && layout.getEllipsisCount(0) > 0;
        @Nullable CharSequence tooltipText = isEllipsized ? textView.getText() : null;
        textView.setTooltipText(tooltipText);
    }

    private static void bindHeaderModelAndTaskView(
            PropertyModel model, View view, PropertyKey key) {
        if (key != TaskManagerProperties.COLUMNS) return;

        Set<PropertyKey> selectedKeys = Set.of(model.get(TaskManagerProperties.COLUMNS));
        for (PropertyKey columnKey : TaskManagerProperties.ALL_COLUMN_KEYS) {
            View textView = view.findViewById(getTaskItemViewId(columnKey));
            if (selectedKeys.contains(columnKey)) {
                textView.setVisibility(View.VISIBLE);
            } else {
                textView.setVisibility(View.GONE);
            }
        }
    }

    /** Converts the given header column key to the resource id of the text for the column. */
    static @StringRes int getColumnTextResourceId(PropertyKey columnKey) {
        if (columnKey == TaskManagerProperties.TASK_NAME) {
            return R.string.task_manager_task_column;
        } else if (columnKey == TaskManagerProperties.MEMORY_FOOTPRINT) {
            return R.string.task_manager_mem_footprint_column;
        } else if (columnKey == TaskManagerProperties.CPU) {
            return R.string.task_manager_cpu_column;
        } else if (columnKey == TaskManagerProperties.NETWORK_USAGE) {
            return R.string.task_manager_net_column;
        } else if (columnKey == TaskManagerProperties.PROCESS_ID) {
            return R.string.task_manager_process_id_column;
        } else if (columnKey == TaskManagerProperties.GPU_MEMORY) {
            return R.string.task_manager_video_memory_column;
        } else {
            throw new IllegalArgumentException("column key " + columnKey + " not supported");
        }
    }

    /** Converts the given resource id of the text for the column to the column property key. */
    private static @Nullable PropertyKey getColumnKeyForResourceId(@StringRes int resId) {
        for (PropertyKey key : TaskManagerProperties.ALL_COLUMN_KEYS) {
            if (getColumnTextResourceId(key) == resId) {
                return key;
            }
        }
        return null;
    }

    /**
     * Converts the given header column key to the resource id of the corresponding view in the task
     * item view.
     */
    static @IdRes int getTaskItemViewId(PropertyKey columnKey) {
        if (columnKey == TaskManagerProperties.TASK_NAME) {
            return R.id.task_name;
        } else if (columnKey == TaskManagerProperties.MEMORY_FOOTPRINT) {
            return R.id.memory_footprint;
        } else if (columnKey == TaskManagerProperties.CPU) {
            return R.id.cpu;
        } else if (columnKey == TaskManagerProperties.NETWORK_USAGE) {
            return R.id.network_usage;
        } else if (columnKey == TaskManagerProperties.PROCESS_ID) {
            return R.id.process_id;
        } else if (columnKey == TaskManagerProperties.GPU_MEMORY) {
            return R.id.gpu_memory_id;
        } else {
            throw new IllegalArgumentException("column key " + columnKey + " not supported");
        }
    }

    /** Converts the given category to the resource id of the corresponding ChipView. */
    static @IdRes int getCategoryChipId(@Category int category) {
        switch (category) {
            case Category.TABS_AND_EXTENSIONS:
                return R.id.category_chip_tabs;
            case Category.BROWSER:
                return R.id.category_chip_browser;
            case Category.ALL_TASKS:
                return R.id.category_chip_all;
            default:
                throw new IllegalArgumentException("category " + category + " not supported");
        }
    }

    private void initToolbar(View taskManagerView, PropertyModel headerModel) {
        ViewStub toolbarStub = taskManagerView.findViewById(R.id.task_manager_toolbar_stub);
        if (toolbarStub == null) return;
        View toolbarView = toolbarStub.inflate();
        initCategoryChips(toolbarView, headerModel);
        initSearchBox(toolbarView);
    }

    private void initCategoryChips(View toolbar, PropertyModel headerModel) {
        View chipsContainer = toolbar.findViewById(R.id.category_chips_container);
        if (chipsContainer == null) return;

        for (@Category int category : CATEGORIES) {
            ChipView chip = toolbar.findViewById(getCategoryChipId(category));
            if (chip != null) {
                // Update the chip data
                chip.setOnClickListener(v -> mMediator.setSelectedCategory(category));
            }
        }

        // Update the chip view
        mModelChangeProcessors.add(
                PropertyModelChangeProcessor.create(
                        headerModel,
                        chipsContainer,
                        (model, view, key) -> {
                            if (key == TaskManagerProperties.SELECTED_CATEGORY) {
                                updateCategoryChipsView(view, model);
                            }
                        }));
    }

    private static void updateCategoryChipsView(View container, PropertyModel model) {
        @Category int selected = model.get(TaskManagerProperties.SELECTED_CATEGORY);
        for (@Category int category : CATEGORIES) {
            ChipView chip = container.findViewById(getCategoryChipId(category));
            if (chip != null) {
                chip.setSelected(selected == category);
            }
        }
    }

    private void initSearchBox(View toolbar) {
        EditText searchInput = toolbar.findViewById(R.id.search_input);
        View clearSearchButton = toolbar.findViewById(R.id.clear_search_button);
        if (searchInput == null || clearSearchButton == null) return;

        searchInput.addTextChangedListener(
                new TextWatcher() {
                    @Override
                    public void beforeTextChanged(
                            CharSequence s, int start, int count, int after) {}

                    @Override
                    public void onTextChanged(CharSequence s, int start, int before, int count) {
                        boolean isEmpty = TextUtils.isEmpty(s);
                        clearSearchButton.setVisibility(isEmpty ? View.GONE : View.VISIBLE);
                        mMediator.setSearchQuery(s != null ? s.toString() : "");
                    }

                    @Override
                    public void afterTextChanged(Editable s) {}
                });

        searchInput.setOnEditorActionListener(
                (v, actionId, event) -> {
                    if (actionId == EditorInfo.IME_ACTION_SEARCH) {
                        KeyboardVisibilityDelegate.getInstance().hideKeyboard(v);
                        return true;
                    }
                    return false;
                });

        clearSearchButton.setOnClickListener(
                v -> {
                    searchInput.setText("");
                });
    }
}
