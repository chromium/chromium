// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewTreeObserver.OnWindowFocusChangeListener;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;

import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Class for showing a dialog to add a new folder. */
@NullMarked
public class BookmarkAddNewFolderCoordinator {
    private final Context mContext;
    private final ModalDialogManager mModalDialogManager;
    private final BookmarkModel mBookmarkModel;

    /**
     * @param context The android context from which this is being called.
     * @param modalDialogManager The manager for modal dialogs.
     * @param bookmarkModel The underlying bookmark model.
     */
    public BookmarkAddNewFolderCoordinator(
            Context context, ModalDialogManager modalDialogManager, BookmarkModel bookmarkModel) {
        mContext = context;
        mModalDialogManager = modalDialogManager;
        mBookmarkModel = bookmarkModel;
    }

    /**
     * Show the dialog for the given parent. If the parent is the root, then the folder will be
     * created under "other bookmarks".
     */
    public void show(BookmarkId parent) {
        View customView =
                LayoutInflater.from(mContext)
                        .inflate(R.layout.bookmark_add_new_folder_input_layout, /* root= */ null);
        BookmarkTextInputLayout folderTitle = customView.findViewById(R.id.folder_title);
        EditText folderTitleEditText = assertNonNull(folderTitle.getEditText());
        OnWindowFocusChangeListener windowFocusChangeListener =
                new OnWindowFocusChangeListener() {
                    @Override
                    public void onWindowFocusChanged(boolean hasFocus) {
                        if (!hasFocus) return;
                        folderTitleEditText.requestFocus();
                        KeyboardUtils.showKeyboard(folderTitleEditText);
                        folderTitleEditText
                                .getViewTreeObserver()
                                .removeOnWindowFocusChangeListener(this);
                    }
                };

        ModalDialogProperties.Controller dialogController =
                new ModalDialogProperties.Controller() {
                    @Override
                    public void onClick(PropertyModel model, int buttonType) {
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE
                                && !folderTitle.validate()) {
                            folderTitle.requestFocus();
                            return;
                        }

                        final @DialogDismissalCause int cause;
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                            addFolder(parent, folderTitle.getTrimmedText());
                            cause = DialogDismissalCause.POSITIVE_BUTTON_CLICKED;
                        } else {
                            cause = DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
                        }

                        mModalDialogManager.dismissDialog(model, cause);
                    }

                    @Override
                    public void onDismiss(PropertyModel model, int dismissalCause) {
                        folderTitleEditText
                                .getViewTreeObserver()
                                .removeOnWindowFocusChangeListener(windowFocusChangeListener);
                    }
                };

        Resources res = mContext.getResources();
        PropertyModel model =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, dialogController)
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                res.getString(R.string.app_banner_add))
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                res.getString(R.string.cancel))
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE)
                        .with(ModalDialogProperties.CUSTOM_VIEW, customView)
                        .build();

        // On Android 17+, physical Enter dispatches IME_ACTION_DONE with a non-null KeyEvent on
        // both ACTION_DOWN and ACTION_UP; submit only on ACTION_DOWN and consume ACTION_UP.
        folderTitleEditText.setOnEditorActionListener(
                (view, actionId, event) -> {
                    if (event == null) {
                        if (actionId == EditorInfo.IME_ACTION_DONE) {
                            dialogController.onClick(
                                    model, ModalDialogProperties.ButtonType.POSITIVE);
                            return true;
                        }
                        return false;
                    }
                    if (KeyNavigationUtil.isEnter(event) && event.hasNoModifiers()) {
                        if (KeyNavigationUtil.isActionDown(event)) {
                            dialogController.onClick(
                                    model, ModalDialogProperties.ButtonType.POSITIVE);
                        }
                        return true;
                    }
                    return false;
                });

        mModalDialogManager.showDialog(model, ModalDialogType.APP);
        folderTitleEditText.requestFocus();
        if (folderTitleEditText.hasWindowFocus()) {
            KeyboardUtils.showKeyboard(folderTitleEditText);
        } else {
            folderTitleEditText
                    .getViewTreeObserver()
                    .addOnWindowFocusChangeListener(windowFocusChangeListener);
        }
    }

    private void addFolder(BookmarkId parent, String title) {
        mBookmarkModel.addFolder(
                parent.equals(mBookmarkModel.getRootFolderId())
                        ? mBookmarkModel.getOtherFolderId()
                        : parent,
                /* index= */ 0,
                title);
    }
}
