// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.appmenu;

import android.animation.Animator;
import android.animation.AnimatorSet;
import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.PorterDuff;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.View.OnKeyListener;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.ImageButton;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.PopupWindow;
import android.widget.RadioGroup;

import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.SysUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.ui.appmenu.internal.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightParams;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightShape;
import org.chromium.ui.UiUtils;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.hierarchicalmenu.FlyoutController.FlyoutHandler;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.interpolators.Interpolators;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.FlyoutPopupSpecCalculator;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.UiWidgetFactory;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/**
 * Shows a popup of menu items anchored to a host view.
 *
 * <p>When an item is selected, we call {@link AppMenuHandlerImpl#onOptionsItemSelected}, which then
 * delegates to {@link AppMenuDelegate#onOptionsItemSelected}.
 *
 * <ul>
 *   <li>Only visible menu items are shown.
 *   <li>Disabled items are grayed out.
 * </ul>
 */
@NullMarked
class AppMenu implements OnKeyListener {

    /** Delegate to be notified of various visibility events from the app menu. */
    interface AppMenuVisibilityDelegate {
        /** Called when the AppMenu is dismissed. */
        void appMenuDismissed();

        /**
         * Called by AppMenu to report that the App Menu visibility has changed.
         *
         * @param isVisible Whether the App Menu is showing.
         */
        void onMenuVisibilityChanged(boolean isVisible);
    }

    /** Provides initial sizing information for the app menu. */
    interface InitialSizingHelper {
        /**
         * Get the preferred initial height for a given view.
         *
         * @param index The index of the view in the Adapter.
         * @return The recommended initial height for the view at a given index (in pixels).
         */
        int getInitialHeightForView(int index);

        /** Return whether the view at the given index can be the last initial view displayed. */
        boolean canBeLastVisibleInitialView(int index);
    }

    /**
     * A data structure that holds the parameters and constraints for calculating the height of the
     * app menu.
     */
    static class MenuSpec {

        /** The display area rect in which AppMenu is supposed to fit in. */
        public final Rect visibleDisplayFrame;

        /** The padding to use for the menu. */
        public final Rect padding;

        /** The height of the footer. */
        public final int footerHeight;

        /** The height of the header. */
        public final int headerHeight;

        /** The anchor {@link View} of the menu. */
        public final View anchorView;

        /** Unusable space either above or below the anchor. */
        public final int anchorViewOffset;

        /**
         * Height from the top of {@link #visibleDisplayFrame} that the menu list must not cover,
         * e.g. the top browser controls when the menu is anchored to the bottom bar. 0 means no
         * constraint.
         */
        public final int reservedTopSpace;

        MenuSpec(
                Rect visibleDisplayFrame,
                Rect padding,
                int footerHeight,
                int headerHeight,
                View anchorView,
                int anchorViewOffset,
                int reservedTopSpace) {
            this.visibleDisplayFrame = visibleDisplayFrame;
            this.padding = padding;
            this.footerHeight = footerHeight;
            this.headerHeight = headerHeight;
            this.anchorView = anchorView;
            this.anchorViewOffset = anchorViewOffset;
            this.reservedTopSpace = reservedTopSpace;
        }
    }

    /**
     * A wrapper class that holds either a main {@link PopupWindow} or a flyout {@link
     * AnchoredPopupWindow}, to accommodate {@link FlyoutHandler}. TODO(crbug.com/454148603): Use
     * {@link AnchoredPopupWindow} for the main popup so that we can remove this wrapper.
     */
    static class AppMenuPopup {
        private final @Nullable PopupWindow mMainPopup;
        private final @Nullable AnchoredPopupWindow mFlyoutPopup;

        /**
         * Constructs an AppMenuPopup for a main popup window.
         *
         * @param popup The {@link PopupWindow} to wrap.
         */
        public AppMenuPopup(PopupWindow popup) {
            mMainPopup = popup;
            mFlyoutPopup = null;
        }

        /**
         * Constructs an AppMenuPopup for a flyout popup window.
         *
         * @param popup The {@link AnchoredPopupWindow} to wrap.
         */
        public AppMenuPopup(AnchoredPopupWindow popup) {
            mMainPopup = null;
            mFlyoutPopup = popup;
        }

        /** Dismisses the currently held popup window (either main or flyout). */
        public void dismiss() {
            assert mMainPopup != null || mFlyoutPopup != null;
            if (mMainPopup != null) {
                mMainPopup.dismiss();
            } else if (mFlyoutPopup != null) {
                mFlyoutPopup.dismiss();
            }
        }

        /**
         * Returns whether this wrapper holds the main popup or the flyout popup.
         *
         * @return {@code true} if main popup, {@code false} if flyout popup.
         */
        public boolean isMainPopup() {
            assert mMainPopup != null || mFlyoutPopup != null;
            return mMainPopup != null;
        }

        /**
         * Gets the main popup window.
         *
         * @return The main {@link Popupwindow}.
         */
        public PopupWindow getMainPopup() {
            assert isMainPopup();

            assert mMainPopup != null;
            return mMainPopup;
        }

        /**
         * Gets the {@link Rect} of the popup, relative to the application window.
         *
         * @return {@link Rect} of this popup.
         */
        public Rect getPopupRect() {
            View contentView = getContentView();
            assert contentView != null;

            Rect rootViewRect = new Rect();
            contentView.getRootView().getWindowVisibleDisplayFrame(rootViewRect);
            int[] viewCoordinates = new int[2];
            contentView.getLocationOnScreen(viewCoordinates);

            int left = viewCoordinates[0] - rootViewRect.left;
            int top = viewCoordinates[1] - rootViewRect.top;

            return new Rect(
                    left, top, left + contentView.getWidth(), top + contentView.getHeight());
        }

