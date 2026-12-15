// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hung_renderer;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonStyles;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;

/** Tab-modal "Page Unresponsive" dialog shown when a foreground renderer hangs. */
@NullMarked
public class HungRendererDialog implements ModalDialogProperties.Controller {
    /** Receives user actions and dismissal notifications from {@link HungRendererDialog}. */
    public interface Delegate {
        /** Called when the user clicks "Wait" to give the renderer more time. */
        void onWait();

        /** Called when the user clicks "Exit page(s)" to terminate the hung renderer. */
        void onExitPages();

        /** Called when the user dismisses the dialog via back press, Escape, or scrim tap. */
        void onUserDismissed();

        /** Called when the dialog is dismissed by tab switch, navigation, or destruction. */
        void onSystemDismissed();
    }

    private final ModalDialogManager mModalDialogManager;
    private @Nullable Delegate mDelegate;
    private @Nullable PropertyModel mDialogModel;

    private HungRendererDialog(ModalDialogManager modalDialogManager, Delegate delegate) {
        mModalDialogManager = modalDialogManager;
        mDelegate = delegate;
    }

    /** Creates and displays a tab-modal hung renderer dialog, or returns null if unavailable. */
    public static @Nullable HungRendererDialog show(
            WindowAndroid windowAndroid,
            Delegate delegate,
            String title,
            String message,
            String waitButtonText,
            String exitButtonText,
            String[] pageTitles,
            @Nullable Bitmap[] pageFavicons) {
        Context context = windowAndroid.getContext().get();
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        if (context == null || modalDialogManager == null) {
            return null;
        }

        HungRendererDialog dialog = new HungRendererDialog(modalDialogManager, delegate);
        dialog.showInternal(
                context, title, message, waitButtonText, exitButtonText, pageTitles, pageFavicons);
        return dialog;
    }

    private void showInternal(
            Context context,
            String title,
            String message,
            String waitButtonText,
            String exitButtonText,
            String[] pageTitles,
            @Nullable Bitmap[] pageFavicons) {
        View contentView = buildContentView(context, message, pageTitles, pageFavicons);
        mDialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, this)
                        .with(ModalDialogProperties.TITLE, title)
                        .with(ModalDialogProperties.CUSTOM_VIEW, contentView)
                        .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true)
                        .with(ModalDialogProperties.POSITIVE_BUTTON_TEXT, waitButtonText)
                        .with(ModalDialogProperties.NEGATIVE_BUTTON_TEXT, exitButtonText)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE)
                        .with(
                                ModalDialogProperties.BUTTON_TAP_PROTECTION_PERIOD_MS,
                                UiUtils.PROMPT_INPUT_PROTECTION_SHORT_DELAY_MS)
                        .build();

        mModalDialogManager.showDialog(mDialogModel, ModalDialogType.TAB);
    }

    private View buildContentView(
            Context context, String message, String[] pageTitles, @Nullable Bitmap[] pageFavicons) {
        LayoutInflater inflater = LayoutInflater.from(context);
        View contentView =
                inflater.inflate(
                        R.layout.hung_renderer_dialog_view,
                        /* root= */ null,
                        /* attachToRoot= */ false);

        TextView messageView = contentView.findViewById(R.id.hung_renderer_message);
        messageView.setText(message);

        LinearLayout pagesList = contentView.findViewById(R.id.hung_renderer_pages_list);
        int count = pageTitles.length;
        for (int i = 0; i < count; i++) {
            View row =
                    inflater.inflate(
                            R.layout.hung_renderer_dialog_row,
                            pagesList,
                            /* attachToRoot= */ false);
            ImageView faviconView = row.findViewById(R.id.hung_renderer_page_favicon);
            Bitmap favicon = i < pageFavicons.length ? pageFavicons[i] : null;
            if (favicon != null) {
                faviconView.setImageBitmap(favicon);
            } else {
                Drawable defaultFavicon =
                        UiUtils.getTintedDrawable(
                                context,
                                R.drawable.ic_globe_24dp,
                                R.color.default_icon_color_tint_list);
                faviconView.setImageDrawable(defaultFavicon);
            }
            TextView titleView = row.findViewById(R.id.hung_renderer_page_title);
            titleView.setText(pageTitles[i]);
            pagesList.addView(row);
        }

        return contentView;
    }

    /** Dismisses the dialog without invoking {@link Delegate} callbacks. */
    public void dismiss() {
        mDelegate = null;
        PropertyModel model = mDialogModel;
        mDialogModel = null;
        if (model != null) {
            mModalDialogManager.dismissDialog(model, DialogDismissalCause.DISMISSED_BY_NATIVE);
        }
    }

    @Override
    public void onClick(PropertyModel model, @ButtonType int buttonType) {
        int dismissalCause =
                buttonType == ButtonType.POSITIVE
                        ? DialogDismissalCause.POSITIVE_BUTTON_CLICKED
                        : DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
        mModalDialogManager.dismissDialog(model, dismissalCause);
    }

    @Override
    public void onDismiss(PropertyModel model, @DialogDismissalCause int dismissalCause) {
        mDialogModel = null;
        Delegate delegate = mDelegate;
        mDelegate = null;
        if (delegate == null) {
            return;
        }

        switch (dismissalCause) {
            case DialogDismissalCause.POSITIVE_BUTTON_CLICKED -> delegate.onWait();
            case DialogDismissalCause.NEGATIVE_BUTTON_CLICKED -> delegate.onExitPages();
            case DialogDismissalCause.NAVIGATE_BACK,
                    DialogDismissalCause.TOUCH_OUTSIDE,
                    DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE ->
                    delegate.onUserDismissed();
            default -> delegate.onSystemDismissed();
        }
    }
}
