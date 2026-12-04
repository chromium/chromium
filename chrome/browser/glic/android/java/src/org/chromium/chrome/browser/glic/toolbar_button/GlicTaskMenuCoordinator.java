// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.text.TextUtils;
import android.view.View;
import android.view.View.OnClickListener;
import android.widget.PopupWindow.OnDismissListener;

import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.annotation.StyleRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.AttrUtils;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;
import java.util.function.Supplier;

/**
 * Coordinates the shared Activity Hub / task list pop-up menu for Glic buttons. Presents background
 * Gemini conversations and actor tasks inside an anchored popup window.
 */
@NullMarked
public class GlicTaskMenuCoordinator {
    @IntDef({ButtonSource.TOOLBAR, ButtonSource.TAB_STRIP, ButtonSource.BOTTOM_BAR})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ButtonSource {
        int TOOLBAR = 0;
        int TAB_STRIP = 1;
        int BOTTOM_BAR = 2;
    }

    private final Context mContext;

    private final Supplier<@Nullable TabModelSelector> mTabModelSelectorSupplier;
    private final GlicButtonDelegate mToggleGlicCallback;
    private final @Nullable GlicSplitButtonDelegateBridge mDelegateBridge;
    private final @GlicInvocationSource int mInvocationSource;
    private final @ButtonSource int mButtonSource;
    private @Nullable AnchoredPopupWindow mMenuWindow;
    private @Nullable OnDismissListener mOnDismiss;
    private int mMenuWidthPx;

    /**
     * Sets a listener to be called when the task menu is dismissed.
     *
     * @param onDismiss The listener to set.
     */
    public void setOnDismiss(@Nullable OnDismissListener onDismiss) {
        mOnDismiss = onDismiss;
    }

    /**
     * Constructs the task menu coordinator with a delegate bridge.
     *
     * @param context The Android context.
     * @param tabModelSelectorSupplier Supplier for the active TabModelSelector.
     * @param toggleGlicCallback Callback to activate or open the Glic UI sheet panel.
     * @param delegateBridge Delegate bridge for native task interaction events.
     * @param invocationSource The Glic invocation source.
     * @param buttonSource The source button triggering the menu.
     */
    public GlicTaskMenuCoordinator(
            Context context,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            GlicButtonDelegate toggleGlicCallback,
            @Nullable GlicSplitButtonDelegateBridge delegateBridge,
            @GlicInvocationSource int invocationSource,
            @ButtonSource int buttonSource) {
        mContext = context;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mToggleGlicCallback = toggleGlicCallback;
        mDelegateBridge = delegateBridge;
        mInvocationSource = invocationSource;
        mButtonSource = buttonSource;
    }

    /**
     * Constructs the task menu coordinator without a delegate bridge.
     *
     * @param context The Android context.
     * @param tabModelSelectorSupplier Supplier for the active TabModelSelector.
     * @param toggleGlicCallback Callback to activate or open the Glic UI sheet panel.
     * @param invocationSource The Glic invocation source.
     * @param buttonSource The source button triggering the menu.
     */
    public GlicTaskMenuCoordinator(
            Context context,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            GlicButtonDelegate toggleGlicCallback,
            @GlicInvocationSource int invocationSource,
            @ButtonSource int buttonSource) {
        this(
                context,
                tabModelSelectorSupplier,
                toggleGlicCallback,
                /* delegateBridge= */ null,
                invocationSource,
                buttonSource);
    }

    /**
     * Displays the task menu anchored directly against an Android View layout element.
     *
     * @param anchorView The View to anchor the pop-up list overlay.
     * @param tasks The collection of active actor tasks to list.
     */
    public void show(View anchorView, List<ActorTask> tasks) {
        showInternal(
                new ViewRectProvider(anchorView), anchorView.getRootView(), buildModelList(tasks));
    }

    /**
     * Displays the task menu anchored to coordinate boundaries supplied by a RectProvider using
     * pre-computed row data.
     *
     * @param rectProvider Coordinates defining the geometric anchor frame.
     * @param rootView The root view hierarchy stack to inject the popup layer.
     * @param rows The prioritized list of Activity Hub rows to list.
     */
    public void showFromRowData(
            RectProvider rectProvider, View rootView, List<GlicActivityRowData> rows) {
        showInternal(rectProvider, rootView, buildModelListFromRowData(rows));
    }

    /** Safely dismisses and tears down the floating activity popup window overlay if visible. */
    public void dismiss() {
        if (mMenuWindow != null) {
            AnchoredPopupWindow menuWindow = mMenuWindow;
            mMenuWindow = null;
            menuWindow.dismiss();
        }
    }

