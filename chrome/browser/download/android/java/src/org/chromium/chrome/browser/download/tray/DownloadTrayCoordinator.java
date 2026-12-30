// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.tray;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.view.ContextThemeWrapper;
import android.view.InputDevice;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;

import androidx.annotation.LayoutRes;
import androidx.annotation.VisibleForTesting;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.DownloadStateModel;
import org.chromium.chrome.browser.download.R;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.Action;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.CompletionPopupCloseReason;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * Entry point for the download toolbar button tray. Shows a popup listing completed downloads,
 * anchored to the toolbar button, mirroring the desktop download bubble.
 */
@NullMarked
public class DownloadTrayCoordinator implements DownloadTrayMediator.PopupController, Destroyable {
    /**
     * How long the completion popup stays before closing by itself. Mirrors desktop's {@code
     * kAutoClosePartialViewDelay}.
     */
    @VisibleForTesting static final long AUTO_DISMISS_MS = TimeUnit.SECONDS.toMillis(5);

    private final Context mContext;
    private final DownloadTrayMediator mMediator;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mAutoDismissRunnable = this::onAutoDismiss;
    private final Runnable mShowActionsForTouchRunnable = () -> setShowActionsForTouch(true);
    private final ViewTreeObserver.OnWindowFocusChangeListener mWindowFocusChangeListener =
            this::onPopupWindowFocusChanged;
    private final View.OnAttachStateChangeListener mWindowFocusAttachListener =
            new View.OnAttachStateChangeListener() {
                @Override
                public void onViewAttachedToWindow(View v) {
                    v.getViewTreeObserver()
                            .addOnWindowFocusChangeListener(mWindowFocusChangeListener);
                }

                @Override
                public void onViewDetachedFromWindow(View v) {
                    v.getViewTreeObserver()
                            .removeOnWindowFocusChangeListener(mWindowFocusChangeListener);
                }
            };

    private @Nullable AnchoredPopupWindow mPopup;
    private @Nullable SimpleRecyclerViewAdapter mAdapter;
    private @Nullable RecyclerView mList;
    private @Nullable View mWindowFocusObservedView;
    private boolean mShowActionsForTouch;

    /**
     * @param context The context used to inflate the tray.
     * @param model The model to observe for download state changes.
     * @param anchorSupplier Supplies the view to anchor popups to, or null if unavailable.
     * @param isWindowFocused Whether this is the window the user last focused; only that window
     *     shows popups.
     * @param isIncognitoSelected Whether this window is showing incognito tabs.
     * @param delegate Performs actions that need dependencies outside the download module.
     */
    public DownloadTrayCoordinator(
            Context context,
            DownloadStateModel model,
            Supplier<@Nullable View> anchorSupplier,
            BooleanSupplier isWindowFocused,
            BooleanSupplier isIncognitoSelected,
            DownloadTrayDelegate delegate) {
        mContext = context;
        mMediator =
                new DownloadTrayMediator(
                        context,
                        model,
                        anchorSupplier,
                        isWindowFocused,
                        isIncognitoSelected,
                        delegate,
                        /* popupController= */ this);
    }

    @Override
    public void destroy() {
        // The mediator also dismisses any popup it showed.
        mMediator.destroy();
    }

    /** Opens or closes the full tray; see {@link DownloadTrayMediator#toggleFullTray(boolean)}. */
    public void toggleFullTray(boolean openedByTouch) {
        mMediator.toggleFullTray(openedByTouch);
    }

    // DownloadTrayMediator.PopupController implementation:

