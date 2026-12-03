// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;

/** Implemented by entities that may host incognito tabs. */
@NullMarked
public interface IncognitoTabHost {
    /**
     * Whether there are any incognito tabs at the moment.
     *
     * @param otrProfile The off-the-record {@link Profile} to scope the check to, or {@code null}
     *     to check across all profiles.
     */
    boolean hasIncognitoTabs(@Nullable Profile otrProfile);

    /**
     * Closes all incognito tabs.
     *
     * @param originalProfile The regular original {@link Profile} to scope the closure to, or
     *     {@code null} (requiring {@code otrProfileId == null}) to close incognito tabs across all
     *     profiles.
     * @param otrProfileId The {@link OtrProfileId} within {@code originalProfile} to scope the
     *     closure to. When {@code originalProfile != null} and {@code otrProfileId == null}, closes
     *     all incognito tabs (primary and non-primary OTR) belonging to {@code originalProfile}.
     *     When {@code originalProfile != null} and {@code otrProfileId != null}, closes only
     *     incognito tabs belonging to {@code (originalProfile, otrProfileId)}; primary-OTR-only
     *     hosts no-op for non-primary {@code otrProfileId} and match {@code originalProfile} so
     *     deferred closes survive OTR profile destruction.
     */
    void closeAllIncognitoTabs(
            @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId);

    /**
     * An async version of {@link #closeAllIncognitoTabs(Profile, OtrProfileId)}, that will wait for
     * init to finish.
     *
     * @param originalProfile The regular original {@link Profile} to scope the closure to, or
     *     {@code null} (requiring {@code otrProfileId == null}) to close incognito tabs across all
     *     profiles.
     * @param otrProfileId The {@link OtrProfileId} within {@code originalProfile} to scope the
     *     closure to. When {@code originalProfile != null} and {@code otrProfileId == null}, closes
     *     all incognito tabs (primary and non-primary OTR) belonging to {@code originalProfile}.
     *     When {@code originalProfile != null} and {@code otrProfileId != null}, closes only
     *     incognito tabs belonging to {@code (originalProfile, otrProfileId)}; primary-OTR-only
     *     hosts no-op for non-primary {@code otrProfileId} and match {@code originalProfile} so
     *     deferred closes survive OTR profile destruction.
     */
    void closeAllIncognitoTabsOnInit(
            @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId);

    /**
     * Whether there is any active incognito session at the moment for the given off-the-record
     * profile.
     *
     * @param otrProfile The off-the-record {@link Profile} to scope the check to.
     */
    boolean isActiveModel(Profile otrProfile);
}
