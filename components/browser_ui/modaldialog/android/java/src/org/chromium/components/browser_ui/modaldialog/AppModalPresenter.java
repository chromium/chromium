// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.modaldialog;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Rect;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;

import androidx.activity.ComponentDialog;
import androidx.activity.OnBackPressedCallback;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.core.graphics.Insets;
import androidx.core.view.OnApplyWindowInsetsListener;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.StrictModeContext;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.LayoutInflaterUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.DialogStyles;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** The presenter that shows a {@link ModalDialogView} in an Android dialog. */
@NullMarked
public class AppModalPresenter extends ModalDialogManager.Presenter {
    // Duration of enter animation. This is an estimation because there is no reliable way to
    // get duration of AlertDialog's enter animation.
    private static final long ENTER_ANIMATION_ESTIMATION_MS = 200;
    private final Context mContext;
    private @Nullable ComponentDialog mDialog;
    private @Nullable ModalDialogView mDialogView;
    private @Nullable PropertyModel mModel;
    private @Nullable PropertyModelChangeProcessor<PropertyModel, ModalDialogView, PropertyKey>
            mModelChangeProcessor;

    private @Nullable InsetObserver mInsetObserver;
    private @Nullable OnApplyWindowInsetsListener mWindowInsetsListener;
    private @Nullable NonNullObservableSupplier<Boolean> mEdgeToEdgeStateSupplier;
    private boolean mIsEdgeToEdgeEverywhereEnabled;

    @SuppressWarnings("NullAway.Init")
    private Callback<Boolean> mEdgeToEdgeStateObserver;

    // Whether the currently showing dialog is a fullscreen dialog. This is cleared when the dialog
    // is dismissed.
    private @TriState int mIsFullscreenDialog;
    private int mFixedMargin;

    private class ViewBinder extends ModalDialogViewBinder {
        @Override
        public void bind(PropertyModel model, ModalDialogView view, PropertyKey propertyKey) {
            if (ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE == propertyKey) {
                assumeNonNull(mDialog)
                        .setCanceledOnTouchOutside(
                                model.get(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE));
            } else if (ModalDialogProperties.BACK_PRESS_HANDLER == propertyKey) {
                assumeNonNull(mDialog)
                        .getOnBackPressedDispatcher()
                        .addCallback(model.get(ModalDialogProperties.BACK_PRESS_HANDLER));
            } else {
                super.bind(model, view, propertyKey);
            }
        }
    }

    /**
     * @param context The {@link Context} associated with the dialog views.
     */
    public AppModalPresenter(Context context) {
        mContext = context;
    }

    private ModalDialogView loadDialogView() {
        return (ModalDialogView)
                LayoutInflaterUtils.inflate(
                        assumeNonNull(mDialog).getContext(), R.layout.modal_dialog_view, null);
    }

