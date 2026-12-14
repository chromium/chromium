// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.external_intents;

import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.text.TextUtils;

import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Evaluates server-configured intent filters against outgoing external {@link Intent}s.
 *
 * <p>Controlled via two comma-separated feature parameters under {@link
 * ExternalIntentsFeatures#EXTERNAL_INTENT_FILTER}:
 *
 * <ul>
 *   <li>{@link #PARAM_BLOCK_PACKAGES}: Target package names to block on outgoing intents, checked
 *       via {@link #isPackageBlocked(String)} and {@link #containsBlockedPackage(List)}.
 *   <li>{@link #PARAM_STRIP_EXTRAS}: Specific extra keys to strip in place via {@link
 *       #stripBlockedExtras(Intent)} before allowing the intent to proceed.
 * </ul>
 */
@NullMarked
public class ServerControlledIntentFilter {
    /** Comma-separated list of specific extra keys to remove from outgoing intents. */
    public static final String PARAM_STRIP_EXTRAS = "strip_extras";

    /** Comma-separated list of target package names to block from outgoing intents. */
    public static final String PARAM_BLOCK_PACKAGES = "block_packages";

    private ServerControlledIntentFilter() {}

    /**
     * Strips any extra keys configured in {@link #PARAM_STRIP_EXTRAS} from {@code intent} in place.
     */
    public static void stripBlockedExtras(Intent intent) {
        ThreadUtils.assertOnUiThread();
        if (intent.getExtras() == null) return;
        for (String key : parseFeatureParam(PARAM_STRIP_EXTRAS)) {
            IntentUtils.safeRemoveExtra(intent, key);
        }
    }

    /**
     * Returns whether {@code packageName} is blocked by the active {@link #PARAM_BLOCK_PACKAGES}
     * configuration.
     */
    public static boolean isPackageBlocked(@Nullable String packageName) {
        ThreadUtils.assertOnUiThread();
        if (TextUtils.isEmpty(packageName)) return false;
        return parseFeatureParam(PARAM_BLOCK_PACKAGES).contains(packageName);
    }

    /**
     * Returns whether any resolved handler in {@code resolvingInfos} belongs to a package blocked
     * by the active {@link #PARAM_BLOCK_PACKAGES} configuration.
     */
    public static boolean containsBlockedPackage(List<ResolveInfo> resolvingInfos) {
        ThreadUtils.assertOnUiThread();
        Set<String> blockedPackages = parseFeatureParam(PARAM_BLOCK_PACKAGES);
        if (blockedPackages.isEmpty()) return false;
        for (ResolveInfo info : resolvingInfos) {
            if (info.activityInfo != null
                    && info.activityInfo.packageName != null
                    && blockedPackages.contains(info.activityInfo.packageName)) {
                return true;
            }
        }
        return false;
    }

    private static Set<String> parseFeatureParam(String paramName) {
        if (!ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER.isEnabled()) {
            return Collections.emptySet();
        }
        String raw =
                ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER.getFieldTrialParamByFeatureAsString(
                        paramName);
        if (TextUtils.isEmpty(raw)) return Collections.emptySet();
        return parseCommaSeparatedList(raw);
    }

    private static Set<String> parseCommaSeparatedList(String rawConfig) {
        Set<String> tokens = new HashSet<>();
        for (String token : rawConfig.split(",", -1)) {
            String trimmed = token.trim();
            if (!trimmed.isEmpty()) tokens.add(trimmed);
        }
        return tokens.isEmpty() ? Collections.emptySet() : Collections.unmodifiableSet(tokens);
    }
}
