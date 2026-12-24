// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import android.content.Context;
import android.os.Build;
import android.os.UserManager;

import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ExternalIntentUrlChecker;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextHelper;
import org.chromium.chrome.browser.tab.Tab;

/** Utility methods shared across cross-device Handoff components. */
@NullMarked
public final class HandoffUtils {
    public static final int HANDOFF_SDK_VERSION = Build.VERSION_CODES.CINNAMON_BUN;

    private static final String FRAGMENT_DIRECTIVE_DELIMITER = ":~:";

    private HandoffUtils() {}

    /** Returns whether cross-device Handoff is disallowed by Android user restrictions. */
    static boolean isDisallowedByPolicy(Context context) {
        UserManager userManager = context.getSystemService(UserManager.class);
        return userManager != null
                && userManager.hasUserRestriction(UserManager.DISALLOW_TASK_CONTINUITY_HANDOFF);
    }

    /** Returns whether {@code tab} has a non-incognito URL eligible for cross-device Handoff. */
    @Contract("null -> false")
    static boolean isHandoffEligibleTab(@Nullable Tab tab) {
        if (tab == null || tab.isIncognitoBranded()) {
            return false;
        }
        return !ExternalIntentUrlChecker.isUnsafeExternalIntentUrl(
                tab.getUrl(), /* allowLocalFiles= */ false);
    }

    /**
     * Returns whether Handoff is enabled for {@code tab} under current user policy and URL safety
     * rules.
     */
    @Contract("_, null -> false")
    static boolean isHandoffEnabled(Context context, @Nullable Tab tab) {
        return isHandoffEligibleTab(tab) && !isDisallowedByPolicy(context);
    }

    /**
     * Appends {@code selector} as a text fragment directive to {@code url}, or strips any existing
     * fragment directives when {@code selector} is empty.
     *
     * @param url The page URL to update.
     * @param selector The encoded text fragment selector, or empty string to remove directives.
     * @return The updated URL with any empty "?" query preserved and at most one ":~:" directive.
     */
    static String appendTextFragment(String url, String selector) {
        // Split on the first '#' rather than using Uri, which drops an empty "?" query.
        int hashIndex = url.indexOf('#');
        String baseUrl = hashIndex >= 0 ? url.substring(0, hashIndex) : url;
        String existingFragment = hashIndex >= 0 ? url.substring(hashIndex + 1) : "";

        // 1. Keep any fragment text before ":~:" (e.g. "intro" in "#intro:~:text=old") and drop
        // every existing directive, so a new selector never produces a second ":~:".
        int directiveIndex = existingFragment.indexOf(FRAGMENT_DIRECTIVE_DELIMITER);
        String baseFragment =
                directiveIndex >= 0
                        ? existingFragment.substring(0, directiveIndex)
                        : existingFragment;

        // 2. When selector is empty, remove any existing ":~:" directives from the URL.
        if (selector.isEmpty()) {
            if (directiveIndex < 0) {
                return url;
            }
            return baseFragment.isEmpty() ? baseUrl : baseUrl + "#" + baseFragment;
        }

        // 3. Otherwise, append ":~:text=<selector>" to baseFragment.
        return baseUrl + "#" + baseFragment + LinkToTextHelper.TEXT_FRAGMENT_PREFIX + selector;
    }
}
