// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.hierarchicalmenu;

import android.graphics.Rect;
import android.os.Handler;
import android.text.TextUtils;
import android.view.View;
import android.widget.ListView;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/**
 * A controller for managing flyout menus in a list-based menu system. This class handles the logic
 * for displaying and dismissing nested submenus (flyouts) based on hover events. It also tracks the
 * currently highlighted menu path and uses a {@link FlyoutHandler} to interact with the actual
 * flyout popup windows.
 *
 * @param <T> The type representing the flyout popup window. This could be a Dialog, PopupWindow, or
 *     any other UI component used to display the submenu.
 */
@NullMarked
public class FlyoutController<T> implements Destroyable {

    private final HierarchicalMenuController<T> mMenuController;
    private final HierarchicalMenuKeyProvider mKeyProvider;
    private final FlyoutHandler<T> mFlyoutHandler;

    private final List<FlyoutPopupEntry<T>> mPopups;

    private @Nullable Runnable mFlyoutAfterDelayRunnable;
    private @Nullable View mPendingFlyoutParentView;

    /**
     * A data class holding a flyout popup window and the (optional) parent ListItem that triggered
     * it. The root popup will have a null parentItem.
     *
     * @param <T> The type of the object representing the flyout popup.
     */
    static class FlyoutPopupEntry<T> {
        public final @Nullable ListItem parentItem;
        public final T popupWindow;

        public FlyoutPopupEntry(@Nullable ListItem parentItem, T popupWindow) {
            this.parentItem = parentItem;
            this.popupWindow = popupWindow;
        }
    }

    /**
     * Defines a contract for managing a series of flyout popups, typically used for nested context
     * menus. An implementing class is responsible for the lifecycle of these popups, including
     * their creation, tracking, and dismissal as the user navigates the menu hierarchy.
     *
     * @param <T> The type of the object representing the flyout popup. This is generic to allow the
     *     implementation to use any UI component.
     */
    public interface FlyoutHandler<T> {
        /**
         * Gets the coordinates of a given popup window, relative to the main application window.
         *
         * @param popupWindow The popup window instance.
         * @return The {@link Rect} representing the popup's position and size.
         */
        Rect getPopupRect(T popupWindow);

        /**
         * Dismiss the given popup window.
         *
         * @param popupWindow The popup window instance.
         */
        void dismissPopup(T popupWindow);

        /**
         * Set focus state to a given window.
         *
         * @param popupWindow The popup window instance.
         * @param hasFocus Whether the window should have focus.
         */
        void setWindowFocus(T popupWindow, boolean hasFocus);

        /**
         * Creates and shows a flyout popup.
         *
         * @param modelList The {@link ModelList} to show.
         * @param view The View that got the hover.
         * @param dismissRunnable Runnable to run when the window is dismissed.
         * @param scrollListener The scroll listener to attach to the flyout popup.
         * @return The created popup of type {@link T}.
         */
        T createAndShowFlyoutPopup(
                List<ListItem> modelList,
                View view,
                Runnable dismissRunnable,
                View.OnScrollChangeListener scrollListener);

        /**
         * Callback triggered after one or more flyout popups are removed.
         *
         * @param removeFromIndex The minimum index of the removed popups.
         */
        default void afterFlyoutPopupsRemoved(int removeFromIndex) {}
    }

    /**
     * Constructs a {@link FlyoutController} instance.
     *
     * @param flyoutHandler The handler responsible for manipulating windows of type T.
     * @param keyProvider The {@link HierarchicalMenuKeyProvider} to use.
     * @param mainPopup The main, first level window of type T.
     * @param menuController The {@link HierarchicalMenuController} coordinating the nesting of
     *     windows of type T.
     * @param scrollListenerAttacher Callback to attach the scroll listener to the main popup.
     */
    public FlyoutController(
            FlyoutHandler<T> flyoutHandler,
            HierarchicalMenuKeyProvider keyProvider,
            T mainPopup,
            HierarchicalMenuController<T> menuController,
            Callback<View.OnScrollChangeListener> scrollListenerAttacher) {
        mFlyoutHandler = flyoutHandler;
        mKeyProvider = keyProvider;
        mMenuController = menuController;

        mPopups = new ArrayList<>();
        mPopups.add(new FlyoutPopupEntry<>(null, mainPopup));

        scrollListenerAttacher.onResult(new ThresholdScrollListener(0));
    }

