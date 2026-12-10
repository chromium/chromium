// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments.handler;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.os.Handler;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanel.StateChangeReason;
import org.chromium.chrome.browser.payments.ServiceWorkerPaymentAppBridge;
import org.chromium.chrome.browser.payments.handler.PaymentHandlerCoordinator.PaymentHandlerUiObserver;
import org.chromium.chrome.browser.payments.handler.toolbar.PaymentHandlerToolbarCoordinator.PaymentHandlerToolbarObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.payments.SslValidityChecker;
import org.chromium.components.payments.ui.InputProtector;
import org.chromium.content_public.browser.LifecycleState;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.payments.mojom.PaymentEventResponseType;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * PaymentHandler mediator, which is responsible for receiving events from the view and notifies the
 * backend (the coordinator).
 */
@NullMarked
/* package */ class PaymentHandlerMediator extends WebContentsObserver
        implements BottomSheetObserver, PaymentHandlerToolbarObserver {
    // The value is picked in order to allow users to see the tab behind this UI.
    /* package */ static final float FULL_HEIGHT_RATIO = 0.9f;
    /* package */ static final float HALF_HEIGHT_RATIO = 0.5f;

    // Height of @drawable/drag_handlebar in bottom_sheet.xml, combined with
    // R.dimen.bottom_sheet_handlebar_padding_top to compute the total handlebar height.
    // TODO(crbug.com/582307863): Get the handlebar height from the bottom sheet instead. The handle
    // bar height is also different on android desktop.
    private static final float HANDLEBAR_DRAWABLE_HEIGHT_DP = 4f;

    // The minimum height of the payment app's web view when it has a preferred height, so that
    // a too small request still leaves room for a select and a pay button. Matches desktop's
    // kPaymentHandlerMinDialogHeight (196) minus its header (48) and progress bar (2).
    private static final int MIN_CONTENT_HEIGHT_DP = 146;

    private final PropertyModel mModel;
    // Whenever invoked, invoked outside of the WebContentsObserver callbacks.
    private final Runnable mHider;
    private final WebContents mPaymentRequestWebContents;
    private final WebContents mPaymentHandlerWebContents;
    private final PaymentHandlerUiObserver mPaymentHandlerUiObserver;
    // Used to postpone execution of a callback to avoid destroy objects (e.g., WebContents) in
    // their own methods.
    private final Handler mHandler = new Handler();
    // Null when the UI is shown through Adaptive UI, which then owns the sheet.
    private final @Nullable BottomSheetController mBottomSheetController;
    private final int mToolbarViewHeightPx;
    // The preferred content height in px: the height set by the payment app via
    // PaymentRequestEvent.openWindow(url, {preferredSize}) or window.resizeTo(), or the default
    // height supplied when it did not set one. Null for the legacy ServiceTabLauncher path, which
    // uses the half/full sheet.
    private @Nullable Integer mPreferredContentHeightPx;
    // Total height of the bottom sheet's drag handlebar in px.
    private final int mHandlebarHeightPx;
    // See MIN_CONTENT_HEIGHT_DP.
    private final int mMinContentHeightPx;
    private final DisplayAndroid mDisplay;
    private @CloseReason int mCloseReason = CloseReason.OTHERS;
    private final ActivityStateListener mActivityStateListener;
    private final InputProtector mInputProtector;

    private boolean mIsDestroyed;

    @IntDef({
        CloseReason.OTHERS,
        CloseReason.USER,
        CloseReason.ACTIVITY_DIED,
        CloseReason.INSECURE_NAVIGATION,
        CloseReason.FAIL_LOAD
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface CloseReason {
        int OTHERS = 0;
        int USER = 1;
        int ACTIVITY_DIED = 2;
        int INSECURE_NAVIGATION = 3;
        int FAIL_LOAD = 4;
    }

    /**
     * Build a new mediator that handle events from outside the payment handler component.
     *
     * @param model The {@link PaymentHandlerProperties} that holds all the view state for the
     *     payment handler component.
     * @param hider The callback to clean up {@link PaymentHandlerCoordinator} when the sheet is
     *     hidden.
     * @param paymentRequestWebContents The WebContents of the merchant's frame.
     * @param paymentHandlerWebContents The WebContents of the payment handler.
     * @param observer The {@link PaymentHandlerUiObserver} that observes this Payment Handler UI.
     * @param bottomSheetController The controller of the bottom sheet that shows this UI, or null
     *     when the UI is shown through Adaptive UI. Adaptive UI only shows the half/full sheet, and
     *     {@link #onAdaptiveUiDismissed()} replaces the bottom sheet hidden callback.
     * @param toolbarViewHeightPx The height of the toolbar view in px.
     * @param preferredContentHeightPx The preferred content height in px: the height set by the
     *     payment app, or the default height supplied when it did not set one. Null for the legacy
     *     ServiceTabLauncher path, which uses the half/full sheet.
     * @param activity The current android {@link Activity}.
     * @param display The {@link DisplayAndroid} of the window showing this UI.
     * @param inputProtector The {@link InputProtector} used to guard against unintended input.
     */
    /* package */ PaymentHandlerMediator(
            PropertyModel model,
            Runnable hider,
            WebContents paymentRequestWebContents,
            WebContents paymentHandlerWebContents,
            PaymentHandlerUiObserver observer,
            @Nullable BottomSheetController bottomSheetController,
            int toolbarViewHeightPx,
            @Nullable Integer preferredContentHeightPx,
            Activity activity,
            DisplayAndroid display,
            InputProtector inputProtector) {
        super(paymentHandlerWebContents);
        assert paymentHandlerWebContents != null;
        // TODO(crbug.com/581058945): Remove once dynamic sizing is migrated to Adaptive UI.
        assert bottomSheetController != null || preferredContentHeightPx == null
                : "Adaptive UI only shows the half/full sheet.";
        mBottomSheetController = bottomSheetController;
        mPaymentRequestWebContents = paymentRequestWebContents;
        mPaymentHandlerWebContents = paymentHandlerWebContents;
        mToolbarViewHeightPx = toolbarViewHeightPx;
        mPreferredContentHeightPx = preferredContentHeightPx;
        // bottom_sheet.xml is inflated with the Activity context, so the handlebar scales with
        // Activity DisplayMetrics (including Automotive UI scaling).
        mHandlebarHeightPx =
                activity.getResources()
                                .getDimensionPixelSize(R.dimen.bottom_sheet_handlebar_padding_top)
                        + ViewUtils.dpToPx(activity, HANDLEBAR_DRAWABLE_HEIGHT_DP);
        // Web content DIPs scale with DisplayAndroid to match Blink and
        // WebContents::GetContainerBounds(), which differ from Activity UI scaling on Automotive
        // (crbug.com/586512452).
        mMinContentHeightPx = DisplayUtil.dpToPx(display, MIN_CONTENT_HEIGHT_DP);
        mDisplay = display;
        mModel = model;
        mModel.set(PaymentHandlerProperties.BACK_PRESS_CALLBACK, this::onSystemBackButtonClicked);
        mHider = hider;
        mPaymentHandlerUiObserver = observer;
        // The height is not set here on purpose. The sheet has not been laid out yet, so any value
        // read now would be wrong. It is set once the sheet settles into a state.
        mInputProtector = inputProtector;

        mActivityStateListener =
                (Activity _, int newState) -> {
                    if (newState == ActivityState.DESTROYED) {
                        mCloseReason = CloseReason.ACTIVITY_DIED;
                        mHider.run();
                    }
                };
        ApplicationStatus.registerStateListenerForActivity(mActivityStateListener, activity);
    }

    /** Destroy the dependencies of the Mediator. */
    public void destroy() {
        if (mIsDestroyed) return;
        mIsDestroyed = true;

        observe(null);

        ApplicationStatus.unregisterActivityStateListener(mActivityStateListener);

        switch (mCloseReason) {
            case CloseReason.INSECURE_NAVIGATION:
                ServiceWorkerPaymentAppBridge.onClosingPaymentAppWindow(
                        mPaymentRequestWebContents,
                        PaymentEventResponseType.PAYMENT_HANDLER_INSECURE_NAVIGATION);
                break;
            case CloseReason.USER:
                ServiceWorkerPaymentAppBridge.onClosingPaymentAppWindow(
                        mPaymentRequestWebContents,
                        PaymentEventResponseType.PAYMENT_HANDLER_WINDOW_CLOSING);
                break;
            case CloseReason.FAIL_LOAD:
                ServiceWorkerPaymentAppBridge.onClosingPaymentAppWindow(
                        mPaymentRequestWebContents,
                        PaymentEventResponseType.PAYMENT_HANDLER_FAIL_TO_LOAD_MAIN_FRAME);
                break;
            case CloseReason.ACTIVITY_DIED:
                ServiceWorkerPaymentAppBridge.onClosingPaymentAppWindow(
                        mPaymentRequestWebContents,
                        PaymentEventResponseType.PAYMENT_HANDLER_ACTIVITY_DIED);
                break;
            case CloseReason.OTHERS:
                // No need to notify ServiceWorkerPaymentAppBridge when merchant aborts the
                // payment request (and thus {@link ChromePaymentRequestService} closes
                // PaymentHandlerMediator). "OTHERS" category includes this cases.
                // TODO(crbug.com/40134410): we should explicitly list merchant aborting payment
                // request as a {@link CloseReason}, renames "OTHERS" as "UNKNOWN" and asserts
                // that PaymentHandler wouldn't be closed for unknown reason.
        }
        mHandler.removeCallbacksAndMessages(null);
    }

    /**
     * Called when Adaptive UI closed the UI for a reason other than this component hiding it, e.g.
     * a swipe, a tap outside or a tab switch. Like a hidden bottom sheet, this counts as the user
     * closing the UI.
     */
    /* package */ void onAdaptiveUiDismissed() {
        if (mIsDestroyed) return;
        mCloseReason = CloseReason.USER;
        mHandler.post(mHider);
    }

    // Implement BottomSheetObserver:
    @Override
    public void onSheetStateChanged(@SheetState int newState, int reason) {
        switch (newState) {
            case SheetState.HIDDEN:
                mCloseReason = CloseReason.USER;
                mHandler.post(mHider);
                break;
            default:
                // The sheet's own measurements are only trustworthy once it has settled into a
                // state.
                updateContentVisibleHeight();
                break;
        }
    }

    /**
     * Pushes the height the payment app's web view should have to the view. This is the height of
     * the sheet's content area when the sheet is fully expanded. It does not change when the user
     * drags the sheet between half and full, because the sheet moves rather than resizes. With a
     * preferred height, it is the clamped preferred height instead; see
     * computeWrapContentWebViewHeightPx().
     */
    private void updateContentVisibleHeight() {
        int visibleHeightPx = contentVisibleHeight();
        if (visibleHeightPx <= 0) return;
        mModel.set(PaymentHandlerProperties.CONTENT_VISIBLE_HEIGHT_PX, visibleHeightPx);
    }

    /**
     * @return The height of visible area of the bottom sheet's content part.
     */
    private int contentVisibleHeight() {
        // TODO(crbug.com/581058945): Remove once the legacy BottomSheetController path is removed.
        // Only the legacy bottom sheet observer and a preferred height reach here.
        BottomSheetController bottomSheetController = assumeNonNull(mBottomSheetController);
        if (mPreferredContentHeightPx != null) {
            return computeWrapContentWebViewHeightPx(
                    mPreferredContentHeightPx,
                    mMinContentHeightPx,
                    mToolbarViewHeightPx,
                    mHandlebarHeightPx,
                    bottomSheetController.getMaxSheetHeight());
        }
        return bottomSheetController.getMaxOffset() - mToolbarViewHeightPx;
    }

    /**
     * Whether the sheet has a preferred height and wraps its content: either the payment app set
     * one via PaymentRequestEvent.openWindow(url, {preferredSize}), or a default height was
     * supplied because it did not. False for the legacy ServiceTabLauncher path, which uses the
     * half/full sheet.
     */
    private boolean hasPreferredHeight() {
        return mPreferredContentHeightPx != null;
    }

    /**
     * Handles window.resizeTo() from the payment handler's top-level page. Unlike other consumers
     * of resizeTo(), which apply the bounds to their outer window, this treats the height as the
     * inner height, i.e. the height of the payment handler WebContents. The width is ignored. The
     * height goes through the same minimum and clamping as the preferred height; see
     * computeWrapContentWebViewHeightPx().
     *
     * <p>Ignored on the legacy ServiceTabLauncher path, which uses the half/full sheet.
     *
     * <p>This is experimental: window.resizeBy(), moveTo() and moveBy() also reach here, but behave
     * unexpectedly, because content builds the bounds from the outer window that hosts the payment
     * handler. TODO(crbug.com/573971229): Handle resizeBy(), moveTo() and moveBy() properly.
     *
     * <p>TODO(crbug.com/574061585): Enforce user activation for resizeTo().
     *
     * @param preferredHeightCssPx The requested height of the payment handler WebContents in CSS
     *     pixels (1 CSS px = 1 dp).
     */
    /* package */ void onDynamicHeightChanged(int preferredHeightCssPx) {
        // Only a sheet that wraps its content can follow a new height. That is every sheet opened
        // through the main path, with the height from openWindow({preferredSize}) or the default
        // height. The legacy ServiceTabLauncher path has no preferred height and uses the fixed
        // half/full sheet, so the request is ignored there.
        if (!hasPreferredHeight()) return;
        // TODO(crbug.com/581058945): Remove once dynamic sizing is migrated to Adaptive UI.
        // A preferred height means the legacy bottom sheet; Adaptive UI only shows the half/full
        // sheet.
        BottomSheetController bottomSheetController = assumeNonNull(mBottomSheetController);
        // Ignore requests that arrive while the sheet is not showing, e.g. after the UI is
        // destroyed, before the sheet opens, or while it animates out.
        if (mIsDestroyed
                || !bottomSheetController.isSheetOpen()
                || bottomSheetController.isSheetHiding()) {
            return;
        }

        // One CSS pixel is one dp at 100% page zoom (page zoom is not applied, matching desktop).
        // Scale with DisplayAndroid rather than Activity DisplayMetrics to match Blink and
        // WebContents::GetContainerBounds() on Automotive (crbug.com/586512452).
        mPreferredContentHeightPx = DisplayUtil.dpToPx(mDisplay, preferredHeightCssPx);
        updateContentVisibleHeight();
    }

    /**
     * Returns the preferred height, raised to the minimum content height, then clamped so that the
     * whole sheet (handlebar, toolbar and web view) fits within the full height ratio of the
     * maximum sheet height. The available space wins over the minimum, so the sheet never overflows
     * a small window.
     *
     * @param preferredContentHeightPx The preferred content height, in pixels: the height set by
     *     the payment app, or the default height supplied when it did not set one.
     * @param minContentHeightPx The minimum content height, in pixels.
     * @param toolbarHeightPx The height of the Payment Handler toolbar, in pixels.
     * @param handlebarHeightPx The height of the bottom sheet's handlebar, in pixels.
     * @param maxSheetHeightPx The maximum height of the bottom sheet, in pixels, or a non-positive
     *     value if unknown.
     * @return The web view height in pixels, or a non-positive value if it can't be computed yet.
     */
    @VisibleForTesting
    /* package */ static int computeWrapContentWebViewHeightPx(
            int preferredContentHeightPx,
            int minContentHeightPx,
            int toolbarHeightPx,
            int handlebarHeightPx,
            int maxSheetHeightPx) {
        int availablePx =
                (int) (FULL_HEIGHT_RATIO * maxSheetHeightPx) - toolbarHeightPx - handlebarHeightPx;
        return Math.min(availablePx, Math.max(minContentHeightPx, preferredContentHeightPx));
    }

    // Implement BottomSheetObserver:
    @Override
    public void onSheetOffsetChanged(float heightFraction, float offsetPx) {}

    // Implement BottomSheetObserver:
    @Override
    public void onSheetOpened(@StateChangeReason int reason) {
        mPaymentHandlerUiObserver.onPaymentHandlerUiShown();
    }

    // Implement BottomSheetObserver:
    @Override
    public void onSheetClosed(@StateChangeReason int reason) {
        // This is invoked when the sheet returns to the peek state, but Payment Handler doesn't
        // have a peek state.
    }

    // Implement BottomSheetObserver:
    @Override
    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
        // Size the web view to the preferred height as soon as the sheet shows this content, i.e.
        // right after requestShowContentWithResult(). The sheet's max height is only known from
        // this point on the first show, since the bottom sheet is created lazily in
        // requestShowContentWithResult().
        if (hasPreferredHeight()) updateContentVisibleHeight();
    }

    // Implement BottomSheetObserver:
    @Override
    public void onContainerSizeChanged(int newWidth, int newHeight) {
        // TODO(crbug.com/582307771): Re-clamp the preferred height when the container size
        // changes, e.g. on rotation.
    }

    // Implement WebContentsObserver:
    @Override
    public void webContentsDestroyed() {
        destroy();
    }

    // Implement WebContentsObserver:
    @Override
    public void didFinishNavigationInPrimaryMainFrame(NavigationHandle navigationHandle) {
        // Checking uncommitted navigations (e.g., Network errors) is unnecessary because
        // they have no chance to be loaded nor rendered.
        if (navigationHandle.isSameDocument() || !navigationHandle.hasCommitted()) {
            return;
        }
        closeIfInsecure();
    }

    // Implement WebContentsObserver:
    @Override
    public void didChangeVisibleSecurityState() {
        closeIfInsecure();
    }

    private void closeIfInsecure() {
        if (!SslValidityChecker.isValidPageInPaymentHandlerWindow(mPaymentHandlerWebContents)) {
            closeUiForInsecureNavigation();
        }
    }

    private void closeUiForInsecureNavigation() {
        mHandler.post(
                () -> {
                    mCloseReason = CloseReason.INSECURE_NAVIGATION;
                    mHider.run();
                });
    }

    // Implement WebContentsObserver:
    @Override
    public void didFailLoad(
            boolean isInPrimaryMainFrame,
            int errorCode,
            GURL failingUrl,
            @LifecycleState int rfhLifecycleState) {
        if (!isInPrimaryMainFrame) return;
        mHandler.post(
                () -> {
                    mCloseReason = CloseReason.FAIL_LOAD;
                    mHider.run();
                });
    }

    // Implement PaymentHandlerToolbarObserver:
    @Override
    public void onToolbarCloseButtonClicked() {
        if (!mInputProtector.shouldInputBeProcessed()) return;
        mCloseReason = CloseReason.USER;
        mHandler.post(mHider);
    }

    private void onSystemBackButtonClicked() {
        NavigationController navigation = mPaymentHandlerWebContents.getNavigationController();
        if (navigation != null && navigation.canGoBack()) navigation.goBack();
    }
}