    @Override
    public boolean showCompletions(View anchor, ModelList rows, boolean isIncognito) {
        if (!showPopup(
                anchor,
                themedContext -> buildList(themedContext, R.layout.download_tray_popup, rows),
                /* focusable= */ false,
                /* openedByTouch= */ false,
                isIncognito)) {
            return false;
        }
        // Leave the popup up for screen reader users, who need time to find it, as desktop does.
        if (!AccessibilityState.isTouchExplorationEnabled()) {
            // Cover the popup decor root (e.g. background padding and non-row space) in addition
            // to the row listener in buildRow().
            View popupContent = assumeNonNull(mPopup).getContentView();
            if (popupContent != null) {
                View.OnHoverListener hoverListener = this::onPopupHover;
                popupContent.getRootView().setOnHoverListener(hoverListener);
                // AnchoredPopupWindow recreates PopupDecorView on an above/below flip while
                // reusing popupContent; re-apply the listener when it re-attaches.
                popupContent.addOnAttachStateChangeListener(
                        new View.OnAttachStateChangeListener() {
                            @Override
                            public void onViewAttachedToWindow(View v) {
                                v.getRootView().setOnHoverListener(hoverListener);
                            }

                            @Override
                            public void onViewDetachedFromWindow(View v) {}
                        });
            }
            mHandler.postDelayed(mAutoDismissRunnable, AUTO_DISMISS_MS);
        }
        return true;
    }

    @Override
    public boolean showFullTray(
            View anchor, ModelList rows, boolean openedByTouch, boolean isIncognito) {
        return showPopup(
                anchor,
                themedContext -> buildFullTray(themedContext, rows),
                /* focusable= */ true,
                openedByTouch,
                isIncognito);
    }

