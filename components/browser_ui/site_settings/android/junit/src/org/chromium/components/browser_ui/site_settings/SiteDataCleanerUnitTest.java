// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.site_settings;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browsing_data.content.BrowsingDataInfo;
import org.chromium.components.browsing_data.content.BrowsingDataModel;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.content_settings.ProviderType;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link SiteDataCleaner}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SiteDataCleanerUnitTest {

    public static final Website ORIGIN_1 =
            new Website(WebsiteAddress.create("https://google.com"), null);
    public static final Website ORIGIN_2 =
            new Website(WebsiteAddress.create("mail.google.com"), null);
    public static final Website ORIGIN_3 =
            new Website(WebsiteAddress.create("https://docs.google.com"), null);
    public static final String GOOGLE_COM = "google.com";
    public static final WebsiteGroup GROUP =
            new WebsiteGroup(
                    GOOGLE_COM, new ArrayList<>(Arrays.asList(ORIGIN_1, ORIGIN_2, ORIGIN_3)));
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WebsitePreferenceBridge.Natives mBridgeMock;

    @Mock private BrowserContextHandle mContextHandle;

    @Mock private SiteSettingsDelegate mSiteSettingsDelegate;

    @Mock private BrowsingDataModel mBrowsingDataModel;

    @Before
    public void setUp() {
        WebsitePreferenceBridgeJni.setInstanceForTesting(mBridgeMock);
        doReturn(mContextHandle).when(mSiteSettingsDelegate).getBrowserContextHandle();
    }

    @Test
    public void testClearData() {
        final AtomicInteger callbacksReceived = new AtomicInteger(0);
        final Runnable callback = callbacksReceived::incrementAndGet;
        SiteDataCleaner.clearData(mSiteSettingsDelegate, GROUP, callback);
        // Check that the callback was invoked only once.
        Assert.assertEquals(1, callbacksReceived.get());
        // Verify that the bridge is called for each of the websites.
        for (Website website : GROUP.getWebsites()) {
            verify(mBridgeMock).clearCookieData(mContextHandle, website.getAddress().getOrigin());
            verify(mBridgeMock).clearBannerData(mContextHandle, website.getAddress().getOrigin());
            verify(mBridgeMock)
                    .clearMediaLicenses(mContextHandle, website.getAddress().getOrigin());
        }
    }

    @Test
    public void testClearDataWithBDM() {
        HashMap<Origin, BrowsingDataInfo> map = buildBrowsingDataModelInfo();

        doReturn(true).when(mSiteSettingsDelegate).isBrowsingDataModelFeatureEnabled();
        doReturn(map).when(mBrowsingDataModel).getBrowsingDataInfo(any(), anyBoolean());

        doAnswer(this::mockBDMCallback)
                .when(mSiteSettingsDelegate)
                .getBrowsingDataModel(MockitoHelper.anyCallback());

        doAnswer(this::mockBDMRemoveCallback)
                .when(mBrowsingDataModel)
                .removeBrowsingData(anyString(), any(Runnable.class));

        final AtomicInteger callbacksReceived = new AtomicInteger(0);
        final Runnable callback = callbacksReceived::incrementAndGet;
        SiteDataCleaner.clearData(mSiteSettingsDelegate, ORIGIN_1, callback);

        // Check that the callback was invoked only once.
        Assert.assertEquals(1, callbacksReceived.get());

        verify(mBridgeMock, times(1))
                .clearBannerData(mContextHandle, ORIGIN_1.getAddress().getOrigin());
        verify(mBridgeMock, times(1))
                .clearCookieData(mContextHandle, ORIGIN_1.getAddress().getOrigin());

        // Media licenses are cleared in the BDM.
        verify(mBridgeMock, times(0))
                .clearMediaLicenses(mContextHandle, ORIGIN_1.getAddress().getOrigin());
    }

    @Test
    public void testClearDataClearsCookiesAndStorageInfoBeforeCallback() {
        Website site = new Website(WebsiteAddress.create("https://example.com"), null);
        site.setCookiesInfo(new CookiesInfo(3));
        site.addStorageInfo(new StorageInfo("example.com", 512));
        Assert.assertEquals(3, site.getNumberOfCookies());
        Assert.assertEquals(512, site.getTotalUsage());

        doAnswer(
                        invocation -> {
                            WebsitePreferenceBridge.StorageInfoClearedCallback clearedCallback =
                                    invocation.getArgument(2);
                            clearedCallback.onStorageInfoCleared();
                            return null;
                        })
                .when(mBridgeMock)
                .clearStorageData(any(), anyString(), any());

        final AtomicInteger cookiesInsideCallback = new AtomicInteger(-1);
        final AtomicInteger usageInsideCallback = new AtomicInteger(-1);
        SiteDataCleaner.clearData(
                mSiteSettingsDelegate,
                site,
                () -> {
                    cookiesInsideCallback.set(site.getNumberOfCookies());
                    usageInsideCallback.set((int) site.getTotalUsage());
                });

        Assert.assertEquals(0, cookiesInsideCallback.get());
        Assert.assertEquals(0, usageInsideCallback.get());
        Assert.assertEquals(0, site.getNumberOfCookies());
        Assert.assertEquals(0, site.getTotalUsage());

        Website cookiesOnlySite = new Website(WebsiteAddress.create("https://cookies.com"), null);
        cookiesOnlySite.setCookiesInfo(new CookiesInfo(2));
        final AtomicInteger cookiesOnlyInsideCallback = new AtomicInteger(-1);
        SiteDataCleaner.clearData(
                mSiteSettingsDelegate,
                cookiesOnlySite,
                () -> cookiesOnlyInsideCallback.set(cookiesOnlySite.getNumberOfCookies()));
        Assert.assertEquals(0, cookiesOnlyInsideCallback.get());
        Assert.assertEquals(0, cookiesOnlySite.getNumberOfCookies());
    }

    @Test
    public void testClearDataWithBDMClearsCookiesAndStorageInfoBeforeCallback() {
        Website site = new Website(WebsiteAddress.create("https://google.com"), null);
        site.setCookiesInfo(new CookiesInfo(4));
        site.setLocalStorageInfo(new LocalStorageInfo("https://google.com", 256, false));
        site.addStorageInfo(new StorageInfo("google.com", 1024));
        site.addSharedDictionaryInfo(
                new SharedDictionaryInfo("https://google.com", "https://google.com", 128));
        Assert.assertEquals(4, site.getNumberOfCookies());
        Assert.assertEquals(1408, site.getTotalUsage());

        doReturn(true).when(mSiteSettingsDelegate).isBrowsingDataModelFeatureEnabled();
        doAnswer(this::mockBDMCallback)
                .when(mSiteSettingsDelegate)
                .getBrowsingDataModel(MockitoHelper.anyCallback());
        doAnswer(this::mockBDMRemoveCallback)
                .when(mBrowsingDataModel)
                .removeBrowsingData(anyString(), any(Runnable.class));

        final AtomicInteger cookiesInsideCallback = new AtomicInteger(-1);
        final AtomicInteger usageInsideCallback = new AtomicInteger(-1);
        SiteDataCleaner.clearData(
                mSiteSettingsDelegate,
                site,
                () -> {
                    cookiesInsideCallback.set(site.getNumberOfCookies());
                    usageInsideCallback.set((int) site.getTotalUsage());
                });

        Assert.assertEquals(0, cookiesInsideCallback.get());
        Assert.assertEquals(0, usageInsideCallback.get());
        Assert.assertEquals(0, site.getNumberOfCookies());
        Assert.assertEquals(0, site.getTotalUsage());
    }

    @Test
    public void testResetPermissionsRevokesFileSystemAccessGrantsAndClearsOtherPermissions() {
        String origin = "https://example.com";
        doReturn(new String[][] {{"/path/a", "/path/b"}, {"a.txt", "b.txt"}})
                .when(mSiteSettingsDelegate)
                .getFileSystemAccessGrants(origin);

        WebsiteAddress address = WebsiteAddress.create(origin);
        Website site = new Website(address, null);
        FileEditingInfo fileEditingInfo = new FileEditingInfo(mSiteSettingsDelegate, origin);
        Assert.assertEquals(2, fileEditingInfo.getGrants().size());
        site.setFileEditingInfo(fileEditingInfo);
        site.setContentSettingException(
                ContentSettingsType.JAVASCRIPT,
                new ContentSettingException(
                        ContentSettingsType.JAVASCRIPT,
                        origin,
                        ContentSetting.BLOCK,
                        ProviderType.PREF_PROVIDER,
                        /* isEmbargoed= */ false));
        site.setPermissionInfo(
                new PermissionInfo(
                        ContentSettingsType.FILE_SYSTEM_WRITE_GUARD,
                        origin,
                        null,
                        /* isEmbargoed= */ false));
        site.addChosenObjectInfo(
                new ChosenObjectInfo(
                        ContentSettingsType.USB_CHOOSER_DATA,
                        origin,
                        "Device",
                        "{}",
                        /* isManaged= */ false));
        site.addEmbeddedPermission(
                new ContentSettingException(
                        ContentSettingsType.STORAGE_ACCESS,
                        "https://embedded.example",
                        origin,
                        ContentSetting.ALLOW,
                        ProviderType.PREF_PROVIDER,
                        /* expirationInDays= */ 0,
                        /* isEmbargoed= */ false));

        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, site);

        verify(mSiteSettingsDelegate, times(1)).revokeFileSystemAccessGrants(origin);
        verify(mSiteSettingsDelegate, never())
                .revokeFileSystemAccessGrant(anyString(), anyString());
        verify(mSiteSettingsDelegate, times(1)).getFileSystemAccessGrants(origin);
        Assert.assertTrue(fileEditingInfo.getGrants().isEmpty());
        verify(mBridgeMock)
                .setContentSettingCustomScope(
                        mContextHandle,
                        ContentSettingsType.JAVASCRIPT,
                        origin,
                        WebsitePreferenceBridge.SITE_WILDCARD,
                        ContentSetting.DEFAULT);
        verify(mBridgeMock)
                .setPermissionSettingForOrigin(
                        mContextHandle,
                        ContentSettingsType.FILE_SYSTEM_WRITE_GUARD,
                        origin,
                        origin,
                        ContentSetting.DEFAULT);
        verify(mBridgeMock)
                .revokeObjectPermission(
                        mContextHandle, ContentSettingsType.USB_CHOOSER_DATA, origin, "{}");
        verify(mBridgeMock)
                .setContentSettingCustomScope(
                        mContextHandle,
                        ContentSettingsType.STORAGE_ACCESS,
                        "https://embedded.example",
                        origin,
                        ContentSetting.DEFAULT);
    }

    @Test
    public void testResetPermissionsRevokesFileSystemAccessGrantsWithoutFileEditingInfo() {
        String origin1 = "https://example.com";
        Website siteWithoutEmbedder = new Website(WebsiteAddress.create(origin1), null);
        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, siteWithoutEmbedder);
        verify(mSiteSettingsDelegate, times(1)).revokeFileSystemAccessGrants(origin1);

        String origin2 = "https://same-origin.example";
        WebsiteAddress address2 = WebsiteAddress.create(origin2);
        Website siteWithSameEmbedder = new Website(address2, address2);
        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, siteWithSameEmbedder);
        verify(mSiteSettingsDelegate, times(1)).revokeFileSystemAccessGrants(origin2);
    }

    @Test
    public void testResetPermissionsGroupRevokesFileSystemAccessGrants() {
        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, GROUP);

        verify(mSiteSettingsDelegate, times(1))
                .revokeFileSystemAccessGrants(ORIGIN_1.getAddress().getOrigin());
        verify(mSiteSettingsDelegate, times(1))
                .revokeFileSystemAccessGrants(ORIGIN_3.getAddress().getOrigin());
        verify(mSiteSettingsDelegate, never())
                .revokeFileSystemAccessGrants(ORIGIN_2.getAddress().getOrigin());
    }

    @Test
    public void testResetPermissionsSkipsWildcardHostOnlyAndEmbeddedSites() {
        Website thirdPartyWildcard =
                new Website(
                        WebsiteAddress.create(WebsitePreferenceBridge.SITE_WILDCARD),
                        WebsiteAddress.create("https://example.com"));
        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, thirdPartyWildcard);

        String[] skippedPatterns = {
            WebsitePreferenceBridge.SITE_WILDCARD,
            "[*.]example.com",
            "https://[*.]example.com",
            "http://[*.]localhost:8080",
            "https://*",
            "file:///*",
            "file:///tmp/sample.txt",
            "https://",
            "http://",
            "chrome-extension://",
            "about:blank",
            "data:text/html,hi",
            "localhost",
        };
        for (String pattern : skippedPatterns) {
            Website site = new Website(WebsiteAddress.create(pattern), null);
            SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, site);
        }

        Website crossOriginEmbedded =
                new Website(
                        WebsiteAddress.create("https://embedded.example"),
                        WebsiteAddress.create("https://top-level.example"));
        SiteDataCleaner.resetPermissions(mSiteSettingsDelegate, crossOriginEmbedded);

        verify(mSiteSettingsDelegate, never()).revokeFileSystemAccessGrants(anyString());
    }

    private static HashMap<Origin, BrowsingDataInfo> buildBrowsingDataModelInfo() {
        var map = new HashMap<Origin, BrowsingDataInfo>();
        var origin = Origin.create(new GURL(ORIGIN_1.getAddress().getOrigin()));
        map.put(origin, new BrowsingDataInfo(origin, 0, 100, false));
        return map;
    }

    private Object mockBDMCallback(InvocationOnMock invocation) {
        Callback<BrowsingDataModel> callback = invocation.getArgument(0);
        callback.onResult(mBrowsingDataModel);
        return null;
    }

    private Object mockBDMRemoveCallback(InvocationOnMock invocation) {
        var callback = (Runnable) invocation.getArguments()[1];
        callback.run();
        return null;
    }
}
