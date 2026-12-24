// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.permissions;

import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.StringRes;

import org.hamcrest.Matchers;
import org.junit.Assert;

import org.chromium.base.ApkInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.permissions.PermissionTestRule.PermissionUpdateWaiter;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.browser.LocationSettingsTestUtil;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.device.geolocation.LocationProviderOverrider;
import org.chromium.device.geolocation.MockLocationProvider;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.AndroidPermissionDelegate;
import org.chromium.ui.permissions.PermissionCallback;

import java.util.Arrays;
import java.util.Set;
import java.util.TreeSet;

/** Utility class to help test the runtime permission prompt (Android level prompt). */
public class RuntimePermissionTestUtils {
    public enum RuntimePromptResponse {
        GRANT,
        DENY,
        NEVER_ASK_AGAIN,
        ASSERT_NEVER_ASKED,
        ALREADY_GRANTED, // Also implies "ASSERT_NEVER_ASKED"
    }

    /** Utility delegate to provide the permissions to be requested and the runtime response. */
    public static class TestAndroidPermissionDelegate implements AndroidPermissionDelegate {
        private RuntimePromptResponse mResponse;
        private final Set<String> mRequestablePermissions;
        private final Set<String> mGrantedPermissions;

        public TestAndroidPermissionDelegate(
                final String[] requestablePermissions, final RuntimePromptResponse response) {
            mRequestablePermissions = new TreeSet<>(Arrays.asList(requestablePermissions));
            mGrantedPermissions = new TreeSet<>();
            mResponse = response;
            if (mResponse == RuntimePromptResponse.ALREADY_GRANTED) {
                mGrantedPermissions.addAll(mRequestablePermissions);
                mResponse = RuntimePromptResponse.ASSERT_NEVER_ASKED;
            }
        }

        @Override
        public boolean hasPermission(final String permission) {
            return mGrantedPermissions.contains(permission);
        }

        @Override
        public boolean canRequestPermission(final String permission) {
            return mRequestablePermissions.contains(permission);
        }

        @Override
        public boolean isPermissionRevokedByPolicy(final String permission) {
            return false;
        }

        @Override
        public void requestPermissions(
                final String[] permissions, final PermissionCallback callback) {
            Assert.assertNotSame(
                    "Runtime permission requested.",
                    mResponse,
                    RuntimePromptResponse.ASSERT_NEVER_ASKED);
            // Call back needs to be made async.
            new Handler(Looper.getMainLooper())
                    .post(
                            () -> {
                                int[] grantResults = new int[permissions.length];
                                for (int i = 0; i < permissions.length; ++i) {
                                    if (mRequestablePermissions.contains(permissions[i])
                                            && mResponse == RuntimePromptResponse.GRANT) {
                                        mGrantedPermissions.add(permissions[i]);
                                        grantResults[i] = PackageManager.PERMISSION_GRANTED;
                                    } else {
                                        grantResults[i] = PackageManager.PERMISSION_DENIED;
                                        if (mResponse == RuntimePromptResponse.NEVER_ASK_AGAIN) {
                                            mRequestablePermissions.remove(permissions[i]);
                                        }
                                    }
                                }
                                callback.onRequestPermissionsResult(permissions, grantResults);
                            });
        }

        @Override
        public boolean handlePermissionResult(
                final int requestCode, final String[] permissions, final int[] grantResults) {
            return false;
        }

        public void setResponse(RuntimePromptResponse response) {
            mResponse = response;
        }
    }

    public static void setupGeolocationSystemMock(boolean enabled) {
        LocationSettingsTestUtil.setSystemLocationSettingEnabled(enabled);
        LocationProviderOverrider.setLocationProviderImpl(new MockLocationProvider());
        ThreadUtils.runOnUiThreadBlocking(
                () -> LocationProviderOverrider.clearCachedGeopositionsForTesting());
    }

    public static void setupGeolocationSystemMock() {
        setupGeolocationSystemMock(true);
    }

    private static void waitUntilDifferentDialogIsShowing(
            final ChromeActivity activity, final PropertyModel previousDialog) {
        CriteriaHelper.pollUiThread(
                () -> {
                    final ModalDialogManager manager = activity.getModalDialogManager();
                    Criteria.checkThat(manager, Matchers.notNullValue());
                    Criteria.checkThat(manager.isShowing(), Matchers.is(true));
                    Criteria.checkThat(
                            manager.getCurrentDialogForTest(), Matchers.not(previousDialog));
                });
    }

    /**
     * Run a test related to the runtime permission prompt, based on the specified parameters.
     *
     * @param page The current page Station to navigate from.
     * @param permissionTestRule The PermissionTestRule of the calling test.
     * @param testAndroidPermissionDelegate The TestAndroidPermissionDelegate to be used for this
     *     test.
     * @param testUrl The URL of the test page to load in order to run the text.
     * @param expectPermissionAllowed Whether to expect that the permissions is granted by the end
     *     of the test.
     * @param promptDecision What to respond on the Chrome permission promp. (`null` means skip
     *     waiting for a permission prompt at all).
     * @param waitForMissingPermissionPrompt Whether to wait for a Chrome dialog informing the user
     *     that the Android permission is missing.
     * @param waitForUpdater Whether to wait for the test page to update the window title to confirm
     *     the test's success.
     * @param javascriptToExecute Some javascript to execute after the page loads (empty or null to
     *     skip).
     * @param missingPermissionPromptTextId The resource string id that matches the text of the
     *     missing permission prompt dialog (0 if not applicable).
     * @return The destination {@link WebPageStation} after loading {@code testUrl}.
     */
    public static WebPageStation runTest(
            final CtaPageStation page,
            final PermissionTestRule permissionTestRule,
            final TestAndroidPermissionDelegate testAndroidPermissionDelegate,
            final String testUrl,
            final boolean expectPermissionAllowed,
            final @PermissionTestRule.PromptDecision int promptDecision,
            final boolean waitForMissingPermissionPrompt,
            final boolean waitForUpdater,
            final String javascriptToExecute,
            final @StringRes int missingPermissionPromptTextId)
            throws Exception {
        return runTestInternal(
                page,
                permissionTestRule,
                testAndroidPermissionDelegate,
                testUrl,
                expectPermissionAllowed,
                promptDecision,
                waitForMissingPermissionPrompt,
                waitForUpdater,
                javascriptToExecute,
                missingPermissionPromptTextId,
                /* useForgivingClick= */ false);
    }