        /**
         * Gets the content view of the popup.
         *
         * @return The content view.
         */
        public @Nullable View getContentView() {
            assert mMainPopup != null || mFlyoutPopup != null;

            if (mMainPopup != null) {
                return mMainPopup.getContentView();
            } else if (mFlyoutPopup != null) {
                return mFlyoutPopup.getContentView();
            }

            return null;
        }

        /**
         * Sets focusability on the popup window.
         *
         * @param focusable Whether the popup should be focusable.
         */
        public void setFocusable(boolean focusable) {
            if (mMainPopup != null) {
                mMainPopup.setFocusable(focusable);
                if (mMainPopup.isShowing()) {
                    mMainPopup.update();
                }
            } else if (mFlyoutPopup != null) {
                mFlyoutPopup.setFocusable(focusable);
            }
        }
    }

    private static final float LAST_ITEM_SHOW_FRACTION = 0.5f;
    private static final int DRILLDOWN_HEIGHT_UPDATE_DURATION_IN_MS = 300;

    /** A means of reporting an exception/stack without crashing. */
    private static @MonotonicNonNull Callback<Throwable> sExceptionReporter;

    private final int mVerticalFadeDistance;
    private final int mNegativeSoftwareVerticalOffset;
    private final int mChipHighlightExtension;
    private final int mBottomBarMenuTopMargin;
    private final int[] mTempLocation;
    private final AppMenuVisibilityDelegate mVisibilityDelegate;
    private boolean mPositionBelowAnchor;

    private @Nullable Context mContext;
    private @Nullable ListView mListView;
    private @Nullable ListAdapter mAdapter;
    private @Nullable View mFooterView;
    private int mCurrentScreenRotation = -1;
    private boolean mIsByPermanentButton;
    private @Nullable AnimatorSet mMenuItemEnterAnimator;
    private long mMenuShownTimeMs;
    private boolean mSelectedItemBeforeDismiss;
    private InitialSizingHelper mInitialSizingHelper;
    private @Nullable MenuSpec mMenuSpec;
    private final HierarchicalMenuController<AppMenuPopup> mHierarchicalMenuController;
    private @Nullable ValueAnimator mHeightAnimator;
    private boolean mShouldHideShortcutHints;
    private final List<AnchoredPopupWindow> mFlyoutPopups = new ArrayList<>();

    /**
     * Creates and sets up the App Menu.
     *
     * @param visibilityDelegate The visibility delegate for the Menu.
     * @param res Resources object used to get dimensions and style attributes.
     */
    AppMenu(
            AppMenuVisibilityDelegate visibilityDelegate,
            Resources res,
            HierarchicalMenuController<AppMenuPopup> hierarchicalMenuController) {
        mVisibilityDelegate = visibilityDelegate;

        mNegativeSoftwareVerticalOffset =
                res.getDimensionPixelSize(R.dimen.menu_negative_software_vertical_offset);
        mVerticalFadeDistance = res.getDimensionPixelSize(R.dimen.menu_vertical_fade_distance);
        mChipHighlightExtension =
                res.getDimensionPixelOffset(R.dimen.menu_chip_highlight_extension);
        mBottomBarMenuTopMargin = res.getDimensionPixelSize(R.dimen.bottom_bar_app_menu_top_margin);

        mTempLocation = new int[2];
        mHierarchicalMenuController = hierarchicalMenuController;
    }

    /**
     * Creates and shows the app menu anchored to the specified view.
     *
     * @param context The context of the AppMenu (ensure the proper theme is set on this context).
     * @param anchorView The anchor {@link View} of the {@link PopupWindow}.
     * @param isByPermanentButton Whether or not permanent hardware button triggered it. (oppose to
     *     software button or keyboard).
     * @param screenRotation Current device screen rotation.
     * @param visibleDisplayFrame The display area rect in which AppMenu is supposed to fit in.
     * @param footer The view to add as a fixed view at the bottom of the menu. Can be null if no
     *     such view is required. The footer is always visible and overlays other app menu items if
     *     necessary.
     * @param header The resource id for a view to add as the first item in menu list. Can be null
     *     if no such view is required. See {@link ListView#addHeaderView(View)}.
     * @param highlightedItemId The resource id of the menu item that should be highlighted. Can be
     *     {@code null} if no item should be highlighted. Note that {@code 0} is dedicated to custom
     *     menu items and can be declared by external apps.
     * @param isMenuIconAtStart Whether the menu is being shown from a menu icon positioned at the
     *     start.
     * @param addTopPaddingBeforeFirstRow Whether top padding is needed above the first row.
     * @param isFromBottomBar Whether the menu is anchored to the bottom bar.
     * @param reservedTopSpace Height from the top of {@code visibleDisplayFrame} that the menu list
     *     must not cover (plus {@code R.dimen.bottom_bar_app_menu_top_margin}). 0 for no
     *     constraint. Only honored when {@code isFromBottomBar} is true and the menu is not opened
     *     by a permanent hardware button.
     * @param isFromPointer Whether the menu was opened by a pointer device (mouse or trackpad). If
     *     true, the menu is positioned below the anchor view.
     */
    void show(
            Context context,
            final View anchorView,
            boolean isByPermanentButton,
            int screenRotation,
            Rect visibleDisplayFrame,
            @Nullable View footer,
            @Nullable View header,
            @Nullable Integer highlightedItemId,
            boolean isMenuIconAtStart,
            @ControlsPosition int controlsPosition,
            boolean addTopPaddingBeforeFirstRow,
            boolean isFromBottomBar,
            int reservedTopSpace,
            boolean isFromPointer,
            FlyoutHandler<AppMenuPopup> flyoutHandler) {
        mContext = context;
        PopupWindow popup = UiWidgetFactory.getInstance().createPopupWindow(context);
        popup.setFocusable(true);
        popup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);

