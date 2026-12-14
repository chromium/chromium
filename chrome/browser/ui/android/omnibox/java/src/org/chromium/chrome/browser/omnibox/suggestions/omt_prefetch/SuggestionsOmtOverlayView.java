// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.view.AttachedSurfaceControl;
import android.view.Gravity;
import android.view.SurfaceControl;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.window.InputTransferToken;

import androidx.annotation.Px;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;
import androidx.recyclerview.widget.RecyclerView;

import org.jni_zero.JniUniquePtr;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtInputAnchor.NativeOmtInputReceiverState;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtInputAnchor.NativeSurfaceControl;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.DeviceInput;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Transparent SurfaceView overlay attached above the {@link OmniboxSuggestionsDropdown} to
 * intercept touches off-main-thread. Only instantiated and used when the OMT prefetch feature is
 * enabled on Android 16+ (Baklava).
 */
@NullMarked
public class SuggestionsOmtOverlayView extends SurfaceView implements SurfaceHolder.Callback {
    private final HandlerThread mInputThread;
    private final Handler mInputHandler;
    private final Handler mMainHandler = new Handler(Looper.getMainLooper());

    /** The companion {@link OmniboxSuggestionsDropdown} whose state dictates overlay visibility. */
    private final OmniboxSuggestionsDropdown mDropdown;

    /**
     * Tracks whether a touch gesture transfer from this overlay to the main window is currently in
     * progress.
     *
     * <p>Threading and Concurrency:
     *
     * <ul>
     *   <li>Written to {@code true} on the background input thread via {@link
     *       #onTouchTransferred()} when {@code WindowManager#transferTouchGesture} succeeds in
     *       native code.
     *   <li>Read on the UI thread in {@link
     *       OmniboxSuggestionsDropdown#dispatchWindowFocusChanged(boolean)} to suppress transient
     *       focus loss on dropdown items while the transfer completes.
     *   <li>Reset to {@code false} on the UI thread when the gesture ends or the surface/parent is
     *       detached.
     * </ul>
     */
    private final AtomicBoolean mTouchTransferActive = new AtomicBoolean(false);

    /**
     * Lifecycle generation counter for this overlay {@link SurfaceView}'s backing {@link
     * SurfaceHolder}.
     *
     * <p>Threading and Concurrency:
     *
     * <ul>
     *   <li>Incremented on the UI thread in {@link #registerSurfaceInputReceiver(SurfaceControl,
     *       InputTransferToken)} (during {@link #surfaceCreated(SurfaceHolder)}) and {@link
     *       #surfaceDestroyed(SurfaceHolder)}.
     *   <li>Read on the background {@link #mInputHandler} thread prior to invoking native {@code
     *       registerInputReceiver()} to skip stale creation tasks when teardown has already been
     *       queued.
     *   <li>Atomic increments paired with {@link #mInputHandler}'s FIFO execution order suffice
     *       without locks: if {@link #surfaceDestroyed(SurfaceHolder)} runs after the background
     *       task reads a matching generation, its teardown runnable is already ordered after the
     *       creation runnable on {@link #mInputHandler}, while the UI-thread-acquired {@code
     *       ScopedSurfaceControl} keeps the native {@code ASurfaceControl} valid across the call.
     * </ul>
     */
    private final AtomicInteger mSurfaceGeneration = new AtomicInteger(0);

    private final View.OnLayoutChangeListener mLayoutChangeListener =
            (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) ->
                    updateOverlayVisualState();

    private final RecyclerView.OnScrollListener mScrollListener =
            new RecyclerView.OnScrollListener() {
                @Override
                public void onScrollStateChanged(RecyclerView recyclerView, int newState) {
                    updateOverlayVisualState();
                }
            };

