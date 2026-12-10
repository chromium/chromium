// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.content.Context;

import androidx.annotation.IntDef;

import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Self-documenting preference class for bookmarks. */
@NullMarked
public class BookmarkUiPrefs {
    // These values are persisted to prefs/logs. Entries should not be renumbered and numeric
    // values should never be reused.
    // LINT.IfChange(BookmarkRowDisplayPref)
    @IntDef({
        BookmarkRowDisplayPref.COMPACT,
        BookmarkRowDisplayPref.VISUAL,
        BookmarkRowDisplayPref.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface BookmarkRowDisplayPref {
        int COMPACT = 0;
        int VISUAL = 1;
        int COUNT = 2;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/bookmarks/enums.xml:MobileBookmarkManagerBookmarkRowDisplayPref,
    // //chrome/browser/android/preferences/browser_prefs_android.cc:BookmarkUiPrefsDefaults)

    // These values are persisted to prefs/logs. Entries should not be renumbered and numeric
    // values should never be reused.
    // LINT.IfChange(BookmarkRowSortOrder)
    @IntDef({
        BookmarkRowSortOrder.CHRONOLOGICAL,
        BookmarkRowSortOrder.REVERSE_CHRONOLOGICAL,
        BookmarkRowSortOrder.ALPHABETICAL,
        BookmarkRowSortOrder.REVERSE_ALPHABETICAL,
        BookmarkRowSortOrder.RECENTLY_USED,
        BookmarkRowSortOrder.MANUAL,
        BookmarkRowSortOrder.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface BookmarkRowSortOrder {
        // Oldest -> newest
        int CHRONOLOGICAL = 0;
        int REVERSE_CHRONOLOGICAL = 1;
        int ALPHABETICAL = 2;
        int REVERSE_ALPHABETICAL = 3;
        int RECENTLY_USED = 4;
        int MANUAL = 5;
        int COUNT = 6;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/bookmarks/enums.xml:MobileBookmarkManagerBookmarkRowSortOrder,
    // //chrome/browser/android/preferences/browser_prefs_android.cc:BookmarkUiPrefsDefaults)

    /** Observer for changes to prefs. */
    public interface Observer {
        /** Called when the current {@link BookmarkRowDisplayPref} changes. */
        default void onBookmarkRowDisplayPrefChanged(@BookmarkRowDisplayPref int displayPref) {}

        /** Called when the current {@link BookmarkRowSortOrder} changes. */
        default void onBookmarkRowSortOrderChanged(@BookmarkRowSortOrder int sortOrder) {}
    }

    private final PrefService mPrefService;
    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;

    /**
     * @param prefService The {@link PrefService} to read/write from, usually {@code
     *     UserPrefs.get(profile.getOriginalProfile())}.
     */
    public BookmarkUiPrefs(PrefService prefService) {
        mPrefService = prefService;
    }

    /**
     * Releases the native {@link PrefChangeRegistrar} lazily created by {@link #addObserver}.
     * Callers that add an observer must call this.
     */
    public void destroy() {
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
    }

    /** Add the given observer to the list. Callers must call {@link #destroy()} when done. */
    public void addObserver(Observer observer) {
        // Observe the prefs only once needed, so that callers which don't observe don't need a
        // native PrefChangeRegistrar.
        if (mPrefChangeRegistrar == null) {
            mPrefChangeRegistrar = mPrefService.createPrefChangeRegistrar();
            mPrefChangeRegistrar.addObserver(
                    Pref.BOOKMARKS_ROW_DISPLAY,
                    () -> notifyObserversForDisplayPrefChange(getBookmarkRowDisplayPref()));
            mPrefChangeRegistrar.addObserver(
                    Pref.BOOKMARKS_ROW_SORT_ORDER,
                    () -> notifyObserversForSortOrderChange(getBookmarkRowSortOrder()));
        }
        mObservers.addObserver(observer);
    }

    /** Remove the given observer from the list. */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /** Returns how the bookmark rows should be displayed, doesn't write anything to prefs. */
    public @BookmarkRowDisplayPref int getBookmarkRowDisplayPref() {
        return mPrefService.getInteger(Pref.BOOKMARKS_ROW_DISPLAY);
    }

    /**
     * Sets the value for the bookmark row display pref.
     *
     * @param displayPref The pref value to be set.
     */
    public void setBookmarkRowDisplayPref(@BookmarkRowDisplayPref int displayPref) {
        BookmarkMetrics.reportBookmarkManagerDisplayPrefChanged(displayPref);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, displayPref);
    }

    private void notifyObserversForDisplayPrefChange(@BookmarkRowDisplayPref int displayPref) {
        for (Observer obs : mObservers) obs.onBookmarkRowDisplayPrefChanged(displayPref);
    }

    /** Returns the order bookmark rows are displayed when not showing order in parent. */
    public @BookmarkRowSortOrder int getBookmarkRowSortOrder() {
        return mPrefService.getInteger(Pref.BOOKMARKS_ROW_SORT_ORDER);
    }

    /** Sets the order to sort bookmark rows. */
    public void setBookmarkRowSortOrder(@BookmarkRowSortOrder int sortOrder) {
        BookmarkMetrics.reportBookmarkManagerSortChanged(sortOrder);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_SORT_ORDER, sortOrder);
    }

    /**
     * Returns the text resource which is read aloud when a sort option is selected (for talkback).
     *
     * @param context The android context to get strings.
     * @param sortOrder The currently active sort order.
     * @return The string to be read aloud when the sort order is selected.
     */
    public String getSortOrderAccessibilityAnnouncementText(
            Context context, @BookmarkRowSortOrder int sortOrder) {
        int stringRes = 0;
        switch (sortOrder) {
            case BookmarkRowSortOrder.CHRONOLOGICAL ->
                    stringRes = R.string.sort_by_oldest_announcement;
            case BookmarkRowSortOrder.REVERSE_CHRONOLOGICAL ->
                    stringRes = R.string.sort_by_newest_announcement;
            case BookmarkRowSortOrder.ALPHABETICAL ->
                    stringRes = R.string.sort_by_alpha_announcement;
            case BookmarkRowSortOrder.REVERSE_ALPHABETICAL ->
                    stringRes = R.string.sort_by_reverse_alpha_announcement;
            case BookmarkRowSortOrder.RECENTLY_USED ->
                    stringRes = R.string.sort_by_last_opened_announcement;
            case BookmarkRowSortOrder.MANUAL -> stringRes = R.string.sort_by_manual_announcement;
            default -> {
                assert false;
            }
        }

        return context.getString(stringRes);
    }

    /**
     * Returns the text resource which is read aloud when a view option is selected (for talkback).
     *
     * @param context The android context to get strings.
     * @param displayPref The row display preference that was selected.
     * @return The string to be read aloud when the view option is selected.
     */
    public String getViewOptionsAccessibilityAnnouncementText(
            Context context, @BookmarkRowDisplayPref int displayPref) {
        int stringRes = 0;
        if (displayPref == BookmarkRowDisplayPref.VISUAL) {
            stringRes = R.string.visual_view_announcement;
        } else if (displayPref == BookmarkRowDisplayPref.COMPACT) {
            stringRes = R.string.compact_view_announcement;
        } else {
            assert false;
        }

        return context.getString(stringRes);
    }

    private void notifyObserversForSortOrderChange(@BookmarkRowSortOrder int sortOrder) {
        for (Observer obs : mObservers) obs.onBookmarkRowSortOrderChanged(sortOrder);
    }
}
