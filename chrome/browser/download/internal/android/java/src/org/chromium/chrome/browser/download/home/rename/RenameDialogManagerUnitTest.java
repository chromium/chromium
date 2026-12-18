// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.rename;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.EditText;
import android.widget.TextView;

import androidx.activity.ComponentDialog;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.components.offline_items_collection.RenameResult;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for {@link RenameDialogManager}. Drives the rename flow through a real {@link
 * ModalDialogManager} and the real dialog views, and checks which dialog is showing and what the
 * backend is asked to do.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class RenameDialogManagerUnitTest {
    private static final String ORIGINAL_NAME = "photo.jpg";

    /** Records the rename attempts and lets the test reply to them. */
    private static class FakeRenameCallback implements RenameDialogManager.RenameCallback {
        final List<String> mAttemptedNames = new ArrayList<>();
        Callback<Integer> mPendingResult;

        @Override
        public void attemptRename(String name, Callback<Integer> callback) {
            mAttemptedNames.add(name);
            mPendingResult = callback;
        }

        void reply(@RenameResult int result) {
            Callback<Integer> callback = mPendingResult;
            mPendingResult = null;
            callback.onResult(result);
        }
    }

    private Context mContext;
    private ModalDialogManager mModalDialogManager;
    private RenameDialogManager mRenameDialogManager;
    private final FakeRenameCallback mRenameCallback = new FakeRenameCallback();

    @Before
    public void setUp() {
        // Mirrors the native contract: the extension includes the leading separator.
        RenameUtilsJni.setInstanceForTesting(
                fileName -> {
                    int dot = fileName.lastIndexOf('.');
                    return dot <= 0 ? "" : fileName.substring(dot);
                });
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mModalDialogManager =
                new ModalDialogManager(
                        new ModalDialogManager.Presenter() {
                            @Override
                            protected void addDialogView(
                                    PropertyModel model,
                                    Callback<ComponentDialog> onDialogCreatedCallback,
                                    Callback<View> onDialogShownCallback) {}

                            @Override
                            protected void removeDialogView(PropertyModel model) {}
                        },
                        ModalDialogType.APP);
        mRenameDialogManager = new RenameDialogManager(mContext, mModalDialogManager);
    }

    @Test
    public void testStartRename_showsRenameDialogWithOriginalName() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);

        assertRenameDialogShowing();
        assertEquals(ORIGINAL_NAME, getFileNameView().getText().toString());
        assertEquals(View.GONE, getErrorMessageView().getVisibility());
    }

    @Test
    public void testSubmitUnchangedName_dismissesWithoutRenaming() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);

        clickPositive();

        assertNull(mModalDialogManager.getCurrentDialogForTest());
        assertTrue(mRenameCallback.mAttemptedNames.isEmpty());
    }

    @Test
    public void testCancelRenameDialog_dismissesWithoutRenaming() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("other.jpg");

        clickNegative();

        assertNull(mModalDialogManager.getCurrentDialogForTest());
        assertTrue(mRenameCallback.mAttemptedNames.isEmpty());
    }

    @Test
    public void testSubmitNewNameSameExtension_successDismissesDialog() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("holiday.jpg");

        clickPositive();
        assertEquals(List.of("holiday.jpg"), mRenameCallback.mAttemptedNames);
        // The dialog stays up until the backend replies.
        assertRenameDialogShowing();

        mRenameCallback.reply(RenameResult.SUCCESS);
        assertNull(mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testExtensionCaseChangeIsNotTreatedAsExtensionChange() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("holiday.JPG");

        clickPositive();

        assertEquals(List.of("holiday.JPG"), mRenameCallback.mAttemptedNames);
        assertRenameDialogShowing();
    }

    @Test
    public void testSubmitNewNameSameExtension_failureShowsErrorInRenameDialog() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("taken.jpg");

        clickPositive();
        mRenameCallback.reply(RenameResult.FAILURE_NAME_CONFLICT);

        assertRenameDialogShowing();
        assertEquals("taken.jpg", getFileNameView().getText().toString());
        assertEquals(View.VISIBLE, getErrorMessageView().getVisibility());
        assertEquals(
                mContext.getString(R.string.rename_failure_name_conflict),
                getErrorMessageView().getText().toString());

        // A retry after the error still goes through to the backend.
        getFileNameView().setText("free.jpg");
        clickPositive();
        assertEquals(List.of("taken.jpg", "free.jpg"), mRenameCallback.mAttemptedNames);
        mRenameCallback.reply(RenameResult.SUCCESS);
        assertNull(mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testChangeExtension_asksForConfirmationBeforeRenaming() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("photo.png");

        clickPositive();

        assertExtensionDialogShowing();
        assertTrue(mRenameCallback.mAttemptedNames.isEmpty());
    }

    @Test
    public void testChangeExtension_confirmAndSucceedDismissesEverything() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("photo.png");
        clickPositive();

        clickPositive();
        assertEquals(List.of("photo.png"), mRenameCallback.mAttemptedNames);

        mRenameCallback.reply(RenameResult.SUCCESS);
        assertNull(mModalDialogManager.getCurrentDialogForTest());
        assertTrue(
                mModalDialogManager.getPendingDialogsForTest(ModalDialogType.APP) == null
                        || mModalDialogManager
                                .getPendingDialogsForTest(ModalDialogType.APP)
                                .isEmpty());
    }

    @Test
    public void testChangeExtension_confirmAndFailReturnsToRenameDialogWithError() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("photo.png");
        clickPositive();
        clickPositive();

        mRenameCallback.reply(RenameResult.FAILURE_NAME_TOO_LONG);

        assertRenameDialogShowing();
        assertEquals("photo.png", getFileNameView().getText().toString());
        assertEquals(View.VISIBLE, getErrorMessageView().getVisibility());
        assertEquals(
                mContext.getString(R.string.rename_failure_name_too_long),
                getErrorMessageView().getText().toString());
    }

    @Test
    public void testChangeExtension_cancelReturnsToRenameDialogWithAttemptedName() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("photo.png");
        clickPositive();

        clickNegative();

        assertRenameDialogShowing();
        assertEquals("photo.png", getFileNameView().getText().toString());
        assertEquals(View.GONE, getErrorMessageView().getVisibility());
        assertTrue(mRenameCallback.mAttemptedNames.isEmpty());
    }

    @Test
    public void testChangeExtension_backPressReturnsToRenameDialog() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        getFileNameView().setText("photo.png");
        clickPositive();
        assertExtensionDialogShowing();

        mModalDialogManager.dismissDialog(
                mModalDialogManager.getCurrentDialogForTest(),
                DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

        assertRenameDialogShowing();
        assertEquals("photo.png", getFileNameView().getText().toString());
        assertTrue(mRenameCallback.mAttemptedNames.isEmpty());
    }

    @Test
    public void testDestroy_dismissesShowingDialog() {
        mRenameDialogManager.startRename(ORIGINAL_NAME, mRenameCallback);
        assertRenameDialogShowing();

        mRenameDialogManager.destroy();

        assertNull(mModalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testDisableNativeForTesting_resetsAfterHooks() {
        RenameUtils.disableNativeForTesting();
        // FileUtils.getExtension omits the leading dot, unlike the native stub in setUp().
        assertEquals("jpg", RenameUtils.getFileExtension(ORIGINAL_NAME));

        try {
            ResettersForTesting.afterHooksDidExecute();
        } finally {
            ResettersForTesting.beforeHooksWillExecute();
        }

        RenameUtilsJni.setInstanceForTesting(fileName -> ".from-jni");
        assertEquals(".from-jni", RenameUtils.getFileExtension(ORIGINAL_NAME));
    }

    private PropertyModel currentDialog() {
        PropertyModel model = mModalDialogManager.getCurrentDialogForTest();
        assertNotNull("No dialog is showing", model);
        return model;
    }

    private void assertRenameDialogShowing() {
        assertEquals(
                mContext.getString(R.string.rename),
                currentDialog().get(ModalDialogProperties.TITLE));
        assertTrue(
                currentDialog().get(ModalDialogProperties.CUSTOM_VIEW)
                        instanceof RenameDialogCustomView);
    }

    private void assertExtensionDialogShowing() {
        assertEquals(
                mContext.getString(R.string.rename_extension_confirmation),
                currentDialog().get(ModalDialogProperties.TITLE));
        assertFalse(
                currentDialog().get(ModalDialogProperties.CUSTOM_VIEW)
                        instanceof RenameDialogCustomView);
    }

    private RenameDialogCustomView getRenameView() {
        return (RenameDialogCustomView) currentDialog().get(ModalDialogProperties.CUSTOM_VIEW);
    }

    private EditText getFileNameView() {
        return getRenameView().findViewById(R.id.file_name);
    }

    private TextView getErrorMessageView() {
        return getRenameView().findViewById(R.id.error_message);
    }

    private void clickPositive() {
        PropertyModel model = currentDialog();
        model.get(ModalDialogProperties.CONTROLLER)
                .onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
    }

    private void clickNegative() {
        PropertyModel model = currentDialog();
        model.get(ModalDialogProperties.CONTROLLER)
                .onClick(model, ModalDialogProperties.ButtonType.NEGATIVE);
    }
}