    /**
     * Returns the main popup window.
     *
     * @return The main popup window.
     */
    public T getMainPopup() {
        assert mPopups.size() > 0;
        return mPopups.get(0).popupWindow;
    }

    /**
     * Returns the number of open popups.
     *
     * @return The number of popups, including the main popup.
     */
    public int getNumberOfPopups() {
        return mPopups.size();
    }

    /**
     * Trigger flyout immediately without the delay, e.g. when keyboard is used to navigate flyout
     * menus.
     *
     * @param item The ListItem that is the target of the focus event.
     * @param view The View associated with the hovered ListItem.
     * @param levelOfHoveredItem The depth of the item within the menu hierarchy (e.g., 0 for root
     *     items, 1 for sub-menu items).
     * @param highlightPath The complete list of items from the root of the menu to the currently
     *     hovered {@code item}, inclusive.
     * @param dismissRunnable The runnable to run when the menu closes.
     */
    public void enterFlyoutWithoutDelay(
            ListItem item,
            View view,
            int levelOfHoveredItem,
            List<ListItem> highlightPath,
            Runnable dismissRunnable) {
        mMenuController.updateHighlights(highlightPath);
        cancelFlyoutDelay();
        onFlyoutAfterDelay(item, view, levelOfHoveredItem, highlightPath, dismissRunnable);
    }

    /**
     * Remove flyout windows with levels larger than or equal to {@code clearFromIndex} immediately,
     * e.g. when keyboard is used to navigate flyout menus.
     *
     * @param clearFromIndex The minimum level of flyout popup to remove.
     * @param highlightPath The complete list of items from the root of the menu to the currently
     *     hovered {@code item}, inclusive.
     */
    public void exitFlyoutWithoutDelay(int clearFromIndex, List<ListItem> highlightPath) {
        // We do not dismiss the main, non-flyout popup here.
        if (clearFromIndex == 0) {
            return;
        }

        cancelFlyoutDelay();

        // We need to remove hover from the popup currently in focus.
        mMenuController.updateHighlights(
                highlightPath.subList(
                        0, Math.max(0, Math.min(highlightPath.size(), clearFromIndex - 1))));

        removeFlyoutWindows(clearFromIndex);
    }

    private void removeFlyoutWindows(int clearFromIndex) {
        // To dismiss all popups, use {@link #destroy()}.
        assert clearFromIndex > 0;

        if (clearFromIndex >= mPopups.size()) {
            return;
        }

        // Snapshot and remove entries before dismissing so synchronous onDismiss callbacks cannot
        // re-entrantly mutate mPopups while iterating.
        List<FlyoutPopupEntry<T>> toDismiss =
                new ArrayList<>(mPopups.subList(clearFromIndex, mPopups.size()));
        mPopups.subList(clearFromIndex, mPopups.size()).clear();

        dismissEntries(toDismiss);

        if (!mPopups.isEmpty()) {
            mFlyoutHandler.setWindowFocus(mPopups.get(mPopups.size() - 1).popupWindow, true);
        }
    }

    /**
     * Starts a timer that removes and adds flyout popups.
     *
     * @param item The hovered item.
     * @param view The hovered view.
     * @param levelOfHoveredItem The depth of the item within the menu hierarchy (e.g., 0 for root
     *     items, 1 for sub-menu items).
     * @param highlightPath The complete list of items from the root of the menu to the currently
     *     hovered {@code item}, inclusive.
     * @param dismissRunnable The runnable to run when the menu closes.
     */
    public void onItemHovered(
            ListItem item,
            View view,
            int levelOfHoveredItem,
            List<ListItem> highlightPath,
            Runnable dismissRunnable) {
        cancelFlyoutDelay();

        // We wait for a set period of time before we go on with the UI changes to ensure user
        // intent.
        mFlyoutAfterDelayRunnable =
                () -> {
                    onFlyoutAfterDelay(
                            item, view, levelOfHoveredItem, highlightPath, dismissRunnable);
                };
        mPendingFlyoutParentView = view;
        Handler handler = view.getHandler();
        assert handler != null;
        handler.postDelayed(
                mFlyoutAfterDelayRunnable,
                view.getContext().getResources().getInteger(R.integer.flyout_menu_delay_in_ms));
    }