    private static WebPageStation runTestInternal(
            final CtaPageStation page,
            final PermissionTestRule permissionTestRule,
            final TestAndroidPermissionDelegate testAndroidPermissionDelegate,
            final String testUrl,
            final boolean expectPermissionAllowed,
            final @PermissionTestRule.PromptDecision int promptDecision,
            final boolean waitForMissingPermissionPrompt,
            final boolean waitForUpdater,
            final String javascriptToExecute,
            final @StringRes int missingPermissionPromptTextId,
            final boolean useForgivingClick)
            throws Exception {
        final ChromeActivity activity = page.getActivity();
        final Tab tab = page.getTab();
        final PermissionUpdateWaiter permissionUpdateWaiter =
                new PermissionUpdateWaiter(
                        expectPermissionAllowed ? "Granted" : "Denied", activity);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        activity.getWindowAndroid()
                                .setAndroidPermissionDelegate(testAndroidPermissionDelegate);
                        tab.addObserver(permissionUpdateWaiter);
                    });
            final String url = permissionTestRule.getURL(testUrl);
            final WebPageStation webPage = page.loadWebPageProgrammatically(url);

            if (javascriptToExecute != null && !javascriptToExecute.isEmpty()) {
                JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult(
                        webPage.webContentsElement.value(), javascriptToExecute);
            }

            PropertyModel askPermissionDialogModel = null;
            if (promptDecision != PermissionTestRule.PromptDecision.NONE) {
                // A permission prompt dialog is expected. Wait for chrome to display and accept or
                // deny.
                PermissionTestRule.waitForDialog(activity);
                waitUntilDifferentDialogIsShowing(activity, /* previousDialog= */ null);
                askPermissionDialogModel =
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> activity.getModalDialogManager().getCurrentDialogForTest());

                if (useForgivingClick) {
                    PermissionTestRule.replyToDialogForgiving(promptDecision, activity);
                } else {
                    PermissionTestRule.replyToDialog(promptDecision, activity);
                }

                if (waitForMissingPermissionPrompt) {
                    // Wait for Chrome to inform user that a permission is missing --> different
                    // dialog
                    waitUntilDifferentDialogIsShowing(activity, askPermissionDialogModel);
                }
            }

            if (waitForMissingPermissionPrompt) {
                // Wait for the dialog that informs the user permissions are missing, when the
                // initial prompt is rejected or expected to not be shown.
                if (promptDecision != PermissionTestRule.PromptDecision.ALLOW) {
                    waitUntilDifferentDialogIsShowing(activity, askPermissionDialogModel);
                }

                // Verify the correct missing permission string resource is displayed.
                String actualText =
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> {
                                    final View dialogText =
                                            activity.getModalDialogManager()
                                                    .getCurrentDialogForTest()
                                                    .get(ModalDialogProperties.CUSTOM_VIEW)
                                                    .findViewById(R.id.text);
                                    return ((TextView) dialogText).getText().toString();
                                });
                String appName = ApkInfo.getHostPackageLabel();
                Assert.assertEquals(
                        activity.getResources().getString(missingPermissionPromptTextId, appName),
                        actualText);

                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            final ModalDialogManager manager = activity.getModalDialogManager();
                            int dialogType = manager.getCurrentType();
                            manager.getCurrentPresenterForTest()
                                    .dismissCurrentDialog(
                                            dialogType == ModalDialogType.APP
                                                    ? DialogDismissalCause
                                                            .NAVIGATE_BACK_OR_TOUCH_OUTSIDE
                                                    : DialogDismissalCause.NAVIGATE_BACK);
                        });
            }

            if (waitForUpdater) {
                // PermissionUpdateWaiter should register a response.
                permissionUpdateWaiter.waitForNumUpdates(0);
            }
            return webPage;
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        tab.removeObserver(permissionUpdateWaiter);
                        if (activity.getWindowAndroid() != null) {
                            activity.getWindowAndroid().setAndroidPermissionDelegate(null);
                        }
                    });
        }
    }

    /**
     * Identical to {@link #runTest} but uses {@link PermissionTestRule#replyToDialogForgiving} to
     * bypass Espresso's default 90% visibility requirement for clicks.
     */
    public static WebPageStation runTestForgiving(
            final CtaPageStation page,
            final PermissionTestRule permissionTestRule,
            final TestAndroidPermissionDelegate testAndroidPermissionDelegate,
            final String testUrl,
            final boolean expectPermissionAllowed,
            final @PermissionTestRule.PromptDecision int promptDecision,
            final boolean waitForMissingPermissionPrompt,
            final boolean waitForUpdater,
            final String javascriptToExecute,
            final @StringRes int missingPermissionPromptTextId)
            throws Exception {
        return runTestInternal(
                page,
                permissionTestRule,
                testAndroidPermissionDelegate,
                testUrl,
                expectPermissionAllowed,
                promptDecision,
                waitForMissingPermissionPrompt,
                waitForUpdater,
                javascriptToExecute,
                missingPermissionPromptTextId,
                /* useForgivingClick= */ true);
    }
}