    /**
     * Owned handle to the allocated {@code OmtInputReceiverState} struct holding the native {@code
     * AInputReceiver}, input transfer tokens, and touch transfer callback.
     *
     * <p>Initialized in {@link #surfaceCreated(SurfaceHolder)} via {@link
     * SuggestionsOmtInputAnchor.Natives#registerInputReceiver} and destroyed in {@link
     * #surfaceDestroyed(SurfaceHolder)} via {@link JniUniquePtr#destroy()}.
     *
     * <p>Threading and Concurrency: Written and cleared exclusively on the background input thread
     * ({@link #mInputHandler}) to serialize native receiver setup and teardown.
     */
    private @Nullable JniUniquePtr<NativeOmtInputReceiverState> mNativeReceiverState;

    /**
     * Reusable scratch buffer for {@link View#getLocationInWindow(int[])} to avoid allocating per
     * layout pass.
     */
    private final int[] mLocationInWindow = new int[2];

    /**
     * Whether a hover interaction has been detected during the current dropdown visibility session.
     *
     * <p>Latched to {@code true} on the UI thread when {@link #onHoverDetected()} fires and reset
     * to {@code false} when the companion dropdown is hidden or this overlay is detached.
     */
    private boolean mHoverDetected;

    /**
     * Constructs a new overlay view and starts its dedicated background input looper thread.
     *
     * @param context The Context the view is running in.
     * @param dropdown The companion {@link OmniboxSuggestionsDropdown}.
     */
    public SuggestionsOmtOverlayView(Context context, OmniboxSuggestionsDropdown dropdown) {
        super(context);
        mDropdown = dropdown;
        mInputThread = new HandlerThread("OmniboxOmtInputThread");
        mInputThread.start();
        mInputHandler = new Handler(mInputThread.getLooper());
        // By default, a SurfaceView's SurfaceControl is placed behind its host window's surface.
        // Because SurfaceFlinger routes input based on surface Z-order, placing this surface on top
        // is required so initial ACTION_DOWN touches within the dropdown bounds hit the background
        // AInputReceiver before being transferred back to the main window. This is safe visually
        // and behaviorally because the surface uses PixelFormat.TRANSLUCENT (drawing nothing), is
        // inset horizontally past system back-gesture zones and the suggestion end action-button
        // strip, is hidden whenever the dropdown is hidden or scrolling or a precision pointer is
        // connected, and immediately transfers any intercepted touch gesture to the main window
        // token on ACTION_DOWN.
        setZOrderOnTop(true);
        getHolder().setFormat(PixelFormat.TRANSLUCENT);
        getHolder().addCallback(this);
    }

    /**
     * Attaches the overlay view as a child to {@code parent}, initially hidden, and synchronizes
     * its visibility state with the companion dropdown.
     *
     * @param parent The parent {@link FrameLayout} (typically the container layout) to attach into.
     */
    @SuppressLint("RtlHardcoded")
    public void attachToParent(FrameLayout parent) {
        setVisibility(View.GONE);
        // Pin to physical TOP|LEFT rather than FrameLayout's default TOP|START (which resolves to
        // RIGHT in RTL) so getLeft() remains 0 when targetWidth < parentWidth and
        // setTranslationX(mDropdown.getLeft() + leftInset) positions the overlay in physical
        // window coordinates.
        parent.addView(
                this,
                new FrameLayout.LayoutParams(
                        mDropdown.getWidth(), mDropdown.getHeight(), Gravity.TOP | Gravity.LEFT));
        mDropdown.addOnLayoutChangeListener(mLayoutChangeListener);
        mDropdown.addOnScrollListener(mScrollListener);
        updateOverlayVisualState();
    }

    /** Detaches the overlay view from its parent and resets active touch transfer state. */
    private void detachFromParent() {
        mDropdown.removeOnLayoutChangeListener(mLayoutChangeListener);
        mDropdown.removeOnScrollListener(mScrollListener);
        resetTouchTransfer();
        mHoverDetected = false;
        ViewGroup parent = (ViewGroup) getParent();
        if (parent != null) {
            parent.removeView(this);
        }
    }

    /** Cleans up resources associated with the overlay view. */
    public void destroy() {
        detachFromParent();
        mInputThread.quitSafely();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        updateOverlayVisibility(matchSuggestionsDropdownPlacement(insets));
        return super.onApplyWindowInsets(insets);
    }

