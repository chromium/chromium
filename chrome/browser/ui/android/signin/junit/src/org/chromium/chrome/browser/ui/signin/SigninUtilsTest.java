// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.junit.Assume.assumeTrue;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.provider.Browser;
import android.provider.Settings;
import android.view.ContextThemeWrapper;

import androidx.browser.customtabs.CustomTabsIntent;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentUtils;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.ui.widget.ToastManager;

/** Unit tests for {@link SigninUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninUtilsTest {
    private static final String INFO_PAGE_URL = "https://example.com/info";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    // TODO(crbug.com/433919394): Use FakeSigninManager instead.
    @Mock private SigninManager mSigninManagerMock;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
    }

    @After
    public void tearDown() {
        ShadowToast.reset();
        ToastManager.resetForTesting();
    }

    @Test
    public void testOpenDeviceSettingsForAllAccounts() {
        assertTrue(SigninUtils.openDeviceSettingsForAllAccounts(mActivity));

        final Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Settings.ACTION_SYNC_SETTINGS, intent.getAction());
        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
    }

    @Test
    public void testShowInfoPage() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        SigninUtils.showInfoPage(activity, INFO_PAGE_URL);

        // The page should be opened in a self-trusted custom tab of this app on top of the current
        // activity.
        Intent intent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(INFO_PAGE_URL, intent.getDataString());
        assertEquals(activity.getPackageName(), intent.getPackage());
        assertTrue(intent.hasExtra(CustomTabsIntent.EXTRA_SESSION));
        assertEquals(
                CustomTabsIntent.SHOW_PAGE_TITLE,
                intent.getIntExtra(
                        CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE, CustomTabsIntent.NO_TITLE));
        assertEquals(0, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                CustomTabsUiType.INFO_PAGE,
                intent.getIntExtra(CustomTabsIntentUtils.EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT));
        assertEquals(
                activity.getPackageName(), intent.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
        assertEquals(
                CustomTabsIntent.COLOR_SCHEME_LIGHT,
                intent.getIntExtra(CustomTabsIntent.EXTRA_COLOR_SCHEME, -1));
    }

    @Test
    public void testShowInfoPage_wrappedActivityContext() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        Context wrappedContext = new ContextThemeWrapper(activity, 0);

        SigninUtils.showInfoPage(wrappedContext, INFO_PAGE_URL);

        Intent intent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(0, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    public void testShowInfoPage_applicationContextAddsNewTaskFlag() {
        Context appContext = ContextUtils.getApplicationContext();

        SigninUtils.showInfoPage(appContext, INFO_PAGE_URL);

        Intent intent = shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    @Config(qualifiers = "night")
    public void testShowInfoPage_nightMode() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        SigninUtils.showInfoPage(activity, INFO_PAGE_URL);

        Intent intent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(
                CustomTabsIntent.COLOR_SCHEME_DARK,
                intent.getIntExtra(CustomTabsIntent.EXTRA_COLOR_SCHEME, -1));
    }

    @Test
    public void testShowInfoPage_nonHttpsUrl() {
        assumeTrue(BuildConfig.ENABLE_ASSERTS);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        assertThrows(
                AssertionError.class,
                () -> SigninUtils.showInfoPage(activity, "http://example.com/info"));
        assertNull(shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testShowCantAddAccountToast() {
        SigninUtils.showCantAddAccountToast(mActivity);

        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.signin_cant_add_account_toast_message),
                        R.id.toast_text));
    }

    @Test
    public void testOpenDeviceSettingsForAllAccountsUnlessBlocked_addingAllowed() {
        when(mSigninManagerMock.canAddAccount()).thenReturn(true);

        SigninUtils.openDeviceSettingsForAllAccountsUnlessBlocked(mActivity, mSigninManagerMock);

        final Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Settings.ACTION_SYNC_SETTINGS, intent.getAction());
    }

    @Test
    public void testOpenDeviceSettingsForAllAccountsUnlessBlocked_addingBlocked() {
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);

        SigninUtils.openDeviceSettingsForAllAccountsUnlessBlocked(mActivity, mSigninManagerMock);

        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }
}