        // The window layout type affects the z-index of the popup window.
        popup.setWindowLayoutType(WindowManager.LayoutParams.TYPE_APPLICATION_SUB_PANEL);

        popup.setOnDismissListener(
                () -> {
                    recordTimeToTakeActionHistogram();
                    if (anchorView instanceof ImageButton) {
                        ((ImageButton) anchorView).setSelected(false);
                    }

                    if (mMenuItemEnterAnimator != null) mMenuItemEnterAnimator.cancel();
                    if (mHeightAnimator != null) mHeightAnimator.cancel();

                    mVisibilityDelegate.appMenuDismissed();
                    mVisibilityDelegate.onMenuVisibilityChanged(false);

                    if (mHierarchicalMenuController.getFlyoutController() != null) {
                        mHierarchicalMenuController.destroyFlyoutController();
                    }

                    mAdapter = null;
                    mListView = null;
                    mFooterView = null;
                    mMenuItemEnterAnimator = null;
                    mHeightAnimator = null;
                    mMenuSpec = null;
                });

        // Some OEMs don't actually let us change the background... but they still return the
        // padding of the new background, which breaks the menu height.  If we still have a
        // drawable here even though our style says @null we should use this padding instead...
        Drawable originalBgDrawable = popup.getBackground();

        // Setting this to a transparent ColorDrawable instead of null because setting it to null
        // prevents the menu from being dismissed by tapping outside or pressing the back button on
        // Android L.
        popup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        // Make sure that the popup window will be closed when touch outside of it.
        popup.setOutsideTouchable(true);
        maybeInterceptOutsideTouchesOnFlyouts(popup);

        if (!isByPermanentButton) {
            popup.setAnimationStyle(
                    isMenuIconAtStart
                            ? R.style.StartIconMenuAnim
                            : (isFromBottomBar || controlsPosition == ControlsPosition.BOTTOM
                                    ? R.style.EndIconMenuAnimBottom
                                    : R.style.EndIconMenuAnim));
        }

        // Turn off window animations for low end devices.
        if (SysUtils.isLowEndDevice()) popup.setAnimationStyle(0);

        mCurrentScreenRotation = screenRotation;
        mIsByPermanentButton = isByPermanentButton;

        View contentView = createAppMenuContentView(context, addTopPaddingBeforeFirstRow);
        mListView = contentView.findViewById(R.id.app_menu_list);

        if (SysUtils.isLowEndDevice()) {
            var sharedDrawable = AppCompatResources.getDrawable(context, R.drawable.popup_bg_8dp);
            if (sharedDrawable != null) {
                var drawable = sharedDrawable.mutate();
                drawable.setTint(SemanticColorUtils.getMenuBgColor(context));
                drawable.setTintMode(PorterDuff.Mode.MULTIPLY);
                contentView.setBackground(drawable);
            }
        }

        Rect bgPadding = new Rect();
        contentView.getBackground().getPadding(bgPadding);

        int contentWidth =
                mAdapter == null
                        ? 0
                        : ListMenuUtils.computeMenuContentDimensions(mAdapter, mListView, Set.of())[
                                0];
        int minWidth = context.getResources().getDimensionPixelSize(R.dimen.menu_width_min);
        int menuMaxWidth = context.getResources().getDimensionPixelSize(R.dimen.menu_width_max);
        int margin = context.getResources().getDimensionPixelSize(R.dimen.menu_horizontal_margin);
        int menuWidth =
                UiUtils.computeMenuWidth(
                        contentWidth, minWidth, menuMaxWidth, margin, visibleDisplayFrame.width());
        // Hide keyboard shortcuts when the menu is too narrow to fit all content without
        // truncation.
        mShouldHideShortcutHints = contentWidth > menuWidth;
        if (mShouldHideShortcutHints && mAdapter != null) {
            // Narrow menus need to hide shortcuts, but only recompute width if there were any
            // keyboard shortcuts hidden to save cycles.
            boolean didHideShortcuts = clearShortcutHints(mAdapter);
            if (didHideShortcuts) {
                contentWidth =
                        ListMenuUtils.computeMenuContentDimensions(mAdapter, mListView, Set.of())[
                                0];
                menuWidth =
                        UiUtils.computeMenuWidth(
                                contentWidth,
                                minWidth,
                                menuMaxWidth,
                                margin,
                                visibleDisplayFrame.width());
            }
        }

        int popupWidth = menuWidth + bgPadding.left + bgPadding.right;

        popup.setWidth(popupWidth);

        Rect padding = new Rect(bgPadding);
        if (isByPermanentButton && originalBgDrawable != null) {
            Rect originalPadding = new Rect();
            originalBgDrawable.getPadding(originalPadding);
            padding.top = originalPadding.top;
            padding.bottom = originalPadding.bottom;
        }

        View innerContainer = contentView.findViewById(R.id.app_menu_content_container);
        if (footer != null) {
            innerContainer.setPadding(
                    innerContainer.getPaddingLeft(),
                    innerContainer.getPaddingTop(),
                    innerContainer.getPaddingRight(),
                    0);
        }
        padding.top += innerContainer.getPaddingTop();
        padding.bottom += innerContainer.getPaddingBottom();

