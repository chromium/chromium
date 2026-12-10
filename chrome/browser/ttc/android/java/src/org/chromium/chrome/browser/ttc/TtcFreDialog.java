// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.content.Context;
import android.content.res.Resources;
import android.text.method.LinkMovementMethod;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.browser_ui.widget.RoundedCornerOutlineProvider;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.SimpleModalDialogController;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.text.SpanApplier.SpanInfo;

/**
 * The TTC first run dialog, shown before the first session starts. Accepting it completes the FRE.
 *
 * <p>TODO(crbug.com/575529047): this is a placeholder; the real strings haven't been finalized yet,
 * and a plain icon stands in for the illustration in the mocks.
 *
 * <p>TODO(crbug.com/575965025): the mocks anchor the dialog to the top of the content area,
 * overlapping the toolbar; no Android modal dialog presenter supports that yet, so it's centered.
 */
@NullMarked
class TtcFreDialog {
    private TtcFreDialog() {}

    /**
     * Shows the dialog as a window-modal dialog, so it stays up across tab switches until the user
     * answers it.
     *
     * @param modalDialogManager The window's dialog manager.
     * @param context The window's context, used to inflate the dialog's content.
     * @param onLearnMore Run each time the user activates the "Learn more" link. The dialog stays
     *     up.
     * @param onDismissed Run once the dialog goes away, with whether the user accepted. Declining,
     *     dismissing, or {@link ModalDialogManager#dismissDialog dismissing it programmatically}
     *     all report false.
     * @return The dialog's model, for dismissing it via {@link ModalDialogManager#dismissDialog}.
     */
    static PropertyModel show(
            ModalDialogManager modalDialogManager,
            Context context,
            Runnable onLearnMore,
            Callback<Boolean> onDismissed) {
        ModalDialogProperties.Controller controller =
                new SimpleModalDialogController(
                        modalDialogManager,
                        dismissalCause ->
                                onDismissed.onResult(
                                        dismissalCause
                                                == DialogDismissalCause.POSITIVE_BUTTON_CLICKED));
        Resources resources = context.getResources();
        // The title lives in the custom view rather than in the dialog's TITLE slot so that the
        // icon can sit above it.
        View contentView =
                LayoutInflater.from(context).inflate(R.layout.ttc_fre_dialog, null, false);
        // Clips the card's rows to its rounded corners.
        View card = contentView.findViewById(R.id.ttc_fre_dialog_card);
        card.setOutlineProvider(
                new RoundedCornerOutlineProvider(
                        resources.getDimensionPixelSize(R.dimen.ttc_fre_card_corner_radius)));
        card.setClipToOutline(true);
        TextView disclaimer = contentView.findViewById(R.id.ttc_fre_dialog_disclaimer);
        disclaimer.setText(
                SpanApplier.applySpans(
                        resources.getString(R.string.ttc_fre_dialog_disclaimer),
                        new SpanInfo(
                                "<link>",
                                "</link>",
                                new ChromeClickableSpan(context, v -> onLearnMore.run()))));
        disclaimer.setMovementMethod(LinkMovementMethod.getInstance());
        PropertyModel model =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .with(ModalDialogProperties.CUSTOM_VIEW, contentView)
                        .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true)
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                resources,
                                R.string.ttc_fre_dialog_allow)
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                resources,
                                R.string.cancel)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE)
                        .build();
        modalDialogManager.showDialog(model, ModalDialogManager.ModalDialogType.APP);
        return model;
    }
}
