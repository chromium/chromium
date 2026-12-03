// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import android.content.Context;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.preference.Preference;
import androidx.preference.PreferenceGroupAdapter;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerViewAccessibilityDelegate;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.widget.containment.SectionIdProvider;

import java.util.function.Function;

/**
 * Accessibility delegate for a preference list whose sections are shown as cards without headers.
 * Accessibility services announce a section's title on its first visible row, e.g. "Safety and
 * protection, Autofill and passwords", so screen reader users can tell where each section starts.
 */
@NullMarked
class SectionTitleAccessibilityDelegate extends RecyclerViewAccessibilityDelegate {
    private final RecyclerView mRecyclerView;
    private final SectionIdProvider mSectionIdProvider;
    private final Function<String, @Nullable CharSequence> mSectionTitleProvider;

    // Created lazily: the super constructor calls getItemDelegate() before fields are assigned.
    private @Nullable ItemDelegate mItemDelegate;

    /**
     * @param recyclerView The preference list.
     * @param sectionIdProvider Assigns rows to sections, as for containment.
     * @param sectionTitleProvider Returns the title of a section id, or null to announce nothing.
     */
    SectionTitleAccessibilityDelegate(
            RecyclerView recyclerView,
            SectionIdProvider sectionIdProvider,
            Function<String, @Nullable CharSequence> sectionTitleProvider) {
        super(recyclerView);
        mRecyclerView = recyclerView;
        mSectionIdProvider = sectionIdProvider;
        mSectionTitleProvider = sectionTitleProvider;
    }

    @Override
    public AccessibilityDelegateCompat getItemDelegate() {
        if (mItemDelegate == null) {
            mItemDelegate =
                    new ItemDelegate(this) {
                        @Override
                        public void onInitializeAccessibilityNodeInfo(
                                View host, AccessibilityNodeInfoCompat info) {
                            super.onInitializeAccessibilityNodeInfo(host, info);
                            addSectionTitle(host, info);
                        }
                    };
        }
        return mItemDelegate;
    }

    private void addSectionTitle(View host, AccessibilityNodeInfoCompat info) {
        // Adapter positions can be stale until the next layout, as in ItemDelegate.
        if (mRecyclerView.hasPendingAdapterUpdates()) return;
        if (!(mRecyclerView.getAdapter() instanceof PreferenceGroupAdapter adapter)) return;
        int position = mRecyclerView.getChildAdapterPosition(host);
        if (position == RecyclerView.NO_POSITION) return;

        Preference preference = adapter.getItem(position);
        if (preference == null) return;
        String sectionId = mSectionIdProvider.getSectionId(preference);
        if (sectionId == null
                || !SelectionDecoration.startsNewSection(adapter, position, mSectionIdProvider)) {
            return;
        }
        CharSequence sectionTitle = mSectionTitleProvider.apply(sectionId);
        if (TextUtils.isEmpty(sectionTitle)) return;

        Context context = host.getContext();
        CharSequence label = info.getContentDescription();
        if (TextUtils.isEmpty(label)) label = host.getContentDescription();
        if (TextUtils.isEmpty(label)) {
            // Setting a content description makes accessibility services stop reading the row's
            // children, so keep what they would have read, e.g. an error icon's description or a
            // managed disclaimer, after the section title.
            label = collectChildLabels(context, host);
        }
        if (TextUtils.isEmpty(label)) {
            label = joinLabelParts(context, preference.getTitle(), preference.getSummary());
        }
        info.setContentDescription(joinLabelParts(context, sectionTitle, label));
    }

    /**
     * Returns the labels accessibility services would read from the visible descendants of {@code
     * view}, in tree order: a view's content description if it has one, otherwise a TextView's
     * text. Returns null if there are none.
     */
    private static @Nullable CharSequence collectChildLabels(Context context, View view) {
        if (!(view instanceof ViewGroup group)) return null;
        CharSequence label = null;
        for (int i = 0; i < group.getChildCount(); i++) {
            View child = group.getChildAt(i);
            if (child.getVisibility() != View.VISIBLE
                    || child.getImportantForAccessibility()
                            == View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS) {
                continue;
            }
            CharSequence childLabel = null;
            if (child.getImportantForAccessibility() != View.IMPORTANT_FOR_ACCESSIBILITY_NO) {
                childLabel = child.getContentDescription();
                if (TextUtils.isEmpty(childLabel) && child instanceof TextView textView) {
                    childLabel = textView.getText();
                }
            }
            if (TextUtils.isEmpty(childLabel)) childLabel = collectChildLabels(context, child);
            label = joinLabelParts(context, label, childLabel);
        }
        return label;
    }

    /** Joins two parts of a spoken label in a localized way, skipping empty parts. */
    private static @Nullable CharSequence joinLabelParts(
            Context context, @Nullable CharSequence first, @Nullable CharSequence second) {
        if (TextUtils.isEmpty(first)) return second;
        if (TextUtils.isEmpty(second)) return first;
        return context.getString(R.string.settings_accessibility_label_parts, first, second);
    }
}
