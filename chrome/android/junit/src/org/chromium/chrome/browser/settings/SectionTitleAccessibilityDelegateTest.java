// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.preference.Preference;
import androidx.preference.PreferenceGroupAdapter;
import androidx.preference.PreferenceManager;
import androidx.preference.PreferenceScreen;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerViewAccessibilityDelegate;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;

import java.util.Map;

/** Unit tests for {@link SectionTitleAccessibilityDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SectionTitleAccessibilityDelegateTest {
    private static final Map<String, String> SECTION_BY_KEY =
            Map.of("a1", "a", "a2", "a", "b1", "b", "c1", "c");
    private static final Map<String, String> TITLE_BY_SECTION =
            Map.of("a", "Section A", "b", "Section B");

    private Context mContext;
    private PreferenceScreen mPreferenceScreen;
    private RecyclerView mRecyclerView;
    private SectionTitleAccessibilityDelegate mDelegate;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_Chromium_Settings);
        mPreferenceScreen = new PreferenceManager(mContext).createPreferenceScreen(mContext);
    }

    private Preference addPreference(String key, @Nullable String summary) {
        Preference preference = new Preference(mContext);
        preference.setKey(key);
        preference.setTitle(key);
        preference.setSummary(summary);
        mPreferenceScreen.addPreference(preference);
        return preference;
    }

    private void createList() {
        mRecyclerView = new RecyclerView(mContext);
        mRecyclerView.setLayoutManager(new LinearLayoutManager(mContext));
        mRecyclerView.setAdapter(new PreferenceGroupAdapter(mPreferenceScreen));
        mDelegate =
                new SectionTitleAccessibilityDelegate(
                        mRecyclerView,
                        preference -> SECTION_BY_KEY.get(preference.getKey()),
                        TITLE_BY_SECTION::get);
        mRecyclerView.setAccessibilityDelegateCompat(mDelegate);
        mRecyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(5000, View.MeasureSpec.EXACTLY));
        mRecyclerView.layout(0, 0, 1000, 5000);
    }

    private @Nullable CharSequence getContentDescription(int position) {
        RecyclerView.ViewHolder holder = mRecyclerView.findViewHolderForAdapterPosition(position);
        AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain();
        mDelegate.getItemDelegate().onInitializeAccessibilityNodeInfo(holder.itemView, info);
        return info.getContentDescription();
    }

    @Test
    public void testFirstRowOfEachSectionAnnouncesSectionTitle() {
        addPreference("a1", null);
        addPreference("a2", null);
        addPreference("b1", null);
        createList();

        assertEquals("Section A, a1", getContentDescription(0));
        assertNull(getContentDescription(1));
        assertEquals("Section B, b1", getContentDescription(2));
    }

    @Test
    public void testSummaryIsKeptAfterSectionTitle() {
        addPreference("a1", "Summary");
        createList();

        assertEquals("Section A, a1, Summary", getContentDescription(0));
    }

    @Test
    public void testHiddenFirstRowMovesSectionTitleToNextRow() {
        addPreference("a1", null).setVisible(false);
        addPreference("a2", null);
        createList();

        assertEquals("Section A, a2", getContentDescription(0));
    }

    @Test
    public void testRowsWithoutSectionOrTitleAreUnchanged() {
        addPreference("ungrouped", null);
        addPreference("c1", null);
        createList();

        assertNull(getContentDescription(0));
        assertNull(getContentDescription(1));
    }

    @Test
    public void testSectionAfterUngroupedRowAnnouncesSectionTitle() {
        addPreference("ungrouped", null);
        addPreference("a1", null);
        createList();

        assertNull(getContentDescription(0));
        assertEquals("Section A, a1", getContentDescription(1));
    }

    @Test
    public void testExistingContentDescriptionIsKeptAfterSectionTitle() {
        addPreference("a1", "Summary");
        createList();
        mRecyclerView.findViewHolderForAdapterPosition(0).itemView.setContentDescription("Custom");

        assertEquals("Section A, Custom", getContentDescription(0));
    }

    @Test
    public void testChildContentDescriptionIsKeptAfterSectionTitle() {
        addPreference("a1", null);
        createList();
        // E.g. an error icon that is described but not part of the preference's title or summary.
        ImageView icon = new ImageView(mContext);
        icon.setContentDescription("Error");
        ((ViewGroup) mRecyclerView.findViewHolderForAdapterPosition(0).itemView).addView(icon);

        assertEquals("Section A, a1, Error", getContentDescription(0));
    }

    @Test
    public void testDelegateUsedByRecyclerViewIsTheSectionTitleDelegate() {
        addPreference("a1", null);
        createList();

        // The super constructor queries getItemDelegate() before the subclass is initialized, so
        // the delegate is created lazily and must be the same ItemDelegate on every call.
        assertNotNull(mDelegate.getItemDelegate());
        assertTrue(
                mDelegate.getItemDelegate()
                        instanceof RecyclerViewAccessibilityDelegate.ItemDelegate);
        assertSame(mDelegate.getItemDelegate(), mDelegate.getItemDelegate());
    }
}
