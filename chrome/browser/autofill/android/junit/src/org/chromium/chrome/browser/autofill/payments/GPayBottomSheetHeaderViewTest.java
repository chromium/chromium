// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.payments;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.equalTo;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.nullValue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.util.AttributeSet;
import android.view.View;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link GPayBottomSheetHeaderView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GPayBottomSheetHeaderViewTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
    }

    @Test
    public void testDefaultLayout() {
        GPayBottomSheetHeaderView view = new GPayBottomSheetHeaderView(mActivity);

        assertThat(view.getOrientation(), is(LinearLayout.VERTICAL));
        ImageView logo = view.findViewById(R.id.gpay_header_logo);
        TextView title = view.findViewById(R.id.gpay_header_title);
        assertThat(logo.getDrawable(), is(nullValue()));
        assertThat(logo.getImportantForAccessibility(), is(View.IMPORTANT_FOR_ACCESSIBILITY_NO));
        assertThat(logo.getContentDescription(), is(nullValue()));
        assertThat(title.getVisibility(), is(View.GONE));
        assertThat(title.isAccessibilityHeading(), is(true));
    }

    @Test
    public void testSetAndClearLogoContentDescription() {
        GPayBottomSheetHeaderView view = new GPayBottomSheetHeaderView(mActivity);
        ImageView logo = view.findViewById(R.id.gpay_header_logo);

        view.setLogoContentDescription("Google Pay");
        assertThat(logo.getImportantForAccessibility(), is(View.IMPORTANT_FOR_ACCESSIBILITY_YES));
        assertThat(logo.getContentDescription().toString(), equalTo("Google Pay"));

        view.setLogoContentDescription(null);
        assertThat(logo.getImportantForAccessibility(), is(View.IMPORTANT_FOR_ACCESSIBILITY_NO));
        assertThat(logo.getContentDescription(), is(nullValue()));

        view.setLogoContentDescription("Google Pay logo");
        assertThat(logo.getImportantForAccessibility(), is(View.IMPORTANT_FOR_ACCESSIBILITY_YES));
        assertThat(logo.getContentDescription().toString(), equalTo("Google Pay logo"));

        view.setLogoContentDescription("");
        assertThat(logo.getImportantForAccessibility(), is(View.IMPORTANT_FOR_ACCESSIBILITY_NO));
        assertThat(logo.getContentDescription(), is(nullValue()));
    }

    @Test
    public void testAttributeSetConstructorForcesVerticalOrientation() {
        AttributeSet attrs =
                Robolectric.buildAttributeSet()
                        .addAttribute(android.R.attr.orientation, "horizontal")
                        .build();

        GPayBottomSheetHeaderView view = new GPayBottomSheetHeaderView(mActivity, attrs);

        ImageView logo = view.findViewById(R.id.gpay_header_logo);
        TextView title = view.findViewById(R.id.gpay_header_title);
        assertThat(view.getOrientation(), is(LinearLayout.VERTICAL));
        assertThat(logo.getDrawable(), is(nullValue()));
        assertThat(title.getVisibility(), is(View.GONE));
    }

    @Test
    public void testSetLogoDrawable() {
        GPayBottomSheetHeaderView view = new GPayBottomSheetHeaderView(mActivity);
        ImageView logo = view.findViewById(R.id.gpay_header_logo);

        view.setLogoDrawable(R.drawable.googlepay_with_gradient);
        assertThat(
                shadowOf(logo.getDrawable()).getCreatedFromResId(),
                is(R.drawable.googlepay_with_gradient));

        view.setLogoDrawable(R.drawable.google_pay);
        assertThat(shadowOf(logo.getDrawable()).getCreatedFromResId(), is(R.drawable.google_pay));
    }

    @Test
    public void testSetAndClearTitle() {
        GPayBottomSheetHeaderView view = new GPayBottomSheetHeaderView(mActivity);
        TextView title = view.findViewById(R.id.gpay_header_title);

        view.setTitle("Custom title");
        assertThat(title.getVisibility(), is(View.VISIBLE));
        assertThat(title.getText().toString(), equalTo("Custom title"));

        view.setTitle(null);
        assertThat(title.getVisibility(), is(View.GONE));
        assertThat(title.getText().toString(), equalTo(""));

        view.setTitle("Another title");
        assertThat(title.getVisibility(), is(View.VISIBLE));
        assertThat(title.getText().toString(), equalTo("Another title"));

        view.setTitle("");
        assertThat(title.getVisibility(), is(View.GONE));
        assertThat(title.getText().toString(), equalTo(""));
    }
}
