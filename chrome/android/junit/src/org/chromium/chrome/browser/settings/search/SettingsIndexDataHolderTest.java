// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.browser_ui.settings.search.PreferenceParser;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;

/** Unit tests for {@link SettingsIndexDataHolder}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class SettingsIndexDataHolderTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile1;
    @Mock private Profile mOtrProfile1;
    @Mock private Profile mProfile2;

    @Before
    public void setUp() {
        SettingsIndexDataHolder.resetForTesting();
        when(mProfile1.getOriginalProfile()).thenReturn(mProfile1);
    }

    @After
    public void tearDown() {
        SettingsIndexDataHolder.resetForTesting();
    }

    @Test
    public void testGetForProfile_isolatesInstancesPerProfile() {
        when(mProfile2.getOriginalProfile()).thenReturn(mProfile2);
        SettingsIndexData index1 = SettingsIndexDataHolder.getForProfile(mProfile1);
        SettingsIndexData index2 = SettingsIndexDataHolder.getForProfile(mProfile2);

        assertSame(index1, SettingsIndexDataHolder.getForProfile(mProfile1));
        assertSame(index2, SettingsIndexDataHolder.getForProfile(mProfile2));
        assertNotSame(index1, index2);

        index1.resetNeedsIndexing();
        assertFalse(index1.needsIndexing());
        assertTrue(index2.needsIndexing());
    }

    @Test
    public void testGetForProfile_redirectsOtrToOriginalProfile() {
        when(mOtrProfile1.getOriginalProfile()).thenReturn(mProfile1);
        SettingsIndexData originalIndex = SettingsIndexDataHolder.getForProfile(mProfile1);
        SettingsIndexData otrIndex = SettingsIndexDataHolder.getForProfile(mOtrProfile1);

        assertSame(originalIndex, otrIndex);
    }

    @Test
    public void testResetForProfile_onlyResetsTargetProfile() {
        when(mProfile2.getOriginalProfile()).thenReturn(mProfile2);
        SettingsIndexData index1 = SettingsIndexDataHolder.getForProfile(mProfile1);
        SettingsIndexData index2 = SettingsIndexDataHolder.getForProfile(mProfile2);
        index1.resetNeedsIndexing();
        index2.resetNeedsIndexing();

        SettingsIndexDataHolder.resetForProfile(mProfile1);

        SettingsIndexData newIndex1 = SettingsIndexDataHolder.getForProfile(mProfile1);
        assertNotSame(index1, newIndex1);
        assertTrue(newIndex1.needsIndexing());
        assertSame(index2, SettingsIndexDataHolder.getForProfile(mProfile2));
        assertFalse(index2.needsIndexing());
    }

    @Test
    public void testOnProfileDestroyed_evictsOnlyDestroyedProfile() {
        when(mProfile2.getOriginalProfile()).thenReturn(mProfile2);
        SettingsIndexData index1 = SettingsIndexDataHolder.getForProfile(mProfile1);
        SettingsIndexData index2 = SettingsIndexDataHolder.getForProfile(mProfile2);
        String entryId = PreferenceParser.createUniqueId("Frag1", "key1");
        index1.addEntry(
                entryId,
                new SettingsIndexData.Entry.Builder(entryId, "key1", "Title 1", "Frag1").build());
        index1.resetNeedsIndexing();
        index2.resetNeedsIndexing();

        ProfileManager.onProfileDestroyed(mProfile1);

        SettingsIndexData newIndex1 = SettingsIndexDataHolder.getForProfile(mProfile1);
        assertNotSame(index1, newIndex1);
        assertNull(newIndex1.getEntry(entryId));
        assertTrue(newIndex1.needsIndexing());
        assertSame(index2, SettingsIndexDataHolder.getForProfile(mProfile2));
        assertFalse(index2.needsIndexing());
    }
}
