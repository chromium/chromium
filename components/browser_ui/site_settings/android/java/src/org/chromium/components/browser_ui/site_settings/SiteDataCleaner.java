// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.site_settings;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Encapsulates clearing the data of {@link Website}s and {@link WebsiteGroup}s.
 * Requires native library to be initialized.
 */
@NullMarked
public class SiteDataCleaner {
    /**
     * Clears the data of the specified site.
     *
     * @param siteSettingsDelegate The delegate used to access the browser context and settings.
     * @param site The site whose data should be cleared.
     * @param finishCallback is called when finished.
     */
    public static void clearData(
            SiteSettingsDelegate siteSettingsDelegate, Website site, Runnable finishCallback) {
        String origin = site.getAddress().getOrigin();
        var browserContextHandle = siteSettingsDelegate.getBrowserContextHandle();
        WebsitePreferenceBridgeJni.get().clearCookieData(browserContextHandle, origin);

        if (!siteSettingsDelegate.isBrowsingDataModelFeatureEnabled()) {
            WebsitePreferenceBridgeJni.get().clearMediaLicenses(browserContextHandle, origin);
        }

        WebsitePreferenceBridgeJni.get().clearBannerData(browserContextHandle, origin);
        site.clearAllStoredData(siteSettingsDelegate, finishCallback::run);
    }

    /**
     * Clears the data for each of the sites in a given group.
     *
     * @param siteSettingsDelegate The delegate used to access the browser context and settings.
     * @param group The group of sites whose data should be cleared.
     * @param finishCallback is called when the entire operation is finished.
     */
    public static void clearData(
            SiteSettingsDelegate siteSettingsDelegate,
            WebsiteGroup group,
            Runnable finishCallback) {

        final AtomicInteger callbacksReceived = new AtomicInteger(0);
        List<Website> sites = group.getWebsites();
        final int websitesCount = sites.size();
        if (websitesCount == 0) {
            finishCallback.run();
            return;
        }
        final Runnable singleWebsiteCallback =
                () -> {
                    if (callbacksReceived.incrementAndGet() >= websitesCount) {
                        finishCallback.run();
                    }
                };
        for (Website site : sites) {
            clearData(siteSettingsDelegate, site, singleWebsiteCallback);
        }
    }

    /** Resets the permissions of the specified site. */
    public static void resetPermissions(SiteSettingsDelegate siteSettingsDelegate, Website site) {
        var browserContextHandle = siteSettingsDelegate.getBrowserContextHandle();
        // Clear the permissions.
        for (ContentSettingException exception : site.getContentSettingExceptions()) {
            site.setContentSetting(
                    browserContextHandle,
                    exception.getContentSettingType(),
                    ContentSetting.DEFAULT);
        }
        for (PermissionInfo info : site.getPermissionInfos()) {
            if (info.getContentSettingsType() == ContentSettingsType.GEOLOCATION_WITH_OPTIONS) {
                info.setGeolocationSetting(browserContextHandle, null);
            } else {
                site.setContentSetting(
                        browserContextHandle,
                        info.getContentSettingsType(),
                        ContentSetting.DEFAULT);
            }
        }

        for (ChosenObjectInfo info : site.getChosenObjectInfo()) {
            info.revoke(browserContextHandle);
        }

        for (var exceptions : site.getEmbeddedPermissions().values()) {
            for (var exception : exceptions) {
                exception.setContentSetting(browserContextHandle, ContentSetting.DEFAULT);
            }
        }

        FileEditingInfo fileEditingInfo = site.getFileEditingInfo();
        if (fileEditingInfo != null) {
            fileEditingInfo.revokeGrants(siteSettingsDelegate);
        } else {
            WebsiteAddress address = site.getAddress();
            WebsiteAddress embedder = site.getEmbedder();
            if (address.hasExplicitOrigin() && (embedder == null || embedder.equals(address))) {
                siteSettingsDelegate.revokeFileSystemAccessGrants(address.getOrigin());
            }
        }
    }

    /** Resets the permissions for each of the sites in a given group. */
    public static void resetPermissions(
            SiteSettingsDelegate siteSettingsDelegate, WebsiteGroup group) {
        for (Website site : group.getWebsites()) {
            resetPermissions(siteSettingsDelegate, site);
        }
    }
}
