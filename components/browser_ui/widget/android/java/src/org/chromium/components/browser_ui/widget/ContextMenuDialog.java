// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget;

import static androidx.core.view.WindowInsetsCompat.Type.navigationBars;
import static androidx.core.view.WindowInsetsCompat.Type.statusBars;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.OnAttachStateChangeListener;
import android.view.View.OnDragListener;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.view.Window;
import android.view.WindowManager;
import android.view.animation.Animation;
import android.view.animation.ScaleAnimation;
import android.widget.FrameLayout;

import androidx.activity.OnBackPressedCallback;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import org.chromium.base.ActivityState;
import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.ui.UiUtils;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.animation.EmptyAnimationListener;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragEventDispatchHelper;
import org.chromium.ui.dragdrop.DragEventDispatchHelper.DragEventDispatchDestination;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.interpolators.Interpolators;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.FlyoutPopupSpecCalculator;
import org.chromium.ui.widget.RectProvider;

/**
 * ContextMenuDialog is a subclass of AlwaysDismissedDialog that ensures that the proper scale
 * animation is played upon calling {@link #show()} and {@link #dismiss()}.
 */
@NullMarked
public class ContextMenuDialog extends AlwaysDismissedDialog {
    public static final int NO_CUSTOM_MARGIN = -1;
    private static final long ENTER_ANIMATION_DURATION_MS = 250;
    // Exit animation duration should be set to 60% of the enter animation duration.
    private static final long EXIT_ANIMATION_DURATION_MS = 150;

    /**
     * Threshold for height change in the layout listener. We ignore minor height changes (e.g. from
     * the keyboard or system bars showing/hiding slightly differently) to avoid dismissing the
     * context menu unnecessarily.
     */
    private static final int HEIGHT_DELTA = 50;

    private static boolean sForceEmptyForTesting;

    private final Activity mActivity;
    private final @Nullable WindowAndroid mWindowAndroid;
    private final View mContentView;
    private final boolean mIsPopup;
    private final boolean mIsFlyout;
    private final boolean mShouldRemoveScrim;

    private float mContextMenuSourceXPx;
    private float mContextMenuSourceYPx;
    private int mContextMenuFirstLocationYPx;
    private @Nullable AnchoredPopupWindow mPopupWindow;
    private final View mLayout;
    private @Nullable OnLayoutChangeListener mOnLayoutChangeListener;
    private @Nullable OnAttachStateChangeListener mDetachListener;
    private boolean mIsActivityStopped;
    private @Nullable DragEventDispatchHelper mDragEventDispatchHelper;
    private final Rect mRect;
    private final int mFlyoutExtraPaddingY;

    private final int mTopMarginPx;
    private final int mBottomMarginPx;

    private final @Nullable Integer mPopupMargin;

    private final @Nullable Runnable mOnDismissCallback;

    private boolean mDismissedForTesting;

    /**
     * View that is showing behind the context menu. If menu is shown as a popup without scrim, this
     * view will be used to dispatch touch events other than ACTION_DOWN.
     */
    private final @Nullable View mTouchEventDelegateView;

    private @Nullable BackPressHandler mBackPressHandler;
    private @Nullable OnBackPressedCallback mBackPressCallback;
    private @Nullable Callback<Boolean> mBackPressCallbackObserver;

