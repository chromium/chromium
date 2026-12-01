// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/**
 * Outcomes of a startup check in which Google Play offers a flexible in-app update: whether the
 * user was prompted, why the prompt was skipped, or that launching Play's update flow failed.
 *
 * <p>Buckets {@code 0-4} are shared across discovery modes; buckets {@code 5-11} are currently
 * recorded only in {@link InAppUpdatePolicy.DiscoveryMode#PLAY_DIALOG} mode.
 *
 * <p>These values are persisted to logs. Entries should not be renumbered and numeric values should
 * never be reused.
 */
// LINT.IfChange(InAppUpdateDiscoveryEvent)
@NullMarked
@IntDef({
    InAppUpdateDiscoveryEvent.PROMPTED,
    InAppUpdateDiscoveryEvent.SKIPPED_STALENESS_UNKNOWN,
    InAppUpdateDiscoveryEvent.SKIPPED_BELOW_STALENESS_THRESHOLD,
    InAppUpdateDiscoveryEvent.SKIPPED_BACKOFF,
    InAppUpdateDiscoveryEvent.SKIPPED_STARTUP_PROMO,
    InAppUpdateDiscoveryEvent.SKIPPED_EXTERNAL_INTENT,
    InAppUpdateDiscoveryEvent.SKIPPED_NOT_IN_FOREGROUND,
    InAppUpdateDiscoveryEvent.SKIPPED_INCOGNITO,
    InAppUpdateDiscoveryEvent.SKIPPED_OMNIBOX_FOCUSED,
    InAppUpdateDiscoveryEvent.SKIPPED_NON_BROWSING_LAYOUT,
    InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI,
    InAppUpdateDiscoveryEvent.START_FLOW_FAILED
})
@Retention(RetentionPolicy.SOURCE)
@Target(ElementType.TYPE_USE)
public @interface InAppUpdateDiscoveryEvent {
    int PROMPTED = 0;
    int SKIPPED_STALENESS_UNKNOWN = 1;
    int SKIPPED_BELOW_STALENESS_THRESHOLD = 2;
    int SKIPPED_BACKOFF = 3;
    int SKIPPED_STARTUP_PROMO = 4;
    int SKIPPED_EXTERNAL_INTENT = 5;
    int SKIPPED_NOT_IN_FOREGROUND = 6;
    int SKIPPED_INCOGNITO = 7;
    int SKIPPED_OMNIBOX_FOCUSED = 8;
    int SKIPPED_NON_BROWSING_LAYOUT = 9;
    int SKIPPED_COMPETING_UI = 10;
    int START_FLOW_FAILED = 11;
    int COUNT = 12;
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:InAppUpdateDiscoveryEvent)
