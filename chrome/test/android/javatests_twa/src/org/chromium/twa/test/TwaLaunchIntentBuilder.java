// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcelable;
import android.text.TextUtils;
import android.view.WindowManager;

import androidx.browser.customtabs.CustomTabsSession;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.FileHandlingData;
import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.TrustedWebActivityDisplayMode;
import androidx.browser.trusted.TrustedWebActivityIntent;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.browser.trusted.sharing.ShareData;
import androidx.browser.trusted.sharing.ShareTarget;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Builds outgoing Trusted Web Activity {@link Intent}s for {@link TestTwaLauncherActivity} from
 * test-harness extras, share intents from the third-party app, and Chrome {@code NAVIGATE_NEW}
 * bounces.
 */
@NullMarked
final class TwaLaunchIntentBuilder {
    private static final int DEFAULT_SESSION_ID = 1;

    static final class BuiltLaunch {
        final Intent mIntent;
        final boolean mAllowFileUri;

        BuiltLaunch(Intent intent, boolean allowFileUri) {
            mIntent = intent;
            mAllowFileUri = allowFileUri;
        }
    }

    private TwaLaunchIntentBuilder() {}

    static boolean isBounceMultipleTask(Intent incoming) {
        boolean fromTestHarness =
                incoming.getBooleanExtra(TwaTestContracts.EXTRA_FROM_TEST_HARNESS, false);
        return !fromTestHarness && (incoming.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0;
    }

    static int resolveSessionId(Intent incoming, boolean isBounceMultipleTask) {
        if (incoming.hasExtra(TwaTestContracts.EXTRA_SESSION_ID)) {
            return incoming.getIntExtra(TwaTestContracts.EXTRA_SESSION_ID, DEFAULT_SESSION_ID);
        }
        // Allocate a dynamic session ID when Chrome bounces NAVIGATE_NEW without harness extras.
        if (isBounceMultipleTask) {
            return TwaSessionClient.allocateDynamicSessionId();
        }
        return DEFAULT_SESSION_ID;
    }

    static String resolveLaunchUrl(Intent incoming) {
        String launchUrl = incoming.getStringExtra(TwaTestContracts.EXTRA_LAUNCH_URL);
        if (!TextUtils.isEmpty(launchUrl)) {
            return launchUrl;
        }
        String dataString = incoming.getDataString();
        if (!TextUtils.isEmpty(dataString)) {
            return dataString;
        }
        // Needed for incoming ACTION_SEND from the third-party app and NAVIGATE_NEW bounces lacking
        // a harness URL.
        String configuredBootstrap = TestTwaControlProvider.getConfiguredBootstrapUrl();
        if (!TextUtils.isEmpty(configuredBootstrap)) {
            return configuredBootstrap;
        }
        throw new IllegalStateException(
                "Missing launch URL in intent extras, data URI, and configured bootstrap_url");
    }

    static BuiltLaunch buildLaunchIntent(
            CustomTabsSession session, Intent incoming, boolean isBounceMultipleTask) {
        String launchUrl = resolveLaunchUrl(incoming);
        TrustedWebActivityIntentBuilder builder =
                new TrustedWebActivityIntentBuilder(Uri.parse(launchUrl));

        applyDisplayMode(builder, incoming);

        if (incoming.hasExtra(TwaTestContracts.EXTRA_CLIENT_MODE)) {
            builder.setLaunchHandlerClientMode(
                    incoming.getIntExtra(
                            TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.AUTO));
        } else {
            // Needed for NAVIGATE_NEW bounces where Chrome omits test-harness extras.
            int defaultClientMode = TestTwaControlProvider.getDefaultClientMode();
            if (defaultClientMode != LaunchHandlerClientMode.AUTO) {
                builder.setLaunchHandlerClientMode(defaultClientMode);
            }
        }

        List<Uri> clipGrantUris = new ArrayList<>();
        int clipGrantFlags = 0;
        boolean hasExplicitGrantFlags =
                incoming.hasExtra(TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS);
        int explicitGrantFlags =
                incoming.getIntExtra(TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS, 0);
        boolean allowFileUri = false;

        // Needed for NAVIGATE_NEW bounces carrying file-handling data.
        Bundle incomingFileBundle =
                incoming.getBundleExtra(TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA);
        ArrayList<Uri> extraFileUris =
                getParcelableUriArrayListExtra(incoming, TwaTestContracts.EXTRA_FILE_URIS);
        if (incomingFileBundle != null) {
            FileHandlingData fileHandlingData = FileHandlingData.fromBundle(incomingFileBundle);
            builder.setFileHandlingData(fileHandlingData);
            if (fileHandlingData.uris != null
                    && (!hasExplicitGrantFlags || explicitGrantFlags != 0)) {
                clipGrantUris.addAll(fileHandlingData.uris);
            }
            if (hasExplicitGrantFlags) {
                clipGrantFlags |= explicitGrantFlags;
            } else {
                clipGrantFlags |=
                        incoming.getFlags()
                                & (Intent.FLAG_GRANT_READ_URI_PERMISSION
                                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            }
        } else {
            List<Uri> launchUris = new ArrayList<>();
            if (extraFileUris != null) {
                launchUris.addAll(extraFileUris);
                if (hasExplicitGrantFlags) {
                    if (explicitGrantFlags != 0) {
                        clipGrantUris.addAll(extraFileUris);
                        clipGrantFlags |= explicitGrantFlags;
                    }
                } else {
                    clipGrantUris.addAll(extraFileUris);
                    clipGrantFlags |=
                            Intent.FLAG_GRANT_READ_URI_PERMISSION
                                    | (incoming.getFlags()
                                            & Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                }
            }
            ArrayList<String> negativeFileUriStrings =
                    incoming.getStringArrayListExtra(
                            TwaTestContracts.EXTRA_NEGATIVE_FILE_URI_STRINGS);
            if (negativeFileUriStrings != null) {
                for (String uriString : negativeFileUriStrings) {
                    if (uriString != null && !uriString.isEmpty()) {
                        allowFileUri = true;
                        launchUris.add(Uri.parse(uriString));
                    }
                }
            }
            if (extraFileUris != null || allowFileUri) {
                builder.setFileHandlingData(new FileHandlingData(launchUris));
            }
        }

        List<Uri> shareGrantUris = applyShareParams(builder, incoming);
        if (!shareGrantUris.isEmpty()
                && !incoming.getBooleanExtra(TwaTestContracts.EXTRA_SKIP_SHARE_CLIP_GRANT, false)) {
            clipGrantUris.addAll(shareGrantUris);
            clipGrantFlags |= Intent.FLAG_GRANT_READ_URI_PERMISSION;
        }

        TrustedWebActivityIntent twaIntent = builder.build(session);
        Intent outIntent = twaIntent.getIntent();

        if (isBounceMultipleTask) {
            outIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        }

        if (!clipGrantUris.isEmpty() && clipGrantFlags != 0) {
            attachClipData(outIntent, clipGrantUris);
            outIntent.addFlags(clipGrantFlags);
        } else if (!hasExplicitGrantFlags
                && incoming.getClipData() != null
                && !incoming.getBooleanExtra(TwaTestContracts.EXTRA_SKIP_SHARE_CLIP_GRANT, false)) {
            // Needed for ACTION_SEND / NAVIGATE_NEW bounce URI grant forwarding.
            outIntent.setClipData(incoming.getClipData());
            int inheritedFlags =
                    incoming.getFlags()
                            & (Intent.FLAG_GRANT_READ_URI_PERMISSION
                                    | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            if (inheritedFlags != 0) {
                outIntent.addFlags(inheritedFlags);
            }
        }

        Bundle rawExtras = incoming.getBundleExtra(TwaTestContracts.EXTRA_RAW_EXTRAS_TO_INJECT);
        if (rawExtras != null) {
            outIntent.putExtras(rawExtras);
        }
        if (incoming.getBooleanExtra(TwaTestContracts.EXTRA_REMOVE_TWA_LAUNCH_EXTRA, false)) {
            outIntent.removeExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY);
        }

        return new BuiltLaunch(outIntent, allowFileUri);
    }

    private static void applyDisplayMode(TrustedWebActivityIntentBuilder builder, Intent incoming) {
        String displayMode = incoming.getStringExtra(TwaTestContracts.EXTRA_DISPLAY_MODE);
        if (TextUtils.isEmpty(displayMode)
                || TwaTestContracts.DISPLAY_MODE_STANDALONE.equals(displayMode)) {
            return;
        }
        if (TwaTestContracts.DISPLAY_MODE_IMMERSIVE.equals(displayMode)) {
            builder.setDisplayMode(
                    new TrustedWebActivityDisplayMode.ImmersiveMode(
                            false,
                            WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES));
        } else if (TwaTestContracts.DISPLAY_MODE_MINIMAL_UI.equals(displayMode)) {
            builder.setDisplayMode(new TrustedWebActivityDisplayMode.MinimalUiMode());
        } else if (TwaTestContracts.DISPLAY_MODE_WCO.equals(displayMode)) {
            builder.setDisplayOverrideList(
                    Collections.singletonList(
                            new TrustedWebActivityDisplayMode.WindowControlsOverlayMode()));
        } else {
            throw new IllegalArgumentException("Unrecognized display mode: " + displayMode);
        }
    }

    private static List<Uri> applyShareParams(
            TrustedWebActivityIntentBuilder builder, Intent incoming) {
        Bundle shareTargetBundle =
                incoming.getBundleExtra(TwaTestContracts.EXTRA_SHARE_TARGET_BUNDLE);
        if (shareTargetBundle == null) {
            // Needed for incoming ACTION_SEND from the third-party app without a harness
            // ShareTarget extra.
            shareTargetBundle = TestTwaControlProvider.getConfiguredShareTargetBundle();
        }
        Bundle shareDataBundle = incoming.getBundleExtra(TwaTestContracts.EXTRA_SHARE_DATA_BUNDLE);
        if (shareTargetBundle == null) {
            if (shareDataBundle != null) {
                throw new IllegalArgumentException(
                        "EXTRA_SHARE_DATA_BUNDLE requires a ShareTarget");
            }
            return Collections.emptyList();
        }
        ShareTarget shareTarget = ShareTarget.fromBundle(shareTargetBundle);
        if (shareTarget == null) {
            throw new IllegalArgumentException("Malformed ShareTarget bundle");
        }

        if (shareDataBundle != null) {
            ShareData shareData = ShareData.fromBundle(shareDataBundle);
            builder.setShareParams(shareTarget, shareData);
            return shareData.uris != null ? shareData.uris : Collections.emptyList();
        }

        if (!Intent.ACTION_SEND.equals(incoming.getAction())) {
            return Collections.emptyList();
        }

        String title = incoming.getStringExtra(Intent.EXTRA_SUBJECT);
        String text = incoming.getStringExtra(Intent.EXTRA_TEXT);
        List<Uri> sharedUris = new ArrayList<>();
        Uri singleStream = getParcelableExtraCompat(incoming, Intent.EXTRA_STREAM);
        if (singleStream != null) {
            sharedUris.add(singleStream);
        }
        ShareData shareData = new ShareData(title, text, sharedUris);
        builder.setShareParams(shareTarget, shareData);
        return sharedUris;
    }

    private static void attachClipData(Intent outIntent, List<Uri> uris) {
        if (uris.isEmpty()) {
            return;
        }
        ClipData clipData = ClipData.newRawUri("twa_uris", uris.get(0));
        for (int i = 1; i < uris.size(); i++) {
            clipData.addItem(new ClipData.Item(uris.get(i)));
        }
        outIntent.setClipData(clipData);
    }

    private static @Nullable Uri getParcelableExtraCompat(Intent intent, String key) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            return intent.getParcelableExtra(key, Uri.class);
        }
        return getParcelableExtraLegacy(intent, key);
    }

    @SuppressWarnings("deprecation")
    private static @Nullable Uri getParcelableExtraLegacy(Intent intent, String key) {
        Parcelable parcelable = intent.getParcelableExtra(key);
        return parcelable instanceof Uri ? (Uri) parcelable : null;
    }

    private static @Nullable ArrayList<Uri> getParcelableUriArrayListExtra(
            Intent intent, String key) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            return intent.getParcelableArrayListExtra(key, Uri.class);
        }
        return getParcelableUriArrayListExtraLegacy(intent, key);
    }

    @SuppressWarnings("deprecation")
    private static @Nullable ArrayList<Uri> getParcelableUriArrayListExtraLegacy(
            Intent intent, String key) {
        return intent.getParcelableArrayListExtra(key);
    }
}
