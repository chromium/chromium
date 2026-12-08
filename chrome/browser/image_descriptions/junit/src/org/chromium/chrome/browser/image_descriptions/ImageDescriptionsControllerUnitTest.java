// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.image_descriptions;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.device.DeviceConditions;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.net.ConnectionType;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.widget.ToastManager;

/** Unit tests for {@link ImageDescriptionsController} */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowToast.class})
public class ImageDescriptionsControllerUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ImageDescriptionsController.Natives mControllerJniMock;

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile.Natives mProfileJniMock;

    private final PrefService mPrefService = PrefService.createForTesting();

    @Mock private ModalDialogManager mModalDialogManager;

    @Mock private MockWebContents mWebContents;

    private Activity mActivity;
    private ImageDescriptionsController mController;
    private ImageDescriptionsControllerDelegate mDelegate;

    @Before
    public void setUp() throws Exception {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        ToastManager.resetForTesting();
        ShadowToast.reset();

        ProfileJni.setInstanceForTesting(mProfileJniMock);
        when(mProfileJniMock.fromWebContents(mWebContents)).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);

        ImageDescriptionsControllerJni.setInstanceForTesting(mControllerJniMock);

        mController = ImageDescriptionsController.getInstance();
        mDelegate = ImageDescriptionsController.getInstance().getDelegate();
    }

    @After
    public void tearDown() throws Exception {
        DeviceConditions.sForceConnectionTypeForTesting = false;
    }

    private void assertImageDescriptionsSettings(boolean enabled, boolean onlyOnWifi) {
        Assert.assertEquals(
                enabled, mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID));
        Assert.assertEquals(
                onlyOnWifi, mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI));
    }

    private void simulateMenuItemClick() {
        mController.onImageDescriptionsMenuItemSelected(
                mActivity, mModalDialogManager, mWebContents);
    }

    @Test
    public void testUserPrefs_justOnceCounter() {
        mDelegate.getImageDescriptionsJustOnce(false, mWebContents);
        Assert.assertEquals(1, mPrefService.getInteger(Pref.IMAGE_DESCRIPTIONS_JUST_ONCE_COUNT));
        Assert.assertFalse(
                "Don't ask again should only be true if our just once count is >= 3",
                mController.shouldShowDontAskAgainOption(mProfile));

        mDelegate.getImageDescriptionsJustOnce(false, mWebContents);
        Assert.assertEquals(2, mPrefService.getInteger(Pref.IMAGE_DESCRIPTIONS_JUST_ONCE_COUNT));
        Assert.assertFalse(
                "Don't ask again should only be true if our just once count is >= 3",
                mController.shouldShowDontAskAgainOption(mProfile));

        mDelegate.getImageDescriptionsJustOnce(false, mWebContents);
        Assert.assertEquals(3, mPrefService.getInteger(Pref.IMAGE_DESCRIPTIONS_JUST_ONCE_COUNT));
        Assert.assertTrue(
                "Don't ask again should be true since our just once count is >= 3",
                mController.shouldShowDontAskAgainOption(mProfile));
    }

    @Test
    public void testUserPrefs_dontAskAgain() {
        Assert.assertFalse(
                "By default, dont ask again should be false",
                mPrefService.getBoolean(Pref.IMAGE_DESCRIPTIONS_DONT_ASK_AGAIN));

        mDelegate.getImageDescriptionsJustOnce(true, mWebContents);

        Assert.assertTrue(
                "After user sets dont ask again, value should stay true",
                mPrefService.getBoolean(Pref.IMAGE_DESCRIPTIONS_DONT_ASK_AGAIN));
    }

    @Test
    public void testUserPrefs_incognitoUsesOriginalProfile() {
        when(mProfileJniMock.fromWebContents(mWebContents)).thenReturn(mIncognitoProfile);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);

        mDelegate.getImageDescriptionsJustOnce(true, mWebContents);

        Assert.assertEquals(1, mPrefService.getInteger(Pref.IMAGE_DESCRIPTIONS_JUST_ONCE_COUNT));
        Assert.assertTrue(mPrefService.getBoolean(Pref.IMAGE_DESCRIPTIONS_DONT_ASK_AGAIN));
    }

    @Test
    public void testUserPrefs_userEnablesFeature() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, false);
        // The registered default.
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI, true);
        Assert.assertFalse(
                "Image descriptions should be disabled by default",
                mController.imageDescriptionsEnabled(mProfile));

        mDelegate.enableImageDescriptions(mProfile);
        mDelegate.setOnlyOnWifiRequirement(false, mProfile);
        Assert.assertTrue(mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID));
        Assert.assertFalse(mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI));

        mDelegate.setOnlyOnWifiRequirement(true, mProfile);
        Assert.assertTrue(mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI));
    }

    @Test
    public void testUserPrefs_userDisablesFeature() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, true);
        Assert.assertTrue(
                "Image descriptions should be enabled",
                mController.imageDescriptionsEnabled(mProfile));

        mDelegate.disableImageDescriptions(mProfile);
        Assert.assertFalse(
                mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID));
    }

    @Test
    public void testUserPrefs_userGetsDescriptionsJustOnce() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, false);
        Assert.assertFalse(
                "Image descriptions should be disabled by default",
                mController.imageDescriptionsEnabled(mProfile));

        mDelegate.getImageDescriptionsJustOnce(false, mWebContents);
        assertImageDescriptionsSettings(false, false);
        verify(mControllerJniMock, times(1)).getImageDescriptionsOnce(mWebContents);
    }

    @Test
    public void testMenuItemSelected_featureEnabled() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, true);
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI, false);
        Assert.assertTrue(
                "Image descriptions should be enabled",
                mController.imageDescriptionsEnabled(mProfile));

        simulateMenuItemClick();

        Assert.assertFalse(
                mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID));
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());

        Assert.assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.image_descriptions_toast_off),
                        R.id.toast_text));
    }

    @Test
    public void testMenuItemSelected_featureEnabled_onlyOnWifi_ethernetConnected()
            throws Exception {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, true);
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI, true);
        Assert.assertTrue(
                "Image descriptions should be enabled",
                mController.imageDescriptionsEnabled(mProfile));
        Assert.assertTrue(
                "Image descriptions only on wifi option should be enabled",
                mController.onlyOnWifiEnabled(mProfile));

        // Setup ETHERNET connection
        DeviceConditions.sForceConnectionTypeForTesting = true;
        DeviceConditions.mConnectionTypeForTesting = ConnectionType.CONNECTION_ETHERNET;

        simulateMenuItemClick();

        Assert.assertFalse(
                mPrefService.getBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID));
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mControllerJniMock, never()).getImageDescriptionsOnce(eq(mWebContents));

        Assert.assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.image_descriptions_toast_off),
                        R.id.toast_text));
    }

    @Test
    public void testMenuItemSelected_featureEnabled_onlyOnWifi_noWifi() throws Exception {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, true);
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ONLY_ON_WIFI, true);
        Assert.assertTrue(
                "Image descriptions should be enabled",
                mController.imageDescriptionsEnabled(mProfile));
        Assert.assertTrue(
                "Image descriptions only on wifi option should be enabled",
                mController.onlyOnWifiEnabled(mProfile));

        // Setup no wifi condition.
        DeviceConditions.sForceConnectionTypeForTesting = true;
        DeviceConditions.mConnectionTypeForTesting = ConnectionType.CONNECTION_NONE;

        simulateMenuItemClick();

        assertImageDescriptionsSettings(true, true);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mControllerJniMock, times(1)).getImageDescriptionsOnce(eq(mWebContents));

        Assert.assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.image_descriptions_toast_just_once),
                        R.id.toast_text));
    }

    @Test
    public void testMenuItemSelected_dontAskAgainEnabled() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, false);
        mPrefService.setBoolean(Pref.IMAGE_DESCRIPTIONS_DONT_ASK_AGAIN, true);
        Assert.assertFalse(
                "Image descriptions should be disabled",
                mController.imageDescriptionsEnabled(mProfile));

        simulateMenuItemClick();

        assertImageDescriptionsSettings(false, false);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mControllerJniMock, times(1)).getImageDescriptionsOnce(eq(mWebContents));

        Assert.assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.image_descriptions_toast_just_once),
                        R.id.toast_text));
    }

    @Test
    public void testMenuItemSelected_featureDisabled() {
        mPrefService.setBoolean(Pref.ACCESSIBILITY_IMAGE_LABELS_ENABLED_ANDROID, false);
        mPrefService.setBoolean(Pref.IMAGE_DESCRIPTIONS_DONT_ASK_AGAIN, false);

        simulateMenuItemClick();

        verify(mModalDialogManager, times(1)).showDialog(any(), anyInt());
    }
}
