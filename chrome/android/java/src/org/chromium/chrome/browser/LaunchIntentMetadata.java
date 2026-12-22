// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import android.content.ComponentName;
import android.content.Intent;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.annotation.CheckResult;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApkInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.nio.ByteBuffer;
import java.security.SecureRandom;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * UI-thread-only in-process store for dispatcher-computed launch metadata, keyed by a 32-byte
 * {@link SecureRandom} token on the dispatched {@link Intent}.
 *
 * <p>Storing these fields in memory instead of raw Intent extras prevents spoofing via direct
 * launches to exported activities (e.g. {@link ChromeTabbedActivity}) and Android 10-12L {@code
 * BaseBundle} Parcel mismatches. A {@code byte[]} token fails {@code
 * PersistableBundle.isValidType()} (auto-stripped by {@code Intent.removeUnsafeExtras()} on API
 * 29-32) and avoids {@code toUri()}/{@code toString()} leaks; Android 13+ relies on explicit {@link
 * #stripToken} calls on outbound copies.
 *
 * <p>Lookups are non-destructive and bounded by access-order LRU eviction, failing closed after
 * process death.
 */
@NullMarked
public final class LaunchIntentMetadata {
    private static final String TAG = "LaunchIntentMeta";

    @VisibleForTesting
    public static final String EXTRA_LAUNCH_METADATA_TOKEN =
            "org.chromium.chrome.browser.launch_metadata_token";

    @VisibleForTesting static final int TOKEN_BYTE_LENGTH = 32;
    @VisibleForTesting static final int MAX_ENTRIES = 64;

    private static @Nullable SecureRandom sSecureRandom;
    private static final Map<ByteBuffer, LaunchIntentMetadata> sMetadataByToken =
            new LinkedHashMap<>(0, 0.75f, /* accessOrder= */ true) {
                @Override
                protected boolean removeEldestEntry(
                        Map.Entry<ByteBuffer, LaunchIntentMetadata> eldest) {
                    return size() > MAX_ENTRIES;
                }
            };

    private final @Nullable String mCallingActivityPackage;
    private final @Nullable String mLaunchedFromPackage;
    private final @Nullable String mActivityReferrer;
    private final boolean mCctEarlyNav;
    private final boolean mLaunchedViaChromeLauncherActivity;
    private final boolean mStartedTabbedChromeTask;

    /** Builder for {@link LaunchIntentMetadata}. */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static final class Builder {
        private @Nullable String mCallingActivityPackage;
        private @Nullable String mLaunchedFromPackage;
        private @Nullable String mActivityReferrer;
        private boolean mCctEarlyNav;
        private boolean mLaunchedViaChromeLauncherActivity;
        private boolean mStartedTabbedChromeTask;

        public Builder setCallingActivityPackage(@Nullable String callingActivityPackage) {
            mCallingActivityPackage = callingActivityPackage;
            return this;
        }

        public Builder setLaunchedFromPackage(@Nullable String launchedFromPackage) {
            mLaunchedFromPackage = launchedFromPackage;
            return this;
        }

        public Builder setActivityReferrer(@Nullable String activityReferrer) {
            mActivityReferrer = activityReferrer;
            return this;
        }

        public Builder setCctEarlyNav(boolean cctEarlyNav) {
            mCctEarlyNav = cctEarlyNav;
            return this;
        }

        public Builder setLaunchedViaChromeLauncherActivity(
                boolean launchedViaChromeLauncherActivity) {
            mLaunchedViaChromeLauncherActivity = launchedViaChromeLauncherActivity;
            return this;
        }

        public Builder setStartedTabbedChromeTask(boolean startedTabbedChromeTask) {
            mStartedTabbedChromeTask = startedTabbedChromeTask;
            return this;
        }

        public LaunchIntentMetadata build() {
            return new LaunchIntentMetadata(this);
        }
    }

    private LaunchIntentMetadata(Builder builder) {
        mCallingActivityPackage = builder.mCallingActivityPackage;
        mLaunchedFromPackage = builder.mLaunchedFromPackage;
        mActivityReferrer = builder.mActivityReferrer;
        mCctEarlyNav = builder.mCctEarlyNav;
        mLaunchedViaChromeLauncherActivity = builder.mLaunchedViaChromeLauncherActivity;
        mStartedTabbedChromeTask = builder.mStartedTabbedChromeTask;
    }

    private LaunchIntentMetadata(LaunchIntentMetadata other, boolean cctEarlyNav) {
        mCallingActivityPackage = other.mCallingActivityPackage;
        mLaunchedFromPackage = other.mLaunchedFromPackage;
        mActivityReferrer = other.mActivityReferrer;
        mCctEarlyNav = cctEarlyNav;
        mLaunchedViaChromeLauncherActivity = other.mLaunchedViaChromeLauncherActivity;
        mStartedTabbedChromeTask = other.mStartedTabbedChromeTask;
    }

    private boolean isEmpty() {
        return mCallingActivityPackage == null
                && mLaunchedFromPackage == null
                && mActivityReferrer == null
                && !mCctEarlyNav
                && !mLaunchedViaChromeLauncherActivity
                && !mStartedTabbedChromeTask;
    }

    /**
     * Strips any token extra from {@code intent} without deleting the stored entry. Drops all
     * extras if {@link Intent#removeExtra} fails on a corrupt parcel.
     */
    public static void stripToken(@Nullable Intent intent) {
        if (intent == null) return;
        try {
            intent.removeExtra(EXTRA_LAUNCH_METADATA_TOKEN);
        } catch (RuntimeException e) {
            Log.e(TAG, "removeExtra failed for launch metadata token.", e);
            intent.replaceExtras((Bundle) null);
        }
    }

    /**
     * Strips any token from {@code bundle} without deleting the stored entry. Attempts {@link
     * Bundle#clear()} on unparcel failures and returns {@code false}; callers must omit {@code
     * bundle} when {@code false} is returned.
     */
    @CheckResult
    public static boolean stripToken(@Nullable Bundle bundle) {
        if (bundle == null) return true;
        try {
            bundle.remove(EXTRA_LAUNCH_METADATA_TOKEN);
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "remove failed for launch metadata token from Bundle.", e);
            try {
                // BaseBundle.initializeFromParcelLocked() may commit a partially populated mMap
                // before rethrowing; clear() wipes any already-unparcelled token.
                bundle.clear();
            } catch (RuntimeException ignored) {
                // Bundle remained parcelled; caller must omit it.
            }
            return false;
        }
    }

    private static boolean targetsSelf(Intent intent) {
        if (intent.getSelector() != null) return false;
        String hostPackage = ApkInfo.getHostPackageName();
        String targetPackage = intent.getPackage();
        boolean hasPackage = !TextUtils.isEmpty(targetPackage);
        if (hasPackage && !hostPackage.equals(targetPackage)) return false;
        ComponentName component = intent.getComponent();
        if (component != null) return hostPackage.equals(component.getPackageName());
        return hasPackage;
    }

    /**
     * Associates {@code metadata} with {@code targetIntent} via a fresh token after stripping any
     * existing token. Refuses non-self intents, empty metadata, and failed extra writes.
     */
    static void attach(Intent targetIntent, LaunchIntentMetadata metadata) {
        ThreadUtils.assertOnUiThread();
        stripToken(targetIntent);
        boolean toSelf = targetsSelf(targetIntent);
        assert toSelf : "LaunchIntentMetadata may only be attached to intents targeting self.";
        if (!toSelf) return;
        attachAfterStrip(targetIntent, metadata);
    }

    private static @Nullable ByteBuffer attachAfterStrip(
            Intent targetIntent, LaunchIntentMetadata metadata) {
        if (metadata.isEmpty()) return null;
        SecureRandom random = sSecureRandom;
        if (random == null) {
            random = new SecureRandom();
            sSecureRandom = random;
        }
        byte[] token = new byte[TOKEN_BYTE_LENGTH];
        random.nextBytes(token);
        // Pass a defensive copy so mutating the extra cannot corrupt the ByteBuffer map key.
        if (!safePutToken(targetIntent, token.clone())) return null;
        ByteBuffer key = ByteBuffer.wrap(token);
        sMetadataByToken.put(key, metadata);
        return key;
    }

    /** Removes the token extra from {@code intent} and deletes its stored entry, if any. */
    static void remove(Intent intent) {
        ThreadUtils.assertOnUiThread();
        ByteBuffer key = sMetadataByToken.isEmpty() ? null : getTokenKey(intent);
        stripToken(intent);
        if (key != null) sMetadataByToken.remove(key);
    }

    /**
     * Marks early Custom Tab navigation on {@code intent}, updating a live entry in place without
     * adopting unrecognized tokens or writing to non-self intents.
     */
    static void markCctEarlyNav(Intent intent) {
        ThreadUtils.assertOnUiThread();
        if (!targetsSelf(intent)) {
            stripToken(intent);
            assert false : "LaunchIntentMetadata may only be attached to intents targeting self.";
            return;
        }
        if (!sMetadataByToken.isEmpty()) {
            ByteBuffer existingKey = getTokenKey(intent);
            if (existingKey != null) {
                LaunchIntentMetadata existing = sMetadataByToken.get(existingKey);
                if (existing != null) {
                    if (!existing.mCctEarlyNav) {
                        sMetadataByToken.put(
                                existingKey,
                                new LaunchIntentMetadata(existing, /* cctEarlyNav= */ true));
                    }
                    return;
                }
            }
        }
        // Never store under an unrecognized (potentially attacker-supplied) token key.
        stripToken(intent);
        attachAfterStrip(intent, new Builder().setCctEarlyNav(true).build());
    }

    private static boolean safePutToken(Intent intent, byte[] token) {
        try {
            intent.putExtra(EXTRA_LAUNCH_METADATA_TOKEN, token);
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "putExtra failed for launch metadata token.", e);
            return false;
        }
    }

    private static @Nullable ByteBuffer getTokenKey(@Nullable Intent intent) {
        if (intent == null) return null;
        byte @Nullable [] token =
                IntentUtils.safeGetByteArrayExtra(intent, EXTRA_LAUNCH_METADATA_TOKEN);
        if (token == null || token.length != TOKEN_BYTE_LENGTH) return null;
        return ByteBuffer.wrap(token);
    }

    private static @Nullable LaunchIntentMetadata lookup(@Nullable Intent intent) {
        ThreadUtils.assertOnUiThread();
        if (intent == null || sMetadataByToken.isEmpty()) return null;
        ByteBuffer key = getTokenKey(intent);
        return key != null ? sMetadataByToken.get(key) : null;
    }

    public static @Nullable String getCallingActivityPackage(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null ? metadata.mCallingActivityPackage : null;
    }

    public static @Nullable String getLaunchedFromPackage(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null ? metadata.mLaunchedFromPackage : null;
    }

    public static @Nullable String getActivityReferrer(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null ? metadata.mActivityReferrer : null;
    }

    public static boolean isCctEarlyNav(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null && metadata.mCctEarlyNav;
    }

    public static boolean isLaunchedViaChromeLauncherActivity(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null && metadata.mLaunchedViaChromeLauncherActivity;
    }

    public static boolean isStartedTabbedChromeTask(@Nullable Intent intent) {
        LaunchIntentMetadata metadata = lookup(intent);
        return metadata != null && metadata.mStartedTabbedChromeTask;
    }

    /** Attaches {@code metadata} to {@code intent} for tests and registers per-token teardown. */
    public static void putForTesting(Intent intent, LaunchIntentMetadata metadata) {
        ThreadUtils.assertOnUiThread();
        stripToken(intent);
        ByteBuffer key = attachAfterStrip(intent, metadata);
        if (key != null) {
            ResettersForTesting.register(
                    () -> {
                        ThreadUtils.assertOnUiThread();
                        sMetadataByToken.remove(key);
                    });
        }
    }

    static void clearForTesting() {
        ThreadUtils.assertOnUiThread();
        sMetadataByToken.clear();
    }
}