        int footerHeight = attachFooter(footer, (ViewGroup) contentView, menuWidth);
        int headerHeight = attachHeader(header, menuWidth);

        if (highlightedItemId != null) {
            View viewToHighlight = contentView.findViewById(highlightedItemId);
            HighlightParams highlightParams = new HighlightParams(HighlightShape.RECTANGLE);
            if (viewToHighlight instanceof ChipView chipViewToHighlight) {
                highlightParams.setCornerRadius(chipViewToHighlight.getCornerRadius());
                highlightParams.setHighlightExtension(mChipHighlightExtension);
                // Set clip children and padding should be false to prevent the highlight from
                // getting clipped.
                if (chipViewToHighlight.getParent() instanceof ViewGroup parentViewGroup) {
                    parentViewGroup.setClipToPadding(false);
                    parentViewGroup.setClipChildren(false);
                }
            }
            ViewHighlighter.turnOnHighlight(viewToHighlight, highlightParams);
        }

        // Set the adapter after the header is added to avoid crashes on JellyBean.
        // See crbug.com/41342640.
        assert mAdapter != null;
        mListView.setAdapter(mAdapter);

        anchorView.getLocationOnScreen(mTempLocation);
        // getLocationOnScreen() may return incorrect location when anchorView is scrolled up and
        // leave the screen. In this case, we reset the location as 0 to indicate that the
        // anchorView is out of the visible screen area. See https://crbug.com/392698392.
        mTempLocation[1] = Math.max(mTempLocation[1], 0);

        int anchorViewOffset =
                Math.min(
                        Math.abs(mTempLocation[1] - visibleDisplayFrame.top),
                        Math.abs(mTempLocation[1] - visibleDisplayFrame.bottom));

        mPositionBelowAnchor = isFromPointer;

        // The cap's padding math assumes the bottom-bar branch of getPopupPosition(), which the
        // permanent-button branch takes precedence over.
        boolean usesBottomBarPositioning = isFromBottomBar && !isByPermanentButton;
        mMenuSpec =
                new MenuSpec(
                        visibleDisplayFrame,
                        padding,
                        footerHeight,
                        headerHeight,
                        anchorView,
                        anchorViewOffset,
                        usesBottomBarPositioning ? reservedTopSpace : 0);

        if (mPositionBelowAnchor) {
            int spaceBelow =
                    visibleDisplayFrame.height()
                            - anchorViewOffset
                            - anchorView.getHeight()
                            - footerHeight
                            - headerHeight
                            - padding.bottom;
            if (spaceBelow <= 0) {
                mPositionBelowAnchor = false;
            }
        }

        int popupHeight = calculateMenuHeight();
        popup.setHeight(popupHeight);

        int[] popupPosition =
                getPopupPosition(
                        mTempLocation,
                        mIsByPermanentButton,
                        isFromBottomBar,
                        mNegativeSoftwareVerticalOffset,
                        mCurrentScreenRotation,
                        visibleDisplayFrame,
                        padding,
                        anchorView,
                        popupWidth,
                        popupHeight,
                        anchorView.getRootView().getLayoutDirection(),
                        mPositionBelowAnchor);
        popup.setContentView(contentView);

        mHierarchicalMenuController.setupFlyoutController(
                /* flyoutHandler= */ flyoutHandler,
                new AppMenuPopup(popup),
                (listener) -> {
                    assert mListView != null;
                    mListView.setOnScrollChangeListener(listener);
                },
                /* drillDownOverrideValue= */ null);

        mHierarchicalMenuController.setupBackPressBehaviorForPopupWindow(
                contentView, this::dismiss);

        showPopup(anchorView, popupPosition);

        mSelectedItemBeforeDismiss = false;
        mMenuShownTimeMs = SystemClock.elapsedRealtime();

        mListView.setItemsCanFocus(true);
        mListView.setOnKeyListener(this);

        mVisibilityDelegate.onMenuVisibilityChanged(true);

        if (mVerticalFadeDistance > 0) {
            mListView.setVerticalFadingEdgeEnabled(true);
            mListView.setFadingEdgeLength(mVerticalFadeDistance);
        }

