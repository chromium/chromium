// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.ImageView.ScaleType;
import android.widget.TextView;

import androidx.annotation.LayoutRes;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;

/**
 * Layout and touch-target tests for desktop bookmark dialog headers in {@code
 * bookmark_edit_desktop.xml} and {@code bookmark_folder_picker_desktop.xml}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkDesktopDialogHeaderTest {
    private static final int DIALOG_WIDTH_DP = 560;

    private Context mThemedContext;
    private int mMinTouchTargetPx;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        // ConstraintLayout#isRtl() requires FLAG_SUPPORTS_RTL on ApplicationInfo, which the
        // chrome_junit_tests manifest omits.
        activity.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        mThemedContext = new ContextThemeWrapper(activity, R.style.Theme_Chromium_DialogWhenLarge);
        mThemedContext
                .getTheme()
                .applyStyle(
                        R.style.ThemeOverlay_Chromium_DialogWhenLarge_ContentWrapping,
                        /* force= */ true);
        mMinTouchTargetPx =
                mThemedContext.getResources().getDimensionPixelSize(R.dimen.min_touch_target_size);
    }

    @Test
    public void testEditDialogHeaderTouchTargetAndAlignment_ltr() {
        ViewGroup root =
                inflateAndLayout(R.layout.bookmark_edit_desktop, View.LAYOUT_DIRECTION_LTR);
        TextView title = root.findViewById(R.id.title);
        ImageView closeButton = root.findViewById(R.id.close_button);
        View scrollView = root.findViewById(R.id.scroll_view);

        title.setText("Edit bookmark");
        measureAndLayout(root);

        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, closeButton);
        assertTrue(
                "Title should end before close button", title.getRight() <= closeButton.getLeft());
        assertTrue(
                "Close button should not overlap scroll view",
                closeButton.getBottom() <= scrollView.getTop());
    }

    @Test
    public void testEditDialogHeaderTouchTargetAndAlignment_rtl() {
        ViewGroup root =
                inflateAndLayout(R.layout.bookmark_edit_desktop, View.LAYOUT_DIRECTION_RTL);
        TextView title = root.findViewById(R.id.title);
        ImageView closeButton = root.findViewById(R.id.close_button);
        View scrollView = root.findViewById(R.id.scroll_view);

        title.setText("Edit bookmark");
        measureAndLayout(root);

        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, closeButton);
        assertTrue(
                "Close button should appear to the left of title in RTL",
                closeButton.getRight() <= title.getLeft());
        assertTrue(
                "Close button should not overlap scroll view",
                closeButton.getBottom() <= scrollView.getTop());
    }

    @Test
    public void testFolderPickerHeaderTouchTargetsAndAlignment_ltr() {
        ViewGroup root =
                inflateAndLayout(
                        R.layout.bookmark_folder_picker_desktop, View.LAYOUT_DIRECTION_LTR);
        ImageView backButton = root.findViewById(R.id.back_button);
        TextView title = root.findViewById(R.id.title);
        ImageView closeButton = root.findViewById(R.id.close_button);
        View recyclerView = root.findViewById(R.id.folder_recycler_view);

        // Verify root state with back_button GONE aligns title flush with recyclerView.
        assertEquals(View.GONE, backButton.getVisibility());
        assertEquals(recyclerView.getLeft(), title.getLeft());
        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, closeButton);
        assertTrue(
                "Close button should not overlap recycler view",
                closeButton.getBottom() <= recyclerView.getTop());

        // Verify subfolder/child-dialog state with back_button VISIBLE.
        backButton.setVisibility(View.VISIBLE);
        title.setText("Choose another folder");
        measureAndLayout(root);

        assertHeaderButtonMeetsTouchTarget(backButton);
        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, backButton);
        assertWithinRootBounds(root, closeButton);
        assertTrue("Back button should end before title", backButton.getRight() <= title.getLeft());
        assertTrue(
                "Title should end before close button", title.getRight() <= closeButton.getLeft());
        assertTrue(
                "Back button should not overlap recycler view",
                backButton.getBottom() <= recyclerView.getTop());
        assertTrue(
                "Close button should not overlap recycler view",
                closeButton.getBottom() <= recyclerView.getTop());
    }

    @Test
    public void testFolderPickerHeaderTouchTargetsAndAlignment_rtl() {
        ViewGroup root =
                inflateAndLayout(
                        R.layout.bookmark_folder_picker_desktop, View.LAYOUT_DIRECTION_RTL);
        ImageView backButton = root.findViewById(R.id.back_button);
        TextView title = root.findViewById(R.id.title);
        ImageView closeButton = root.findViewById(R.id.close_button);
        View recyclerView = root.findViewById(R.id.folder_recycler_view);

        // Verify root state with back_button GONE aligns title flush with recyclerView in RTL.
        assertEquals(View.GONE, backButton.getVisibility());
        assertEquals(recyclerView.getRight(), title.getRight());
        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, closeButton);

        backButton.setVisibility(View.VISIBLE);
        title.setText("Choose another folder");
        measureAndLayout(root);

        assertHeaderButtonMeetsTouchTarget(backButton);
        assertHeaderButtonMeetsTouchTarget(closeButton);
        assertWithinRootBounds(root, backButton);
        assertWithinRootBounds(root, closeButton);
        assertTrue(
                "Close button should appear to the left of title in RTL",
                closeButton.getRight() <= title.getLeft());
        assertTrue(
                "Title should appear to the left of back button in RTL",
                title.getRight() <= backButton.getLeft());
        assertTrue(
                "Back button should not overlap recycler view",
                backButton.getBottom() <= recyclerView.getTop());
        assertTrue(
                "Close button should not overlap recycler view",
                closeButton.getBottom() <= recyclerView.getTop());
    }

    private ViewGroup inflateAndLayout(@LayoutRes int layoutId, int layoutDirection) {
        ViewGroup root =
                (ViewGroup) LayoutInflater.from(mThemedContext).inflate(layoutId, /* root= */ null);
        root.setLayoutDirection(layoutDirection);
        measureAndLayout(root);
        return root;
    }

    private void measureAndLayout(ViewGroup root) {
        float density = mThemedContext.getResources().getDisplayMetrics().density;
        int widthPx = Math.round(DIALOG_WIDTH_DP * density);
        root.measure(
                MeasureSpec.makeMeasureSpec(widthPx, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(/* size= */ 0, MeasureSpec.UNSPECIFIED));
        root.layout(/* l= */ 0, /* t= */ 0, root.getMeasuredWidth(), root.getMeasuredHeight());
    }

    private void assertHeaderButtonMeetsTouchTarget(ImageView button) {
        assertTrue(
                "Button width " + button.getWidth() + "px < " + mMinTouchTargetPx + "px",
                button.getWidth() >= mMinTouchTargetPx);
        assertTrue(
                "Button height " + button.getHeight() + "px < " + mMinTouchTargetPx + "px",
                button.getHeight() >= mMinTouchTargetPx);
        assertEquals(ScaleType.CENTER, button.getScaleType());
    }

    private static void assertWithinRootBounds(ViewGroup root, View child) {
        assertFalse("Root must not clip header buttons in padding", root.getClipToPadding());
        assertTrue("Child left clipped", child.getLeft() >= 0);
        assertTrue("Child top clipped", child.getTop() >= 0);
        assertTrue("Child right clipped", child.getRight() <= root.getWidth());
        assertTrue("Child bottom clipped", child.getBottom() <= root.getHeight());
    }
}
