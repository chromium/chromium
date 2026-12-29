// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.content.Context;
import android.text.style.ClickableSpan;
import android.view.View;

import org.chromium.base.Callback;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.download.interstitial.NewDownloadTab;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;

/**
 * Dialog for confirming that user want to download a file that already exists on disk, using the
 * default model dialog from ModalDialogManager.
 */
@NullMarked
public class DuplicateDownloadDialog {
    private ModalDialogManager mModalDialogManager;
    private PropertyModel mPropertyModel;

    /**
     * Called to show a warning dialog for duplicate download.
     *
     * @param context Context for showing the dialog.
     * @param modalDialogManager Manager for managing the modal dialog.
     * @param windowAndroid Window showing the dialog, if available.
     * @param filePath Path of the download file.
     * @param pageUrl URL of the page, empty for file downloads.
     * @param totalBytes Total bytes of the file.
     * @param duplicateExists Whether a duplicate download is in progress.
     * @param otrProfileId Off the record profile ID.
     * @param callback Callback to run when confirming the download, true for accept the download,
     *     false otherwise.
     */
    @Initializer
    public void show(
            Context context,
            ModalDialogManager modalDialogManager,
            @Nullable WindowAndroid windowAndroid,
            String filePath,
            String pageUrl,
            long totalBytes,
            boolean duplicateExists,
            @Nullable OtrProfileId otrProfileId,
            Callback<Boolean> callback) {
        var resources = context.getResources();
        mModalDialogManager = modalDialogManager;
        ArrayList<CharSequence> message = new ArrayList<>();
        message.add(
                getClickableSpan(
                        context, filePath, pageUrl, totalBytes, duplicateExists, otrProfileId));
        if (OtrProfileId.isOffTheRecord(otrProfileId)) {
            message.add(resources.getString(R.string.download_location_incognito_warning));
        }

        mPropertyModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(
                                ModalDialogProperties.NAME,
                                ModalDialogManager.DialogName.DUPLICATE_DOWNLOAD_DIALOG)
                        .with(
                                ModalDialogProperties.CONTROLLER,
                                getController(windowAndroid, modalDialogManager, callback))
                        .with(
                                ModalDialogProperties.TITLE,
                                resources,
                                pageUrl.isEmpty()
                                        ? R.string.duplicate_download_dialog_title
                                        : R.string.duplicate_page_download_dialog_title)
                        .with(ModalDialogProperties.MESSAGE_PARAGRAPHS, message)
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                resources,
                                R.string.duplicate_download_dialog_confirm_text)
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                resources,
                                R.string.cancel)
                        .build();

        modalDialogManager.showDialog(mPropertyModel, ModalDialogManager.ModalDialogType.TAB);
    }

    private ModalDialogProperties.Controller getController(
            @Nullable WindowAndroid windowAndroid,
            ModalDialogManager modalDialogManager,
            Callback<Boolean> callback) {
        return new ModalDialogProperties.Controller() {
            @Override
            public void onClick(PropertyModel model, int buttonType) {
                boolean isConfirm = buttonType == ModalDialogProperties.ButtonType.POSITIVE;
                if (callback != null) {
                    callback.onResult(isConfirm);
                }
                modalDialogManager.dismissDialog(
                        model,
                        isConfirm
                                ? DialogDismissalCause.POSITIVE_BUTTON_CLICKED
                                : DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
            }

            @Override
            public void onDismiss(PropertyModel model, int dismissalCause) {
                if (dismissalCause == DialogDismissalCause.POSITIVE_BUTTON_CLICKED) {
                    return;
                }
                if (callback != null
                        && dismissalCause != DialogDismissalCause.NEGATIVE_BUTTON_CLICKED) {
                    callback.onResult(false);
                }
                if (windowAndroid != null) {
                    NewDownloadTab.closeExistingNewDownloadTab(windowAndroid);
                }
            }
        };
    }

    /**
     * Called to close the dialog.
     *
     * @param isOfflinePage Whether this is an offline page download.
     */
    private void closeDialog() {
        mModalDialogManager.dismissDialog(mPropertyModel, DialogDismissalCause.ACTION_ON_CONTENT);
    }

    /**
     * Gets the clickable span to display on the dialog.
     *
     * @param context Context for showing the dialog.
     * @param filePath Path of the download file. Or the actual page URL for offline page download.
     * @param pageUrl URL of the page, formatted for better display and empty for file downloads.
     * @param totalBytes Total bytes of the file.
     * @param duplicateExists Whether a duplicate download is in progress.
     * @param otrProfileId Off the record profile ID.
     */
    private CharSequence getClickableSpan(
            Context context,
            String filePath,
            String pageUrl,
            long totalBytes,
            boolean duplicateExists,
            @Nullable OtrProfileId otrProfileId) {
        if (pageUrl.isEmpty()) {
            DuplicateDownloadClickableSpan span =
                    new DuplicateDownloadClickableSpan(
                            filePath,
                            this::closeDialog,
                            otrProfileId,
                            DownloadOpenSource.DUPLICATE_DOWNLOAD_DIALOG);
            String template = context.getString(R.string.duplicate_download_dialog_text);
            return DownloadUtils.getDownloadMessageText(
                    context, template, filePath, true, totalBytes, span);
        }
        return DownloadUtils.getOfflinePageMessageText(
                context,
                filePath,
                duplicateExists,
                new ClickableSpan() {
                    @Override
                    public void onClick(View view) {
                        closeDialog();
                        DownloadUtils.openPageUrl(context, filePath);
                    }
                });
    }
}
