// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.adaptive_ui;

import android.content.Context;
import android.graphics.Rect;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.Px;
import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.base.TimeUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiProperties.Delegate;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiProperties.SecondaryButtonBehavior;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.widget.FadingEdgeScrollView;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.ReadableFloatPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/**
 * Presents an {@link AdaptiveUiProperties} {@link PropertyModel} as a {@link BottomSheetContent}.
 *
 * <p>Inflates {@code R.layout.adaptive_ui_sheet} and binds visual properties through {@link
 * PropertyModelChangeProcessor} and {@link AdaptiveUiSheetViewBinder}. Action clicks and back
 * presses are evaluated at event time and hide the sheet.
 *
 * <p>Also drives the {@link BottomSheetController}: {@link #show()} requests the sheet, and the
 * owner hears when it is shown and when it is gone. A HIDDEN state change only records why the
 * sheet was hidden, because the sheet may be suppressed or put back in the queue and shown again.
 * The entry is dismissed once the {@link BottomSheetController} calls {@link #destroy()}.
 */
@NullMarked
final class AdaptiveUiSheetCoordinator
        implements AdaptiveUiControllerImpl.Presenter, BottomSheetContent {
    // Matches the bottom sheet's default half height ratio, which isn't public.
    private static final float DEFAULT_HALF_HEIGHT_RATIO = 0.75f;

    private final PropertyModel mModel;
    private final @AdaptiveUiScope int mScope;
    private final BottomSheetController mBottomSheetController;
    private final Runnable mOnShown;
    private final Callback<Integer> mOnDismissed;
    private final View mContentView;
    // The sheet's own scroll view around the description, custom view and footer. Null when the
    // custom view scrolls itself: the body is then laid out without it.
    private final @Nullable FadingEdgeScrollView mBodyScrollView;
    private final View mBody;
    private final View mButtonBar;
    private final Rect mBodyClipBounds = new Rect();
    private final int[] mScreenLocation = new int[2];
    private final ViewGroup mCustomViewContainer;
    private final PropertyModelChangeProcessor<PropertyModel, View, PropertyKey> mChangeProcessor;
    private final BottomSheetObserver mSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
                    if (newContent != AdaptiveUiSheetCoordinator.this) {
                        mTapProtectionStartTimestampMs = -1;
                        return;
                    }
                    // The controller swaps content only while hidden, so the clock normally
                    // starts on the settled state below. If this content ever becomes current in
                    // an already-open sheet, start now so the buttons can't stay blocked.
                    mTapProtectionStartTimestampMs =
                            isSettledOpenState(mBottomSheetController.getSheetState())
                                    ? TimeUtils.elapsedRealtimeMillis()
                                    : -1;
                    // Shown again after a HIDDEN that was not a dismissal (suppressed, or pushed
                    // back by higher-priority content): a hide requested before that did not
                    // happen, so accept input again.
                    mRequestedDismissReason = null;
                    notifyShown();
                    pinButtonBar(mBottomSheetController.getCurrentOffset());
                }

                @Override
                public void onSheetOffsetChanged(float heightFraction, float offsetPx) {
                    if (!isCurrent()) return;
                    pinButtonBar(Math.round(offsetPx));
                }

                @Override
                public void onSheetClosed(@StateChangeReason int reason) {
                    // Sent while this content is still current, before the HIDDEN state change.
                    // Recording the reason here too keeps it right when the BottomSheetController
                    // destroys the content before this observer sees HIDDEN (when
                    // BottomSheetDeferContentSwapOnHidden is off).
                    if (mBottomSheetController.getCurrentSheetContent()
                            == AdaptiveUiSheetCoordinator.this) {
                        onSheetHidden(reason);
                    }
                }

                @Override
                public void onSheetStateChanged(
                        @SheetState int newState, @StateChangeReason int reason) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != AdaptiveUiSheetCoordinator.this) {
                        return;
                    }
                    // With BottomSheetDeferContentSwapOnHidden on, the hidden content is still
                    // current while observers are notified, before the BottomSheetController
                    // decides whether to destroy it.
                    if (newState == SheetState.HIDDEN) {
                        onSheetHidden(reason);
                    } else if (isSettledOpenState(newState) && mTapProtectionStartTimestampMs < 0) {
                        // Buttons sit at the bottom and are only fully visible once settled.
                        mTapProtectionStartTimestampMs = TimeUtils.elapsedRealtimeMillis();
                    }
                }
            };
    private boolean mDestroyed;
    private boolean mShown;
    private @Nullable @DismissReason Integer mRequestedDismissReason;
    private @StateChangeReason int mLastHiddenReason = StateChangeReason.NONE;
    private long mTapProtectionStartTimestampMs = -1;

    /**
     * @param context The {@link Context} used to inflate the sheet layout.
     * @param model The feature's model, built with {@link AdaptiveUiProperties#ALL_KEYS}. Its
     *     sheet-only keys ({@link AdaptiveUiProperties#SHEET_INITIAL_STATE}, {@link
     *     AdaptiveUiProperties#SHEET_USER_INITIATED} and {@link
     *     AdaptiveUiProperties#SHEET_USER_CRITICAL}) are read here.
     * @param scope The {@link AdaptiveUiScope} governing whether the sheet survives tab switches
     *     and navigation ({@link AdaptiveUiScope#WINDOW}) or is cleared automatically ({@link
     *     AdaptiveUiScope#TRANSIENT}).
     * @param bottomSheetController The window's {@link BottomSheetController} that shows the sheet.
     * @param onShown Runs once, when the {@link BottomSheetController} takes this content (the
     *     sheet starts opening). Not run again if the sheet is suppressed or re-queued and later
     *     shown again.
     * @param onDismissed Receives the {@link DismissReason} exactly once, from {@link #destroy()},
     *     when the sheet is gone. Prefers any latched reason from {@link #requestDismiss} or {@link
     *     #hide}, otherwise translates the last {@link StateChangeReason} recorded by {@link
     *     #onSheetHidden} via {@link #fromStateChangeReason}.
     */
    AdaptiveUiSheetCoordinator(
            Context context,
            PropertyModel model,
            @AdaptiveUiScope int scope,
            BottomSheetController bottomSheetController,
            Runnable onShown,
            Callback<Integer> onDismissed) {
        mModel = model;
        mScope = scope;
        mBottomSheetController = bottomSheetController;
        mOnShown = onShown;
        mOnDismissed = onDismissed;
        // TODO(crbug.com/580967946): Confirm sheet layout and dimensions with UX.
        mContentView =
                LayoutInflater.from(context).inflate(R.layout.adaptive_ui_sheet, /* root= */ null);
        // Inflating without a root drops the layout params of the XML root, and the sheet would
        // then add this view as MATCH_PARENT. On phones a WRAP_CONTENT sheet lays its container
        // out at the full container height and only shows the content's wrapped height, so a
        // MATCH_PARENT view would push the button bar below the screen. A half sheet lays its
        // view out at the full container height and slides between half and full; pinButtonBar()
        // keeps the button bar on screen.
        mContentView.setLayoutParams(
                new ViewGroup.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        isHalfSheet()
                                ? ViewGroup.LayoutParams.MATCH_PARENT
                                : ViewGroup.LayoutParams.WRAP_CONTENT));
        ViewStub bodyStub = mContentView.findViewById(R.id.adaptive_ui_sheet_body_stub);
        bodyStub.setLayoutResource(
                model.get(AdaptiveUiProperties.CUSTOM_VIEW_SCROLLS_ITSELF)
                        ? R.layout.adaptive_ui_sheet_body_self_scrolling
                        : R.layout.adaptive_ui_sheet_body);
        mBody = bodyStub.inflate();
        mButtonBar = mContentView.findViewById(R.id.adaptive_ui_sheet_button_bar);
        // The sizes the pin depends on are only known after layout.
        mContentView.addOnLayoutChangeListener(
                (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                    if (isCurrent()) pinButtonBar(mBottomSheetController.getCurrentOffset());
                });
        mBodyScrollView = mContentView.findViewById(R.id.adaptive_ui_sheet_scroll_view);
        if (mBodyScrollView != null) {
            // A Tab stop only when it can scroll, like ModalDialogView's title scroll view.
            mBodyScrollView.addOnLayoutChangeListener(
                    (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                        boolean isScrollable =
                                v.canScrollVertically(-1) || v.canScrollVertically(1);
                        v.setFocusable(isScrollable);
                    });
        }
        mCustomViewContainer =
                mContentView.findViewById(R.id.adaptive_ui_sheet_custom_view_container);

        mContentView
                .findViewById(R.id.adaptive_ui_sheet_primary_button)
                .setOnClickListener(v -> onPrimaryButtonClicked());
        mContentView
                .findViewById(R.id.adaptive_ui_sheet_secondary_button)
                .setOnClickListener(v -> onSecondaryButtonClicked());
        mContentView
                .findViewById(R.id.adaptive_ui_sheet_close_button)
                .setOnClickListener(v -> requestDismiss(DismissReason.CLOSE_BUTTON));

        mChangeProcessor =
                PropertyModelChangeProcessor.create(
                        model, mContentView, AdaptiveUiSheetViewBinder::bind);
    }

    /**
     * Latches the {@link DismissReason} to report when the sheet is subsequently destroyed. First
     * call wins: ignored if a reason was already latched (by an earlier call or an in-sheet action)
     * or after {@link #destroy()}.
     */
    void setDismissReason(@DismissReason int reason) {
        if (!mDestroyed && mRequestedDismissReason == null) {
            mRequestedDismissReason = reason;
        }
    }

    /**
     * Hands the sheet to the {@link BottomSheetController}, which may queue it.
     *
     * @return {@code true} if the sheet is showing or taking over now; {@code false} if it was
     *     queued, suppressed, or dropped.
     */
    @Override
    public boolean show() {
        if (mDestroyed) return false;
        mBottomSheetController.addObserver(mSheetObserver);
        return mBottomSheetController.requestShowContent(this, /* animate= */ true);
    }

    /**
     * Hides the sheet if it is showing or queued; {@code onDismissed} reports {@code reason}.
     *
     * @param reason Why the entry is closed.
     * @param animate Whether to animate. When false, {@code onDismissed} fires before this returns.
     */
    @Override
    public void hide(@DismissReason int reason, boolean animate) {
        if (mDestroyed) return;
        setDismissReason(reason);
        boolean wasCurrent = isCurrent();
        mBottomSheetController.hideContent(this, animate, toStateChangeReason(reason));
        // The BottomSheetController does not destroy content it removes from its queue, so a
        // queued sheet is destroyed here. A current sheet hidden without animation is destroyed by
        // the controller synchronously inside hideContent(); destroying it here as well is a no-op
        // and only makes onDismissed() timing explicit. In both cases the reason was latched above,
        // so it does not matter that this sheet's observer no longer sees the HIDDEN change.
        if (!wasCurrent || !animate) destroy();
    }

    @Override
    public boolean isCurrent() {
        return mBottomSheetController.getCurrentSheetContent() == this;
    }

    /**
     * Records why the sheet was hidden. Does not dismiss the entry: the sheet may be suppressed or
     * put back in the queue and shown again. A later call overwrites the earlier reason.
     *
     * @param stateChangeReason The {@link StateChangeReason} of the latest HIDDEN state change.
     */
    void onSheetHidden(@StateChangeReason int stateChangeReason) {
        if (mDestroyed) return;
        mTapProtectionStartTimestampMs = -1;
        mLastHiddenReason = stateChangeReason;
    }

    @Override
    public View getContentView() {
        return mContentView;
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

    /**
     * Like a standard sheet's toolbar: a drag that starts on the header, or on any other view that
     * is not scrolled down (a feature's own toolbar inside {@link
     * AdaptiveUiProperties#CUSTOM_VIEW}), drags the sheet even when the body is scrolled. A drag
     * inside a scrolled-down view still scrolls that view up first (see {@link
     * #getVerticalScrollOffset()}).
     */
    @Override
    public boolean canDragSheet(@Nullable MotionEvent event) {
        return event != null
                && !isInsideScrolledView(mContentView, event.getRawX(), event.getRawY());
    }

    @Override
    public int getVerticalScrollOffset() {
        if (mBodyScrollView != null) return mBodyScrollView.getScrollY();
        // BottomSheetCoordinator#isContentScrolledToTop only checks `<= 0` (so a downward swipe
        // scrolls inner content up before dragging the sheet), so returning 1 or 0 suffices.
        View customView = mModel.get(AdaptiveUiProperties.CUSTOM_VIEW);
        return customView != null && canScrollUp(customView) ? 1 : 0;
    }

    /**
     * Called by the {@link BottomSheetController} once the content is gone for good (hidden and not
     * put back in the queue, or dropped from the queue), or by {@link #hide}. Reports the dismissal
     * exactly once.
     */
    @Override
    public void destroy() {
        if (mDestroyed) return;
        mDestroyed = true;
        mBottomSheetController.removeObserver(mSheetObserver);
        mChangeProcessor.destroy();
        mCustomViewContainer.removeAllViews();
        mOnDismissed.onResult(
                mRequestedDismissReason != null
                        ? mRequestedDismissReason
                        : fromStateChangeReason(mLastHiddenReason));
    }

    @Override
    public @ContentPriority int getPriority() {
        return ContentPriority.HIGH;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return !mModel.get(AdaptiveUiProperties.GESTURE_DISMISSAL_DISABLED);
    }

    @Override
    public boolean showHandlebar() {
        return mModel.get(AdaptiveUiProperties.SHOW_SHEET_HANDLEBAR);
    }

    @Override
    public float getHalfHeightRatio() {
        // The BottomSheetController opens the sheet in its lowest enabled state, so enabling the
        // half state makes the sheet open at the half height.
        if (!isHalfSheet()) return HeightMode.DISABLED;
        float halfRatio =
                getCustomRatio(AdaptiveUiProperties.SHEET_HALF_HEIGHT_RATIO, HeightMode.DEFAULT);
        // A half height above the full height would open the sheet above its full height. An unset
        // full ratio makes getFullHeightRatio() return DEFAULT, which the sheet resolves to
        // MAX_HEIGHT_RATIO, so the check uses that.
        float fullRatio =
                getCustomRatio(AdaptiveUiProperties.SHEET_FULL_HEIGHT_RATIO, MAX_HEIGHT_RATIO);
        assert (halfRatio == HeightMode.DEFAULT ? DEFAULT_HALF_HEIGHT_RATIO : halfRatio)
                        <= fullRatio
                : "The half height ratio must not be above the full height ratio.";
        return halfRatio;
    }

    @Override
    public float getFullHeightRatio() {
        // A WRAP_CONTENT full height disables the half state. Like a standard bottom sheet, a half
        // sheet keeps its content at the full height and slides between the half and full heights.
        if (!isHalfSheet()) return HeightMode.WRAP_CONTENT;
        return getCustomRatio(AdaptiveUiProperties.SHEET_FULL_HEIGHT_RATIO, HeightMode.DEFAULT);
    }

    @Override
    public BottomSheetType getSheetType() {
        return new BottomSheetType.Builder()
                .setModal(/* isModal= */ true)
                .setPersistent(mScope == AdaptiveUiScope.WINDOW)
                .setUserInitiated(mModel.get(AdaptiveUiProperties.SHEET_USER_INITIATED))
                .setUserCritical(mModel.get(AdaptiveUiProperties.SHEET_USER_CRITICAL))
                .build();
    }

    @Override
    public boolean hasCustomLifecycle() {
        return mScope == AdaptiveUiScope.WINDOW;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return ObservableSuppliers.alwaysTrue();
    }

    @Override
    public void onBackPressed() {
        if (isDismissing()) return;
        OnBackPressedCallback handler = mModel.get(AdaptiveUiProperties.BACK_PRESS_HANDLER);
        if (handler != null && handler.isEnabled()) {
            handler.handleOnBackPressed();
            return;
        }
        requestDismiss(DismissReason.BACK_PRESS);
    }

    @Override
    public boolean handleBackPress() {
        onBackPressed();
        return true;
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        return getAccessibilityStringId(AdaptiveUiProperties.SHEET_OPENED_ACCESSIBILITY_STRING_ID);
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return getAccessibilityStringId(AdaptiveUiProperties.SHEET_OPENED_ACCESSIBILITY_STRING_ID);
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return getAccessibilityStringId(AdaptiveUiProperties.SHEET_CLOSED_ACCESSIBILITY_STRING_ID);
    }

    /** Returns the ratio set for {@code key}, or {@code defaultRatio} if it's unset. */
    private float getCustomRatio(ReadableFloatPropertyKey key, float defaultRatio) {
        float ratio = mModel.get(key);
        assert ratio >= 0f && ratio <= MAX_HEIGHT_RATIO : "Invalid sheet height ratio: " + ratio;
        return ratio > 0f ? ratio : defaultRatio;
    }

    /** Returns the string ID set for {@code key}, or the generic description if it's unset. */
    private @StringRes int getAccessibilityStringId(ReadableIntPropertyKey key) {
        int id = mModel.get(key);
        return id != 0 ? id : R.string.bottom_sheet_accessibility_description;
    }

    private void onPrimaryButtonClicked() {
        if (isDismissing() || isWithinButtonTapProtectionPeriod()) return;
        Delegate delegate = mModel.get(AdaptiveUiProperties.DELEGATE);
        if (delegate != null) delegate.onPrimaryButtonClicked();
        if (mModel.get(AdaptiveUiProperties.PRIMARY_BUTTON_KEEPS_OPEN)) return;
        requestDismiss(DismissReason.PRIMARY_ACTION);
    }

    private void onSecondaryButtonClicked() {
        if (isDismissing() || isWithinButtonTapProtectionPeriod()) return;
        switch (mModel.get(AdaptiveUiProperties.SECONDARY_BUTTON_BEHAVIOR)) {
            case SecondaryButtonBehavior.CLOSE:
                requestDismiss(DismissReason.SECONDARY_ACTION);
                return;
            case SecondaryButtonBehavior.ACTION_THEN_STAY_OPEN:
                runSecondaryButtonCallback();
                return;
            case SecondaryButtonBehavior.ACTION_THEN_DISMISS:
            default:
                runSecondaryButtonCallback();
                requestDismiss(DismissReason.SECONDARY_ACTION);
                return;
        }
    }

    private void runSecondaryButtonCallback() {
        Delegate delegate = mModel.get(AdaptiveUiProperties.DELEGATE);
        if (delegate != null) delegate.onSecondaryButtonClicked();
    }

    private boolean isWithinButtonTapProtectionPeriod() {
        long durationMs = mModel.get(AdaptiveUiProperties.BUTTON_TAP_PROTECTION_PERIOD_MS);
        if (durationMs <= 0) return false;
        if (mTapProtectionStartTimestampMs < 0) return true;
        long now = TimeUtils.elapsedRealtimeMillis();
        boolean blocked = now <= mTapProtectionStartTimestampMs + durationMs;
        mTapProtectionStartTimestampMs = now;
        return blocked;
    }

    /**
     * Whether {@code view} or a visible descendant is scrolled down. Uses {@link
     * View#canScrollVertically}({@code -1}) because {@code RecyclerView#getScrollY()} is always 0
     * and {@code View#computeVerticalScrollOffset()} is protected.
     */
    private static boolean canScrollUp(View view) {
        if (view.getVisibility() != View.VISIBLE) return false;
        if (view.canScrollVertically(-1)) return true;
        if (!(view instanceof ViewGroup group)) return false;
        for (int i = 0; i < group.getChildCount(); i++) {
            if (canScrollUp(group.getChildAt(i))) return true;
        }
        return false;
    }

    /** Whether the screen point is inside a visible view under {@code view} that can scroll up. */
    private boolean isInsideScrolledView(View view, float rawX, float rawY) {
        if (view.getVisibility() != View.VISIBLE) return false;
        view.getLocationOnScreen(mScreenLocation);
        if (rawX < mScreenLocation[0]
                || rawX >= mScreenLocation[0] + view.getWidth()
                || rawY < mScreenLocation[1]
                || rawY >= mScreenLocation[1] + view.getHeight()) {
            return false;
        }
        if (view.canScrollVertically(-1)) return true;
        if (!(view instanceof ViewGroup group)) return false;
        for (int i = 0; i < group.getChildCount(); i++) {
            if (isInsideScrolledView(group.getChildAt(i), rawX, rawY)) return true;
        }
        return false;
    }

    /**
     * Whether the sheet opens at the half height. A half sheet takes its height from a ratio of the
     * screen and slides its full-height content between them; any other sheet wraps its content.
     */
    private boolean isHalfSheet() {
        return mModel.get(AdaptiveUiProperties.SHEET_INITIAL_STATE) == SheetState.HALF;
    }

    /**
     * Sizes a half sheet's content to the sheet's full height and keeps the button bar at the
     * bottom of the visible sheet while the sheet slides.
     *
     * <p>The sheet lays its content out below the handlebar and shows the top {@code offsetPx} of
     * the sheet. Bottom padding equal to the part of the content below the full height makes the
     * content end with the button bar at the full height. Between the half and full heights the bar
     * is moved up by the hidden amount, so it stays at the visible bottom while dragging; the body
     * is laid out behind it and clipped there, never resized. Below the half height (opening,
     * closing, swiping away) the bar keeps its half-height position and slides with the sheet.
     *
     * @param offsetPx The sheet's current offset from the bottom of the container in px.
     */
    private void pinButtonBar(@Px int offsetPx) {
        if (!isHalfSheet()) return;
        // Where the content ends, measured from the sheet's top like the offset: the content
        // container sits below the handlebar. On phones the container is MATCH_PARENT with the
        // edge-to-edge inset as bottom padding, so the content ends above the container's bottom
        // by the inset. On large form factors the sheet sizes the container to the sheet state (the
        // full height while dragging), so a settled sheet hides nothing and needs no padding.
        // LINT.IfChange(ContentContainerSizing)
        View contentContainer = (View) mContentView.getParent();
        if (contentContainer == null) return;
        int contentBottom = contentContainer.getTop() + mContentView.getBottom();
        // Content below the screen: when the sheet is fully open (the root's bottom padding, so the
        // content ends with the button bar at the full height) and right now (grows as the sheet
        // slides down). Their difference is how far the bar has to move up.
        int hiddenAtFull = Math.max(0, contentBottom - mBottomSheetController.getMaxOffset());
        // Below the half height the bar keeps its half-height position.
        float halfRatio = getHalfHeightRatio();
        if (halfRatio == HeightMode.DEFAULT) halfRatio = DEFAULT_HALF_HEIGHT_RATIO;
        int halfOffset = Math.round(halfRatio * mBottomSheetController.getMaxSheetHeight());
        int hiddenNow = Math.max(0, contentBottom - Math.max(offsetPx, halfOffset));
        // LINT.ThenChange(//components/browser_ui/bottomsheet/android/internal/java/src/org/chromium/components/browser_ui/bottomsheet/BottomSheetMediator.java:ContentContainerSizing)
        if (mContentView.getPaddingBottom() != hiddenAtFull) {
            mContentView.setPaddingRelative(
                    mContentView.getPaddingStart(),
                    mContentView.getPaddingTop(),
                    mContentView.getPaddingEnd(),
                    hiddenAtFull);
            // This often runs from mContentView's own layout listener, where the layout request
            // made by the padding change is dropped. Lay the view out again now; the nested pass
            // re-enters here with the padding already applied, so it changes nothing.
            if (mContentView.getHeight() > 0) {
                mContentView.measure(
                        View.MeasureSpec.makeMeasureSpec(
                                mContentView.getWidth(), View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(
                                mContentView.getHeight(), View.MeasureSpec.EXACTLY));
                mContentView.layout(
                        mContentView.getLeft(),
                        mContentView.getTop(),
                        mContentView.getRight(),
                        mContentView.getBottom());
            }
        }
        int shift = Math.max(0, hiddenNow - hiddenAtFull);
        mButtonBar.setTranslationY(-shift);
        if (shift > 0) {
            mBodyClipBounds.set(0, 0, mBody.getWidth(), mBody.getHeight() - shift);
            mBody.setClipBounds(mBodyClipBounds);
        } else {
            mBody.setClipBounds(null);
        }
    }

    private static boolean isSettledOpenState(@SheetState int state) {
        return state == SheetState.HALF || state == SheetState.FULL;
    }

    /** Whether the sheet is destroyed or a dismissal was already requested. */
    private boolean isDismissing() {
        return mDestroyed || mRequestedDismissReason != null;
    }

    private void requestDismiss(@DismissReason int reason) {
        if (isDismissing()) return;
        mRequestedDismissReason = reason;
        hide(reason, /* animate= */ true);
    }

    private void notifyShown() {
        // A sheet put back in the queue and shown again is still the same presentation.
        if (mDestroyed || mShown) return;
        mShown = true;
        mOnShown.run();
    }

    // LINT.IfChange(SheetDismissReasonMapping)
    static @StateChangeReason int toStateChangeReason(@DismissReason int reason) {
        switch (reason) {
            case DismissReason.BACK_PRESS:
                return StateChangeReason.BACK_PRESS;
            case DismissReason.TOUCH_OUTSIDE:
                return StateChangeReason.TAP_SCRIM;
            case DismissReason.SWIPE_DOWN:
                return StateChangeReason.SWIPE;
            case DismissReason.CLOSE_BUTTON:
                return StateChangeReason.CLOSE_BUTTON;
            case DismissReason.PRIMARY_ACTION:
            case DismissReason.SECONDARY_ACTION:
                return StateChangeReason.INTERACTION_COMPLETE;
            case DismissReason.NAVIGATION:
            case DismissReason.TAB_SWITCHED:
            case DismissReason.TAB_CLOSED:
            case DismissReason.DISMISSED_BY_FEATURE:
            default:
                return StateChangeReason.NONE;
        }
    }

    private static @DismissReason int fromStateChangeReason(@StateChangeReason int reason) {
        switch (reason) {
            case StateChangeReason.BACK_PRESS:
                return DismissReason.BACK_PRESS;
            case StateChangeReason.TAP_SCRIM:
                return DismissReason.TOUCH_OUTSIDE;
            case StateChangeReason.SWIPE:
                return DismissReason.SWIPE_DOWN;
            case StateChangeReason.CLOSE_BUTTON:
                return DismissReason.CLOSE_BUTTON;
            case StateChangeReason.INTERACTION_COMPLETE:
                return DismissReason.PRIMARY_ACTION;
            // BottomSheetManager.clearRequestsAndHide() hides with StateChangeReason.NONE for tab
            // switch, page load, and tab destroy, so a sheet closed by a tab switch reports
            // NAVIGATION while a dialog reports TAB_SWITCHED.
            case StateChangeReason.NAVIGATION:
            case StateChangeReason.NONE:
            case StateChangeReason.COMPOSITED_UI:
            case StateChangeReason.VR:
            case StateChangeReason.PROMOTE_TAB:
            case StateChangeReason.OMNIBOX_FOCUS:
            default:
                return DismissReason.NAVIGATION;
        }
    }
    // LINT.ThenChange(//components/browser_ui/adaptive_ui/android/java/src/org/chromium/components/browser_ui/adaptive_ui/DismissReason.java:DismissReason)
}