    /**
     * Shows a popup with {@code content} anchored to {@code anchor}, replacing any shown popup.
     *
     * @param focusable Whether the popup takes focus, for keyboard access and Escape to close it.
     *     Only for popups the user opened, so one opening on its own leaves keystrokes to the page.
     * @param openedByTouch Whether the popup was opened via touchscreen.
     * @param isIncognito Whether the window is showing incognito tabs.
     */
    @SuppressLint("ClickableViewAccessibility")
    private boolean showPopup(
            View anchor,
            AnchoredPopupWindow.ViewBuilder content,
            boolean focusable,
            boolean openedByTouch,
            boolean isIncognito) {
        dismiss();
        mShowActionsForTouch = openedByTouch;
        // AnchoredPopupWindow dismisses on anchor hide without exposing the reason; intercept here
        // to label completion-popup metrics.
        ViewRectProvider anchorRectProvider =
                new ViewRectProvider(anchor) {
                    @Override
                    protected void notifyRectHidden() {
                        mMediator.recordCompletionPopupClosed(
                                CompletionPopupCloseReason.ANCHOR_HIDDEN);
                        super.notifyRectHidden();
                    }
                };
        // The activity theme doesn't follow the selected tab model, so apply the incognito overlay
        // while incognito is selected.
        Context popupContext =
                isIncognito
                        ? new ContextThemeWrapper(
                                mContext, R.style.ThemeOverlay_BrowserUI_TabbedMode_Incognito)
                        : mContext;
        mPopup =
                new AnchoredPopupWindow.Builder(
                                popupContext,
                                anchor.getRootView(),
                                assumeNonNull(popupContext.getDrawable(R.drawable.menu_bg_tinted)),
                                content,
                                anchorRectProvider)
                        .setDesiredContentWidth(
                                mContext.getResources()
                                        .getDimensionPixelSize(R.dimen.download_tray_popup_width))
                        .setPreferredVerticalOrientation(
                                AnchoredPopupWindow.VerticalOrientation.BELOW)
                        // Open toward whichever side has more room and overlap the anchor so the
                        // tray's edge aligns with the toolbar button's (end edge in LTR/RTL),
                        // matching desktop's download bubble.
                        .setPreferredHorizontalOrientation(
                                AnchoredPopupWindow.HorizontalOrientation.MAX_AVAILABLE_SPACE)
                        .setHorizontalOverlapAnchor(true)
                        .setFocusable(focusable)
                        // As desktop's download bubble, taps outside close it and still reach what
                        // they're on; taps inside are the content's.
                        .setOutsideTouchable(true)
                        // A tap on the toolbar button is left to the button, which toggles the
                        // tray, so the popup doesn't close here only for that tap to reopen it.
                        // It clicks nothing itself, so ClickableViewAccessibility is suppressed.
                        .setTouchInterceptor(
                                (v, event) -> {
                                    if (event.getActionMasked() == MotionEvent.ACTION_DOWN
                                            && event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)
                                            && !mShowActionsForTouch) {
                                        // Post so any row receiving this tap finishes dispatch
                                        // first (avoiding accidental clicks on previously hidden
                                        // buttons), while taps on the header, footer, or list
                                        // reveal row actions for touch.
                                        mHandler.removeCallbacks(mShowActionsForTouchRunnable);
                                        mHandler.post(mShowActionsForTouchRunnable);
                                    }
                                    if (event.getAction() != MotionEvent.ACTION_OUTSIDE) {
                                        // Any touch interaction inside the popup cancels the
                                        // auto-dismiss timer, as desktop's
                                        // DownloadBubblePartialView::OnInteracted() does for mouse
                                        // entry and focus.
                                        mHandler.removeCallbacks(mAutoDismissRunnable);
                                        return false;
                                    }
                                    if (isOnView(anchor, event.getRawX(), event.getRawY())) {
                                        return true;
                                    }
                                    mMediator.recordCompletionPopupClosed(
                                            CompletionPopupCloseReason.DISMISSED_OUTSIDE);
                                    return false;
                                })
                        .setDismissOnScreenSizeChange(true)
                        .addOnDismissListener(
                                () -> {
                                    anchor.setSelected(false);
                                    onPopupDismissed();
                                })
                        .build();
        mPopup.show();
        if (!mPopup.isShowing()) {
            // AnchoredPopupWindow skips popups too small to interact with (e.g. a very short
            // window), but show() has already started observing the window and the anchor, and its
            // dismiss listener never runs. Stop the observers it lets us reach and reset state.
            mPopup.dismiss();
            anchorRectProvider.stopObserving();
            onPopupDismissed();
            return false;
        }
        // As desktop highlights its download button while the bubble it opened shows.
        anchor.setSelected(focusable);
        if (focusable) {
            observeWindowFocus(mPopup.getContentView());
        }
        return true;
    }

    @Override
    public void dismiss() {
        if (mPopup != null) mPopup.dismiss();
    }

    private void onAutoDismiss() {
        mMediator.recordCompletionPopupClosed(CompletionPopupCloseReason.AUTO_DISMISSED);
        dismiss();
    }

    /**
     * Dismisses the popup when focus leaves its window (e.g. Alt+Tab to another app, notification
     * shade, or a dialog), matching desktop's download bubble ({@code close_on_deactivate}) so
     * reopening refreshes externally removed downloads. Any future focus-taking UI launched from a
     * tray row (e.g. a dialog or context menu) will also close the tray.
     */
    private void observeWindowFocus(@Nullable View popupContent) {
        if (popupContent == null) {
            return;
        }
        mWindowFocusObservedView = popupContent;
        // Register/unregister on the live window ViewTreeObserver across attach/detach (including
        // if AnchoredPopupWindow re-attaches popupContent on an above/below flip).
        if (popupContent.isAttachedToWindow()) {
            popupContent
                    .getViewTreeObserver()
                    .addOnWindowFocusChangeListener(mWindowFocusChangeListener);
        }
        popupContent.addOnAttachStateChangeListener(mWindowFocusAttachListener);
    }

    private void onPopupWindowFocusChanged(boolean hasFocus) {
        if (!hasFocus) {
            dismiss();
        }
    }

    private boolean onPopupHover(View v, MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_HOVER_ENTER) {
            mHandler.removeCallbacks(mAutoDismissRunnable);
        }
        return false;
    }

    /** Inflates {@code layout}, which contains the tray's list, and binds {@code rows} to it. */
    private View buildList(Context themedContext, @LayoutRes int layout, ModelList rows) {
        View content = LayoutInflater.from(themedContext).inflate(layout, /* root= */ null);
        RecyclerView list = content.findViewById(R.id.download_tray_list);
        mList = list;
        list.setLayoutManager(new LinearLayoutManager(themedContext));
        // The adapter keeps each row's view bound to its model while the popup shows.
        mAdapter = new SimpleRecyclerViewAdapter(rows);
        mAdapter.registerType(
                DownloadTrayItemProperties.ROW_TYPE,
                this::buildRow,
                DownloadTrayItemViewBinder::bind);
        list.setAdapter(mAdapter);
        return content;
    }

    private View buildFullTray(Context themedContext, ModelList rows) {
        View content = buildList(themedContext, R.layout.download_tray_full_tray, rows);
        content.findViewById(R.id.download_tray_close)
                .setOnClickListener(
                        v -> {
                            DownloadTrayMetrics.recordAction(Action.CLOSE);
                            dismiss();
                        });
        content.findViewById(R.id.download_tray_full_history)
                .setOnClickListener(v -> mMediator.onFullHistoryClicked());
        return content;
    }

    private View buildRow(ViewGroup parent) {
        DownloadTrayItemView row =
                (DownloadTrayItemView)
                        LayoutInflater.from(parent.getContext())
                                .inflate(
                                        R.layout.download_tray_item_row,
                                        parent,
                                        /* attachToRoot= */ false);
        row.setShowActionsForTouchController(
                () -> mShowActionsForTouch, this::setShowActionsForTouch);
        // As on desktop (DownloadBubblePartialView::OnMouseEntered), once the mouse enters the
        // popup it stays until dismissed, so it doesn't close under a pointer about to click it.
        // Rows consume hover events, so the listener goes on each row and on the popup container.
        row.setOnHoverListener(this::onPopupHover);
        return row;
    }

    /**
     * Switches tray-wide touch-action visibility. Returning to pointer mode happens when a
     * non-touchscreen hover or press reaches a row (not on header/footer hover).
     */
    private void setShowActionsForTouch(boolean showActionsForTouch) {
        mHandler.removeCallbacks(mShowActionsForTouchRunnable);
        if (mShowActionsForTouch == showActionsForTouch) return;
        mShowActionsForTouch = showActionsForTouch;
        if (mList == null) return;
        // Only attached children are updated; off-screen recycled rows re-read the state in
        // onAttachedToWindow().
        for (int i = 0; i < mList.getChildCount(); i++) {
            if (mList.getChildAt(i) instanceof DownloadTrayItemView row) {
                row.onShowActionsForTouchChanged();
            }
        }
    }

    private void onPopupDismissed() {
        mHandler.removeCallbacks(mAutoDismissRunnable);
        mHandler.removeCallbacks(mShowActionsForTouchRunnable);
        if (mWindowFocusObservedView != null) {
            mWindowFocusObservedView.removeOnAttachStateChangeListener(mWindowFocusAttachListener);
            mWindowFocusObservedView
                    .getViewTreeObserver()
                    .removeOnWindowFocusChangeListener(mWindowFocusChangeListener);
            mWindowFocusObservedView = null;
        }
        mShowActionsForTouch = false;
        mList = null;
        if (mAdapter != null) {
            mAdapter.destroy();
            mAdapter = null;
        }
        mPopup = null;
        mMediator.onDismissed();
    }

    @Nullable AnchoredPopupWindow getPopupForTesting() {
        return mPopup;
    }

    /** Whether the screen position ({@code x}, {@code y}) is on {@code view}. */
    private static boolean isOnView(View view, float x, float y) {
        int[] location = new int[2];
        view.getLocationOnScreen(location);
        return x >= location[0]
                && x < location[0] + view.getWidth()
                && y >= location[1]
                && y < location[1] + view.getHeight();
    }
}
