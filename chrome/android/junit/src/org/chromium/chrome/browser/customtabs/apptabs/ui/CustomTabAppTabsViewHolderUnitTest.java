// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.graphics.drawable.ColorDrawable;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link CustomTabAppTabsViewHolder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppTabsViewHolderUnitTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private TestActivity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
    }

    @Test
    public void inflate_exposesRootAndEditorContainer() {
        CustomTabAppTabsViewHolder viewHolder = new CustomTabAppTabsViewHolder(mActivity);

        ViewGroup rootView = viewHolder.getRootView();
        ViewGroup editorContainer = viewHolder.getEditorContainer();

        assertNotNull(rootView);
        assertNotNull(editorContainer);
        assertEquals(R.id.cct_app_tabs_root, rootView.getId());
        assertEquals(R.id.cct_app_tabs_editor_container, editorContainer.getId());
        assertEquals(1, rootView.getChildCount());
        assertSame(editorContainer, rootView.getChildAt(0));

        FrameLayout.LayoutParams editorParams =
                (FrameLayout.LayoutParams) editorContainer.getLayoutParams();
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, editorParams.width);
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, editorParams.height);

        // Standalone activity content view should not introduce an extra focus stop on the root.
        assertFalse(rootView.isClickable());
        assertFalse(rootView.isFocusable());
    }

    @Test
    public void rootView_isUnattachedUntilSetAsContentView() {
        CustomTabAppTabsViewHolder viewHolder = new CustomTabAppTabsViewHolder(mActivity);

        assertNull(viewHolder.getRootView().getParent());
    }

    @Test
    public void rootView_usesSemanticSurfaceBackground() {
        CustomTabAppTabsViewHolder viewHolder = new CustomTabAppTabsViewHolder(mActivity);
        ViewGroup rootView = viewHolder.getRootView();

        assertTrue(rootView.getBackground() instanceof ColorDrawable);
        assertEquals(
                SemanticColorUtils.getDefaultBgColor(mActivity),
                ((ColorDrawable) rootView.getBackground()).getColor());
    }
}