    /**
     * Creates an instance of the ContextMenuDialog.
     *
     * @param ownerActivity The activity in which the dialog should run
     * @param windowAndroid The {@link WindowAndroid} associated with the activity.
     * @param theme A style resource describing the theme to use for the window, or {@code 0} to use
     *     the default dialog theme
     * @param topMarginPx An explicit top margin for the dialog, or -1 to use default defined in
     *     XML.
     * @param bottomMarginPx An explicit bottom margin for the dialog, or -1 to use default defined
     *     in XML.
     * @param layout The context menu layout that will house the menu.
     * @param contentView The context menu view to display on the dialog.
     * @param isPopup Whether the context menu is being shown in a {@link AnchoredPopupWindow}.
     * @param isFlyout Whether the popup is a flyout.
     * @param shouldRemoveScrim Whether the context menu should removes the scrim behind the dialog
     *     visually.
     * @param popupMargin The margin for the context menu.
     * @param touchEventDelegateView View View that is showing behind the context menu. If menu is
     *     shown as a popup without scrim, and this view is provided, the context menu will dispatch
     *     touch events other than ACTION_DOWN.
     * @param rect Rect location where context menu is triggered. If this menu is a popup, the
     *     coordinates are expected to be screen coordinates.
     * @param shouldPadForWindowInsets If a wrapper layout should be applied to window inset
     *     padding.
     * @param onDismissCallback Callback to run when the dialog is dismissed.
     * @param flyoutExtraPaddingY Extra vertical padding for flyout positioning.
     */
    public ContextMenuDialog(
            Activity ownerActivity,
            @Nullable WindowAndroid windowAndroid,
            int theme,
            int topMarginPx,
            int bottomMarginPx,
            View layout,
            View contentView,
            boolean isPopup,
            boolean isFlyout,
            boolean shouldRemoveScrim,
            @Nullable Integer popupMargin,
            @Nullable View touchEventDelegateView,
            Rect rect,
            boolean shouldPadForWindowInsets,
            @Nullable Runnable onDismissCallback,
            int flyoutExtraPaddingY) {
        super(ownerActivity, theme, shouldPadForWindowInsets);
        mActivity = ownerActivity;
        mWindowAndroid = windowAndroid;
        mTopMarginPx = topMarginPx;
        mBottomMarginPx = bottomMarginPx;
        mContentView = contentView;
        mLayout = layout;
        mIsPopup = isPopup;
        mIsFlyout = isFlyout;
        mShouldRemoveScrim = shouldRemoveScrim;
        mPopupMargin = popupMargin;
        mTouchEventDelegateView = touchEventDelegateView;
        mRect = rect;
        mOnDismissCallback = onDismissCallback;
        mFlyoutExtraPaddingY = flyoutExtraPaddingY;
    }

    @Override
    public void onStart() {
        super.onStart();
        Window dialogWindow = assumeNonNull(getWindow());
        dialogWindow.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        dialogWindow.setLayout(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
        if (mShouldRemoveScrim) {
            dialogWindow.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            dialogWindow.addFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL);

            if (mIsFlyout) {
                dialogWindow.addFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE);
            }
        }
        Window activityWindow = mActivity.getWindow();
        WindowInsetsControllerCompat activityInsetsController =
                WindowCompat.getInsetsController(activityWindow, activityWindow.getDecorView());
        WindowInsetsControllerCompat dialogInsetsController =
                WindowCompat.getInsetsController(dialogWindow, dialogWindow.getDecorView());

        dialogWindow
                .getDecorView()
                .setSystemUiVisibility(activityWindow.getDecorView().getSystemUiVisibility());
        if ((activityWindow.getAttributes().flags & WindowManager.LayoutParams.FLAG_FULLSCREEN)
                != 0) {
            dialogWindow.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        }

        InsetObserver insetObserver =
                mWindowAndroid == null ? null : mWindowAndroid.getInsetObserver();
        WindowInsetsCompat insets =
                insetObserver == null ? null : insetObserver.getLastRawWindowInsets();
        if (insets != null) {
            int typesToHide = 0;
            if (!insets.isVisible(statusBars())) {
                typesToHide |= statusBars();
            }
            if (!insets.isVisible(navigationBars())) {
                typesToHide |= navigationBars();
            }
            if (typesToHide != 0) {
                dialogInsetsController.hide(typesToHide);
            }
            dialogInsetsController.setSystemBarsBehavior(
                    activityInsetsController.getSystemBarsBehavior());
        }