    /**
     * Checks whether the pop-up menu bubble is active and visible on screen.
     *
     * @return true if the window drop-down overlay is visible.
     */
    public boolean isShowing() {
        return mMenuWindow != null && mMenuWindow.isShowing();
    }

    /**
     * Creates and returns the content view for the activity menu list from a list of actor tasks.
     *
     * @param tasks The collection of active actor tasks to list.
     * @return The populated menu {@link View}.
     */
    @VisibleForTesting
    View createContentView(List<ActorTask> tasks) {
        return createContentView(buildModelList(tasks));
    }

    /**
     * Creates and returns the content view for the task menu list from a model list.
     *
     * @param modelList The {@link ModelList} of menu items.
     * @return The populated menu {@link View}.
     */
    @VisibleForTesting
    View createContentView(ModelList modelList) {
        ListMenu.Delegate delegate =
                new ListMenu.Delegate() {
                    @Override
                    public void onItemSelected(PropertyModel model, View view) {
                        OnClickListener listener = model.get(ListMenuItemProperties.CLICK_LISTENER);

                        if (listener != null) {
                            listener.onClick(view);
                        }
                    }
                };

        BasicListMenu listMenu =
                BrowserUiListMenuUtils.getBasicListMenu(mContext, modelList, delegate);
        View contentView = listMenu.getContentView();

        int maxWidthPx = AttrUtils.getDimensionPixelSize(mContext, R.attr.glicTaskMenuMaxWidth);
        if (mButtonSource == ButtonSource.TAB_STRIP) {
            mMenuWidthPx = maxWidthPx;
        } else {
            int lateralPadding = contentView.getPaddingLeft() + contentView.getPaddingRight();
            mMenuWidthPx = Math.min(listMenu.getMaxItemWidth() + lateralPadding, maxWidthPx);
        }

        return contentView;
    }

    /** Returns the desired menu width in pixels for testing. */
    int getMenuWidthPxForTesting() {
        return mMenuWidthPx;
    }

    private void showInternal(RectProvider rectProvider, View rootView, ModelList modelList) {
        dismiss();
        if (modelList.isEmpty()) {
            return;
        }

        View contentView = createContentView(modelList);

        // Add gap to the right of the menu so it is not at the right edge of the screen.
        int endOffsetPx =
                mContext.getResources().getDimensionPixelSize(R.dimen.glic_task_menu_end_offset);
        int maxWidthPx = AttrUtils.getDimensionPixelSize(mContext, R.attr.glicTaskMenuMaxWidth);

        mMenuWindow =
                new AnchoredPopupWindow.Builder(
                                mContext,
                                rootView,
                                new ColorDrawable(Color.TRANSPARENT),
                                () -> contentView,
                                rectProvider)
                        .setFocusable(true)
                        .setTouchModal(true)
                        .setDismissOnTouchInteraction(true)
                        .setHorizontalOverlapAnchor(true)
                        .setVerticalOverlapAnchor(false)
                        .setPreferredHorizontalOrientation(
                                AnchoredPopupWindow.HorizontalOrientation.LAYOUT_DIRECTION)
                        .setDesiredContentWidth(mMenuWidthPx)
                        .setMaxWidth(maxWidthPx)
                        .setMargin(endOffsetPx)
                        .setAnimateFromAnchor(true)
                        .setAllowNonTouchableSize(true)
                        .build();
        mMenuWindow.addOnDismissListener(
                () -> {
                    if (mOnDismiss != null) {
                        mOnDismiss.onDismiss();
                    }
                    if (mDelegateBridge != null) {
                        mDelegateBridge.onActorTaskListBubbleDismissed();
                    }
                });
        mMenuWindow.show();
    }

    /** Constructs the model list from a collection of Activity Hub row data. */
    @VisibleForTesting
    ModelList buildModelListFromRowData(List<GlicActivityRowData> rows) {
        ModelList modelList = new ModelList();
        for (GlicActivityRowData row : rows) {
            modelList.add(
                    buildTaskListItem(
                            row.title,
                            row.subtitle,
                            row.iconType,
                            row.isEnabled,
                            row.hasTab,
                            row.needsReview,
                            row.isHighlighted,
                            createRowClickListener(row)));
        }

        maybeAddOpenChatSection(modelList);
        return modelList;
    }

