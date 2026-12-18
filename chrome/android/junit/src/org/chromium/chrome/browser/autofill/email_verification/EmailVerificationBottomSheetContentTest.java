// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.view.View;
import android.widget.ScrollView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link EmailVerificationBottomSheetContent}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class EmailVerificationBottomSheetContentTest {
    private EmailVerificationBottomSheetContent mContent;
    private View mContentView;
    private ScrollView mScrollView;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mContentView = new View(activity);
        mScrollView = new ScrollView(activity);
        mContent = new EmailVerificationBottomSheetContent(mContentView, mScrollView);
    }

    @Test
    public void testContentView() {
        assertEquals(mContentView, mContent.getContentView());
    }

    @Test
    public void testNoToolbarView() {
        assertNull(mContent.getToolbarView());
    }

    @Test
    public void testVerticalScrollOffset() {
        assertEquals(0, mContent.getVerticalScrollOffset());
    }

    @Test
    public void testSwipeToDismissEnabled() {
        assertTrue(mContent.swipeToDismissEnabled());
    }

    @Test
    public void testShowHandlebar() {
        assertTrue(mContent.showHandlebar());
    }

    @Test
    public void testPriority() {
        assertEquals(BottomSheetContent.ContentPriority.HIGH, mContent.getPriority());
    }

    @Test
    public void testFullHeightRatio() {
        assertEquals(
                BottomSheetContent.HeightMode.WRAP_CONTENT,
                mContent.getFullHeightRatio(),
                /* delta= */ 0);
    }

    @Test
    public void testHalfHeightRatio() {
        assertEquals(
                BottomSheetContent.HeightMode.DISABLED,
                mContent.getHalfHeightRatio(),
                /* delta= */ 0);
    }

    @Test
    public void testPeekHeight() {
        assertEquals(BottomSheetContent.HeightMode.DISABLED, mContent.getPeekHeight());
    }

    @Test
    public void testHideOnScroll() {
        assertTrue(mContent.hideOnScroll());
    }

    @Test
    public void testSheetFullHeightAccessibilityString() {
        assertEquals(
                R.string.autofill_email_verification_sheet_full_height,
                mContent.getSheetFullHeightAccessibilityStringId());
    }

    @Test
    public void testSheetClosedAccessibilityString() {
        assertEquals(
                R.string.autofill_email_verification_sheet_closed,
                mContent.getSheetClosedAccessibilityStringId());
    }
}
