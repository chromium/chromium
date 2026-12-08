// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.view.View;
import android.widget.ImageView;

import androidx.annotation.LayoutRes;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.AddAccountRowProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Unit tests for {@link AddAccountRowViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AddAccountRowViewBinderTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mAddAccountRunnable;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testEnabledRow_bottomSheet() {
        checkEnabledRow(R.layout.account_picker_bottom_sheet_new_account_row);
    }

    @Test
    public void testEnabledRow_dialog() {
        checkEnabledRow(R.layout.account_picker_dialog_new_account_row);
    }

    @Test
    public void testDisabledRow_bottomSheet() {
        checkDisabledRow(R.layout.account_picker_bottom_sheet_new_account_row);
    }

    @Test
    public void testDisabledRow_dialog() {
        checkDisabledRow(R.layout.account_picker_dialog_new_account_row);
    }

    private void checkEnabledRow(@LayoutRes int layout) {
        final View row = mActivity.getLayoutInflater().inflate(layout, null);
        // The row is bound as disabled first, to check that the binder restores a recycled view.
        bind(row, /* isEnabled= */ false);

        bind(row, /* isEnabled= */ true);

        assertTrue(row.isEnabled());
        assertTrue(row.findViewById(R.id.account_picker_add_account_text).isEnabled());
        assertNotEquals(R.drawable.ic_domain, getShownIconId(row));
        assertEquals(
                View.GONE,
                row.findViewById(R.id.account_picker_add_account_disabled_text).getVisibility());
        row.performClick();
        verify(mAddAccountRunnable).run();
    }

    private void checkDisabledRow(@LayoutRes int layout) {
        final View row = mActivity.getLayoutInflater().inflate(layout, null);
        // The row is bound as enabled first, to check that the binder updates a recycled view.
        bind(row, /* isEnabled= */ true);

        bind(row, /* isEnabled= */ false);

        assertFalse(row.isEnabled());
        assertFalse(row.findViewById(R.id.account_picker_add_account_text).isEnabled());
        assertEquals(R.drawable.ic_domain, getShownIconId(row));
        assertEquals(
                View.VISIBLE,
                row.findViewById(R.id.account_picker_add_account_disabled_text).getVisibility());
        // A click that doesn't come from a tap, for example from an accessibility service, is
        // ignored too.
        row.performClick();
        verify(mAddAccountRunnable, never()).run();
    }

    private void bind(View row, boolean isEnabled) {
        final PropertyModel model =
                AddAccountRowProperties.createModel(mAddAccountRunnable, isEnabled);
        PropertyModelChangeProcessor.create(model, row, new AddAccountRowViewBinder());
    }

    /** Returns the resource of the drawable that the icon's state list currently shows. */
    private static int getShownIconId(View row) {
        final ImageView icon = row.findViewById(R.id.account_picker_add_account_icon);
        return shadowOf(icon.getDrawable().getCurrent()).getCreatedFromResId();
    }
}
