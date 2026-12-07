// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.rename;

import static org.junit.Assert.assertEquals;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.EditText;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.components.offline_items_collection.RenameResult;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link RenameDialogCustomView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RenameDialogCustomViewUnitTest {
    private Context mContext;
    private RenameDialogCustomView mView;
    private EditText mFileName;
    private TextView mErrorMessage;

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
        mView =
                (RenameDialogCustomView)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.download_rename_custom_dialog, null);
        mFileName = mView.findViewById(R.id.file_name);
        mErrorMessage = mView.findViewById(R.id.error_message);
    }

    @Test
    public void testInitializeView_showsNameAndHidesError() {
        mView.initializeView("report.pdf");

        assertEquals("report.pdf", mView.getTargetName());
        assertEquals("report.pdf", mFileName.getText().toString());
        assertEquals(View.GONE, mErrorMessage.getVisibility());
    }

    @Test
    public void testInitializeView_emptyNameKeepsPreviousText() {
        mView.initializeView("report.pdf");
        mView.initializeView("");

        assertEquals("report.pdf", mView.getTargetName());
    }

    @Test
    public void testFocus_selectsNameWithoutExtension() {
        mView.initializeView("report.pdf");

        focusFileName();

        assertEquals(0, mFileName.getSelectionStart());
        assertEquals("report".length(), mFileName.getSelectionEnd());
    }

    @Test
    public void testFocus_selectsAllWhenThereIsNoExtension() {
        mView.initializeView("README");

        focusFileName();

        assertEquals(0, mFileName.getSelectionStart());
        assertEquals("README".length(), mFileName.getSelectionEnd());
    }

    @Test
    public void testFocusLost_doesNotChangeSelection() {
        mView.initializeView("report.pdf");
        mFileName.setSelection(2);

        mFileName.getOnFocusChangeListener().onFocusChange(mFileName, false);

        assertEquals(2, mFileName.getSelectionStart());
        assertEquals(2, mFileName.getSelectionEnd());
    }

    @Test
    public void testUpdateToErrorView_showsMessageForEachFailure() {
        assertErrorMessage(
                RenameResult.FAILURE_NAME_CONFLICT, R.string.rename_failure_name_conflict);
        assertErrorMessage(
                RenameResult.FAILURE_NAME_TOO_LONG, R.string.rename_failure_name_too_long);
        assertErrorMessage(RenameResult.FAILURE_NAME_INVALID, R.string.rename_failure_name_invalid);
        assertErrorMessage(RenameResult.FAILURE_UNAVAILABLE, R.string.rename_failure_unavailable);
    }

    @Test
    public void testUpdateToErrorView_successIsIgnored() {
        mView.initializeView("report.pdf");

        mView.updateToErrorView("other.pdf", RenameResult.SUCCESS);

        assertEquals("report.pdf", mView.getTargetName());
        assertEquals(View.GONE, mErrorMessage.getVisibility());
    }

    @Test
    public void testInitializeView_clearsPreviousError() {
        mView.updateToErrorView("taken.pdf", RenameResult.FAILURE_NAME_CONFLICT);
        assertEquals(View.VISIBLE, mErrorMessage.getVisibility());

        mView.initializeView("taken.pdf");
        assertEquals(View.GONE, mErrorMessage.getVisibility());
    }

    @Test
    public void testEmptyInputObserver_reportsWhenNameBecomesEmpty() {
        List<Boolean> results = new ArrayList<>();
        mView.setEmptyInputObserver(results::add);

        mFileName.setText("a.txt");
        mFileName.setText("");
        mFileName.setText("b.txt");

        assertEquals(List.of(false, true, false), results);
    }

    @Test
    public void testEmptyInputObserver_notRequired() {
        // Editing without an observer must not crash.
        mFileName.setText("");
        assertEquals("", mView.getTargetName());
    }

    private void assertErrorMessage(@RenameResult int result, int expectedStringId) {
        mView.initializeView("original.pdf");

        mView.updateToErrorView("suggested.pdf", result);

        assertEquals("suggested.pdf", mView.getTargetName());
        assertEquals(View.VISIBLE, mErrorMessage.getVisibility());
        assertEquals(mContext.getString(expectedStringId), mErrorMessage.getText().toString());
    }

    private void focusFileName() {
        mFileName.getOnFocusChangeListener().onFocusChange(mFileName, true);
    }
}
