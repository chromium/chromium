// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.listmenu;

import android.app.Activity;
import android.content.res.TypedArray;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.util.AttributeSet;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.widget.PopupWindow;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.hierarchicalmenu.FlyoutController.FlyoutHandler;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.FlyoutPopupSpecCalculator;
import org.chromium.ui.widget.RectProvider;

import java.util.List;

/**
 * The host class that makes a view capable of triggering list menu. The core logic is extracted
 * from ListMenuButton.
 */
@NullMarked
public class ListMenuHost
        implements AnchoredPopupWindow.LayoutObserver, FlyoutHandler<AnchoredPopupWindow> {
    /** A listener that is notified when the popup menu is shown or dismissed. */
    @FunctionalInterface
    public interface PopupMenuShownListener {
        void onPopupMenuShown();

        default void onPopupMenuDismissed() {}
    }

    public interface PressedStateSetter {
        void setPressedState(boolean pressed);
    }

    @VisibleForTesting
    @FunctionalInterface
    public interface PopupMenuHelper {
        /**
         * Called when the popup menu is requested to be shown or dismissed, then inject a test
         * value.
         *
         * @param menu The popup menu owned by the ListMenuHost.
         * @return The menu to be owned during test.
         */
        AnchoredPopupWindow injectPopupMenu(@Nullable AnchoredPopupWindow menu);
    }

    private static ListMenuHost.@Nullable PopupMenuHelper sPopupMenuHelperForTesting;

    private final View mView;
    private boolean mMenuVerticalOverlapAnchor;
    private final boolean mMenuHorizontalOverlapAnchor;
    private final OnClickListener mHostClickListener = (view) -> showMenu();

    private int mMenuMaxWidth;
    private int mMenuMaxHeight;
    private @HorizontalOrientation int mMenuHorizontalOrientation =
            HorizontalOrientation.MAX_AVAILABLE_SPACE;
    private boolean mMenuTouchModal;

    // Nullable for lazy initialization.
    private @MonotonicNonNull HierarchicalMenuController<AnchoredPopupWindow>
            mHierarchicalMenuController;

    private @Nullable ListMenuDelegate mDelegate;
    private final ObserverList<PopupMenuShownListener> mPopupListeners = new ObserverList<>();
    private boolean mTryToFitLargestItem;
    private boolean mKeepSoftInputVisible;
    private boolean mHasHostClickListener;
    private final boolean mPositionedAtStart;
    private final boolean mPositionedAtEnd;

    private final @Nullable PressedStateSetter mPressedStateSetter;

    /**
     * Creates a new {@link ListMenuHost}.
     *
     * @param view The {@link View} used to trigger list menu.
     * @param attrs The specific {@link AttributeSet} used to set read styles.
     */
    public ListMenuHost(View view, @Nullable AttributeSet attrs) {
        this(view, attrs, null);
    }

    /**
     * Creates a new {@link ListMenuHost}.
     *
     * @param view The {@link View} used to trigger list menu.
     * @param attrs The specific {@link AttributeSet} used to set read styles.
     * @param pressedStateSetter The interface used to set the "pressed" state to the button.
     */
    public ListMenuHost(
            View view,
            @Nullable AttributeSet attrs,
            @Nullable PressedStateSetter pressedStateSetter) {
        mView = view;

        TypedArray a = view.getContext().obtainStyledAttributes(attrs, R.styleable.ListMenuButton);
        mMenuMaxWidth =
                a.getDimensionPixelSize(
                        R.styleable.ListMenuButton_menuMaxWidth,
                        mView.getResources().getDimensionPixelSize(R.dimen.list_menu_width));
        mMenuMaxHeight = a.getDimensionPixelSize(R.styleable.ListMenuButton_menuMaxHeight, 0);
        mMenuHorizontalOverlapAnchor =
                a.getBoolean(R.styleable.ListMenuButton_menuHorizontalOverlapAnchor, true);
        mMenuVerticalOverlapAnchor =
                a.getBoolean(R.styleable.ListMenuButton_menuVerticalOverlapAnchor, true);
        mPositionedAtStart = a.getBoolean(R.styleable.ListMenuButton_menuPositionedAtStart, false);
        mPositionedAtEnd = a.getBoolean(R.styleable.ListMenuButton_menuPositionedAtEnd, false);
        mPressedStateSetter = pressedStateSetter;

        assert !(mPositionedAtStart && mPositionedAtEnd)
                : "menuPositionedAtStart and menuPositionedAtEnd are both true.";

        a.recycle();
    }

    /**
     * Sets the delegate this menu will rely on for populating the popup menu and handling selection
     * responses. The menu will not show or work without the delegate.
     *
     * @param delegate The {@link ListMenuDelegate} to use for menu creation and selection handling.
     * @param overrideOnClickListener Whether to override the click listener on the anchor view to
     *     trigger the popup menu. When {@code true}, asserts that the anchor view does not already
     *     have an external {@link OnClickListener} set; pass {@code false} or clear the listener
     *     first when managing clicks externally. Only {@link ListMenuButton} anchors track listener
     *     changes made after the host installs its own listener.
     */
    public void setDelegate(@Nullable ListMenuDelegate delegate, boolean overrideOnClickListener) {
        dismiss();
        mDelegate = delegate;
        if (overrideOnClickListener) {
            assert !mView.hasOnClickListeners() || mHasHostClickListener
                    : "Cannot override external OnClickListener; pass"
                            + " overrideOnClickListener=false.";
            mHasHostClickListener = true;
            mView.setOnClickListener(mHostClickListener);
        }
    }

    /** A getter for {@link HierarchicalMenuController} for lazy initialization. */
    private HierarchicalMenuController<AnchoredPopupWindow>
            getHierarchicalMenuControllerInternal() {
        if (mHierarchicalMenuController == null) {
            mHierarchicalMenuController =
                    ListMenuUtils.createHierarchicalMenuController(mView.getContext());
        }
        return mHierarchicalMenuController;
    }

    /** Called to dismiss any popup menu that might be showing for this button. */
    public void dismiss() {
        if (mPressedStateSetter != null) {
            mPressedStateSetter.setPressedState(false);
        }

        if (mHierarchicalMenuController == null
                || mHierarchicalMenuController.getFlyoutController() == null) {
            return;
        }
        mHierarchicalMenuController.destroyFlyoutController();

        if (sPopupMenuHelperForTesting != null) {
            sPopupMenuHelperForTesting.injectPopupMenu(null);
        }
    }

    /** Returns whether the popup menu is currently showing. */
    public boolean isMenuShowing() {
        if (mHierarchicalMenuController == null) {
            return false;
        }
        FlyoutController<AnchoredPopupWindow> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            return false;
        }

        return controller.getNumberOfPopups() > 0;
    }

    /** Shows a popupWindow built by ListMenuButton */
    public void showMenu() {
        if (!mView.isAttachedToWindow()) return;
        dismiss();
        initPopupWindow();

        FlyoutController<AnchoredPopupWindow> controller =
                getHierarchicalMenuControllerInternal().getFlyoutController();
        assert controller != null;
        controller.getMainPopup().show();

        if (mPressedStateSetter != null) {
            mPressedStateSetter.setPressedState(true);
        }
        notifyPopupListeners(true);
    }

    /**
     * Set the max width of the popup menu.
     *
     * @param maxWidth The max width of the popup.
     */
    public void setMenuMaxWidth(int maxWidth) {
        mMenuMaxWidth = maxWidth;
    }

    /**
     * Sets whether the popup menu may cover the anchor vertically, which otherwise comes from the
     * {@code menuVerticalOverlapAnchor} attribute and defaults to {@code true}. With {@code false},
     * the menu opens next to the anchor instead, below or above it: on the side the menu fits on,
     * or with more space if it fits on both. Useful for an anchor that isn't inflated from a
     * layout.
     *
     * @param overlap Whether the menu may cover the anchor vertically.
     */
    public void setMenuVerticalOverlapAnchor(boolean overlap) {
        mMenuVerticalOverlapAnchor = overlap;
    }

    /**
     * Sets which side of the anchor the popup menu opens towards. Defaults to {@link
     * HorizontalOrientation#MAX_AVAILABLE_SPACE}. E.g. with {@link
     * HorizontalOrientation#LAYOUT_DIRECTION}, the menu starts at the anchor's start and extends
     * towards its end, while it fits.
     */
    public void setMenuHorizontalOrientation(@HorizontalOrientation int orientation) {
        mMenuHorizontalOrientation = orientation;
    }

    /**
     * Sets whether the popup menu takes the touches outside it, which then only dismiss it, rather
     * than letting them through to the views below. Defaults to {@code false}. With {@code true},
     * tapping the anchor while the menu is showing dismisses the menu rather than showing it again.
     */
    public void setMenuTouchModal(boolean touchModal) {
        mMenuTouchModal = touchModal;
    }

    /**
     * Set the max height of the popup menu.
     *
     * @param maxHeight The max height of the popup.
     */
    public void setMenuMaxHeight(int maxHeight) {
        mMenuMaxHeight = maxHeight;
    }

    /**
     * Sets whether the popup should keep any soft keyboard shown by the anchor's window visible.
     *
     * <p>Defaults to {@code false}. Set to {@code true} for menus anchored to a focused text field
     * (e.g. the omnibox): the popup stays focusable (so it remains reachable by accessibility and
     * key navigation) but does not take input-method focus, so showing it does not dismiss the soft
     * keyboard. This avoids the keyboard flickering while the menu is up. See crbug.com/544573787.
     *
     * @param keepSoftInputVisible Whether to keep the soft keyboard visible when the menu shows.
     */
    public void setKeepSoftInputVisible(boolean keepSoftInputVisible) {
        mKeepSoftInputVisible = keepSoftInputVisible;
    }

    /** Init the popup window with provided attributes, called before {@link #showMenu()} */
    private void initPopupWindow() {
        if (mDelegate == null) throw new IllegalStateException("Delegate was not set.");

        ListMenu menu = mDelegate.getListMenu();
        menu.addContentViewClickRunnable(this::dismiss);

        final View contentView = menu.getContentView();
        ViewParent viewParent = contentView.getParent();
        // TODO(crbug.com/40838478): figure out why contentView is not removed from popup menu.
        if (viewParent instanceof ViewGroup) {
            ((ViewGroup) viewParent).removeView(contentView);
        }

        AnchoredPopupWindow.Builder builder =
                new AnchoredPopupWindow.Builder(
                                mView.getContext(),
                                mView,
                                new ColorDrawable(Color.TRANSPARENT),
                                (unused) -> contentView,
                                mDelegate.getRectProvider(mView))
                        .setDismissOnScreenSizeChange(true)
                        .setVerticalOverlapAnchor(mMenuVerticalOverlapAnchor)
                        .setHorizontalOverlapAnchor(mMenuHorizontalOverlapAnchor)
                        .setPreferredHorizontalOrientation(mMenuHorizontalOrientation)
                        .setTouchModal(mMenuTouchModal)
                        .setMaxWidth(mMenuMaxWidth)
                        .setMaxHeight(mMenuMaxHeight)
                        .setFocusable(true)
                        .setAnimateFromAnchor(true)
                        .addOnDismissListener(
                                () -> {
                                    notifyPopupListeners(false);
                                    dismiss();
                                })
                        // This should be called explicitly since it is not a default behavior on
                        // Android S in split-screen mode. See crbug.com/1246956.
                        .setOutsideTouchable(true);

        if (mTryToFitLargestItem) {
            // Content width includes the padding around the items, so add it here.
            final int lateralPadding = contentView.getPaddingLeft() + contentView.getPaddingRight();
            builder.setDesiredContentWidth(menu.getMaxItemWidth() + lateralPadding);
        }

        if (mPositionedAtStart || mPositionedAtEnd) {
            builder.setLayoutObserver(this);
        }

        AnchoredPopupWindow popupMenu = builder.build();
        if (mKeepSoftInputVisible) {
            // Keep the popup focusable (for accessibility and key navigation) but do not let it
            // take
            // input-method focus, so the soft keyboard shown by the anchor stays visible instead of
            // flickering. See crbug.com/544573787.
            popupMenu.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        }
        getHierarchicalMenuControllerInternal()
                .setupFlyoutController(
                        /* flyoutHandler= */ this,
                        popupMenu,
                        menu::addOnScrollListener,
                        /* drillDownOverrideValue= */ null);

        if (sPopupMenuHelperForTesting != null) {
            AnchoredPopupWindow spiedPopupMenu =
                    sPopupMenuHelperForTesting.injectPopupMenu(popupMenu);
            FlyoutController<AnchoredPopupWindow> flyoutController =
                    getHierarchicalMenuControllerInternal().getFlyoutController();
            assert flyoutController != null;
            flyoutController.setMainPopupForTest(spiedPopupMenu);
        }
    }

    @Override
    public Rect getPopupRect(AnchoredPopupWindow popupWindow) {
        View contentView = popupWindow.getContentView();

        if (contentView == null) {
            return new Rect();
        }

        return ListMenuUtils.getViewRectRelativeToItsRootView(contentView);
    }

    @Override
    public void dismissPopup(AnchoredPopupWindow popupWindow) {
        popupWindow.dismiss();
    }

    @Override
    public AnchoredPopupWindow createAndShowFlyoutPopup(
            List<ListItem> items,
            View view,
            Runnable dismissRunnable,
            View.OnScrollChangeListener scrollListener) {
        if (mDelegate == null) throw new IllegalStateException("Delegate was not set.");
        ListMenu menu = mDelegate.getListMenuFromItems(items);
        assert menu != null;

        final View contentView = menu.getContentView();

        final int lateralPadding = contentView.getPaddingLeft() + contentView.getPaddingRight();

        Activity activity = ContextUtils.activityFromContext(mView.getContext());
        assert activity != null;
        View rootView = activity.getWindow().getDecorView().getRootView();

        AnchoredPopupWindow popupMenu =
                new AnchoredPopupWindow.Builder(
                                mView.getContext(),
                                rootView,
                                new ColorDrawable(Color.TRANSPARENT),
                                (unused) -> contentView,
                                new RectProvider(
                                        FlyoutController.calculateFlyoutAnchorRect(view, rootView)))
                        .setDismissOnScreenSizeChange(true)
                        .setVerticalOverlapAnchor(true)
                        .setHorizontalOverlapAnchor(false)
                        .setMaxWidth(mMenuMaxWidth)
                        .setMaxHeight(mMenuMaxHeight)
                        .setFocusable(true)
                        .setTouchModal(false)
                        .setAnimateFromAnchor(false)
                        .setAnimationStyle(R.style.PopupWindowAnimFade)
                        .setSpecCalculator(new FlyoutPopupSpecCalculator())
                        .setDesiredContentWidth(menu.getMaxItemWidth() + lateralPadding)
                        .addOnDismissListener(
                                () -> {
                                    dismissRunnable.run();
                                })
                        .build();

        menu.addOnScrollListener(scrollListener);
        popupMenu.show();
        return popupMenu;
    }

    @Override
    public void setWindowFocus(AnchoredPopupWindow popupWindow, boolean hasFocus) {
        popupWindow.setFocusable(hasFocus);
        ViewGroup contentView = (ViewGroup) popupWindow.getContentView();
        if (contentView == null) return;

        HierarchicalMenuController.setWindowFocusForFlyoutMenus(contentView, hasFocus);
    }

    /**
     * Adds a listener which will be notified when the popup menu is shown.
     *
     * @param l The listener of interest.
     */
    public void addPopupListener(PopupMenuShownListener l) {
        mPopupListeners.addObserver(l);
    }

    /**
     * Removes a popup menu listener.
     *
     * @param l The listener of interest.
     */
    public void removePopupListener(PopupMenuShownListener l) {
        mPopupListeners.removeObserver(l);
    }

    // AnchoredPopupWindow.LayoutObserver implementation.
    @Override
    public void onPreLayoutChange(
            boolean positionBelow, int x, int y, int width, int height, Rect anchorRect) {
        FlyoutController<AnchoredPopupWindow> controller =
                getHierarchicalMenuControllerInternal().getFlyoutController();
        assert controller != null;

        // This animation style is only for the main pane, not for flyout popups.
        AnchoredPopupWindow popupMenu = controller.getMainPopup();

        if (mPositionedAtEnd) {
            popupMenu.setAnimationStyle(
                    positionBelow ? R.style.EndIconMenuAnim : R.style.EndIconMenuAnimBottom);
        } else if (mPositionedAtStart) {
            popupMenu.setAnimationStyle(
                    positionBelow ? R.style.StartIconMenuAnim : R.style.StartIconMenuAnimBottom);
        }
    }

    /**
     * Determines whether to try to fit the largest menu item without overflowing by measuring the
     * exact width of each item.
     *
     * <p>WARNING: do not call when the menu list has more than a handful of items, the performance
     * will be terrible since it measures every single item.
     *
     * @param value Determines whether to try to exactly fit the width of the largest item in the
     *     list.
     */
    public void tryToFitLargestItem(boolean value) {
        mTryToFitLargestItem = value;
    }

    /**
     * Notify all of the PopupMenuShownListeners of a popup menu action.
     *
     * @param shown Whether the popup menu was shown or dismissed.
     */
    private void notifyPopupListeners(boolean shown) {
        for (var l : mPopupListeners) {
            if (shown) {
                l.onPopupMenuShown();
            } else {
                l.onPopupMenuDismissed();
            }
        }
    }

    /**
     * Gets the {@link HierarchicalMenuController}.
     *
     * @return The {@link HierarchicalMenuController} for this object.
     */
    public HierarchicalMenuController<AnchoredPopupWindow> getHierarchicalMenuController() {
        return getHierarchicalMenuControllerInternal();
    }

    // Updates click-listener ownership when a ListMenuButton's OnClickListener changes.
    /* package */ void onClickListenerSet(@Nullable OnClickListener listener) {
        mHasHostClickListener = listener == mHostClickListener;
    }

    public static void setMenuChangedListenerForTesting(PopupMenuHelper listener) {
        sPopupMenuHelperForTesting = listener;
        ResettersForTesting.register(() -> sPopupMenuHelperForTesting = null);
    }
}
