// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import org.jni_zero.CalledByNative;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Keeps the latest preference settings chosen by users from search results. Duplicated entries are
 * removed, and the entries are ordered as they are inserted.
 */
@NullMarked
public class RecentSearchQueue extends LinkedHashMap<String, SettingsIndexData.Entry> {
    private static final String TAG = "RecentSearchQueue";
    private static final int MAX_SIZE = 3;

    // Incognito shares the original profile's recent searches.
    private static final ProfileKeyedMap<RecentSearchQueue> sInstances =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    // Always an original profile, since sInstances redirects to it.
    private final Profile mProfile;
    private boolean mDirty;

    private RecentSearchQueue(Profile profile) {
        mProfile = profile;
    }

    /** Returns the {@link RecentSearchQueue} instance for {@code profile}. */
    public static RecentSearchQueue getInstance(Profile profile) {
        return sInstances.getForProfile(profile, RecentSearchQueue::new);
    }

    private void addInternal(SettingsIndexData.Entry entry) {
        put(entry.key, entry);
    }

    /** Adds a new search entry to the recent search list. */
    public void add(SettingsIndexData.Entry entry) {
        addInternal(entry);
        mDirty = true;
    }

    private void clearInternal() {
        super.clear();
    }

    @Override
    public void clear() {
        clearInternal();
        mDirty = true;
    }

    /**
     * Clears recent entries and immediately schedules the explicit user deletion for persistence.
     */
    public void clearAndPersist() {
        clear();
        flushIfDirty();
    }

    @Override
    protected boolean removeEldestEntry(Map.Entry<String, SettingsIndexData.Entry> eldest) {
        return size() > MAX_SIZE;
    }

    @CalledByNative
    public static void deleteDiskData(Profile profile) {
        RecentSearchQueue instance = sInstances.getForProfile(profile);
        if (instance != null) {
            instance.clearInternal();
            instance.mDirty = false;
        }
        UserPrefs.get(profile.getOriginalProfile()).clearPref(Pref.SETTINGS_SEARCH_RECENT_ENTRIES);
    }

    /** Drops the queues of all profiles without persisting them. */
    public static void resetForTesting() {
        sInstances.destroy();
    }

    /** Persists pending user mutations, if any. */
    public void flushIfDirty() {
        if (!mDirty) return;

        JSONArray jsonArray = new JSONArray();
        for (SettingsIndexData.Entry entry : values()) {
            var obj = entry.toJsonObject();
            if (obj != null) jsonArray.put(obj);
        }
        UserPrefs.get(mProfile)
                .setString(Pref.SETTINGS_SEARCH_RECENT_ENTRIES, jsonArray.toString());
        mDirty = false;
    }

    /** Persist the recent entries to disk and reset cached data. */
    public void persistToDiskAndReset() {
        flushIfDirty();
        clearInternal();
        RecentSearchQueue unused = sInstances.removeForProfile(mProfile);
    }

    /**
     * Restore the recent search entries from disk.
     *
     * @throws IllegalArgumentException if there's an error retrieving the data.
     */
    public void restoreFromDisk() throws IllegalArgumentException {
        String data = UserPrefs.get(mProfile).getString(Pref.SETTINGS_SEARCH_RECENT_ENTRIES);
        JSONArray jsonArray;
        try {
            jsonArray = new JSONArray(data);
        } catch (JSONException e) {
            Log.e(TAG, "Error restoring recent search from a disk file");
            return;
        }
        for (int i = 0; i < jsonArray.length(); i++) {
            try {
                JSONObject obj = jsonArray.getJSONObject(i);
                var entry = SettingsIndexData.Entry.fromJson(obj);
                if (entry != null) addInternal(entry);
            } catch (JSONException e) {
                Log.e(TAG, "Error restoring Entry from JSON object");
            }
        }
    }
}
