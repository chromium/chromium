// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import android.content.Intent;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.PackageManagerUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.omnibox.SuggestTemplateInfoProtoIntDef.ActionType;
import org.chromium.components.omnibox.action.ActionPresentationMode;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.omnibox.action.OmniboxPedalId;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.url.GURL;

/** A factory creating the OmniboxAction instances. */
@NullMarked
public class OmniboxActionFactory {
    private static volatile @Nullable Boolean sDialerAvailable;

    /** Private constructor to suppress direct instantiation of this class. */
    private OmniboxActionFactory() {}

    /** Pre-warms dialer availability, asynchronously when startup optimizations are enabled. */
    public static void preloadDialerAvailability() {
        if (sDialerAvailable != null) return;
        Runnable queryDialer =
                () -> {
                    if (sDialerAvailable == null) {
                        sDialerAvailable =
                                PackageManagerUtils.canResolveActivity(
                                        new Intent(Intent.ACTION_DIAL));
                    }
                };
        if (ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()) {
            PostTask.postTask(TaskTraits.BEST_EFFORT_MAY_BLOCK, queryDialer);
        } else {
            queryDialer.run();
        }
    }

    /**
     * Returns whether a dialer activity is available (false if the background check is still
     * pending).
     */
    public static boolean isDialerAvailable() {
        ThreadUtils.assertOnUiThread();
        return Boolean.TRUE.equals(sDialerAvailable);
    }

    /**
     * Set whether a dialer activity is available for testing.
     *
     * @param dialerAvailable Whether a dialer activity is available, or {@code null} to reset.
     */
    public static void setDialerAvailableForTesting(@Nullable Boolean dialerAvailable) {
        Boolean oldValue = sDialerAvailable;
        sDialerAvailable = dialerAvailable;
        ResettersForTesting.register(() -> sDialerAvailable = oldValue);
    }

    @CalledByNative
    public static @Nullable OmniboxAction buildCrossDeviceTabAction(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint) {
        return new CrossDeviceTabAction(nativeInstance, hint, accessibilityHint);
    }

    @CalledByNative
    public static @Nullable OmniboxAction buildOmniboxLensOverlayAction(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint) {
        return new OmniboxLensOverlayAction(nativeInstance, hint, accessibilityHint);
    }

    @CalledByNative
    public static OmniboxAction buildOmniboxContextualSearchFulfillmentAction(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint,
            @JniType("GURL") GURL fulfillmentUrl) {
        return new OmniboxContextualSearchFulfillmentAction(
                nativeInstance, hint, accessibilityHint, fulfillmentUrl);
    }

    @CalledByNative
    public static @Nullable OmniboxAction buildOmniboxPedal(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint,
            @OmniboxPedalId int pedalId) {
        return new OmniboxPedal(nativeInstance, hint, accessibilityHint, pedalId);
    }

    @CalledByNative
    public static @Nullable OmniboxAction buildSiteSearchAction(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint,
            @JniType("std::u16string") String keyword,
            @StarterPackId int starterPackId) {
        return new SiteSearchAction(
                nativeInstance, hint, accessibilityHint, keyword, starterPackId);
    }

    @CalledByNative
    public static @Nullable OmniboxAction buildActionInSuggest(
            long nativeInstance,
            @JniType("std::u16string") String hint,
            @JniType("std::u16string") String accessibilityHint,
            @ActionType int actionType,
            @JniType("std::string") String actionUri,
            int tabId,
            @ActionPresentationMode int presentationMode) {
        if (actionType == ActionType.CALL && !isDialerAvailable()) {
            return null;
        }

        return new OmniboxActionInSuggest(
                nativeInstance,
                hint,
                accessibilityHint,
                actionType,
                actionUri,
                tabId,
                presentationMode);
    }
}