        // Don't animate the menu items for low end devices.
        if (!SysUtils.isLowEndDevice()) {
            mListView.addOnLayoutChangeListener(
                    new View.OnLayoutChangeListener() {
                        @Override
                        public void onLayoutChange(
                                View v,
                                int left,
                                int top,
                                int right,
                                int bottom,
                                int oldLeft,
                                int oldTop,
                                int oldRight,
                                int oldBottom) {
                            v.removeOnLayoutChangeListener(this);

                            // If a view layout pass was not completed before the popup dismissal,
                            // this listener may trigger after mListView is set to null.
                            // If this is the case, since the popup is already dismissed, we won't
                            // need to run the menu item enter animations.
                            if (mListView == null) return;
                            runMenuItemEnterAnimations();
                        }
                    });
        }
    }

    /**
     * Creates, displays, and tracks a new flyout sub-menu. This is called by {@link
     * AppMenuHandlerImpl} to fulfill the {@link FlyoutHandler} interface.
     *
     * @param adapter The {@link ListAdapter} containing the items to display in the new flyout.
     * @param view The menu item {@link View} that is triggering this flyout (used as the anchor).
     * @param dismissRunnable The runnable to run after the window is dismissed.
     * @param scrollListener The scroll listener to attach to the flyout popup.
     */
    public AppMenuPopup createAndShowFlyoutPopup(
            ListAdapter adapter,
            View view,
            Runnable dismissRunnable,
            View.OnScrollChangeListener scrollListener) {
        assert mContext != null;
        View contentView =
                createAppMenuContentView(mContext, /* addTopPaddingBeforeFirstRow= */ true);

        ListView listView = contentView.findViewById(R.id.app_menu_list);
        listView.setAdapter(adapter);
        listView.setItemsCanFocus(true);
        listView.setOnScrollChangeListener(scrollListener);
        setRadioGroupAccessibilityDelegate(listView, adapter.getCount());

        final int lateralPadding = contentView.getPaddingLeft() + contentView.getPaddingRight();
        int maxWidth =
                mContext.getResources().getDimensionPixelSize(R.dimen.flyout_menu_max_width)
                        + lateralPadding;
        int menuWidth =
                ListMenuUtils.computeMenuContentDimensions(adapter, listView, Set.of())[0]
                        + lateralPadding;

        assert mMenuSpec != null;
        AnchoredPopupWindow popup =
                new AnchoredPopupWindow.Builder(
                                view.getContext(),
                                mMenuSpec.anchorView.getRootView(),
                                new ColorDrawable(Color.TRANSPARENT),
                                () -> contentView,
                                new RectProvider(
                                        FlyoutController.calculateFlyoutAnchorRect(
                                                view, mMenuSpec.anchorView.getRootView())))
                        .setVerticalOverlapAnchor(true)
                        .setHorizontalOverlapAnchor(false)
                        .setFocusable(true)
                        .setDesiredContentWidth(menuWidth)
                        .setMaxWidth(maxWidth)
                        .setTouchModal(false)
                        .setAnimateFromAnchor(false)
                        .setAnimationStyle(R.style.PopupWindowAnimFade)
                        .setSpecCalculator(
                                new FlyoutPopupSpecCalculator(
                                        contentView
                                                .findViewById(R.id.app_menu_content_container)
                                                .getPaddingTop()))
                        .setWindowLayoutType(WindowManager.LayoutParams.TYPE_APPLICATION_SUB_PANEL)
                        .addOnDismissListener(
                                () -> {
                                    dismissRunnable.run();
                                })
                        .build();
        maybeTrackFlyoutPopup(popup);

        popup.show();
        return new AppMenuPopup(popup);
    }

    /**
     * Returns whether {@code event} is an outside touch on the main popup that landed on an open
     * flyout popup. Such touches are consumed so that they don't dismiss the menu.
     *
     * @param mainPopupView The root view of the main popup window that received the event.
     * @param event The touch event received by the main popup window.
     */
    @VisibleForTesting
    boolean isOutsideTouchOnFlyout(View mainPopupView, MotionEvent event) {
        if (event.getActionMasked() != MotionEvent.ACTION_OUTSIDE || mFlyoutPopups.isEmpty()) {
            return false;
        }
        mainPopupView.getLocationOnScreen(mTempLocation);
        float screenX = mTempLocation[0] + event.getX();
        float screenY = mTempLocation[1] + event.getY();
        for (AnchoredPopupWindow flyout : mFlyoutPopups) {
            View contentView = flyout.getContentView();
            if (!flyout.isShowing() || contentView == null) continue;
            contentView.getLocationOnScreen(mTempLocation);
            if (screenX >= mTempLocation[0]
                    && screenX < mTempLocation[0] + contentView.getWidth()
                    && screenY >= mTempLocation[1]
                    && screenY < mTempLocation[1] + contentView.getHeight()) {
                return true;
            }
        }
        return false;
    }

    /**
     * Makes {@code mainPopup} ignore outside touches that land on an open flyout, on Android XR
     * only.
     *
     * <p>A tap on an open flyout is outside of the main popup. Android XR delivers that outside
     * touch to the main popup, and the default handling dismisses the whole menu, including the
     * flyout, before the flyout item receives the tap.
     *
     * @param mainPopup The main popup window of the menu.
     */
    @VisibleForTesting
    void maybeInterceptOutsideTouchesOnFlyouts(PopupWindow mainPopup) {
        if (!DeviceInfo.isXr()) return;
        mainPopup.setTouchInterceptor(this::isOutsideTouchOnFlyout);
    }

    /**
     * Tracks {@code flyoutPopup} until it is dismissed, so that {@link #isOutsideTouchOnFlyout} can
     * find it. Only needed on Android XR, see {@link #maybeInterceptOutsideTouchesOnFlyouts}.
     *
     * @param flyoutPopup The flyout popup window that was just created.
     */
    @VisibleForTesting
    void maybeTrackFlyoutPopup(AnchoredPopupWindow flyoutPopup) {
        if (!DeviceInfo.isXr()) return;
        mFlyoutPopups.add(flyoutPopup);
        flyoutPopup.addOnDismissListener(() -> mFlyoutPopups.remove(flyoutPopup));
    }

    void setContentDescription(@Nullable String desc) {
        PopupWindow mainPopup = getPopup();
        if (mainPopup == null) return;

        View contentView = mainPopup.getContentView();
        if (contentView == null) return;

        contentView.setAccessibilityLiveRegion(
                desc != null
                        ? View.ACCESSIBILITY_LIVE_REGION_POLITE
                        : View.ACCESSIBILITY_LIVE_REGION_NONE);
        contentView.setContentDescription(desc);
    }

    @VisibleForTesting
    static int[] getPopupPosition(
            int[] tempLocation,
            boolean isByPermanentButton,
            boolean isFromBottomBar,
            int negativeSoftwareVerticalOffset,
            int screenRotation,
            Rect appRect,
            Rect padding,
            View anchorView,
            int popupWidth,
            int popupHeight,
            int viewLayoutDirection,
            boolean positionBelowAnchor) {
        anchorView.getLocationInWindow(tempLocation);
        int anchorViewX = tempLocation[0];
        int anchorViewY = tempLocation[1];

        int[] offsets = new int[2];
        // If we have a hardware menu button, locate the app menu closer to the estimated
        // hardware menu button location.
        if (isByPermanentButton) {
            int horizontalOffset = -anchorViewX;
            switch (screenRotation) {
                case Surface.ROTATION_0:
                case Surface.ROTATION_180:
                    horizontalOffset += (appRect.width() - popupWidth) / 2;
                    break;
                case Surface.ROTATION_90:
                    horizontalOffset += appRect.width() - popupWidth;
                    break;
                case Surface.ROTATION_270:
                    break;
                default:
                    assert false;
                    break;
            }
            offsets[0] = horizontalOffset;
            // The menu is displayed above the anchored view, so shift the menu up by the bottom
            // padding of the background.
            offsets[1] = -padding.bottom;
            int xPos = anchorViewX + offsets[0];
            int yPos = anchorViewY + offsets[1];
            return new int[] {xPos, yPos};
        } else if (isFromBottomBar) {
            int margin =
                    anchorView
                            .getContext()
                            .getResources()
                            .getDimensionPixelSize(R.dimen.bottom_bar_app_menu_lateral_margin);
            // Adjust xPos by lateral padding so the visible menu boundary aligns with the margin.
            int xPos =
                    (viewLayoutDirection == View.LAYOUT_DIRECTION_RTL)
                            ? appRect.left + margin - padding.left
                            : appRect.right - margin - popupWidth + padding.right;
            // Shift yPos down by bottom padding to align the visible menu with the anchor view.
            int yPos = anchorViewY - popupHeight + padding.bottom;
            return new int[] {xPos, yPos};
        } else {
            if (positionBelowAnchor) {
                offsets[1] = anchorView.getHeight() - padding.top;
            } else {
                offsets[1] = -negativeSoftwareVerticalOffset;
            }
            if (viewLayoutDirection != View.LAYOUT_DIRECTION_RTL) {
                offsets[0] = anchorView.getWidth() - popupWidth;
            }
            int xPos = anchorViewX + offsets[0];
            int yPos = anchorViewY + offsets[1];
            return new int[] {xPos, yPos};
        }
    }

    /** Marks whether an item was selected prior to dismissal. */
    public void setSelectedItemBeforeDismiss(boolean selected) {
        mSelectedItemBeforeDismiss = selected;
    }

    @Override
    public boolean onKey(View v, int keyCode, KeyEvent event) {
        if (mListView == null) return false;
        if (event.getKeyCode() != KeyEvent.KEYCODE_MENU
                && event.getKeyCode() != KeyEvent.KEYCODE_BACK) {
            return false;
        }

        if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
            event.startTracking();
            v.getKeyDispatcherState().startTracking(event, this);
            return true;
        }

        if (event.getAction() != KeyEvent.ACTION_UP) {
            return false;
        }

        v.getKeyDispatcherState().handleUpEvent(event);

        // TODO(crbug.com/530498012): Investigate if {@code isCanceled()} is really necessary.
        if (!event.isTracking() || event.isCanceled()) {
            return false;
        }

        if (event.getKeyCode() == KeyEvent.KEYCODE_MENU
                || !mHierarchicalMenuController.handleBackPress()) {
            dismiss();
        }

        return true;
    }

    /**
     * Update the menu items.
     *
     * @param sizingHelper The initial sizing helper for the menu.
     * @param adapter The adapter for visible items in the Menu.
     */
    @Initializer
    void updateMenu(InitialSizingHelper sizingHelper, ListAdapter adapter) {
        mInitialSizingHelper = sizingHelper;
        mAdapter = adapter;
    }

    /** Dismisses the app menu and cancels the drag-to-scroll if it is taking place. */
    void dismiss() {
        if (mHierarchicalMenuController.getFlyoutController() != null) {
            mHierarchicalMenuController.destroyFlyoutController();
        }
    }

    /**
     * @return Whether the app menu is currently showing.
     */
    boolean isShowing() {
        PopupWindow mainPopup = getPopup();
        return mainPopup != null ? mainPopup.isShowing() : false;
    }

    /**
     * @return {@link PopupWindow} that displays all the menu options and optional footer.
     */
    @Nullable PopupWindow getPopup() {
        FlyoutController<AppMenuPopup> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            return null;
        }

        return controller.getMainPopup().getMainPopup();
    }

    /**
     * @return {@link ListView} that contains all of the menu options.
     */
    @Nullable ListView getListView() {
        return mListView;
    }

    /**
     * @return Whether shortcut hints should be hidden for the currently showing menu due to narrow
     *     window width.
     */
    boolean shouldHideShortcutHints() {
        return mShouldHideShortcutHints;
    }

    private static boolean clearShortcutHints(ListAdapter adapter) {
        boolean cleared = false;
        for (int i = 0; i < adapter.getCount(); i++) {
            if (adapter.getItem(i) instanceof ListItem listItem) {
                cleared |= clearShortcutHint(listItem.model);
            }
        }
        return cleared;
    }

    static void clearShortcutHints(List<ListItem> items) {
        for (ListItem item : items) {
            clearShortcutHint(item.model);
        }
    }

    private static boolean clearShortcutHint(PropertyModel model) {
        if (model.containsKey(AppMenuItemProperties.SHORTCUT_TEXT)
                && !TextUtils.isEmpty(model.get(AppMenuItemProperties.SHORTCUT_TEXT))) {
            model.set(AppMenuItemProperties.SHORTCUT_TEXT, null);
            return true;
        }
        return false;
    }

    /**
     * Recalculates and updates the height of the popup window while it is showing with an
     * animation.
     */
    public void updateMenuHeightWithAnimation() {
        if (mHeightAnimator != null && mHeightAnimator.isRunning()) {
            mHeightAnimator.cancel();
        }

        PopupWindow mainPopup = getPopup();
        assert mainPopup != null && mainPopup.isShowing();

        mHeightAnimator = ValueAnimator.ofInt(mainPopup.getHeight(), calculateMenuHeight());
        mHeightAnimator.setDuration(DRILLDOWN_HEIGHT_UPDATE_DURATION_IN_MS);
        mHeightAnimator.setInterpolator(Interpolators.STANDARD_INTERPOLATOR);
        mHeightAnimator.addUpdateListener(
                new ValueAnimator.AnimatorUpdateListener() {
                    @Override
                    public void onAnimationUpdate(ValueAnimator animation) {
                        mainPopup.update(mainPopup.getWidth(), (int) animation.getAnimatedValue());
                    }
                });

        mHeightAnimator.start();
    }

    private int calculateMenuHeight() {
        assert mAdapter != null;

        if (mInitialSizingHelper == null || mMenuSpec == null) {
            return 0;
        }

        int anchorViewImpactHeight =
                (mIsByPermanentButton || mPositionBelowAnchor)
                        ? mMenuSpec.anchorView.getHeight()
                        : 0;

        int availableScreenSpace =
                mMenuSpec.visibleDisplayFrame.height()
                        - mMenuSpec.anchorViewOffset
                        - mMenuSpec.padding.bottom
                        - mMenuSpec.footerHeight
                        - mMenuSpec.headerHeight
                        - anchorViewImpactHeight;

        if (mIsByPermanentButton) availableScreenSpace -= mMenuSpec.padding.top;
        int uncappedScreenSpace = availableScreenSpace;
        if (mMenuSpec.reservedTopSpace > 0) {
            // availableScreenSpace already subtracts padding.bottom, but getPopupPosition() shifts
            // the bottom-bar popup down by padding.bottom. Add it back so the list top sits at
            // least reservedTopSpace + mBottomBarMenuTopMargin below visibleDisplayFrame.top.
            availableScreenSpace -=
                    mMenuSpec.reservedTopSpace + mBottomBarMenuTopMargin - mMenuSpec.padding.bottom;
        }
        // Report on the uncapped space: the cap can legitimately leave no room, in which case
        // calculateHeightForItems() falls back to showing ~1.5 items past the cap.
        if (uncappedScreenSpace <= 0 && sExceptionReporter != null) {
            String logMessage =
                    "there is no screen space for app menu, mIsByPermanentButton = "
                            + mIsByPermanentButton
                            + ", anchorViewOffset = "
                            + mMenuSpec.anchorViewOffset
                            + ", visibleDisplayFrame.height() = "
                            + mMenuSpec.visibleDisplayFrame.height()
                            + ", anchorView.getHeight() = "
                            + mMenuSpec.anchorView.getHeight()
                            + ", padding.top = "
                            + mMenuSpec.padding.top
                            + ", padding.bottom = "
                            + mMenuSpec.padding.bottom
                            + ", footerHeight = "
                            + mMenuSpec.footerHeight
                            + ", headerHeight = "
                            + mMenuSpec.headerHeight
                            + ", reservedTopSpace = "
                            + mMenuSpec.reservedTopSpace;
            PostTask.postTask(
                    TaskTraits.BEST_EFFORT_MAY_BLOCK,
                    () -> sExceptionReporter.onResult(new Throwable(logMessage)));
        }

        // Find the height for each menu item.
        int itemCount = mAdapter == null ? 0 : mAdapter.getCount();
        int[] heightList = new int[itemCount];
        boolean[] canBeLastList = new boolean[itemCount];
        for (int i = 0; i < itemCount; i++) {
            heightList[i] = mInitialSizingHelper.getInitialHeightForView(i);
            canBeLastList[i] = mInitialSizingHelper.canBeLastVisibleInitialView(i);
        }

        int menuHeight = calculateHeightForItems(heightList, canBeLastList, availableScreenSpace);
        menuHeight +=
                mMenuSpec.footerHeight
                        + mMenuSpec.headerHeight
                        + mMenuSpec.padding.top
                        + mMenuSpec.padding.bottom;

        return menuHeight;
    }

    @VisibleForTesting
    static int calculateHeightForItems(
            int[] heightList, boolean[] canBeLastVisibleList, int screenSpaceForItems) {
        int availableScreenSpace = screenSpaceForItems > 0 ? screenSpaceForItems : 0;
        int spaceForFullItems = 0;

        assert heightList.length == canBeLastVisibleList.length;
        for (int height : heightList) {
            spaceForFullItems += height;
        }

        int menuHeight;
        // Fade out the last item if we cannot fit all items.
        if (availableScreenSpace < spaceForFullItems) {
            int spaceForItems = 0;
            int lastItem = 0;
            // App menu should show 1 full item at least.
            do {
                spaceForItems += heightList[lastItem++];
                if (spaceForItems + heightList[lastItem] > availableScreenSpace) {
                    break;
                }
            } while (lastItem < heightList.length - 1);

            int spaceForPartialItem = (int) (LAST_ITEM_SHOW_FRACTION * heightList[lastItem]);
            // Determine which item needs hiding. We only show Partial of the last item, if there is
            // not enough screen space to partially show the last identified item, then partially
            // show the second to last item instead. We also do not show the partial divider line.
            while (lastItem > 1
                    && (spaceForItems + spaceForPartialItem > availableScreenSpace
                            || !canBeLastVisibleList[lastItem])) {
                // If we have space for < 2.5 items, size menu to available screen space.
                if (spaceForItems <= availableScreenSpace && lastItem < 3) {
                    spaceForPartialItem = availableScreenSpace - spaceForItems;
                    break;
                }
                spaceForItems -= heightList[lastItem - 1];
                spaceForPartialItem = (int) (LAST_ITEM_SHOW_FRACTION * heightList[lastItem - 1]);
                lastItem--;
            }

            menuHeight = spaceForItems + spaceForPartialItem;
        } else {
            menuHeight = spaceForFullItems;
        }
        return menuHeight;
    }

    @RequiresNonNull("mListView")
    private void runMenuItemEnterAnimations() {
        mMenuItemEnterAnimator = new AnimatorSet();
        AnimatorSet.Builder builder = null;

        ViewGroup list = mListView;
        for (int i = 0; i < list.getChildCount(); i++) {
            View view = list.getChildAt(i);
            Object animatorObject = view.getTag(R.id.menu_item_enter_anim_id);
            if (animatorObject != null) {
                if (builder == null) {
                    builder = mMenuItemEnterAnimator.play((Animator) animatorObject);
                } else {
                    builder.with((Animator) animatorObject);
                }
            }
        }

        mMenuItemEnterAnimator.start();
    }

    private View createAppMenuContentView(Context context, boolean addTopPaddingBeforeFirstRow) {
        ViewGroup contentView =
                (ViewGroup) LayoutInflater.from(context).inflate(R.layout.app_menu_layout, null);

        ViewGroup innerContainer = contentView.findViewById(R.id.app_menu_content_container);

        // Ensure the inner shape has standard padding, and conditionally add visual menu top
        // padding.
        int padding = context.getResources().getDimensionPixelSize(R.dimen.app_menu_padding);
        int topPadding = addTopPaddingBeforeFirstRow ? padding : 0;
        innerContainer.setPadding(0, topPadding, 0, padding);

        return contentView;
    }

    private int attachFooter(@Nullable View footer, ViewGroup contentView, int menuWidth) {
        if (footer == null) {
            mFooterView = null;
            return 0;
        }

        mFooterView = footer;
        mFooterView.setId(R.id.app_menu_footer);
        ViewGroup innerContainer = contentView.findViewById(R.id.app_menu_content_container);
        innerContainer.addView(
                footer,
                innerContainer.indexOfChild(innerContainer.findViewById(R.id.app_menu_list)) + 1);

        int widthMeasureSpec = MeasureSpec.makeMeasureSpec(menuWidth, MeasureSpec.EXACTLY);
        int heightMeasureSpec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        mFooterView.measure(widthMeasureSpec, heightMeasureSpec);

        return mFooterView.getMeasuredHeight();
    }

    @RequiresNonNull("mListView")
    private int attachHeader(@Nullable View header, int menuWidth) {
        if (header == null) return 0;

        mListView.addHeaderView(header);

        int widthMeasureSpec = MeasureSpec.makeMeasureSpec(menuWidth, MeasureSpec.EXACTLY);
        int heightMeasureSpec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        header.measure(widthMeasureSpec, heightMeasureSpec);

        return header.getMeasuredHeight();
    }

    void finishAnimationsForTests() {
        if (mMenuItemEnterAnimator != null) mMenuItemEnterAnimator.end();
        if (mHeightAnimator != null) mHeightAnimator.end();
    }

    private void recordTimeToTakeActionHistogram() {
        final String histogramName =
                "Mobile.AppMenu.TimeToTakeAction."
                        + (mSelectedItemBeforeDismiss ? "SelectedItem" : "Abandoned");
        final long timeToTakeActionMs = SystemClock.elapsedRealtime() - mMenuShownTimeMs;
        RecordHistogram.deprecatedRecordMediumTimesHistogram(histogramName, timeToTakeActionMs);
    }

    /**
     * @param reporter A means of reporting an exception without crashing.
     */
    static void setExceptionReporter(Callback<Throwable> reporter) {
        sExceptionReporter = reporter;
    }

    private void showPopup(View anchorView, int[] popupPosition) {
        PopupWindow mainPopup = getPopup();

        if (mainPopup == null) return;
        try {
            mainPopup.showAtLocation(
                    anchorView.getRootView(),
                    Gravity.NO_GRAVITY,
                    popupPosition[0],
                    popupPosition[1]);
        } catch (WindowManager.BadTokenException e) {
            // Intentionally ignore BadTokenException. This can happen in a real
            // edge case where parent.getWindowToken is not valid. See
            // http://crbug.com/41379062 & https://crbug.com/40706027.
            return;
        }
    }

    private void setRadioGroupAccessibilityDelegate(ListView listView, int itemCount) {
        listView.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        info.setClassName(RadioGroup.class.getName());
                        info.setCollectionInfo(
                                AccessibilityNodeInfo.CollectionInfo.obtain(
                                        /* rowCount= */ itemCount,
                                        /* columnCount= */ 1,
                                        /* hierarchical= */ false,
                                        AccessibilityNodeInfo.CollectionInfo
                                                .SELECTION_MODE_SINGLE));
                    }
                });
    }
}