    private void onFlyoutAfterDelay(
            ListItem hoveredItem,
            View view,
            int levelOfHoveredItem,
            List<ListItem> highlightPath,
            Runnable dismissRunnable) {
        if (levelOfHoveredItem >= mPopups.size()) {
            return;
        }

        boolean keepChildWindow = false;

        // If child popups exist.
        if (levelOfHoveredItem < mPopups.size() - 1) {
            // We want to keep the direct child open if the hover is still on the same child.
            FlyoutPopupEntry<T> currentFlyoutPopupEntry = mPopups.get(levelOfHoveredItem + 1);
            keepChildWindow = hoveredItem == currentFlyoutPopupEntry.parentItem;

            int clearFromIndex = keepChildWindow ? levelOfHoveredItem + 2 : levelOfHoveredItem + 1;
            if (clearFromIndex < mPopups.size()) {
                removeFlyoutWindows(clearFromIndex);
            }
        }

        if (keepChildWindow) {
            return;
        }

        WritableObjectPropertyKey<Supplier<List<ListItem>>> providerKey =
                mKeyProvider.getSubmenuProviderKey();
        if (!hoveredItem.model.containsKey(providerKey)
                || hoveredItem.model.get(providerKey) == null) {
            return;
        }

        List<ListItem> items =
                mMenuController.getLoadedSubmenuItems(
                        /* headerModelList= */ null,
                        new ModelList(),
                        hoveredItem,
                        dismissRunnable,
                        levelOfHoveredItem,
                        highlightPath);

        T popup =
                mFlyoutHandler.createAndShowFlyoutPopup(
                        items,
                        view,
                        () -> {
                            removeFlyoutWindows(levelOfHoveredItem + 1);
                        },
                        new ThresholdScrollListener(levelOfHoveredItem + 1));
        mPopups.add(new FlyoutPopupEntry<>(hoveredItem, popup));

        assert mPopups.size() > 1;

        // We have to give special treatment to cases when all items in the new window are disabled.
        WritableBooleanPropertyKey enabledKey = mKeyProvider.getEnabledKey();
        boolean newWindowFocusable = false;
        for (ListItem item : items) {
            if (item.model.containsKeyEqualTo(enabledKey, true)) {
                newWindowFocusable = true;
                break;
            }
        }

        if (newWindowFocusable) {
            mFlyoutHandler.setWindowFocus(mPopups.get(mPopups.size() - 2).popupWindow, false);
            mFlyoutHandler.setWindowFocus(popup, true);
        } else {
            // If all items in the new window are disabled, we don't move
            // keyboard focus to the new window, and instead keep it in the
            // parent window.
            mFlyoutHandler.setWindowFocus(popup, false);
            if (!items.isEmpty()) {
                CharSequence title =
                        HierarchicalMenuController.getItemTitle(
                                items.get(0), mKeyProvider, view.getContext());
                if (!TextUtils.isEmpty(title)) {
                    view.announceForAccessibility(title);
                }
            }
        }

        hoveredItem.model.set(
                mKeyProvider.getIsExpandedKey(), levelOfHoveredItem < mPopups.size() - 1);
    }

    /**
     * Gets the {@link Rect} of the main (non-flyout) popup of the menu.
     *
     * @return The rect of the main popup.
     */
    public Rect getMainPopupRect() {
        assert mPopups.size() > 0;
        return mFlyoutHandler.getPopupRect(mPopups.get(0).popupWindow);
    }

