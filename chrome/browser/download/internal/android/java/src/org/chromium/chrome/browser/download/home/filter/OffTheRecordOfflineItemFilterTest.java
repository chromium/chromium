// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.filter;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.OtrProfileIdJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.offline_items_collection.OfflineItem;

import java.util.Collection;
import java.util.Set;

/** Unit tests for the TypeOfflineItemFilter class. */
@RunWith(BaseRobolectricTestRunner.class)
public class OffTheRecordOfflineItemFilterTest {

    @Mock private OtrProfileId.Natives mOtrProfileIdNatives;

    @Mock private OfflineItemFilterSource mSource;

    @Mock private Profile mRegularProfile;

    @Mock private Profile mOtherProfile;

    @Mock private Profile mOtrProfile;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Before
    public void setup() {
        OtrProfileIdJni.setInstanceForTesting(mOtrProfileIdNatives);
        when(mRegularProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mOtherProfile.getOriginalProfile()).thenReturn(mOtherProfile);
    }

    @Test
    public void testPassthrough() {
        when(mRegularProfile.hasOffTheRecordProfile(any())).thenReturn(true);
        OfflineItem item1 = buildItem(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem item2 = buildItem(null);
        Collection<OfflineItem> sourceItems = Set.of(item1, item2);
        when(mSource.getItems()).thenReturn(sourceItems);

        OffTheRecordOfflineItemFilter filter =
                new OffTheRecordOfflineItemFilter(mRegularProfile, true, mSource);
        Assert.assertEquals(Set.of(item1, item2), filter.getItems());
    }

    @Test
    public void testFiltersOutItems() {
        when(mRegularProfile.hasOffTheRecordProfile(any())).thenReturn(true);
        OfflineItem item1 = buildItem(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem item2 = buildItem(null);
        Collection<OfflineItem> sourceItems = Set.of(item1, item2);
        when(mSource.getItems()).thenReturn(sourceItems);

        OffTheRecordOfflineItemFilter filter =
                new OffTheRecordOfflineItemFilter(mRegularProfile, false, mSource);
        Assert.assertEquals(Set.of(item2), filter.getItems());
    }

    @Test
    public void testFiltersOutItemsForNonPrimaryOtrProfiles() {
        when(mRegularProfile.hasOffTheRecordProfile(any())).thenReturn(true);
        OfflineItem item1 = buildItem(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem item2 = buildItem(null);
        OfflineItem item3 = buildItem(new OtrProfileId("profile::CCT-Test"));
        Collection<OfflineItem> sourceItems = Set.of(item1, item2, item3);
        when(mSource.getItems()).thenReturn(sourceItems);

        OffTheRecordOfflineItemFilter filter =
                new OffTheRecordOfflineItemFilter(mRegularProfile, true, mSource);
        Assert.assertEquals(Set.of(item1, item2), filter.getItems());
    }

    @Test
    public void testFiltersOutItemsForOtherProfile() {
        when(mOtherProfile.hasOffTheRecordProfile(any())).thenReturn(false);

        OfflineItem item1 = buildItem(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem item2 = buildItem(null);
        Collection<OfflineItem> sourceItems = Set.of(item1, item2);
        when(mSource.getItems()).thenReturn(sourceItems);

        OffTheRecordOfflineItemFilter filter =
                new OffTheRecordOfflineItemFilter(mOtherProfile, true, mSource);
        Assert.assertEquals(Set.of(item2), filter.getItems());
    }

    @Test
    public void testNormalizesOtrProfileToOriginalProfile() {
        when(mOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mRegularProfile.hasOffTheRecordProfile(any())).thenReturn(true);

        OfflineItem item1 = buildItem(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem item2 = buildItem(null);
        when(mSource.getItems()).thenReturn(Set.of(item1, item2));

        OffTheRecordOfflineItemFilter filter =
                new OffTheRecordOfflineItemFilter(mOtrProfile, true, mSource);

        Assert.assertEquals(Set.of(item1, item2), filter.getItems());
        verify(mRegularProfile).hasOffTheRecordProfile(OtrProfileId.getPrimaryOtrProfileId());
        verify(mOtrProfile, never()).hasOffTheRecordProfile(any());
    }

    private static OfflineItem buildItem(OtrProfileId otrProfileId) {
        OfflineItem item = new OfflineItem();
        item.isOffTheRecord = OtrProfileId.isOffTheRecord(otrProfileId);
        item.otrProfileId = OtrProfileId.serialize(otrProfileId);
        return item;
    }
}