    /**
     * Updates the overlay surface visibility and bounds based on live dropdown dimensions, scroll
     * state, connected pointing devices, accessibility state, hover state, and layout bounds.
     *
     * <p>Must be called on the UI thread.
     */
    public void updateOverlayVisualState() {
        updateOverlayVisibility(matchSuggestionsDropdownPlacement(getRootWindowInsets()));
    }

    private void updateOverlayVisibility(boolean hasBounds) {
        boolean isDropdownShown = mDropdown.isShown();
        if (!isDropdownShown) {
            mHoverDetected = false;
        }

        // Require the host window to hold focus so focusable popups or dialogs displayed over part
        // of the dropdown are not blocked from receiving outside-touch dismissal events by the
        // overlay's Z-order-on-top surface. However, when ACTION_DOWN hits the overlay surface,
        // InputDispatcher shifts input focus to the overlay's surface token and dispatches
        // MSG_WINDOW_FOCUS_CHANGED(false) to ViewRootImpl, setting mAttachInfo.mHasWindowFocus to
        // false until transferTouchGesture returns focus to the main window. Treating an active
        // touch transfer as focused prevents layout callbacks during that transient window-focus
        // loss from hiding the SurfaceView and destroying its SurfaceControl/AInputReceiver
        // mid-gesture.
        boolean isVisible =
                isDropdownShown
                        && mDropdown.getWindowVisibility() == View.VISIBLE
                        && (mDropdown.hasWindowFocus() || isTouchTransferActive());
        boolean isIdle = mDropdown.getScrollState() == RecyclerView.SCROLL_STATE_IDLE;
        // Enable overlay only when the dropdown is visible, stationary (IDLE),
        // no precision pointing devices, touch exploration, or hover interactions are active,
        // and the inset overlay bounds are positive and non-empty.
        boolean shouldBeVisible =
                isVisible
                        && isIdle
                        && !DeviceInput.supportsPrecisionPointer()
                        && !AccessibilityState.isTouchExplorationEnabled()
                        && !mHoverDetected
                        && hasBounds;
        setVisibility(shouldBeVisible ? View.VISIBLE : View.GONE);
    }

    /**
     * Synchronizes this overlay's position and size to {@link #mDropdown}, inset horizontally past
     * system back-gesture edge zones and the end-side suggestion action-button strip.
     *
     * @param windowInsets Active window insets in root-window coordinates, or {@code null} if
     *     unavailable.
     * @return Whether the resulting overlay bounds have positive width and height.
     */
    private boolean matchSuggestionsDropdownPlacement(@Nullable WindowInsets windowInsets) {
        int dropdownWidth = mDropdown.getWidth();
        int leftInset = 0;
        int rightInset = 0;

        // Inset past systemGestures() in window coordinates so edge back swipes never hit this
        // focusable AInputReceiver surface and trigger window-focus loss.

        // windowInsets can be null when getRootWindowInsets() is queried before this view is
        // attached to a window, before ViewRootImpl's initial insets pass populates root insets,
        // or in Robolectric tests without root insets configured.
        if (windowInsets != null) {
            Insets gestureInsets =
                    WindowInsetsCompat.toWindowInsetsCompat(windowInsets, this)
                            .getInsets(WindowInsetsCompat.Type.systemGestures());
            mDropdown.getLocationInWindow(mLocationInWindow);
            int dropdownWindowLeft = mLocationInWindow[0];
            int dropdownWindowRight = dropdownWindowLeft + dropdownWidth;
            int rootViewWidth = mDropdown.getRootView().getWidth();

            leftInset = Math.max(0, gestureInsets.left - dropdownWindowLeft);
            rightInset = Math.max(0, dropdownWindowRight - (rootViewWidth - gestureInsets.right));
        }

        // Exclude the end-side action-button strip (refine/remove/action buttons) to match
        // on-main-thread prefetch (where ActionButtonView consumes ACTION_DOWN before
        // BaseSuggestionView's touch listener runs) and avoid focus churn on refine taps.
        int endActionButtonInset = getEndActionButtonInsetPx();
        if (mDropdown.getLayoutDirection() == LAYOUT_DIRECTION_RTL) {
            leftInset = Math.max(leftInset, endActionButtonInset);
        } else {
            rightInset = Math.max(rightInset, endActionButtonInset);
        }

        int targetWidth = Math.max(0, dropdownWidth - leftInset - rightInset);
        int targetHeight = mDropdown.getHeight();
        setTranslationX(mDropdown.getLeft() + leftInset);
        setTranslationY(mDropdown.getTop());
        updateLayoutParamsIfNeeded(targetWidth, targetHeight);
        return targetWidth > 0 && targetHeight > 0;
    }

