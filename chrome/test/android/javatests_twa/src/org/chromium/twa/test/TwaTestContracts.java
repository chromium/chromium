// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import org.chromium.build.annotations.NullMarked;

/**
 * Shared package, component, authority, intent-extra, and control-provider constants exchanged
 * across the three distinct Android apps/UIDs used in cross-UID TWA integration tests:
 *
 * <ul>
 *   <li>Chrome ({@code org.chromium.chrome.tests}, instrumentation target under test)
 *   <li>The TWA client app ({@code org.chromium.twa.test}, {@code JavatestsTwa.apk})
 *   <li>A third-party app ({@code org.chromium.twa.thirdparty}, {@code JavatestsTwaThirdParty.apk})
 * </ul>
 */
@NullMarked
public final class TwaTestContracts {
    private TwaTestContracts() {}

    // Package, component, and ContentProvider authority identifiers for Chrome, the TWA client
    // app, and the third-party app.
    public static final String CHROME_TESTS_PACKAGE = "org.chromium.chrome.tests";
    public static final String CUSTOM_TAB_ACTIVITY =
            "org.chromium.chrome.browser.customtabs.CustomTabActivity";
    public static final String TWA_PACKAGE = "org.chromium.twa.test";
    public static final String TWA_LAUNCHER_ACTIVITY =
            "org.chromium.twa.test.TestTwaLauncherActivity";
    public static final String TWA_CONTROL_AUTHORITY = "org.chromium.twa.test.control";
    public static final String THIRD_PARTY_PACKAGE = "org.chromium.twa.thirdparty";
    public static final String THIRD_PARTY_SHARE_ACTIVITY =
            "org.chromium.twa.thirdparty.TestThirdPartyShareActivity";
    public static final String THIRD_PARTY_AUTHORITY = "org.chromium.twa.thirdparty.provider";

    // Distinct org.chromium.twa.test.* harness extras keep incoming test directives separate from
    // outgoing Chrome TWA extras so spoof-attack tests can inject raw TWA extras independently.
    public static final String EXTRA_TEST_DIRECT_UNEXPORTED_CCT =
            "org.chromium.twa.test.EXTRA_TEST_DIRECT_UNEXPORTED_CCT";
    public static final String EXTRA_LAUNCH_URL = "org.chromium.twa.test.EXTRA_LAUNCH_URL";
    public static final String EXTRA_SESSION_ID = "org.chromium.twa.test.EXTRA_SESSION_ID";
    public static final String EXTRA_DISPLAY_MODE = "org.chromium.twa.test.EXTRA_DISPLAY_MODE";
    public static final String EXTRA_CLIENT_MODE = "org.chromium.twa.test.EXTRA_CLIENT_MODE";
    public static final String EXTRA_FILE_URIS = "org.chromium.twa.test.EXTRA_FILE_URIS";
    public static final String EXTRA_CLIP_DATA_GRANT_FLAGS =
            "org.chromium.twa.test.EXTRA_CLIP_DATA_GRANT_FLAGS";
    public static final String EXTRA_SHARE_TARGET_BUNDLE =
            "org.chromium.twa.test.EXTRA_SHARE_TARGET_BUNDLE";
    public static final String EXTRA_SHARE_DATA_BUNDLE =
            "org.chromium.twa.test.EXTRA_SHARE_DATA_BUNDLE";
    public static final String EXTRA_SKIP_SHARE_CLIP_GRANT =
            "org.chromium.twa.test.EXTRA_SKIP_SHARE_CLIP_GRANT";
    public static final String EXTRA_RAW_EXTRAS_TO_INJECT =
            "org.chromium.twa.test.EXTRA_RAW_EXTRAS_TO_INJECT";
    public static final String EXTRA_REMOVE_TWA_LAUNCH_EXTRA =
            "org.chromium.twa.test.EXTRA_REMOVE_TWA_LAUNCH_EXTRA";
    public static final String EXTRA_NEGATIVE_FILE_URI_STRINGS =
            "org.chromium.twa.test.EXTRA_NEGATIVE_FILE_URI_STRINGS";
    // TestTwaLauncherActivity declares its own taskAffinity ("org.chromium.twa.test.trampoline"),
    // and the launched TWA remains on top of that task after the trampoline finishes. Harness
    // launches should pass Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK
    // together with EXTRA_FROM_TEST_HARNESS (as TestThirdPartyShareActivity does) so repeated
    // launches with filterEquals()-identical intents call onCreate() instead of bringing the old
    // task to front.
    public static final String EXTRA_FROM_TEST_HARNESS =
            "org.chromium.twa.test.EXTRA_FROM_TEST_HARNESS";