        dialogWindow.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        // Set the navigation bar when API level >= 27 to match android:navigationBarColor
        // reference in styles.xml.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O_MR1) {
            dialogWindow.setNavigationBarColor(activityWindow.getNavigationBarColor());
            UiUtils.setNavigationBarIconColor(
                    dialogWindow.getDecorView(),
                    mActivity.getResources().getBoolean(R.bool.window_light_navigation_bar));
        }
        // Apply the status bar color in case the website had override them.
        int statusBarColor = activityWindow.getStatusBarColor();
        UiUtils.setStatusBarColor(dialogWindow, statusBarColor);
        UiUtils.setStatusBarIconColor(
                dialogWindow.getDecorView().getRootView(),
                !ColorUtils.shouldUseLightForegroundOnBackground(statusBarColor));

        // Both bottom margin and top margin must be set together to ensure default
        // values are not relied upon for custom behavior.
        if (mTopMarginPx != NO_CUSTOM_MARGIN && mBottomMarginPx != NO_CUSTOM_MARGIN) {
            // TODO(benwgold): Update to relative layout to avoid have to set fixed margin.
            FrameLayout.LayoutParams layoutParams =
                    (FrameLayout.LayoutParams) mContentView.getLayoutParams();
            if (layoutParams == null) return;
            layoutParams.bottomMargin = mBottomMarginPx;
            layoutParams.topMargin = mTopMarginPx;
        }

        final int threshold =
                (int) (HEIGHT_DELTA * mActivity.getResources().getDisplayMetrics().density);

        mOnLayoutChangeListener =
                new OnLayoutChangeListener() {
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
                        // // If the layout size does not change (e.g. call due to #forceLayout), do
                        // nothing // because we don't want to dismiss the context menu.
                        if (left == oldLeft
                                && right == oldRight
                                && top == oldTop
                                && bottom == oldBottom) {
                            return;
                        }

                        if (mIsPopup) {
                            // If the menu is a popup, wait for the layout to be measured, then
                            // proceed with showing the popup window.
                            if (v.getMeasuredHeight() == 0) return;

                            // If dialog is showing and the layout changes, we might lost the anchor
                            // point.
                            // We'll dismiss the context menu and remove the listener.
                            if (mPopupWindow != null && mPopupWindow.isShowing()) {
                                if (left == oldLeft
                                        && right == oldRight
                                        && Math.abs((bottom - top) - (oldBottom - oldTop))
                                                < threshold) {
                                    return;
                                }
                                dismiss();
                                return;
                            }

                            // Convert absolute screen coordinates to Dialog-relative coordinates.
                            int[] layoutScreenLocation = new int[2];
                            mLayout.getLocationOnScreen(layoutScreenLocation);
                            Rect popupRect = new Rect(mRect);
                            popupRect.offset(-layoutScreenLocation[0], -layoutScreenLocation[1]);

                            // Ensure that the context menu does not occupy the entire screen and
                            // leaves space to click outside to dismiss the menu.
                            int maxHeight =
                                    mActivity.getWindow().getDecorView().getHeight()
                                            - mActivity
                                                    .getResources()
                                                    .getDimensionPixelSize(
                                                            R.dimen.min_touch_target_size);

                            // ContextMenuDialog extends AlwaysDismissedDialog, which dismisses
                            // the dialog when the Activity stops or restarts, so mContentView
                            // is never reused across Context restarts.
                            AnchoredPopupWindow.Builder builder =
                                    new AnchoredPopupWindow.Builder(
                                                    mActivity,
                                                    mLayout,
                                                    new ColorDrawable(Color.TRANSPARENT),
                                                    (unused) -> mContentView,
                                                    new RectProvider(popupRect))
                                            .setSmartAnchorWithMaxWidth(true)
                                            .setVerticalOverlapAnchor(true)
                                            .setMaxHeight(maxHeight)
                                            .setOutsideTouchable(true)
                                            .setAnimateFromAnchor(true)
                                            // Set popup focusable so the screen reader can announce
                                            // the popup properly, and key press events are handled
                                            // correctly for context menu keyboard navigation.
                                            .setFocusable(true)
                                            // Set touch modal false (outside touches will be sent
                                            // to other windows behind it) so that touches from
                                            // drag-drop will dismiss the context menu.
                                            .setTouchModal(false)
                                            // If the popup is dismissed, dismiss this dialog as
                                            // well. This is required when the popup is dismissed
                                            // through backpress / hardware accessories where the
                                            // #dismiss is not triggered by #onTouchEvent.
                                            .addOnDismissListener(
                                                    () -> {
                                                        if (mOnDismissCallback != null) {
                                                            mOnDismissCallback.run();
                                                        }
                                                        ContextMenuDialog.this.dismiss();
                                                    });

                            if (mPopupMargin != null) {
                                builder.setMargin(mPopupMargin);
                            }
                            if (mIsFlyout) {
                                builder.setSpecCalculator(
                                        new FlyoutPopupSpecCalculator(mFlyoutExtraPaddingY));
                                builder.setAnimationStyle(R.style.PopupWindowAnimFade);
                            }

                            mPopupWindow = builder.build();
                            mPopupWindow.show();
                        } else {
                            // Otherwise, the menu will already be in the hierarchy, and we need to
                            // make sure the menu itself is measured before starting the
                            // animation.
                            if (v.getMeasuredHeight() == 0) return;

                            startEnterAnimation();
                            v.removeOnLayoutChangeListener(this);
                            mOnLayoutChangeListener = null;
                        }
                    }
                };
        (mIsPopup ? mLayout : mContentView).addOnLayoutChangeListener(mOnLayoutChangeListener);

        // Forward the drag events to delegate view if it is an DragEventDispatchDestination.
        if (isDialogNonModal()) {
            DragEventDispatchDestination dest =
                    DragEventDispatchDestination.from(mTouchEventDelegateView);
            if (dest != null) {
                mDragEventDispatchHelper = new DragEventDispatchHelper(mLayout, dest);
            }
        }
    }

    /**
     * Gets the {@link Rect} of this dialog, relative to the application window.
     *
     * @return {@link Rect} of this popup.
     */
    public Rect getDialogRect() {
        if (mContentView == null) {
            return new Rect();
        }

        return ListMenuUtils.getViewRectRelativeToItsRootView(mContentView);
    }

    /** Returns the content view of this dialog. */
    public View getContentView() {
        return mContentView;
    }

    /**
     * Start the entering animation for context menu dialog. Only used when dialog is presenting as
     * a full screen dialog.
     */
    private void startEnterAnimation() {
        Rect windowRect = new Rect();
        Window window = mActivity.getWindow();
        window.getDecorView().getWindowVisibleDisplayFrame(windowRect);

        float xOffsetPx = windowRect.left;
        float yOffsetPx = windowRect.top;

        int[] currentLocationOnScreenPx = new int[2];
        mContentView.getLocationOnScreen(currentLocationOnScreenPx);

        mContextMenuFirstLocationYPx = currentLocationOnScreenPx[1];

        // Start entering animation from the center of where ContextMenu is triggered on screen.
        // Noting that the Rect already considered the top content offset of the content view that
        // context menu is hosted.
        mContextMenuSourceXPx = mRect.centerX() - currentLocationOnScreenPx[0] + xOffsetPx;
        mContextMenuSourceYPx = mRect.centerY() - currentLocationOnScreenPx[1] + yOffsetPx;

        Animation animation = getScaleAnimation(true, mContextMenuSourceXPx, mContextMenuSourceYPx);
        mContentView.startAnimation(animation);
    }

    private void cleanupBackPressHandler() {
        if (mBackPressHandler != null && mBackPressCallbackObserver != null) {
            mBackPressHandler
                    .getHandleBackPressChangedSupplier()
                    .removeObserver(mBackPressCallbackObserver);
        }
        if (mBackPressCallback != null) {
            mBackPressCallback.remove();
        }
        mBackPressCallbackObserver = null;
        mBackPressCallback = null;
    }

    /** Sets a {@link BackPressHandler} to intercept back presses when the dialog/menu is open. */
    public void setBackPressHandler(@Nullable BackPressHandler backPressHandler) {
        cleanupBackPressHandler();
        mBackPressHandler = backPressHandler;
        if (backPressHandler != null) {
            mBackPressCallback =
                    new OnBackPressedCallback(false) {
                        @Override
                        public void handleOnBackPressed() {
                            if (mBackPressHandler != null) {
                                mBackPressHandler.handleBackPress();
                            }
                        }
                    };
            mBackPressCallbackObserver = mBackPressCallback::setEnabled;
            backPressHandler
                    .getHandleBackPressChangedSupplier()
                    .addSyncObserverAndPostIfNonNull(mBackPressCallbackObserver);
            getOnBackPressedDispatcher().addCallback(mBackPressCallback);
        }
    }

    @Override
    public void show() {
        if (sForceEmptyForTesting) return;
        super.show();
    }

    @Override
    protected void onStop() {
        super.onStop();
        cleanupBackPressHandler();
        clearDetachListener();
    }

    @Override
    public void onActivityStateChange(Activity activity, @ActivityState int newState) {
        super.onActivityStateChange(activity, newState);
        mIsActivityStopped = newState == ActivityState.STOPPED;
        if (mIsActivityStopped && mDetachListener != null) {
            dismiss();
        }
    }

    private void clearDetachListener() {
        if (mDetachListener != null) {
            mContentView.removeOnAttachStateChangeListener(mDetachListener);
            mDetachListener = null;
        }
    }

    @Override
    public void dismiss() {
        cleanupBackPressHandler();
        if (sForceEmptyForTesting) {
            mDismissedForTesting = true;
            return;
        }

        if (mIsPopup) {
            if (mPopupWindow != null) {
                mPopupWindow.dismiss();
                mPopupWindow = null;
            }
            if (mOnLayoutChangeListener != null) {
                mLayout.removeOnLayoutChangeListener(mOnLayoutChangeListener);
                mOnLayoutChangeListener = null;
            }
            if (mDragEventDispatchHelper != null) {
                mDragEventDispatchHelper.stop();
                mDragEventDispatchHelper = null;
            }
            super.dismiss();

            return;
        }

        if (mOnLayoutChangeListener != null) {
            mContentView.removeOnLayoutChangeListener(mOnLayoutChangeListener);
            mOnLayoutChangeListener = null;
        }
        if (!mContentView.isShown()
                || mContentView.getWindowVisibility() != View.VISIBLE
                || mActivity.isFinishing()
                || mActivity.isDestroyed()
                || mIsActivityStopped) {
            clearDetachListener();
            mContentView.clearAnimation();
            super.dismiss();
            return;
        }
        if (mDetachListener != null) {
            return;
        }
        int[] contextMenuFinalLocationPx = new int[2];
        mContentView.getLocationOnScreen(contextMenuFinalLocationPx);
        // Recalculate mContextMenuDestinationY because the context menu's final location may not be
        // the same as its first location if it changed in height.
        float contextMenuDestinationYPx =
                mContextMenuSourceYPx
                        + (mContextMenuFirstLocationYPx - contextMenuFinalLocationPx[1]);

        mDetachListener =
                new OnAttachStateChangeListener() {
                    @Override
                    public void onViewAttachedToWindow(View v) {}

                    @Override
                    public void onViewDetachedFromWindow(View v) {
                        clearDetachListener();
                        ContextMenuDialog.super.dismiss();
                    }
                };
        mContentView.addOnAttachStateChangeListener(mDetachListener);

        Animation exitAnimation =
                getScaleAnimation(false, mContextMenuSourceXPx, contextMenuDestinationYPx);
        exitAnimation.setAnimationListener(
                new EmptyAnimationListener() {
                    @Override
                    public void onAnimationEnd(Animation animation) {
                        clearDetachListener();
                        ContextMenuDialog.super.dismiss();
                    }
                });
        mContentView.startAnimation(exitAnimation);
    }

    public boolean getShouldRemoveScrimForTesting() {
        return mShouldRemoveScrim;
    }

    public @Nullable View getTouchEventDelegateViewForTesting() {
        return mTouchEventDelegateView;
    }

    public Rect getRectForTesting() {
        return mRect;
    }

    public boolean isDismissedForTesting() {
        return mDismissedForTesting;
    }

    public static void setForceEmptyForTesting(boolean forceEmpty) {
        sForceEmptyForTesting = forceEmpty;
        ResettersForTesting.register(() -> sForceEmptyForTesting = false);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (event.getAction() == MotionEvent.ACTION_DOWN) {
            dismiss();
            return true;
        }
        if (isDialogNonModal() && mTouchEventDelegateView.isAttachedToWindow()) {
            return mTouchEventDelegateView.dispatchTouchEvent(event);
        }
        return false;
    }

    /**
     * @param isEnterAnimation Whether the animation to be returned is for showing the context menu
     *                         as opposed to hiding it.
     * @param pivotX The X coordinate of the point about which the object is being scaled, specified
     *               as an absolute number where 0 is the left edge.
     * @param pivotY The Y coordinate of the point about which the object is being scaled, specified
     *               as an absolute number where 0 is the top edge.
     * @return Returns the scale animation for the context menu.
     */
    private Animation getScaleAnimation(boolean isEnterAnimation, float pivotX, float pivotY) {
        float fromX = isEnterAnimation ? 0f : 1f;
        float toX = isEnterAnimation ? 1f : 0f;
        float fromY = fromX;
        float toY = toX;

        ScaleAnimation animation =
                new ScaleAnimation(
                        fromX,
                        toX,
                        fromY,
                        toY,
                        Animation.ABSOLUTE,
                        pivotX,
                        Animation.ABSOLUTE,
                        pivotY);

        long duration = isEnterAnimation ? ENTER_ANIMATION_DURATION_MS : EXIT_ANIMATION_DURATION_MS;
        animation.setDuration((long) (duration * AccessibilityState.getAnimatorDurationScale()));
        animation.setInterpolator(Interpolators.LINEAR_OUT_SLOW_IN_INTERPOLATOR);
        return animation;
    }

    @EnsuresNonNullIf("mTouchEventDelegateView")
    private boolean isDialogNonModal() {
        return mIsPopup && mShouldRemoveScrim && mTouchEventDelegateView != null;
    }

    @Nullable
    OnDragListener getOnDragListenerForTesting() {
        return mDragEventDispatchHelper;
    }

    /**
     * Set the focus state for this dialog's content view.
     *
     * @param hasFocus Whether this dialog's content should have focus.
     */
    public void setWindowFocusForFlyoutMenus(boolean hasFocus) {
        HierarchicalMenuController.setWindowFocusForFlyoutMenus((ViewGroup) mContentView, hasFocus);
    }
}