    private void updateLayoutParamsIfNeeded(int targetWidth, int targetHeight) {
        ViewGroup.LayoutParams layoutParams = getLayoutParams();
        if (layoutParams == null
                || (layoutParams.width == targetWidth && layoutParams.height == targetHeight)) {
            return;
        }
        layoutParams.width = targetWidth;
        layoutParams.height = targetHeight;
        // OnLayoutChangeListener fires synchronously inside mDropdown.layout() while the parent
        // ViewGroup is iterating through its children in onLayout(). Because this overlay was
        // added after mDropdown, it has already been measured with its old LayoutParams in the
        // current traversal and is about to have its own layout() called next in the parent's
        // loop. Calling setLayoutParams() synchronously during layout sets PFLAG_FORCE_LAYOUT /
        // PFLAG_LAYOUT_REQUIRED, which the subsequent layout() call immediately clears using the
        // stale measured dimensions, causing ViewRootImpl to drop the layout request. Posting
        // defers requestLayout() until after performLayout() finishes.
        if (isInLayout()) {
            mMainHandler.post(() -> setLayoutParams(layoutParams));
        } else {
            setLayoutParams(layoutParams);
        }
    }

    /**
     * Returns the horizontal span occupied by a single end-aligned suggestion action button and the
     * suggestion card's outer end margin.
     *
     * <p>{@code SuggestionLayout#applySideSpacing} applies {@code
     * omnibox_suggestion_side_spacing_smallest} (8dp) as each row's outer horizontal margin inside
     * the dropdown (or 4dp popover shift padding when outer margins are disabled), and {@code
     * SuggestionLayout} places each {@code ACTION_BUTTON} flush against the row's end edge (zero
     * extra end padding when an action button is present) with width {@code
     * omnibox_suggestion_action_button_width} (48dp). Summing both matches the dropdown-edge offset
     * covering a standard single action button (e.g., refine or remove); rows with multiple action
     * buttons (e.g., current-URL edit/share/copy) extend further inward.
     */
    @VisibleForTesting
    @Px
    int getEndActionButtonInsetPx() {
        return getResources().getDimensionPixelSize(R.dimen.omnibox_suggestion_action_button_width)
                + getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_suggestion_side_spacing_smallest);
    }

    void onTouchTransferred() {
        mTouchTransferActive.set(true);
    }

    void onHoverDetected() {
        mMainHandler.post(
                () -> {
                    if (!mDropdown.isShown() || mHoverDetected) {
                        return;
                    }
                    mHoverDetected = true;
                    updateOverlayVisualState();
                });
    }

    /** Returns whether a touch gesture transfer to the main window is currently in progress. */
    public boolean isTouchTransferActive() {
        return mTouchTransferActive.get();
    }

    void resetTouchTransfer() {
        mTouchTransferActive.set(false);
    }

    /**
     * Notifies the overlay that the active touch gesture on the dropdown ended so transient focus
     * loss suppression can be cleared once queued window-focus messages are processed.
     */
    public void onGestureEnded() {
        // WindowManager dispatches MSG_WINDOW_FOCUS_CHANGED asynchronously via the main
        // Looper queue. For fast taps or flings, ACTION_UP completes before the queued focus
        // messages are processed. Posting the reset places it at the tail of the FIFO queue
        // so in-flight focus transitions from the transfer are processed before clearing state.
        mMainHandler.post(
                () -> {
                    mTouchTransferActive.set(false);
                    updateOverlayVisualState();
                });
    }

    @Override
    @RequiresApi(Build.VERSION_CODES.BAKLAVA)
    public void surfaceCreated(SurfaceHolder holder) {
        AttachedSurfaceControl control = getRootSurfaceControl();
        if (control == null) {
            return;
        }
        InputTransferToken mainWindowToken = control.getInputTransferToken();
        if (mainWindowToken == null) {
            return;
        }
        registerSurfaceInputReceiver(getSurfaceControl(), mainWindowToken);
    }

    /**
     * Acquires a native {@code ASurfaceControl} reference synchronously on the UI thread while
     * {@code surfaceControl} is valid, then posts {@code AInputReceiver} registration to {@link
     * #mInputHandler}.
     *
     * <p>{@link SurfaceView#getSurfaceControl()} returns {@code SurfaceView.mSurfaceControl}
     * directly; hiding or detaching the view synchronously invokes {@link SurfaceControl#release()}
     * on the UI thread, zeroing {@code mNativeObject} in place. Because {@link SurfaceView} creates
     * and releases {@code mSurfaceControl} exclusively on the UI thread, checking {@link
     * SurfaceControl#isValid()} and calling {@code acquireSurfaceControl} synchronously on the UI
     * thread guarantees {@code mNativeObject} cannot become {@code 0} before {@code
     * ASurfaceControl_fromJava} increments the native strong reference.
     *
     * <p>Separated from {@link #surfaceCreated(SurfaceHolder)} so unit tests can exercise the
     * cross-thread {@code ScopedSurfaceControl} handoff without a live SurfaceFlinger window
     * ({@link #getRootSurfaceControl()}).
     *
     * <p>Required calling context:
     *
     * <ul>
     *   <li>Must be called on the UI thread while {@link #mInputThread} is running (prior to {@link
     *       #destroy()}).
     *   <li>Must strictly alternate with {@link #surfaceDestroyed(SurfaceHolder)} (enforced by
     *       {@link SurfaceView} for attached surfaces).
     * </ul>
     *
     * @param surfaceControl Java {@link SurfaceControl} backing this overlay, or {@code null} if
     *     unavailable.
     * @param mainWindowToken Main window {@link InputTransferToken} to pair with the receiver.
     */
    void registerSurfaceInputReceiver(
            @Nullable SurfaceControl surfaceControl, InputTransferToken mainWindowToken) {
        if (surfaceControl == null || !surfaceControl.isValid()) {
            return;
        }
        JniUniquePtr<NativeSurfaceControl> scopedSurfaceControl =
                SuggestionsOmtInputAnchorJni.get().acquireSurfaceControl(surfaceControl);
        if (scopedSurfaceControl == null) {
            return;
        }
        final int generation = mSurfaceGeneration.incrementAndGet();
        boolean posted =
                mInputHandler.post(
                        () -> {
                            try {
                                if (mSurfaceGeneration.get() != generation) {
                                    return;
                                }
                                mNativeReceiverState =
                                        SuggestionsOmtInputAnchorJni.get()
                                                .registerInputReceiver(
                                                        scopedSurfaceControl,
                                                        mainWindowToken,
                                                        this::onTouchTransferred,
                                                        this::onHoverDetected);
                            } finally {
                                // AInputReceiver only uses ASurfaceControl* synchronously during
                                // channel creation, so release the temporary native strong
                                // reference immediately on both normal completion and
                                // stale-generation skips.
                                scopedSurfaceControl.destroy();
                            }
                        });
        if (!posted) {
            scopedSurfaceControl.destroy();
        }
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        mTouchTransferActive.set(false);
        mSurfaceGeneration.incrementAndGet();
        mInputHandler.post(
                () -> {
                    if (mNativeReceiverState != null) {
                        mNativeReceiverState.destroy();
                        mNativeReceiverState = null;
                    }
                });
    }

    public HandlerThread getInputThreadForTesting() {
        return mInputThread;
    }

    Handler getInputHandlerForTesting() {
        return mInputHandler;
    }
}
