// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewStub;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.annotation.LayoutRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Base class for creating autofill save card prompts. */
@NullMarked
public abstract class AutofillSaveCardPromptBase implements ModalDialogProperties.Controller {
    protected PropertyModel mDialogModel;
    protected @Nullable ModalDialogManager mModalDialogManager;
    protected Context mContext;
    protected View mDialogView;

    interface AutofillSaveCardPromptBaseDelegate {
        /** Called whenever the dialog is dismissed. */
        void onPromptDismissed();

        /**
         * Called when the dialog is dismissed neither because the user accepted/confirmed the
         * prompt or it was dismissed by native code.
         */
        void onUserDismiss();
    }

    /**
     * @param context The {@link Context} to inflate layout xml.
     * @param contentLayoutId The content of the prompt dialog. Set 0 to make content empty.
     * @param customTitleLayoutId Layout id for a custom title and icon view.
     * @param title Title of the prompt dialog.
     * @param titleIcon Icon near the title. Set 0 to ignore this icon.
     * @param confirmButtonLabel The text of confirm button.
     */
    protected AutofillSaveCardPromptBase(
            Context context,
            @LayoutRes int contentLayoutId,
            @LayoutRes int customTitleLayoutId,
            String title,
            @DrawableRes int titleIcon,
            String confirmButtonLabel) {
        LayoutInflater inflater = LayoutInflater.from(context);
        mDialogView = inflater.inflate(R.layout.autofill_save_card_base_layout, null);
        boolean useCustomTitleView = customTitleLayoutId != Resources.ID_NULL;

        if (useCustomTitleView) {
            ViewStub stub = mDialogView.findViewById(R.id.title_with_icon_stub);
            stub.setLayoutResource(customTitleLayoutId);
            stub.inflate();
        }

        if (contentLayoutId != 0) {
            ViewStub stub = mDialogView.findViewById(R.id.autofill_save_card_content_stub);
            stub.setLayoutResource(contentLayoutId);
            stub.inflate();
        }

        PropertyModel.Builder builder =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, this)
                        .with(ModalDialogProperties.CUSTOM_VIEW, mDialogView)
                        .with(ModalDialogProperties.POSITIVE_BUTTON_TEXT, confirmButtonLabel)
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                context.getResources(),
                                R.string.cancel)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, false)
                        .with(ModalDialogProperties.POSITIVE_BUTTON_DISABLED, true)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles
                                        .PRIMARY_OUTLINE_NEGATIVE_OUTLINE);

        updateTitleView(useCustomTitleView, title, titleIcon, builder, context);
        mDialogModel = builder.build();
        mContext = context;
    }

    /**
     * Show the dialog.
     *
     * @param activity The current activity, used for context. When null, the method does nothing.
     * @param modalDialogManager Used to display modal dialogs. When null, the method does nothing.
     */
    public final void show(
            @Nullable Activity activity, @Nullable ModalDialogManager modalDialogManager) {
        if (activity == null || modalDialogManager == null) return;

        mContext = activity;
        mModalDialogManager = modalDialogManager;
        mModalDialogManager.showDialog(mDialogModel, ModalDialogManager.ModalDialogType.APP);
    }

    /**
     * Updates the title and icon view. If `useCustomTitleView` is true, sets title and icon in the
     * customView otherwise uses PropertyModel.Builder for title and icon.
     *
     * @param useCustomTitleView Indicates true/false to use custom title view.
     * @param title Title of the prompt dialog.
     * @param titleIcon Icon near the title.
     * @param builder The PropertyModel.Builder instance.
     * @param context The {@link Context} to inflate layout xml.
     */
    private void updateTitleView(
            boolean useCustomTitleView,
            String title,
            @DrawableRes int titleIcon,
            PropertyModel.Builder builder,
            Context context) {
        if (useCustomTitleView) {
            TextView titleView = mDialogView.findViewById(R.id.title);
            titleView.setText(title);

            if (titleIcon != Resources.ID_NULL) {
                ImageView iconView = mDialogView.findViewById(R.id.title_icon);
                iconView.setImageResource(titleIcon);
            } else {
                mDialogView.findViewById(R.id.title_icon).setVisibility(View.GONE);
            }
        } else {
            builder.with(ModalDialogProperties.TITLE, title);
            if (titleIcon != Resources.ID_NULL) {
                builder.with(ModalDialogProperties.TITLE_ICON, context, titleIcon);
            }
        }
    }

    public void dismiss(@DialogDismissalCause int dismissalCause) {
        if (mModalDialogManager != null) {
            mModalDialogManager.dismissDialog(mDialogModel, dismissalCause);
        }
    }
}