    // Supported EXTRA_DISPLAY_MODE values.
    public static final String DISPLAY_MODE_STANDALONE = "standalone";
    public static final String DISPLAY_MODE_MINIMAL_UI = "minimal-ui";
    public static final String DISPLAY_MODE_WCO = "wco";
    public static final String DISPLAY_MODE_IMMERSIVE = "immersive";

    // TestTwaControlProvider methods and Bundle keys.
    public static final String METHOD_CONFIGURE = "configure";
    public static final String METHOD_RESET = "reset";
    public static final String METHOD_GET_STATE = "get_state";

    public static final String KEY_BOOTSTRAP_URL = "bootstrap_url";
    public static final String KEY_SHARE_TARGET = "share_target";
    public static final String KEY_CLIENT_MODE = "client_mode";
    public static final String KEY_LAST_DIRECT_CCT_SECURITY_EXCEPTION =
            "last_direct_cct_security_exception";
    public static final String KEY_LAUNCH_COUNT = "launch_count";
    public static final String KEY_LAST_SESSION_ID = "last_session_id";
    public static final String KEY_LAST_WAS_MULTIPLE_TASK = "last_was_multiple_task";
    public static final String KEY_DELEGATION_EXTRA_COMMAND_COUNT =
            "delegation_extra_command_count";
    public static final String KEY_LAST_DELEGATION_EXTRA_COMMAND = "last_delegation_extra_command";

    // TestTwaDelegationService echo command contract.
    public static final String DELEGATION_COMMAND_ECHO = "echo";
    public static final String DELEGATION_KEY_MESSAGE = "msg";
    public static final String DELEGATION_KEY_REPLY = "reply";
    public static final String DELEGATION_KEY_UID = "uid";
    public static final String DELEGATION_KEY_PACKAGE = "package";

    // TestThirdPartyShareActivity intent extras (third-party app -> TWA client app).
    public static final String TP_EXTRA_RESET_FILES =
            "org.chromium.twa.thirdparty.EXTRA_RESET_FILES";
    public static final String TP_EXTRA_REVOKE_CHROME_GRANTS =
            "org.chromium.twa.thirdparty.EXTRA_REVOKE_CHROME_GRANTS";
    public static final String TP_EXTRA_GRANT_READ_TO_CHROME_ONLY =
            "org.chromium.twa.thirdparty.EXTRA_GRANT_READ_TO_CHROME_ONLY";
    public static final String TP_EXTRA_SKIP_FORWARD =
            "org.chromium.twa.thirdparty.EXTRA_SKIP_FORWARD";
    public static final String TP_EXTRA_SEED_FILE_NAMES =
            "org.chromium.twa.thirdparty.EXTRA_SEED_FILE_NAMES";
    public static final String TP_EXTRA_SEED_FILE_CONTENTS =
            "org.chromium.twa.thirdparty.EXTRA_SEED_FILE_CONTENTS";
    public static final String TP_EXTRA_FORWARD_ACTION =
            "org.chromium.twa.thirdparty.EXTRA_FORWARD_ACTION";
    public static final String TP_EXTRA_FORWARD_URIS =
            "org.chromium.twa.thirdparty.EXTRA_FORWARD_URIS";
    public static final String TP_EXTRA_FORWARD_EXTRAS =
            "org.chromium.twa.thirdparty.EXTRA_FORWARD_EXTRAS";
    public static final String TP_EXTRA_OMIT_GRANT = "org.chromium.twa.thirdparty.EXTRA_OMIT_GRANT";
    public static final String TP_EXTRA_GRANT_WRITE =
            "org.chromium.twa.thirdparty.EXTRA_GRANT_WRITE";
}
