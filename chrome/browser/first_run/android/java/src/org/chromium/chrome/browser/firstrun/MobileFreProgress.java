// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

// LINT.IfChange(MobileFreProgress)
/**
 * This is used for histograms to track the FRE progress. It should therefore be treated as
 * append-only. See {@code MobileFreProgress} in tools/metrics/histograms/metadata/mobile/enums.xml.
 */
@IntDef({
    MobileFreProgress.STARTED,
    MobileFreProgress.WELCOME_SHOWN,
    MobileFreProgress.DEPRECATED_DATA_SAVER_SHOWN,
    MobileFreProgress.DEPRECATED_SYNC_CONSENT_SHOWN,
    MobileFreProgress.DEPRECATED_SYNC_CONSENT_ACCEPTED,
    MobileFreProgress.DEPRECATED_SYNC_CONSENT_DISMISSED,
    MobileFreProgress.DEFAULT_SEARCH_ENGINE_SHOWN,
    MobileFreProgress.WELCOME_ADD_ACCOUNT,
    MobileFreProgress.WELCOME_SIGNIN_WITH_DEFAULT_ACCOUNT,
    MobileFreProgress.WELCOME_SIGNIN_WITH_NON_DEFAULT_ACCOUNT,
    MobileFreProgress.WELCOME_DISMISS,
    MobileFreProgress.SYNC_CONSENT_SETTINGS_LINK_CLICK,
    MobileFreProgress.HISTORY_SYNC_OPT_IN_SHOWN,
    MobileFreProgress.HISTORY_SYNC_ACCEPTED,
    MobileFreProgress.HISTORY_SYNC_DISMISSED,
    MobileFreProgress.DEFAULT_BROWSER_PROMO_SHOWN,
    MobileFreProgress.DEPRECATED_DEFAULT_BROWSER_PROMO_ACCEPTED,
    MobileFreProgress.DEPRECATED_DEFAULT_BROWSER_PROMO_REJECTED,
    MobileFreProgress.SAFETY_PROMO_SHOWN,
    MobileFreProgress.SAFETY_PROMO_START_BROWSING_CLICKED,
    MobileFreProgress.SAFETY_PROMO_CAROUSEL_SHOWN,
    MobileFreProgress.MAX,
})
@Retention(RetentionPolicy.SOURCE)
@NullMarked
public @interface MobileFreProgress {
    int STARTED = 0;
    int WELCOME_SHOWN = 1;
    int DEPRECATED_DATA_SAVER_SHOWN = 2;
    int DEPRECATED_SYNC_CONSENT_SHOWN = 3;

    /** The user clicked on the continue button to continue with sync consent. */
    int DEPRECATED_SYNC_CONSENT_ACCEPTED = 4;

    /** The user clicked on the |No thanks| button to continue without sync consent. */
    int DEPRECATED_SYNC_CONSENT_DISMISSED = 5;

    int DEFAULT_SEARCH_ENGINE_SHOWN = 6;

    /** The user started adding account from welcome screen. */
    int WELCOME_ADD_ACCOUNT = 7;

    /** The user signed in with default account from welcome screen. */
    int WELCOME_SIGNIN_WITH_DEFAULT_ACCOUNT = 8;

    /** The user signed in with non-default account from welcome screen. */
    int WELCOME_SIGNIN_WITH_NON_DEFAULT_ACCOUNT = 9;

    /** The user clicked the dismiss button on welcome screen. */
    int WELCOME_DISMISS = 10;

    /** The user clicked on the |settings| link on sync consent screen. */
    int SYNC_CONSENT_SETTINGS_LINK_CLICK = 11;

    int HISTORY_SYNC_OPT_IN_SHOWN = 12;

    /** The user clicked on the |Yes, I'm in| button to accept history sync. */
    int HISTORY_SYNC_ACCEPTED = 13;

    /** The user clicked on the |No thanks| button to decline history sync. */
    int HISTORY_SYNC_DISMISSED = 14;

    /** The default browser promo was shown to the user. */
    int DEFAULT_BROWSER_PROMO_SHOWN = 15;

    /** The user accepted the default browser promo. */
    int DEPRECATED_DEFAULT_BROWSER_PROMO_ACCEPTED = 16;

    /** The user rejected the default browser promo. */
    int DEPRECATED_DEFAULT_BROWSER_PROMO_REJECTED = 17;

    /** The safety promo was shown to the user. */
    int SAFETY_PROMO_SHOWN = 18;

    /** The user clicked the start browsing button on the safety promo. */
    int SAFETY_PROMO_START_BROWSING_CLICKED = 19;

    /** The safety promo carousel was shown to the user. */
    int SAFETY_PROMO_CAROUSEL_SHOWN = 20;

    int MAX = 21;
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/mobile/enums.xml:MobileFreProgress)
