// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.thirdparty;

import android.app.Activity;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.twa.test.TwaTestContracts;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/**
 * Exported foreground helper activity in the third-party app ({@code org.chromium.twa.thirdparty})
 * that seeds files in {@link TestThirdPartyProvider} and dispatches cross-UID share or
 * file-handling intents into the TWA client app ({@code org.chromium.twa.test}).
 */
@NullMarked
public class TestThirdPartyShareActivity extends Activity {
    private static final String KEY_FORWARDED = "org.chromium.twa.thirdparty.KEY_FORWARDED";

    private boolean mForwarded;

    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // Guard against Activity recreation re-dispatching a duplicate forward intent.
        if (savedInstanceState != null && savedInstanceState.getBoolean(KEY_FORWARDED, false)) {
            mForwarded = true;
            finish();
            return;
        }

        Intent incoming = getIntent();
        ArrayList<Uri> forwardUris =
                getParcelableUriList(incoming, TwaTestContracts.TP_EXTRA_FORWARD_URIS);
        if (incoming.getBooleanExtra(TwaTestContracts.TP_EXTRA_REVOKE_CHROME_GRANTS, false)) {
            for (Uri uri : requireNonEmptyUris(forwardUris, "TP_EXTRA_REVOKE_CHROME_GRANTS")) {
                revokeUriPermission(
                        TwaTestContracts.CHROME_TESTS_PACKAGE,
                        uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION
                                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            }
        }
        if (incoming.getBooleanExtra(TwaTestContracts.TP_EXTRA_RESET_FILES, false)) {
            TestThirdPartyProvider.clearAllFiles(this);
        }

        ArrayList<String> seedNames =
                incoming.getStringArrayListExtra(TwaTestContracts.TP_EXTRA_SEED_FILE_NAMES);
        ArrayList<String> seedContents =
                incoming.getStringArrayListExtra(TwaTestContracts.TP_EXTRA_SEED_FILE_CONTENTS);
        if ((seedNames == null) != (seedContents == null)) {
            throw new IllegalArgumentException(
                    "TP_EXTRA_SEED_FILE_NAMES and TP_EXTRA_SEED_FILE_CONTENTS must both be"
                            + " provided");
        }
        if (seedNames != null && seedContents != null) {
            if (seedNames.size() != seedContents.size()) {
                throw new IllegalArgumentException(
                        "TP_EXTRA_SEED_FILE_NAMES and TP_EXTRA_SEED_FILE_CONTENTS size mismatch: "
                                + seedNames.size()
                                + " vs "
                                + seedContents.size());
            }
            try {
                for (int i = 0; i < seedNames.size(); i++) {
                    TestThirdPartyProvider.seedFile(this, seedNames.get(i), seedContents.get(i));
                }
            } catch (IOException e) {
                throw new RuntimeException("Failed seeding third-party test file", e);
            }
        }

        boolean grantReadToChromeOnly =
                incoming.getBooleanExtra(
                        TwaTestContracts.TP_EXTRA_GRANT_READ_TO_CHROME_ONLY, false);
        if (grantReadToChromeOnly) {
            for (Uri uri : requireNonEmptyUris(forwardUris, "TP_EXTRA_GRANT_READ_TO_CHROME_ONLY")) {
                grantUriPermission(
                        TwaTestContracts.CHROME_TESTS_PACKAGE,
                        uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION);
            }
        }

        if (incoming.getBooleanExtra(TwaTestContracts.TP_EXTRA_SKIP_FORWARD, false)) {
            mForwarded = true;
            finish();
            return;
        }

        String forwardAction = incoming.getStringExtra(TwaTestContracts.TP_EXTRA_FORWARD_ACTION);
        if (TextUtils.isEmpty(forwardAction)) {
            forwardAction = Intent.ACTION_SEND;
        }

        Intent forwardIntent = new Intent(forwardAction);
        forwardIntent.setComponent(
                new ComponentName(
                        TwaTestContracts.TWA_PACKAGE, TwaTestContracts.TWA_LAUNCHER_ACTIVITY));

        Bundle forwardExtras = incoming.getBundleExtra(TwaTestContracts.TP_EXTRA_FORWARD_EXTRAS);
        if (forwardExtras != null) {
            forwardIntent.putExtras(forwardExtras);
        }

        String subject = incoming.getStringExtra(Intent.EXTRA_SUBJECT);
        if (subject != null) {
            forwardIntent.putExtra(Intent.EXTRA_SUBJECT, subject);
        }
        String text = incoming.getStringExtra(Intent.EXTRA_TEXT);
        if (text != null) {
            forwardIntent.putExtra(Intent.EXTRA_TEXT, text);
        }

        if (Intent.ACTION_SEND.equals(forwardAction)) {
            forwardIntent.setType("text/plain");
            if (forwardUris != null && !forwardUris.isEmpty()) {
                forwardIntent.putExtra(Intent.EXTRA_STREAM, forwardUris.get(0));
            }
        }

        boolean omitGrant = incoming.getBooleanExtra(TwaTestContracts.TP_EXTRA_OMIT_GRANT, false);
        boolean grantWrite = incoming.getBooleanExtra(TwaTestContracts.TP_EXTRA_GRANT_WRITE, false);
        if (!omitGrant && !grantReadToChromeOnly && forwardUris != null && !forwardUris.isEmpty()) {
            attachClipData(forwardIntent, forwardUris);
            int flags = Intent.FLAG_GRANT_READ_URI_PERMISSION;
            if (grantWrite) {
                flags |= Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
            }
            forwardIntent.addFlags(flags);
        }

        forwardIntent.putExtra(TwaTestContracts.EXTRA_FROM_TEST_HARNESS, true);
        forwardIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        mForwarded = true;
        startActivity(forwardIntent);
        finish();
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putBoolean(KEY_FORWARDED, mForwarded);
    }

    private static ArrayList<Uri> requireNonEmptyUris(
            @Nullable ArrayList<Uri> uris, String extraName) {
        if (uris == null || uris.isEmpty()) {
            throw new IllegalArgumentException(
                    extraName + " requires non-empty TP_EXTRA_FORWARD_URIS");
        }
        for (Uri uri : uris) {
            if (uri == null) {
                throw new IllegalArgumentException(
                        "TP_EXTRA_FORWARD_URIS must not contain null entries");
            }
        }
        return uris;
    }

    private static void attachClipData(Intent outIntent, List<Uri> uris) {
        if (uris.isEmpty()) {
            return;
        }
        ClipData clipData = ClipData.newRawUri("thirdparty_uris", uris.get(0));
        for (int i = 1; i < uris.size(); i++) {
            clipData.addItem(new ClipData.Item(uris.get(i)));
        }
        outIntent.setClipData(clipData);
    }

    private static @Nullable ArrayList<Uri> getParcelableUriList(Intent intent, String key) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            return intent.getParcelableArrayListExtra(key, Uri.class);
        }
        return getParcelableUriListLegacy(intent, key);
    }

    @SuppressWarnings("deprecation")
    private static @Nullable ArrayList<Uri> getParcelableUriListLegacy(Intent intent, String key) {
        return intent.getParcelableArrayListExtra(key);
    }
}
