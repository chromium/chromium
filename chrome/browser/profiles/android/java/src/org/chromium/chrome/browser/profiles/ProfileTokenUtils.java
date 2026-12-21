// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import android.content.Intent;

import androidx.annotation.VisibleForTesting;

import com.google.protobuf.InvalidProtocolBufferException;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

import java.util.Base64;

/**
 * Utilities for carrying a {@link Profile} reference through intents, PendingIntents and
 * notifications, so that the receiving side acts on the right Profile.
 *
 * <p>A Profile is represented by the bytes of its {@link ProfileResolver} token, encoded as
 * URL-safe base64. It is stable across restarts and differs between Profiles, including between a
 * regular Profile and its off-the-record Profiles. It is encoded but not opaque: it decodes to the
 * Profile's directory name (and, for off-the-record Profiles, its off-the-record id). Encoded
 * tokens end up persisted (e.g. in PendingIntents and notification tags), so see the comment on the
 * native ProfileToken proto before changing what is encoded.
 */
@NullMarked
public final class ProfileTokenUtils {
    /** Intent extras holding the Profile token, initialized on first use. */
    @VisibleForTesting
    static final class Constants {
        static final String PROFILE_TOKEN_EXTRA =
                ContextUtils.getApplicationContext().getPackageName() + "_profile_token";

        // Extra holding the raw (not encoded) token, used before tokens were encoded.
        // TODO(crbug.com/585922618): Remove in M163 once intents posted before then have expired.
        static final String LEGACY_PROFILE_TOKEN_EXTRA =
                ContextUtils.getApplicationContext().getPackageName() + "_profile_key";
    }

    // Separates the feature's tag prefix from the encoded token in notification tags. Tags end up
    // persisted with posted notifications, so this must not change.
    private static final String NOTIFICATION_TAG_SEPARATOR = ":";

    private ProfileTokenUtils() {}

    /** Returns whether the intent is trusted and carries a {@link Profile}. */
    public static boolean hasProfileToken(Intent intent) {
        return IntentUtils.isTrustedIntentFromSelf(intent)
                && (intent.hasExtra(Constants.PROFILE_TOKEN_EXTRA)
                        || intent.hasExtra(Constants.LEGACY_PROFILE_TOKEN_EXTRA));
    }

    /**
     * Returns the encoded Profile token carried by the intent, or null if the intent is not trusted
     * or carries no token. Doesn't require native and doesn't check that the Profile still exists;
     * resolve the token with {@link #resolveProfileToken}. Tokens added before tokens were encoded
     * are not returned.
     *
     * @param intent The intent that may carry the {@link Profile}.
     */
    public static @Nullable String getProfileToken(Intent intent) {
        if (!IntentUtils.isTrustedIntentFromSelf(intent)) return null;
        return IntentUtils.safeGetStringExtra(intent, Constants.PROFILE_TOKEN_EXTRA);
    }

    /**
     * Copies the Profile token of {@code from}, if it has one, to {@code to}. Use this when an
     * Activity's launch intent is replaced, so that the Activity keeps resolving the same Profile.
     *
     * @param from The trusted intent carrying the Profile token.
     * @param to The intent that should carry the same Profile token. Must target this app.
     */
    public static void copyProfileToken(Intent from, Intent to) {
        String encodedToken = getProfileToken(from);
        if (encodedToken == null) return;
        putProfileToken(to, encodedToken);
    }

    /**
     * Resolves the {@link Profile} of an encoded token returned by {@link #getProfileToken}.
     *
     * @param encodedToken The encoded Profile token.
     * @param profileCallback The callback to be notified with the {@link Profile}, or null if the
     *     token is malformed or the {@link Profile} is not resolved. If the {@link Profile} is
     *     already loaded, this callback will be notified synchronously.
     */
    public static void resolveProfileToken(
            String encodedToken, Callback<@Nullable Profile> profileCallback) {
        byte[] token = decodeToken(encodedToken);
        if (token == null) {
            profileCallback.onResult(null);
            return;
        }
        new ProfileResolver().resolveProfileFromBytes(token, profileCallback);
    }

    /**
     * Adds the {@link Profile} to the intent so that it can be retrieved by the receiving component
     * with {@link #retrieveProfileFromIntent}. Also marks the intent as trusted and sets its {@link
     * Intent#setIdentifier(String) identifier} to the encoded Profile token so that PendingIntents
     * created from otherwise equal intents for different Profiles are distinct, rather than sharing
     * (and overwriting) one PendingIntent. Per-notification or per-action uniqueness within the
     * same Profile belongs in the PendingIntent {@code requestCode}. Setting the identifier doesn't
     * affect how the intent is resolved.
     *
     * <p>The intent must not already have an identifier set.
     *
     * @param profile The {@link Profile} that should be associated with the intent.
     * @param intent The intent that will store the {@link Profile}.
     */
    public static void addProfileToIntent(Profile profile, Intent intent) {
        assert intent.getIdentifier() == null
                : "Intent already has an identifier: " + intent.getIdentifier();
        putProfileToken(intent, encodeToken(profile));
    }

