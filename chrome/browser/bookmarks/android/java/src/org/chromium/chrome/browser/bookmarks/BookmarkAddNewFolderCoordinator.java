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
import org.chromium.build.annotations.Nullable;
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
    public void show(@Nullable BookmarkId parent) {
        BookmarkId targetParent = resolveTargetParent(parent);
        if (targetParent == null) return;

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

        class DialogLifecycle extends BookmarkModelObserver
                implements ModalDialogProperties.Controller {
            private @Nullable PropertyModel mDialogModel;

            void attach(PropertyModel dialogModel) {
                mDialogModel = dialogModel;
                mBookmarkModel.addObserver(this);
            }

            @Override
            public void bookmarkModelChanged() {
                if (BookmarkUtils.canAddFolderToParent(mBookmarkModel, targetParent)) {
                    return;
                }
                mBookmarkModel.removeObserver(this);
                PropertyModel dialogModel = mDialogModel;
                mDialogModel = null;
                if (dialogModel != null) {
                    mModalDialogManager.dismissDialog(
                            dialogModel, DialogDismissalCause.ACTION_ON_DIALOG_NOT_POSSIBLE);
                }
            }

            @Override
            public void onClick(PropertyModel model, int buttonType) {
                if (mDialogModel == null) return;
                if (buttonType == ModalDialogProperties.ButtonType.POSITIVE
                        && !folderTitle.validate()) {
                    folderTitle.requestFocus();
                    return;
                }

                mDialogModel = null;
                final @DialogDismissalCause int cause;
                if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                    mBookmarkModel.removeObserver(this);
                    if (BookmarkUtils.canAddFolderToParent(mBookmarkModel, targetParent)) {
                        mBookmarkModel.addFolder(
                                targetParent, /* index= */ 0, folderTitle.getTrimmedText());
                        cause = DialogDismissalCause.POSITIVE_BUTTON_CLICKED;
                    } else {
                        cause = DialogDismissalCause.ACTION_ON_DIALOG_NOT_POSSIBLE;
                    }
                } else {
                    cause = DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
                }

                mModalDialogManager.dismissDialog(model, cause);
            }

            @Override
            public void onDismiss(PropertyModel model, int dismissalCause) {
                mDialogModel = null;
                mBookmarkModel.removeObserver(this);
                folderTitleEditText
                        .getViewTreeObserver()
                        .removeOnWindowFocusChangeListener(windowFocusChangeListener);
            }
        }
        DialogLifecycle dialogLifecycle = new DialogLifecycle();

        Resources res = mContext.getResources();
        PropertyModel model =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, dialogLifecycle)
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
                            dialogLifecycle.onClick(
                                    model, ModalDialogProperties.ButtonType.POSITIVE);
                            return true;
                        }
                        return false;
                    }
                    if (KeyNavigationUtil.isEnter(event) && event.hasNoModifiers()) {
                        if (KeyNavigationUtil.isActionDown(event)) {
                            dialogLifecycle.onClick(
                                    model, ModalDialogProperties.ButtonType.POSITIVE);
                        }
                        return true;
                    }
                    return false;
                });

        dialogLifecycle.attach(model);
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

    private @Nullable BookmarkId resolveTargetParent(@Nullable BookmarkId parent) {
        if (parent == null || !mBookmarkModel.isBookmarkModelLoaded()) {
            return null;
        }
        BookmarkId targetParent =
                parent.equals(mBookmarkModel.getRootFolderId())
                        ? mBookmarkModel.getOtherFolderId()
                        : parent;
        return BookmarkUtils.canAddFolderToParent(mBookmarkModel, targetParent)
                ? targetParent
                : null;
    }
}