    private @Nullable OnClickListener createRowClickListener(GlicActivityRowData row) {
        if (!row.isEnabled) {
            return null;
        }
        if (row.isTaskRow()) {
            return v -> {
                dismiss();
                if (mDelegateBridge != null) {
                    mDelegateBridge.onTaskRowClicked(row.taskId);
                    if (row.tabId == Tab.INVALID_TAB_ID && TextUtils.isEmpty(row.conversationId)) {
                        mToggleGlicCallback.onClick(/* preventClose= */ true, mInvocationSource);
                    }
                } else {
                    TabModelSelector selector = mTabModelSelectorSupplier.get();
                    if (selector != null && row.tabId != Tab.INVALID_TAB_ID) {
                        TabModelUtils.selectTabById(
                                selector, row.tabId, TabSelectionType.FROM_USER);
                    }
                    mToggleGlicCallback.onClick(/* preventClose= */ true, mInvocationSource);
                }
            };
        }
        if (!TextUtils.isEmpty(row.conversationId)) {
            String conversationId = row.conversationId;
            return v -> {
                dismiss();
                if (mDelegateBridge != null) {
                    mDelegateBridge.onConversationRowClicked(conversationId);
                }
            };
        }
        return null;
    }

    /** Constructs the model list from a collection of actor tasks. */
    @VisibleForTesting
    ModelList buildModelList(List<ActorTask> tasks) {
        ModelList modelList = new ModelList();
        // TODO(crbug.com/498721993): Listen to the task and update menu item when needed.
        for (ActorTask task : tasks) {
            boolean needsReview =
                    GlicButtonStateController.mapTaskStateToButtonState(task.getState())
                            == GlicButtonStateController.ButtonState.NEEDS_REVIEW;
            String subtitle =
                    mButtonSource == ButtonSource.TAB_STRIP
                            ? getTaskSubtitle(mContext, task)
                            : null;
            OnClickListener clickListener =
                    v -> {
                        dismiss();
                        switchToActuatingTab(task);
                        mToggleGlicCallback.onClick(/* preventClose= */ true, mInvocationSource);
                        if (mDelegateBridge != null) {
                            mDelegateBridge.onTaskRowClicked(task.getId());
                        }
                    };

            @GlicActivityIcon
            int iconType = needsReview ? GlicActivityIcon.HOURGLASS : GlicActivityIcon.CURSOR_SPARK;
            modelList.add(
                    buildTaskListItem(
                            task.getTitle(),
                            subtitle,
                            iconType,
                            /* isEnabled= */ true,
                            /* hasTab= */ true,
                            needsReview,
                            /* isHighlighted= */ false,
                            clickListener));
        }

        maybeAddOpenChatSection(modelList);
        return modelList;
    }

    private ListItem buildTaskListItem(
            String title,
            @Nullable String subtitle,
            @GlicActivityIcon int iconType,
            boolean isEnabled,
            boolean hasTab,
            boolean needsReview,
            boolean isHighlighted,
            @Nullable OnClickListener clickListener) {
        int endIconWidthPx =
                AttrUtils.getDimensionPixelSize(mContext, R.attr.glicTaskMenuEndIconWidth);
        ListItemBuilder builder =
                new ListItemBuilder()
                        .withTitle(title)
                        .withIsIncognito(false)
                        .withIsTextEllipsizedAtEnd(true)
                        .withEnabled(isEnabled)
                        .withStartIconRes(getStartIconRes(iconType));

        if (isHighlighted && isEnabled) {
            builder.withIconTintColorStateList(R.color.default_icon_color_accent1_tint_list);
        }

        if (clickListener != null) {
            builder.withClickListener(clickListener);
        }

        if (mButtonSource == ButtonSource.TAB_STRIP) {
            int verticalPaddingPx =
                    mContext.getResources()
                            .getDimensionPixelSize(R.dimen.glic_task_menu_item_vertical_padding);
            @StyleRes
            int titleAppearance =
                    isEnabled
                            ? R.style.TextAppearance_TextLarge_Primary
                            : R.style.TextAppearance_TextLarge_Disabled;
            builder.withVerticalPaddingPx(verticalPaddingPx)
                    .withTextAppearanceStyle(titleAppearance);
            if (!TextUtils.isEmpty(subtitle)) {
                @StyleRes
                int subtitleAppearance =
                        !isEnabled
                                ? R.style.TextAppearance_TextMedium_Disabled
                                : isHighlighted
                                        ? R.style.TextAppearance_TextMedium_Accent1
                                        : R.style.TextAppearance_TextMedium_Secondary;
                builder.withSubtitle(subtitle)
                        .withSubtitleTextAppearanceStyle(subtitleAppearance)
                        .withIsSubtitleEllipsizedAtEnd(true);
            }
        }

        @DrawableRes
        int endIconRes =
                getEndIconRes(
                        isEnabled,
                        hasTab,
                        needsReview,
                        /* showActionIcons= */ mButtonSource == ButtonSource.TAB_STRIP);
        boolean shouldTintEndIcon =
                endIconRes != Resources.ID_NULL
                        && !isHighlighted
                        && endIconRes != R.drawable.glic_menu_dot
                        && endIconRes != R.drawable.glic_menu_end_icon_needs_review;
        builder.withEndIconRes(endIconRes).withShouldTintEndIcon(shouldTintEndIcon);
        if (endIconRes != Resources.ID_NULL) {
            builder.withEndIconWidth(endIconWidthPx);
        }

        return builder.build();
    }

