// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import androidx.annotation.Nullable;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.site_settings.ChromeSiteSettingsDelegate;
import org.chromium.chrome.browser.site_settings.ChromeSiteSettingsDelegateJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.site_settings.BaseSiteSettingsFragment;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.browsing_data.content.BrowsingDataModel;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.page_info.PageInfoControllerDelegate;
import org.chromium.components.page_info.PageInfoMainController;
import org.chromium.components.page_info.PageInfoPermissionsController;
import org.chromium.components.page_info.PageInfoPermissionsController.PermissionObject;
import org.chromium.components.page_info.PageInfoRowView;
import org.chromium.components.permissions.AndroidPermissionRequester;
import org.chromium.components.permissions.PermissionUtil;
import org.chromium.components.permissions.PermissionUtilJni;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.HashMap;
import java.util.List;

/** Tests for PageInfoPermissionsController. */
@RunWith(RobolectricTestRunner.class)
public class PageInfoPermissionsControllerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Mock private PageInfoMainController mMainController;
    @Mock private PageInfoControllerDelegate mDelegate;
    @Mock private WebContents mWebContents;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private PermissionUtil.Natives mPermissionUtilJni;
    @Mock private ChromeSiteSettingsDelegate.Natives mSiteSettingsDelegateJni;
    @Mock private WebsitePreferenceBridge.Natives mWebsitePreferenceBridgeJni;
    @Mock private Profile mProfile;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BrowsingDataModel mBrowsingDataModel;

    private Activity mActivity;
    private GURL mPageUrl;
    private PageInfoPermissionsController mController;
    private boolean mRequestAndroidPermissionsResult;
    private AndroidPermissionRequester.RequestDelegate mRequestDelegateCaptured;

    @Before
    public void setUp() {
        PermissionUtilJni.setInstanceForTesting(mPermissionUtilJni);
        mPageUrl = new GURL("https://example.com");

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        PageInfoRowView rowView = new PageInfoRowView(mActivity, null);
        when(mMainController.getURL()).thenReturn(mPageUrl);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);

        mController =
                new PageInfoPermissionsController(
                        mMainController,
                        rowView,
                        mDelegate,
                        mWebContents,
                        ContentSettingsType.NOTIFICATIONS) {
                    @Override
                    protected boolean requestAndroidPermissions(
                            WindowAndroid windowAndroid,
                            int[] contentSettingsTypes,
                            AndroidPermissionRequester.RequestDelegate delegate) {
                        mRequestDelegateCaptured = delegate;
                        return mRequestAndroidPermissionsResult;
                    }

                    @Override
                    protected boolean canCreateSubpageFragment() {
                        return true;
                    }

                    @Override
                    protected @Nullable View addSubpageFragment(BaseSiteSettingsFragment fragment) {
                        return null;
                    }

                    @Override
                    protected void removeSubpageFragment() {}
                };
    }

    @After
    public void tearDown() {
        PermissionUtilJni.setInstanceForTesting(null);
    }

    @Test
    public void testOnNotificationSubscribeClicked_RequestsPermission_Granted() {
        when(mPermissionUtilJni.resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW))
                .thenReturn(true);
        mRequestAndroidPermissionsResult = true;
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Permissions.ClapperLoud.PageInfo.OsPromptResolved", true);

        mController.onNotificationSubscribeClicked();

        mRequestDelegateCaptured.onAndroidPermissionAccepted();

        verify(mPermissionUtilJni)
                .resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnNotificationSubscribeClicked_RequestsPermission_OS_Level_Canceled() {
        mRequestAndroidPermissionsResult = true;
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Permissions.ClapperLoud.PageInfo.OsPromptResolved", false);

        mController.onNotificationSubscribeClicked();

        mRequestDelegateCaptured.onAndroidPermissionCanceled();

        verify(mPermissionUtilJni).dismissNotificationsPermissionRequest(mWebContents, mPageUrl);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnNotificationSubscribeClicked_PermissionAlreadyGranted() {
        when(mPermissionUtilJni.resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW))
                .thenReturn(true);
        mRequestAndroidPermissionsResult = false;
        mController.onNotificationSubscribeClicked();

        verify(mPermissionUtilJni)
                .resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW);
    }

    @Test
    public void testOnNotificationSubscribeClicked_NullWindow() {
        when(mPermissionUtilJni.resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW))
                .thenReturn(true);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);

        mController.onNotificationSubscribeClicked();

        verify(mPermissionUtilJni)
                .resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.ALLOW);
    }

    @Test
    public void testOnSubpageRemoved_RequestsPermission_Denied() throws Exception {
        PermissionObject permission =
                new PermissionObject(
                        ContentSettingsType.NOTIFICATIONS,
                        "Notifications",
                        "notifications",
                        /* allowed= */ false,
                        /* warningTextResource= */ 0,
                        /* requested= */ true);
        mController.setPermissions(Arrays.asList(permission));

        mController.onSubpageRemoved();

        verify(mPermissionUtilJni)
                .resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.BLOCK);
    }

    @Test
    public void testOnPermissionsReset_RequestsPermission_Revoked() {
        PermissionObject permission =
                new PermissionObject(
                        ContentSettingsType.NOTIFICATIONS,
                        "Notifications",
                        "notifications",
                        /* allowed= */ false,
                        /* warningTextResource= */ 0,
                        /* requested= */ true);
        mController.setPermissions(Arrays.asList(permission));

        mController.onPermissionsReset();

        verify(mPermissionUtilJni)
                .resolveNotificationsPermissionRequest(
                        mWebContents, mPageUrl, ContentSetting.DEFAULT);
    }

    @Test
    @DisableFeatures({
        ContentFeatureList.WEB_BLUETOOTH_NEW_PERMISSIONS_BACKEND,
        ContentFeatureList.WEB_HID,
        PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION,
    })
    public void testClearDataRevokesFileSystemAccessGrants() {
        ChromeSiteSettingsDelegateJni.setInstanceForTesting(mSiteSettingsDelegateJni);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mWebsitePreferenceBridgeJni);

        ChromeSiteSettingsDelegate siteSettingsDelegate =
                spy(new ChromeSiteSettingsDelegate(mActivity, mProfile));
        OneshotSupplierImpl<SnackbarManager> snackbarManagerSupplier = new OneshotSupplierImpl<>();
        snackbarManagerSupplier.set(mSnackbarManager);
        siteSettingsDelegate.setSnackbarManagerSupplier(snackbarManagerSupplier);
        ShadowLooper.idleMainLooper();

        doReturn(true).when(siteSettingsDelegate).isBrowsingDataModelFeatureEnabled();
        doReturn(new HashMap<>()).when(mBrowsingDataModel).getBrowsingDataInfo(any(), anyBoolean());
        doAnswer(
                        invocation -> {
                            Callback<BrowsingDataModel> callback = invocation.getArgument(0);
                            callback.onResult(mBrowsingDataModel);
                            return null;
                        })
                .when(siteSettingsDelegate)
                .getBrowsingDataModel(any());
        when(mDelegate.getSiteSettingsDelegate()).thenReturn(siteSettingsDelegate);
        when(mSiteSettingsDelegateJni.getOriginsWithFileSystemAccessGrants(mProfile))
                .thenReturn(List.of("https://example.com"));
        when(mSiteSettingsDelegateJni.getFileSystemAccessGrants(mProfile, "https://example.com"))
                .thenReturn(new String[][] {{"/path/a"}, {"a.txt"}});

        mController.clearData();

        verify(mSiteSettingsDelegateJni)
                .revokeFileSystemAccessGrants(mProfile, "https://example.com");
        verify(mSiteSettingsDelegateJni, never()).revokeFileSystemAccessGrant(any(), any(), any());
        verify(mSnackbarManager, never()).showSnackbar(any());
        verify(mMainController).refreshPermissions();
    }
}