    @Override
    protected void addDialogView(
            PropertyModel model,
            @Nullable Callback<ComponentDialog> onDialogCreatedCallback,
            @Nullable Callback<View> onDialogShownCallback) {
        mModel = model;
        int[][] styles = {
            {
                R.style.ThemeOverlay_BrowserUI_ModalDialog_TextPrimaryButton,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_TextPrimaryButton_Fullscreen,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_TextPrimaryButton_DialogWhenLarge,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_TextPrimaryButton_Fullscreen_Dark
            },
            {
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledPrimaryButton,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledPrimaryButton_Fullscreen,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledPrimaryButton_DialogWhenLarge,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledPrimaryButton_Fullscreen_Dark
            },
            {
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledNegativeButton,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledNegativeButton_Fullscreen,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledNegativeButton_DialogWhenLarge,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledNegativeButton_Fullscreen_Dark
            },
            {
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledButtons,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledButtons_Fullscreen,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledButtons_DialogWhenLarge,
                R.style.ThemeOverlay_BrowserUI_ModalDialog_FilledButtons_Fullscreen_Dark
            }
        };
        int dialogIndex = 0;
        int dialogStyle = mModel.get(ModalDialogProperties.DIALOG_STYLES);

        if (dialogStyle == ModalDialogProperties.DialogStyles.FULLSCREEN_DIALOG) {
            dialogIndex = 1;
        } else if (dialogStyle == ModalDialogProperties.DialogStyles.DIALOG_WHEN_LARGE) {
            dialogIndex = 2;
        } else if (dialogStyle == ModalDialogProperties.DialogStyles.FULLSCREEN_DARK_DIALOG) {
            dialogIndex = 3;
        }
        int buttonIndex = 0;
        int buttonStyle = mModel.get(ModalDialogProperties.BUTTON_STYLES);
        if (buttonStyle == ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE
                || buttonStyle == ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NO_NEGATIVE) {
            buttonIndex = 1;
        } else if (buttonStyle
                == ModalDialogProperties.ButtonStyles.PRIMARY_OUTLINE_NEGATIVE_FILLED) {
            buttonIndex = 2;
        } else if (buttonStyle
                == ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_FILLED) {
            buttonIndex = 3;
        }
        mDialog = new ComponentDialog(mContext, styles[buttonIndex][dialogIndex]);
        if (mIsEdgeToEdgeEverywhereEnabled) {
            drawDialogWindowEdgeToEdge();
        }
        mDialog.setOnCancelListener(
                dialogInterface -> {
                    dismissCurrentDialog(DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);
                });

        if (DeviceInfo.isXr() && mModel.get(ModalDialogProperties.DISABLE_SCRIM)) {
            Window window = mDialog.getWindow();
            if (window != null) {
                window.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            }
        } else if (ModalDialogFeatureMap.isLargeFormFactorUiEnabled(mContext)) {
            Window window = mDialog.getWindow();
            if (window != null) {
                int scrimColor =
                        ContextCompat.getColor(mContext, R.color.modal_dialog_scrim_color_lff);
                window.setDimAmount(Color.alpha(scrimColor) / 255.0f);
            }
        }

        // Cancel on touch outside should be disabled by default. The ModelChangeProcessor wouldn't
        // notify change if the property is not set during initialization.
        mDialog.setCanceledOnTouchOutside(false);
        mDialogView = loadDialogView();

        // Observe application of dialog window insets, to calculate margins to avoid drawing the
        // dialog into the insets' regions. See crbug/365110749 for more details on why we use
        // |mInsetObserver|, and for tracking a more favorable long-term solution.
        if (ModalDialogFeatureMap.sModalDialogLayoutWithSystemInsets.isEnabled()) {
            mWindowInsetsListener =
                    (view, windowInsetsCompat) -> {
                        applyWindowInsets();
                        return windowInsetsCompat;
                    };
            ViewCompat.setOnApplyWindowInsetsListener(
                    getWindow().getDecorView().getRootView(), mWindowInsetsListener);
        } else {
            // No listener to apply the margins, so apply them once here.
            applyWindowInsets();
        }

        mModelChangeProcessor =
                PropertyModelChangeProcessor.create(mModel, mDialogView, new ViewBinder());
        // setContentView() can trigger using LayoutInflater, which may read from disk.
        try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
            FrameLayout.LayoutParams params =
                    new FrameLayout.LayoutParams(
                            ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.MATCH_PARENT,
                            Gravity.CENTER_HORIZONTAL);
            mDialog.setContentView(mDialogView, params);
        }

        mDialog.setOnShowListener(
                (ignored) -> {
                    if (mDialogView != null) {
                        mDialogView.onEnterAnimationStarted(ENTER_ANIMATION_ESTIMATION_MS);
                    }
                });

        if (onDialogCreatedCallback != null) {
            onDialogCreatedCallback.onResult(mDialog);
        }