    private void maybeAddOpenChatSection(ModelList modelList) {
        if (!shouldShowOpenChat()) {
            return;
        }
        // Divider
        modelList.add(BasicListMenu.buildMenuDivider(false));

        // Open Chat
        modelList.add(
                new ListItemBuilder()
                        .withTitleRes(R.string.glic_open_gemini_label)
                        .withStartIconRes(R.drawable.ic_spark_24dp)
                        .withIsIncognito(false)
                        .withClickListener(
                                v -> {
                                    mToggleGlicCallback.onClick(
                                            /* preventClose= */ false, mInvocationSource);
                                    dismiss();
                                })
                        .build());
    }

    private String getTaskSubtitle(Context context, ActorTask task) {
        boolean hasTab = false;
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector != null) {
            for (int tabId : task.getLastActedTabs()) {
                if (selector.getTabById(tabId) != null) {
                    hasTab = true;
                    break;
                }
            }
        }

        if (!hasTab && task.isCompleted()) {
            return context.getString(R.string.actor_task_list_bubble_row_tab_closed_subtitle);
        }

        switch (task.getState()) {
            case ActorTaskState.WAITING_ON_USER:
            case ActorTaskState.PAUSED_BY_ACTOR:
                return context.getString(R.string.actor_task_list_bubble_row_check_task_subtitle);
            case ActorTaskState.FINISHED:
                return context.getString(
                        R.string.actor_task_list_bubble_row_completed_task_subtitle);
            case ActorTaskState.FAILED:
                return context.getString(R.string.actor_task_list_bubble_row_failed_task_subtitle);
            case ActorTaskState.PAUSED_BY_USER:
                return context.getString(R.string.actor_task_list_bubble_row_paused_task_subtitle);
            default:
                return context.getString(R.string.actor_task_list_bubble_row_acting_task_subtitle);
        }
    }

    private void switchToActuatingTab(ActorTask task) {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null) return;

        for (int tabId : task.getLastActedTabs()) {
            if (selector.getTabById(tabId) != null) {
                TabModelUtils.selectTabById(selector, tabId, TabSelectionType.FROM_USER);
                return;
            }
        }

        if (task.isCompleted()) {
            // If the task is completed/stopped and its tab was closed by the user, open a new NTP
            // tab.
            selector.openNewTab(
                    new LoadUrlParams(UrlConstantResolver.getOriginalNativeNtpUrl()),
                    TabLaunchType.FROM_CHROME_UI,
                    /* parent= */ null,
                    /* incognito= */ false);
        }
    }

    @DrawableRes
    private static int getStartIconRes(@GlicActivityIcon int iconType) {
        switch (iconType) {
            case GlicActivityIcon.HOURGLASS:
                return R.drawable.ic_hourglass_empty_24dp;
            case GlicActivityIcon.TASK_SPARK:
                return R.drawable.task_spark_24dp;
            case GlicActivityIcon.CHAT_SPARK:
                return R.drawable.ic_chat_spark_24dp;
            case GlicActivityIcon.AUTO_BROWSE:
            case GlicActivityIcon.CURSOR_SPARK:
            case GlicActivityIcon.NONE:
            default:
                return R.drawable.ic_arrow_selector_spark_24dp;
        }
    }

    @DrawableRes
    private static int getEndIconRes(
            boolean isEnabled, boolean hasTab, boolean needsReview, boolean showActionIcons) {
        if (!isEnabled) {
            return Resources.ID_NULL;
        }
        if (showActionIcons) {
            if (!hasTab) {
                return Resources.ID_NULL;
            }
            return needsReview
                    ? R.drawable.glic_menu_end_icon_needs_review
                    : R.drawable.glic_menu_end_icon_standard;
        }
        return needsReview ? R.drawable.glic_menu_dot : Resources.ID_NULL;
    }

    private boolean shouldShowOpenChat() {
        return mButtonSource != ButtonSource.TAB_STRIP;
    }
}
