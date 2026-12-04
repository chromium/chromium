// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.filter;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.offline_items_collection.OfflineItem;

/**
 * A {@link OfflineItemFilter} responsible for pruning out off the record items if we are not
 * showing them for this instance of the download manager.
 */
@NullMarked
public class OffTheRecordOfflineItemFilter extends OfflineItemFilter {
    private final Profile mOriginalProfile;
    private final boolean mIncludeOffTheRecordItems;

    /**
     * Creates an instance of this filter and wraps {@code source}.
     *
     * @param profile The {@link Profile} used to verify off-the-record items. Normalized via {@link
     *     Profile#getOriginalProfile()} so callers never retain an ephemeral off-the-record {@link
     *     Profile}.
     * @param offTheRecord Whether off-the-record items should be shown.
     * @param source The {@link OfflineItemFilterSource} to wrap.
     */
    public OffTheRecordOfflineItemFilter(
            Profile profile, boolean offTheRecord, OfflineItemFilterSource source) {
        super(source);
        mOriginalProfile = profile.getOriginalProfile();
        mIncludeOffTheRecordItems = offTheRecord;
        onFilterChanged();
    }

    // OfflineItemFilter implementation.
    @Override
    protected boolean isFilteredOut(OfflineItem item) {
        // Always show downloads from regular mode.
        if (!item.isOffTheRecord) return false;

        try {
            // Only show downloads from primary OTR profile if mIncludeOffTheRecordItems is true.
            OtrProfileId profileId =
                    OtrProfileId.deserializeAndVerify(
                            assumeNonNull(item.otrProfileId), mOriginalProfile);
            boolean isPrimaryOtr = assumeNonNull(profileId).isPrimaryOtrId();
            return !(mIncludeOffTheRecordItems && isPrimaryOtr);
        } catch (IllegalStateException e) {
            return true;
        }
    }
}
