// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Outcomes of a startup check in which Google Play offers a flexible in-app update: either the user
 * was prompted, or the reason the prompt was skipped.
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
    InAppUpdateDiscoveryEvent.SKIPPED_STARTUP_PROMO
})
@Retention(RetentionPolicy.SOURCE)
public @interface InAppUpdateDiscoveryEvent {
    int PROMPTED = 0;
    int SKIPPED_STALENESS_UNKNOWN = 1;
    int SKIPPED_BELOW_STALENESS_THRESHOLD = 2;
    int SKIPPED_BACKOFF = 3;
    int SKIPPED_STARTUP_PROMO = 4;
    int COUNT = 5;
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:InAppUpdateDiscoveryEvent)