    /**
     * Calculate the rect for flyout popups to anchor to, which is useful in case the flyout popup
     * uses {@code AnchoredPopupWindow}. The rect represents the bounds of the {@code itemView}
     * relative to the {@code rootView}, adjusted with the overlap.
     *
     * @param itemView The {@link View} that triggers the flyout menu (e.g., the list item).
     * @param rootView The root {@link View} of the window/popup, used to calculate the relative
     *     coordinates.
     * @return A new {@link Rect} defining the anchor bounds for the flyout popup.
     */
    public static Rect calculateFlyoutAnchorRect(View itemView, View rootView) {
        int[] result = new int[2];
        itemView.getLocationOnScreen(result);

        int[] rootCoordinates = new int[2];
        rootView.getLocationOnScreen(rootCoordinates);

        int horizontalOverlap =
                itemView.getContext()
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.hierarchical_menu_flyout_popup_horizontal_overlap);

        return new Rect(
                result[0] - rootCoordinates[0] + horizontalOverlap,
                result[1] - rootCoordinates[1],
                result[0] - rootCoordinates[0] + itemView.getWidth() - horizontalOverlap,
                result[1] - rootCoordinates[1] + itemView.getHeight());
    }

    /**
     * Cancels the timer that was supposed to remove or add flyout popups.
     *
     * @param view The hovered view.
     */
    public void cancelFlyoutDelay(View view) {
        if (mFlyoutAfterDelayRunnable != null && mPendingFlyoutParentView == view) {
            cancelFlyoutDelay();
        }
    }

    /** Cancels the timer that was supposed to remove or add flyout popups. */
    public void cancelFlyoutDelay() {
        if (mPendingFlyoutParentView != null && mFlyoutAfterDelayRunnable != null) {
            Handler handler = mPendingFlyoutParentView.getHandler();
            if (handler != null) {
                handler.removeCallbacks(mFlyoutAfterDelayRunnable);
            }
            mFlyoutAfterDelayRunnable = null;
            mPendingFlyoutParentView = null;
        }
    }

    @Override
    public void destroy() {
        cancelFlyoutDelay();
        // Snapshot and clear mPopups before dismissing so synchronous onDismiss callbacks cannot
        // re-entrantly mutate mPopups or refocus parent popups during teardown.
        List<FlyoutPopupEntry<T>> toDismiss = new ArrayList<>(mPopups);
        mPopups.clear();
        dismissEntries(toDismiss);
    }

    private void dismissEntries(List<FlyoutPopupEntry<T>> toDismiss) {
        for (int i = toDismiss.size() - 1; i >= 0; i--) {
            FlyoutPopupEntry<T> entry = toDismiss.get(i);
            if (entry.parentItem != null) {
                entry.parentItem.model.set(mKeyProvider.getIsExpandedKey(), false);
            }
            mFlyoutHandler.dismissPopup(entry.popupWindow);
        }
    }

    public void setMainPopupForTest(T popupWindow) {
        mPopups.set(0, new FlyoutPopupEntry<>(null, popupWindow));
    }

    public List<T> getPopupsForTest() {
        List<T> popups = new ArrayList<>();
        for (FlyoutPopupEntry<T> entry : mPopups) {
            popups.add(entry.popupWindow);
        }
        return popups;
    }

    /**
     * A scroll listener that triggers an action only when the scroll distance exceeds a threshold.
     */
    private class ThresholdScrollListener implements View.OnScrollChangeListener {
        private final int mLevel;
        private @Nullable Integer mLatestFirstVisiblePosition;

        public ThresholdScrollListener(int level) {
            mLevel = level;
        }

        @Override
        public void onScrollChange(
                View v, int scrollX, int scrollY, int oldScrollX, int oldScrollY) {
            // All menus managed by {@link FlyoutController} currently use {@link ListView}.
            assert v instanceof ListView;
            ListView listView = (ListView) v;

            // Android's View.getScrollY() (which populates scrollY) always returns 0 for
            // ListView. We cannot use the scrollY arguments directly, and must use
            // getFirstVisiblePosition() to detect scrolling.
            int firstVisiblePosition = listView.getFirstVisiblePosition();
            if (mLatestFirstVisiblePosition == null) {
                mLatestFirstVisiblePosition = firstVisiblePosition;
                return;
            }

            if (firstVisiblePosition != mLatestFirstVisiblePosition) {
                removeFlyoutWindows(mLevel + 1);
                mLatestFirstVisiblePosition = firstVisiblePosition;
            }
        }
    }
}
