// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.json.JSONArray;
import org.json.JSONException;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link RecentSearchQueue}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class RecentSearchQueueTest {
    private static final String PREF_KEY = Pref.SETTINGS_SEARCH_RECENT_ENTRIES;

    private TestProfile mProfile;
    private PrefService mPreferences;
    private RecentSearchQueue mQueue;

    @Before
    public void setUp() {
        mProfile = TestProfile.createRegular();
        mPreferences = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPreferences);
        resetQueue();
        mQueue = RecentSearchQueue.getInstance(mProfile);
    }

    @After
    public void tearDown() {
        resetQueue();
    }

    @Test
    public void testUserSelectionsPersistOnlyWhenFlushed() throws JSONException {
        mQueue.add(createEntry("one"));
        mQueue.add(createEntry("two"));

        assertFalse(mPreferences.hasPrefPath(PREF_KEY));

        mQueue.flushIfDirty();

        JSONArray entries = new JSONArray(mPreferences.getString(PREF_KEY));
        assertEquals(2, entries.length());
        assertEquals("one", entries.getJSONObject(0).getString("key"));
        assertEquals("two", entries.getJSONObject(1).getString("key"));

        mPreferences.clearPref(PREF_KEY);
        mQueue.flushIfDirty();
        assertFalse(mPreferences.hasPrefPath(PREF_KEY));
    }

    @Test
    public void testRestoreDoesNotMarkQueueDirty() {
        mQueue.add(createEntry("restored"));
        mQueue.flushIfDirty();
        mQueue.persistToDiskAndReset();

        mQueue = RecentSearchQueue.getInstance(mProfile);
        mQueue.restoreFromDisk();
        assertEquals(1, mQueue.size());

        mPreferences.clearPref(PREF_KEY);
        mQueue.flushIfDirty();
        assertFalse(mPreferences.hasPrefPath(PREF_KEY));
    }

    @Test
    public void testClearAndPersistUpdatesPreference() {
        mQueue.add(createEntry("deleted"));
        mQueue.flushIfDirty();

        mQueue.clearAndPersist();

        assertTrue(mQueue.isEmpty());
        assertEquals("[]", mPreferences.getString(PREF_KEY));

        mQueue.persistToDiskAndReset();
        mQueue = RecentSearchQueue.getInstance(mProfile);
        mQueue.restoreFromDisk();
        assertTrue(mQueue.isEmpty());
    }

    @Test
    public void testDeleteDiskDataClearsPendingMutation() {
        mQueue.add(createEntry("deleted"));

        RecentSearchQueue.deleteDiskData(mProfile);
        mQueue.flushIfDirty();

        assertTrue(mQueue.isEmpty());
        assertFalse(mPreferences.hasPrefPath(PREF_KEY));
    }

    @Test
    public void testPersistToDiskAndResetFlushesPendingMutation() {
        mQueue.add(createEntry("final"));

        mQueue.persistToDiskAndReset();

        mQueue = RecentSearchQueue.getInstance(mProfile);
        mQueue.restoreFromDisk();
        assertEquals(1, mQueue.size());
        assertTrue(mQueue.containsKey("final"));
    }

    @Test
    public void testIncognitoSharesOriginalProfileQueue() {
        TestProfile incognito = TestProfile.createIncognito(mProfile);
        assertTrue(RecentSearchQueue.getInstance(incognito) == mQueue);
    }

    @Test
    public void testProfilesDoNotShareQueues() {
        TestProfile otherProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(otherProfile, PrefService.createForTesting());
        RecentSearchQueue otherQueue = RecentSearchQueue.getInstance(otherProfile);
        assertTrue(otherQueue != mQueue);

        mQueue.add(createEntry("default"));
        otherQueue.add(createEntry("other"));

        assertEquals(1, mQueue.size());
        assertTrue(mQueue.containsKey("default"));
        assertEquals(1, otherQueue.size());
        assertTrue(otherQueue.containsKey("other"));

        RecentSearchQueue.deleteDiskData(otherProfile);
        assertTrue(otherQueue.isEmpty());
        assertEquals(1, mQueue.size());
    }

    private static SettingsIndexData.Entry createEntry(String key) {
        return new SettingsIndexData.Entry.Builder("id_" + key, key, "Title " + key, "Parent")
                .build();
    }

    private void resetQueue() {
        RecentSearchQueue.deleteDiskData(mProfile);
        RecentSearchQueue.resetForTesting();
    }
}
