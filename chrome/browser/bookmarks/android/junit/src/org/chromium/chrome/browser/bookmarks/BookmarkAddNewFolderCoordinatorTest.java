// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;

import androidx.appcompat.widget.DialogTitle;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link BookmarkAddNewFolderCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkAddNewFolderCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BookmarkModel mBookmarkModel;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private BookmarkId mUserBokmarkId;
    @Mock private BookmarkId mRootFolderId;
    @Mock private BookmarkId mOtherFolderId;
    @Captor private ArgumentCaptor<PropertyModel> mModelCaptor;

    private ActivityController<TestActivity> mActivityController;
    private BookmarkAddNewFolderCoordinator mAddNewFolderCoordinator;
    private Context mContext;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(TestActivity.class);
        mActivityController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        mContext = mActivityController.setup().get();

        // Setup the bookmark model ids/items.
        doReturn(mRootFolderId).when(mBookmarkModel).getRootFolderId();
        doReturn(mOtherFolderId).when(mBookmarkModel).getOtherFolderId();

        mAddNewFolderCoordinator =
                new BookmarkAddNewFolderCoordinator(mContext, mModalDialogManager, mBookmarkModel);
    }

    @After
    public void tearDown() {
        mActivityController.destroy();
    }

    @Test
    public void testAdd() {
        mAddNewFolderCoordinator.show(mUserBokmarkId);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        assertEquals("Add", model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
        assertEquals("Cancel", model.get(ModalDialogProperties.NEGATIVE_BUTTON_TEXT));

        DialogTitle title =
                model.get(ModalDialogProperties.CUSTOM_VIEW).findViewById(R.id.dialog_title);
        assertEquals("Create new folder", title.getText());

        BookmarkTextInputLayout folderTitle =
                model.get(ModalDialogProperties.CUSTOM_VIEW).findViewById(R.id.folder_title);
        folderTitle.getEditText().setText("user folder");

        ModalDialogProperties.Controller dialogController =
                model.get(ModalDialogProperties.CONTROLLER);
        dialogController.onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mBookmarkModel).addFolder(mUserBokmarkId, /* index= */ 0, "user folder");
    }

    @Test
    public void testAdd_rootFolder() {
        mAddNewFolderCoordinator.show(mRootFolderId);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        BookmarkTextInputLayout folderTitle =
                model.get(ModalDialogProperties.CUSTOM_VIEW).findViewById(R.id.folder_title);
        folderTitle.getEditText().setText("user folder");

        ModalDialogProperties.Controller dialogController =
                model.get(ModalDialogProperties.CONTROLLER);
        dialogController.onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mBookmarkModel).addFolder(mOtherFolderId, /* index= */ 0, "user folder");
    }

    @Test
    public void testAdd_enterKey() {
        mAddNewFolderCoordinator.show(mUserBokmarkId);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        BookmarkTextInputLayout folderTitle = customView.findViewById(R.id.folder_title);
        EditText editText = folderTitle.getEditText();

        assertTrue(editText.hasFocus());
        InputMethodManager imm =
                (InputMethodManager) mContext.getSystemService(Context.INPUT_METHOD_SERVICE);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());

        mActivityController.get().setContentView(customView);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());

        mActivityController.windowFocusChanged(/* hasFocus= */ true);
        assertTrue(editText.hasFocus());
        assertTrue(Shadows.shadowOf(imm).isSoftInputVisible());

        // Verify the window focus listener removes itself after showing the keyboard once.
        imm.hideSoftInputFromWindow(editText.getWindowToken(), /* flags= */ 0);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());
        mActivityController.windowFocusChanged(/* hasFocus= */ false);
        mActivityController.windowFocusChanged(/* hasFocus= */ true);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());

        assertEquals(
                EditorInfo.IME_ACTION_DONE, editText.getImeOptions() & EditorInfo.IME_MASK_ACTION);

        assertTrue(
                editText.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER)));
        assertTrue(
                editText.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER)));
        assertEquals(mContext.getString(R.string.bookmark_missing_title), folderTitle.getError());
        assertTrue(editText.hasFocus());
        verify(mBookmarkModel, never())
                .addFolder(/* parent= */ any(), /* index= */ anyInt(), /* title= */ any());
        verify(mModalDialogManager, never())
                .dismissDialog(/* model= */ any(), /* dismissalCause= */ anyInt());

        editText.setText("user folder");
        editText.dispatchKeyEvent(
                new KeyEvent(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_ENTER,
                        /* repeat= */ 0,
                        KeyEvent.META_SHIFT_ON));
        verify(mBookmarkModel, never())
                .addFolder(/* parent= */ any(), /* index= */ anyInt(), /* title= */ any());

        assertTrue(
                editText.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER)));
        assertTrue(
                editText.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER)));
        verify(mBookmarkModel).addFolder(mUserBokmarkId, /* index= */ 0, "user folder");
        verify(mModalDialogManager)
                .dismissDialog(model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }

    @Test
    public void testDismissBeforeWindowFocus_doesNotShowKeyboard() {
        mAddNewFolderCoordinator.show(mUserBokmarkId);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        mActivityController.get().setContentView(customView);

        InputMethodManager imm =
                (InputMethodManager) mContext.getSystemService(Context.INPUT_METHOD_SERVICE);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());

        model.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
        mActivityController.windowFocusChanged(/* hasFocus= */ true);
        assertFalse(Shadows.shadowOf(imm).isSoftInputVisible());
    }

    @Test
    public void testAdd_imeActionDone() {
        mAddNewFolderCoordinator.show(mUserBokmarkId);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        BookmarkTextInputLayout folderTitle =
                model.get(ModalDialogProperties.CUSTOM_VIEW).findViewById(R.id.folder_title);
        EditText editText = folderTitle.getEditText();

        editText.onEditorAction(EditorInfo.IME_ACTION_DONE);
        assertEquals(mContext.getString(R.string.bookmark_missing_title), folderTitle.getError());
        assertTrue(editText.hasFocus());
        verify(mBookmarkModel, never())
                .addFolder(/* parent= */ any(), /* index= */ anyInt(), /* title= */ any());
        verify(mModalDialogManager, never())
                .dismissDialog(/* model= */ any(), /* dismissalCause= */ anyInt());

        editText.setText("user folder");
        editText.onEditorAction(EditorInfo.IME_ACTION_DONE);
        verify(mBookmarkModel).addFolder(mUserBokmarkId, /* index= */ 0, "user folder");
        verify(mModalDialogManager)
                .dismissDialog(model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }
}
