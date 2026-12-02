// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;

/** Unit tests for {@link BookmarkTextInputLayout}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkTextInputLayoutTest {
    private BookmarkTextInputLayout mBookmarkTextInputLayout;

    @Before
    public void setUp() {
        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);

        View customView =
                LayoutInflater.from(context)
                        .inflate(R.layout.bookmark_add_new_folder_input_layout, /* root= */ null);
        mBookmarkTextInputLayout = customView.findViewById(R.id.folder_title);
    }

    @Test
    public void testValidate() {
        mBookmarkTextInputLayout.getEditText().setText("test");
        assertTrue(mBookmarkTextInputLayout.validate());
        assertFalse(mBookmarkTextInputLayout.isErrorEnabled());
        assertNull(mBookmarkTextInputLayout.getError());
    }

    @Test
    public void testValidate_empty() {
        String expectedError =
                mBookmarkTextInputLayout.getContext().getString(R.string.bookmark_missing_title);

        assertFalse(mBookmarkTextInputLayout.validate());
        assertTrue(mBookmarkTextInputLayout.isErrorEnabled());
        assertEquals(expectedError, mBookmarkTextInputLayout.getError());

        // Typing non-empty text clears the active empty error via EmptyTextWatcher.
        mBookmarkTextInputLayout.getEditText().setText("test");
        assertFalse(mBookmarkTextInputLayout.isErrorEnabled());
        assertNull(mBookmarkTextInputLayout.getError());

        // Whitespace-only input is trimmed and treated as empty.
        mBookmarkTextInputLayout.getEditText().setText("   ");
        assertFalse(mBookmarkTextInputLayout.validate());
        assertTrue(mBookmarkTextInputLayout.isErrorEnabled());
        assertEquals(expectedError, mBookmarkTextInputLayout.getError());
    }
}