        try {
            mDialog.show();
            if (onDialogShownCallback != null) {
                onDialogShownCallback.onResult(mDialogView);
            }
        } catch (WindowManager.BadTokenException badToken) {
            // See https://crbug.com/926688.
            dismissCurrentDialog(DialogDismissalCause.NOT_ATTACHED_TO_WINDOW);
        }
    }

    @Override
    protected void removeDialogView(@Nullable PropertyModel model) {
        if (model != null) {
            OnBackPressedCallback callback = model.get(ModalDialogProperties.BACK_PRESS_HANDLER);
            if (callback != null) {
                callback.remove();
            }
        }

        if (mModelChangeProcessor != null) {
            mModelChangeProcessor.destroy();
            mModelChangeProcessor = null;
        }

        if (mDialog != null) {
            if (mWindowInsetsListener != null) {
                mWindowInsetsListener = null;
                ViewCompat.setOnApplyWindowInsetsListener(
                        getWindow().getDecorView().getRootView(), null);
            }
            mDialog.dismiss();
            mDialog = null;
            mDialogView = null;
            mModel = null;
            mIsFullscreenDialog = TriState.NOT_SET;
        }

        if (mEdgeToEdgeStateSupplier != null) {
            mEdgeToEdgeStateSupplier.removeObserver(mEdgeToEdgeStateObserver);
        }
    }

    @Override
    protected void replayButtonTapProtection() {
        if (mDialogView != null) mDialogView.replayButtonTapProtection();
    }

    @Override
    protected void setInsetObserver(InsetObserver insetObserver) {
        mInsetObserver = insetObserver;
    }

    @Override
    protected void setEdgeToEdgeStateSupplier(
            NonNullObservableSupplier<Boolean> edgeToEdgeStateSupplier,
            boolean isEdgeToEdgeEverywhereEnabled) {
        if (!ModalDialogFeatureMap.sModalDialogLayoutWithSystemInsets.isEnabled()) return;
        mEdgeToEdgeStateSupplier = edgeToEdgeStateSupplier;
        mIsEdgeToEdgeEverywhereEnabled = isEdgeToEdgeEverywhereEnabled;
        if (mIsEdgeToEdgeEverywhereEnabled) {
            drawDialogWindowEdgeToEdge();
        }
        mEdgeToEdgeStateObserver =
                isEdgeToEdgeActive -> {
                    drawDialogWindowEdgeToEdge();
                    applyWindowInsets();
                };
        mEdgeToEdgeStateSupplier.addSyncObserverAndPostIfNonNull(mEdgeToEdgeStateObserver);
    }

    /**
     * Set decorFitsSystemWindows explicitly to ensure that the dialog window is drawing
     * edge-to-edge if edge-to-edge is active, ensuring that no double-padding is applied to account
     * for edge-to-edge status. On some devices, padding is applied to some of the parent views to
     * the content view if this is not set explicitly, regardless of whether the caller has set this
     * already.
     */
    private void drawDialogWindowEdgeToEdge() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return;
        }
        if (mDialog != null) {
            Window window = mDialog.getWindow();
            if (window != null) {
                WindowCompat.setDecorFitsSystemWindows(window, !isEdgeToEdgeActive());
            }
        }
    }

    /**
     * Update to account for changes in window insets. This should also be called to account for
     * changes in edge-to-edge status, which affects how the dialog should interact with window
     * insets.
     */
    private void applyWindowInsets() {
        if (mDialog == null) return;
        if (isFullScreenDialog(mContext, mModel)) {
            // If edge-to-edge everywhere is enabled, apply padding to fullscreen dialogs to ensure
            // the dialog content fits within the system bars. Since the dialog is "fullscreen", it
            // is padding, and not margins, that should be applied.
            if (mIsEdgeToEdgeEverywhereEnabled) {
                updatePaddingForEdgeToEdge();
            }
        } else {
            updateMargins();
        }
    }

    /**
     * Updates dialog margins to maintain a fixed distance from the app window's edges and to avoid
     * drawing into system insets' regions when edge-to-edge is active.
     */
    private void updateMargins() {
        if (mDialog == null) return;
        assert mModel != null;

        // All modals should maintain a fixed distance from the app window's edges.
        if (mFixedMargin == 0) {
            // Extract the resource if not already extracted.
            mFixedMargin =
                    mContext.getResources()
                            .getDimensionPixelSize(R.dimen.modal_dialog_view_external_margin);
        }
        int horizontalMargin = hasFixedHorizontalMargin() ? mFixedMargin : 0;
        int verticalMargin =
                ModalDialogFeatureMap.isLargeFormFactorUiEnabled(mContext)
                        ? mContext.getResources()
                                .getDimensionPixelSize(
                                        R.dimen.modal_dialog_view_vertical_margin_lff)
                        : mFixedMargin;

        // Recalculate the margins to account for system insets if applicable.
        if (mInsetObserver != null && isEdgeToEdgeActive()) {
            var windowInsets = mInsetObserver.getLastRawWindowInsets();
            if (windowInsets != null) {
                var systemInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars());
                horizontalMargin =
                        Math.max(Math.max(systemInsets.left, systemInsets.right), horizontalMargin);
                verticalMargin =
                        Math.max(Math.max(systemInsets.top, systemInsets.bottom), verticalMargin);
            }
        }

        int currHorizontalMargin = mModel.get(ModalDialogProperties.HORIZONTAL_MARGIN);
        int currVerticalMargin = mModel.get(ModalDialogProperties.VERTICAL_MARGIN);

        // Margins for the current modal are already updated as needed.
        if (currHorizontalMargin == horizontalMargin && currVerticalMargin == verticalMargin) {
            return;
        }

        mModel.set(ModalDialogProperties.HORIZONTAL_MARGIN, horizontalMargin);
        mModel.set(ModalDialogProperties.VERTICAL_MARGIN, verticalMargin);
        // Clear padding, as the margins will be used instead.
        mModel.set(ModalDialogProperties.PADDING, new Rect());

        // If the dialog is already showing when the insets are applied, request a layout for the
        // margins to take effect immediately.
        if (mDialog.isShowing()) {
            ViewUtils.requestLayout(assumeNonNull(mDialogView), "AppModalPresenter.updateMargins");
        }
    }

    /**
     * Apply padding to ensure the dialog content fits within the system bars. Any margins will be
     * cleared to applying insets multiple times.
     */
    private void updatePaddingForEdgeToEdge() {
        if (mDialog == null) return;
        assert mModel != null;
        assert isEdgeToEdgeActive();

        if (mInsetObserver != null) {
            @Nullable WindowInsetsCompat windowInsets = mInsetObserver.getLastRawWindowInsets();
            if (windowInsets == null) return;

            Insets padding = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars());
            Rect paddingRect = new Rect(padding.left, padding.top, padding.right, padding.bottom);

            mModel.set(ModalDialogProperties.PADDING, paddingRect);
            mModel.set(ModalDialogProperties.HORIZONTAL_MARGIN, 0);
            mModel.set(ModalDialogProperties.VERTICAL_MARGIN, 0);
        }
    }

    private boolean isEdgeToEdgeActive() {
        return mEdgeToEdgeStateSupplier != null && mEdgeToEdgeStateSupplier.get();
    }

    /**
     * Whether the dialog keeps a fixed distance from the app window's left and right edges. On
     * phones, the theme's minimum window width already keeps the window off the edges, and a fixed
     * margin would make the dialog view narrower than its window and background.
     *
     * <p>TODO(crbug.com/552592781): Drop the flag check once ModalDialogUiPolish is removed.
     */
    private boolean hasFixedHorizontalMargin() {
        return !ModalDialogFeatureMap.sModalDialogUiPolish.isEnabled()
                || DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext);
    }

    private boolean isFullScreenDialog(Context context, @Nullable PropertyModel model) {
        assert model != null : "Model should not be null.";
        // Check cached value on whether the dialog is fullscreen or not to keep a consistent value
        // even if its dimensions are changed by the user.
        if (mIsFullscreenDialog != TriState.NOT_SET) {
            return mIsFullscreenDialog == TriState.TRUE;
        }

        int dialogStyle = model.get(ModalDialogProperties.DIALOG_STYLES);

        int screenSize =
                context.getResources().getConfiguration().screenLayout
                        & Configuration.SCREENLAYOUT_SIZE_MASK;
        boolean isFullscreen =
                (dialogStyle == DialogStyles.DIALOG_WHEN_LARGE
                                && screenSize < Configuration.SCREENLAYOUT_SIZE_LARGE)
                        || dialogStyle == DialogStyles.FULLSCREEN_DIALOG
                        || dialogStyle == DialogStyles.FULLSCREEN_DARK_DIALOG;
        mIsFullscreenDialog = TriStateUtils.from(isFullscreen);
        return isFullscreen;
    }

    @VisibleForTesting
    public Window getWindow() {
        Window window = assumeNonNull(mDialog).getWindow();
        assert window != null;
        return window;
    }

    public @Nullable ModalDialogView getDialogViewForTesting() {
        return mDialogView;
    }

    public @Nullable ComponentDialog getDialogForTesting() {
        return mDialog;
    }

    @Nullable OnApplyWindowInsetsListener getWindowInsetsListenerForTesting() {
        return mWindowInsetsListener;
    }
}