    /**
     * Adds the owning regular {@link Profile} ({@link Profile#getOriginalProfile()}) of {@code
     * profile} to {@code intent} via {@link #addProfileToIntent} when {@link
     * ChromeFeatureList#sAndroidMultiprofile} is enabled.
     *
     * <p>No-op if the feature is disabled. Asserts that neither {@code profile} nor its original
     * profile has started shutting down, and preserves {@link #addProfileToIntent}'s assertion that
     * {@code intent} does not already have an identifier.
     *
     * @param profile The {@link Profile} whose original regular Profile should be attached.
     * @param intent The fresh intent that will store the original {@link Profile}.
     */
    public static void maybeAddOriginalProfileToIntent(Profile profile, Intent intent) {
        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()) return;
        assert !profile.shutdownStarted();
        Profile originalProfile = profile.getOriginalProfile();
        assert !originalProfile.shutdownStarted();
        addProfileToIntent(originalProfile, intent);
    }

    /**
     * Adds the owning regular {@link Profile} of {@code profile} to {@code intent} via {@link
     * #maybeAddOriginalProfileToIntent} when {@link ChromeFeatureList#sAndroidMultiprofile} is
     * enabled and {@code intent} does not already carry a trusted Profile token ({@link
     * #hasProfileToken(Intent)}).
     *
     * <p>Preserves any existing trusted current or legacy Profile token on {@code intent}. When
     * absent, delegates to {@link #maybeAddOriginalProfileToIntent}, asserting that neither {@code
     * profile} nor its original profile has started shutting down and that {@code intent} does not
     * already have an {@link Intent#getIdentifier() identifier}.
     *
     * @param profile The {@link Profile} whose original regular Profile should be attached.
     * @param intent The intent that may already carry a Profile token.
     */
    public static void maybeAddOriginalProfileToIntentIfAbsent(Profile profile, Intent intent) {
        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()) return;
        if (hasProfileToken(intent)) return;
        maybeAddOriginalProfileToIntent(profile, intent);
    }

    private static void putProfileToken(Intent intent, String encodedToken) {
        intent.putExtra(Constants.PROFILE_TOKEN_EXTRA, encodedToken);
        intent.setIdentifier(encodedToken);
        IntentUtils.addTrustedIntentExtras(intent);
    }

    /**
     * Retrieves the {@link Profile} associated with the given intent if one exists. This requires
     * the intent be marked as trusted for it to attempt to retrieve the {@link Profile}.
     *
     * @param intent The intent containing the {@link Profile}.
     * @param profileCallback The callback to be notified if the {@link Profile} is resolved, or
     *     null if the {@link Profile} is not resolved. If the {@link Profile} is already loaded,
     *     this callback will be notified synchronously.
     */
    public static void retrieveProfileFromIntent(
            Intent intent, Callback<@Nullable Profile> profileCallback) {
        if (!IntentUtils.isTrustedIntentFromSelf(intent)) {
            assert !intent.hasExtra(Constants.PROFILE_TOKEN_EXTRA)
                            && !intent.hasExtra(Constants.LEGACY_PROFILE_TOKEN_EXTRA)
                    : "Profile token passed on non-trusted intent.";
            profileCallback.onResult(null);
            return;
        }
        String encodedToken = getProfileToken(intent);
        if (encodedToken != null) {
            resolveProfileToken(encodedToken, profileCallback);
            return;
        }
        String legacyToken =
                IntentUtils.safeGetStringExtra(intent, Constants.LEGACY_PROFILE_TOKEN_EXTRA);
        if (legacyToken == null) {
            profileCallback.onResult(null);
            return;
        }
        new ProfileResolver().resolveProfile(legacyToken, profileCallback);
    }

    /**
     * Returns a notification tag specific to the {@link Profile}, so that each Profile's
     * notifications are separate.
     *
     * @param tagPrefix The feature's notification tag, shared by all Profiles.
     * @param profile The {@link Profile} the notification is for.
     */
    public static String getNotificationTag(String tagPrefix, Profile profile) {
        return buildNotificationTag(tagPrefix, encodeToken(profile));
    }

    /**
     * Returns the notification tag that {@link #getNotificationTag} returns for the {@link Profile}
     * added to the intent with {@link #addProfileToIntent}. Doesn't require native to be
     * initialized, e.g. to dismiss the notification from a receiver.
     *
     * @param tagPrefix The feature's notification tag, shared by all Profiles.
     * @param intent The trusted intent carrying the {@link Profile}.
     * @return The tag, or null if the intent isn't trusted or carries no (current) Profile token.
     */
    public static @Nullable String getNotificationTagFromIntent(String tagPrefix, Intent intent) {
        if (!IntentUtils.isTrustedIntentFromSelf(intent)) return null;
        String encodedToken = IntentUtils.safeGetStringExtra(intent, Constants.PROFILE_TOKEN_EXTRA);
        if (encodedToken == null) return null;
        return buildNotificationTag(tagPrefix, encodedToken);
    }

    /**
     * Parses a URL-safe base64 encoded {@link ProfileToken} proto, as written to intents by {@link
     * #addProfileToIntent}. Safe to call before native is initialized.
     *
     * @param encodedToken The encoded Profile token, or null.
     * @return The parsed {@link ProfileToken}, or null if {@code encodedToken} is null, empty,
     *     malformed, or lacks a {@code relative_path}.
     */
    public static @Nullable ProfileToken parseProfileToken(@Nullable String encodedToken) {
        if (encodedToken == null || encodedToken.isEmpty()) {
            return null;
        }
        byte[] token = decodeToken(encodedToken);
        if (token == null || token.length == 0) {
            return null;
        }
        ProfileToken proto;
        try {
            proto = ProfileToken.parseFrom(token);
        } catch (InvalidProtocolBufferException e) {
            return null;
        }
        // C++ ProfileResolver requires a non-empty subdirectory under UserDataDir; treat an
        // empty relative_path (e.g. default/empty proto) as invalid rather than returning "".
        if (proto.getRelativePath().isEmpty()) {
            return null;
        }
        return proto;
    }

    /**
     * Returns the owning regular profile's directory base name parsed from {@code encodedToken}
     * without requiring native initialization, or null if {@code encodedToken} is null, empty,
     * malformed, or lacks a {@code relative_path}.
     *
     * @param encodedToken The encoded Profile token, or null.
     * @return The owning regular profile directory base name, or null if {@code encodedToken}
     *     cannot be parsed into a valid {@link ProfileToken}.
     */
    public static @Nullable String getOriginalProfileBaseName(@Nullable String encodedToken) {
        ProfileToken parsedToken = parseProfileToken(encodedToken);
        return parsedToken == null ? null : parsedToken.getRelativePath();
    }

    /**
     * Validates that {@code profileToken} represents a regular (non-OTR) profile with a safe
     * directory base name (not empty, {@code "."}, {@code ".."}, or containing {@code '/'}).
     *
     * @param profileToken The {@link ProfileToken} to validate.
     * @throws IllegalArgumentException if {@code profileToken} is off-the-record or has an invalid
     *     {@code relative_path}.
     */
    public static void checkRegularProfileToken(ProfileToken profileToken) {
        if (!profileToken.getOtrProfileId().isEmpty()) {
            throw new IllegalArgumentException(
                    "Invalid token: requires a regular profile token; clear otr_profile_id if"
                            + " parent-profile persistence is intended.");
        }
        checkProfileDirName(profileToken.getRelativePath());
    }

    /**
     * Validates that {@code profileDirName} is a non-empty single directory segment without path
     * separators or traversal segments.
     *
     * @param profileDirName The profile directory base name to validate.
     * @throws IllegalArgumentException if {@code profileDirName} is invalid.
     */
    /* package */ static void checkProfileDirName(String profileDirName) {
        if (profileDirName.isEmpty()
                || profileDirName.equals(".")
                || profileDirName.equals("..")
                || profileDirName.indexOf('/') >= 0) {
            throw new IllegalArgumentException(
                    "\"" + profileDirName + "\" is not a profile directory name.");
        }
    }

    private static String buildNotificationTag(String tagPrefix, String encodedToken) {
        return tagPrefix + NOTIFICATION_TAG_SEPARATOR + encodedToken;
    }

    /* package */ static String encodeTokenBytes(byte[] token) {
        return Base64.getUrlEncoder().withoutPadding().encodeToString(token);
    }

    // LINT.IfChange(SerializeProfileToken)
    /* package */ static byte[] tokenizeToBytes(Profile profile) {
        String baseName = profile.getBaseName();
        if (baseName.isEmpty()) return new byte[0];
        ProfileToken.Builder builder = ProfileToken.newBuilder().setRelativePath(baseName);
        String serializedOtrProfileId = OtrProfileId.serialize(profile.getOtrProfileId());
        if (serializedOtrProfileId != null) {
            builder.setOtrProfileId(serializedOtrProfileId);
        }
        return builder.build().toByteArray();
    }

    // LINT.ThenChange(//chrome/browser/profiles/android/profile_resolver.cc:SerializeProfileToken)

    /* package */ static String encodeToken(Profile profile) {
        return encodeTokenBytes(tokenizeToBytes(profile));
    }

    private static byte @Nullable [] decodeToken(String encodedToken) {
        try {
            return Base64.getUrlDecoder().decode(encodedToken);
        } catch (IllegalArgumentException e) {
            return null;
        }
    }
}
