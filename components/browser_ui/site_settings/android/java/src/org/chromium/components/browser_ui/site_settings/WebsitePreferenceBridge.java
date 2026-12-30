// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.site_settings;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.permissions.PermissionUtil.getGeolocationType;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.FeatureList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingSource;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.content_settings.ProviderType;
import org.chromium.components.location.LocationUtils;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.components.permissions.PermissionsAndroidFeatureMap;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.device.DeviceFeatureList;
import org.chromium.device.DeviceFeatureMap;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Utility class that interacts with native to retrieve and set website settings. */
@NullMarked
public class WebsitePreferenceBridge {
    public static final String SITE_WILDCARD = "*";

    /** Interface for an object that listens to storage info is cleared callback. */
    public interface StorageInfoClearedCallback {
        @CalledByNative
        void onStorageInfoCleared();
    }

    /**
     * @return the list of all origins that have permissions in non-incognito mode.
     */
    @SuppressWarnings("unchecked")
    public List<PermissionInfo> getPermissionInfo(
            BrowserContextHandle browserContextHandle, @ContentSettingsType.EnumType int type) {
        ArrayList<PermissionInfo> list = new ArrayList<>();
        boolean managedOnly = false;
        // Camera, Location & Microphone can be managed by the custodian
        // of a supervised account or by enterprise policy.
        switch (type) {
            case ContentSettingsType.GEOLOCATION:
            case ContentSettingsType.GEOLOCATION_WITH_OPTIONS:
            case ContentSettingsType.MEDIASTREAM_CAMERA:
            case ContentSettingsType.MEDIASTREAM_MIC:
                managedOnly = !isContentSettingUserModifiable(browserContextHandle, type);
        }
        WebsitePreferenceBridgeJni.get()
                .getOriginsForPermission(browserContextHandle, type, list, managedOnly);
        return list;
    }

    @CalledByNative
    private static void insertPermissionInfoIntoList(
            @ContentSettingsType.EnumType int type,
            List<PermissionInfo> list,
            @JniType("std::string_view") String origin,
            @JniType("std::optional<std::string>") @Nullable String embedder,
            boolean isEmbargoed) {
        if (type == ContentSettingsType.MEDIASTREAM_CAMERA
                || type == ContentSettingsType.MEDIASTREAM_MIC) {
            for (PermissionInfo info : list) {
                if (info.getOrigin().equals(origin)
                        && assumeNonNull(info.getEmbedder()).equals(embedder)) {
                    return;
                }
            }
        }
        list.add(new PermissionInfo(type, origin, embedder, isEmbargoed));
    }

    @CalledByNative
    private static void insertStorageInfoIntoList(
            List<StorageInfo> list, @JniType("std::string") String host, long size) {
        list.add(new StorageInfo(host, size));
    }

    @CalledByNative
    private static List<StorageInfo> createStorageInfoList() {
        return new ArrayList<>();
    }

    @CalledByNative
    private static Map<String, LocalStorageInfo> createLocalStorageInfoMap() {
        return new HashMap<>();
    }

    @CalledByNative
    private static void insertLocalStorageInfoIntoMap(
            Map<String, LocalStorageInfo> map,
            @JniType("std::string") String origin,
            long size,
            boolean important) {
        map.put(origin, new LocalStorageInfo(origin, size, important));
    }

    @CalledByNative
    private static List<SharedDictionaryInfo> createSharedDictionaryInfoList() {
        return new ArrayList<>();
    }

    @SuppressWarnings("unchecked")
    @CalledByNative
    private static void insertSharedDictionaryInfoIntoList(
            List<SharedDictionaryInfo> list,
            @JniType("std::string") String origin,
            @JniType("std::string") String topFrameSite,
            long size) {
        list.add(new SharedDictionaryInfo(origin, topFrameSite, size));
    }

    @CalledByNative
    private static Map<String, CookiesInfo> createCookiesInfoMap() {
        return new HashMap<>();
    }

    @CalledByNative
    private static void insertCookieIntoMap(
            Map<String, CookiesInfo> map, @JniType("std::string") String origin) {
        CookiesInfo cookiesInfo = map.get(origin);
        if (cookiesInfo == null) {
            cookiesInfo = new CookiesInfo();
            map.put(origin, cookiesInfo);
        }
        cookiesInfo.increment();
    }

    public List<ContentSettingException> getContentSettingsExceptions(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        List<ContentSettingException> exceptions = new ArrayList<>();
        WebsitePreferenceBridgeJni.get()
                .getContentSettingsExceptions(
                        browserContextHandle, contentSettingsType, exceptions);
        if (!isContentSettingManaged(browserContextHandle, contentSettingsType)) {
            return exceptions;
        }

        List<ContentSettingException> managedExceptions = new ArrayList<>();
        for (ContentSettingException exception : exceptions) {
            if (exception.getSource() == ProviderType.POLICY_PROVIDER) {
                managedExceptions.add(exception);
            }
        }
        return managedExceptions;
    }

    public void fetchLocalStorageInfo(
            BrowserContextHandle browserContextHandle,
            Callback<Map<String, LocalStorageInfo>> callback,
            boolean fetchImportant) {
        WebsitePreferenceBridgeJni.get()
                .fetchLocalStorageInfo(browserContextHandle, callback, fetchImportant);
    }

    public void fetchStorageInfo(
            BrowserContextHandle browserContextHandle, Callback<List<StorageInfo>> callback) {
        WebsitePreferenceBridgeJni.get().fetchStorageInfo(browserContextHandle, callback);
    }

    public void fetchSharedDictionaryInfo(
            BrowserContextHandle browserContextHandle,
            Callback<List<SharedDictionaryInfo>> callback) {
        WebsitePreferenceBridgeJni.get().fetchSharedDictionaryInfo(browserContextHandle, callback);
    }

    public void fetchCookiesInfo(
            BrowserContextHandle browserContextHandle,
            Callback<Map<String, CookiesInfo>> callback) {
        WebsitePreferenceBridgeJni.get().fetchCookiesInfo(browserContextHandle, callback);
    }

    /**
     * Returns the list of all chosen object permissions for the given ContentSettingsType.
     *
     * <p>There will be one ChosenObjectInfo instance for each granted permission. That means that
     * if two origin/embedder pairs have permission for the same object there will be two
     * ChosenObjectInfo instances.
     */
    public List<ChosenObjectInfo> getChosenObjectInfo(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        ArrayList<ChosenObjectInfo> list = new ArrayList<>();
        WebsitePreferenceBridgeJni.get()
                .getChosenObjects(browserContextHandle, contentSettingsType, list);
        return list;
    }

    /** Inserts a ChosenObjectInfo into a list. */
    @CalledByNative
    private static void insertChosenObjectInfoIntoList(
            List<ChosenObjectInfo> list,
            @ContentSettingsType.EnumType int contentSettingsType,
            @JniType("std::string") String origin,
            @JniType("std::u16string") String name,
            @JniType("std::string") String object,
            boolean isManaged) {
        list.add(new ChosenObjectInfo(contentSettingsType, origin, name, object, isManaged));
    }

    /** Returns whether the DSE (Default Search Engine) origin matches the given origin. */
    public static boolean isDseOrigin(BrowserContextHandle browserContextHandle, GURL origin) {
        return WebsitePreferenceBridgeJni.get().isDseOrigin(browserContextHandle, origin);
    }

    /**
     * Returns whether this origin is activated for ad blocking, and will have resources blocked
     * unless they are explicitly allowed via a permission.
     */
    public static boolean getAdBlockingActivated(
            BrowserContextHandle browserContextHandle, String origin) {
        return WebsitePreferenceBridgeJni.get()
                .getAdBlockingActivated(browserContextHandle, origin);
    }

    @CalledByNative
    private static void addContentSettingExceptionToList(
            List<ContentSettingException> list,
            @ContentSettingsType.EnumType int contentSettingsType,
            @JniType("std::string") String primaryPattern,
            @JniType("std::optional<std::string>") @Nullable String secondaryPattern,
            int contentSetting,
            @ProviderType.EnumType int source,
            final boolean hasExpiration,
            final int expirationInDays,
            boolean isEmbargoed) {
        ContentSettingException exception =
                new ContentSettingException(
                        contentSettingsType,
                        primaryPattern,
                        secondaryPattern,
                        contentSetting,
                        source,
                        hasExpiration ? expirationInDays : null,
                        isEmbargoed);
        list.add(exception);
    }

    /**
     * Returns whether a particular content setting type is enabled.
     *
     * @param contentSettingsType The content setting type to check.
     */
    public static boolean isContentSettingEnabled(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return WebsitePreferenceBridgeJni.get()
                .isContentSettingEnabled(browserContextHandle, contentSettingsType);
    }

    /**
     * @return Whether a particular content setting type is managed by policy.
     * @param contentSettingsType The content setting type to check.
     */
    public static boolean isContentSettingManaged(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return getDefaultContentSettingProviderSource(browserContextHandle, contentSettingsType)
                == ContentSettingSource.POLICY;
    }

    /**
     * @return Whether a particular content setting type is managed by custodian.
     * @param contentSettingsType The content setting type to check.
     */
    public static boolean isContentSettingManagedByCustodian(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return getDefaultContentSettingProviderSource(browserContextHandle, contentSettingsType)
                == ContentSettingSource.SUPERVISED;
    }

    /**
     * @return Whether a particular content setting type is the JAVASCRIPT_OPTIMIZER content setting
     *     and the content setting originates from an operating system permission.
     * @param contentSettingsType The content setting type to check.
     */
    public static boolean isJavascriptOptimizerOsProvidedSetting(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return contentSettingsType == ContentSettingsType.JAVASCRIPT_OPTIMIZER
                && getDefaultContentSettingProviderSource(browserContextHandle, contentSettingsType)
                        == ContentSettingSource.OS_JAVASCRIPT_OPTIMIZER;
    }

    /**
     * Return the ContentSettingSource for the default content-setting for the passed-in
     * content-setting type.
     */
    public static @ContentSettingSource int getDefaultContentSettingProviderSource(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return WebsitePreferenceBridgeJni.get()
                .getDefaultContentSettingProviderSource(browserContextHandle, contentSettingsType);
    }

    /**
     * Sets a default value for content setting type.
     *
     * @param contentSettingsType The content setting type to check.
     * @param enabled Whether the default value should be disabled or enabled.
     */
    public static void setContentSettingEnabled(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            boolean enabled) {
        WebsitePreferenceBridgeJni.get()
                .setContentSettingEnabled(browserContextHandle, contentSettingsType, enabled);
    }

    /** Whether the setting type requires tri-state (Allowed/Ask/Blocked) setting. */
    public static boolean requiresTriStateContentSetting(
            @ContentSettingsType.EnumType int contentSettingsType) {
        switch (contentSettingsType) {
            case ContentSettingsType.PROTECTED_MEDIA_IDENTIFIER:
                return true;
            case ContentSettingsType.SENSORS:
                assert FeatureList.isNativeInitialized();
                return DeviceFeatureMap.isEnabled(
                        DeviceFeatureList.SENSORS_ALLOW_ASK_BLOCK_PERMISSION_MODEL);
            default:
                return false;
        }
    }

    /** Sets the preferences on whether to enable/disable given setting. */
    public static void setCategoryEnabled(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            boolean allow) {
        assert !requiresTriStateContentSetting(contentSettingsType);
        setContentSettingEnabled(browserContextHandle, contentSettingsType, allow);
    }

    public static boolean isCategoryEnabled(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        assert !requiresTriStateContentSetting(contentSettingsType);
        return isContentSettingEnabled(browserContextHandle, contentSettingsType);
    }

    /**
     * Gets the default ContentSetting for a settings type. Should only be used for more complex
     * settings where a binary on/off value is not sufficient. Otherwise, use isCategoryEnabled()
     * above.
     *
     * @param contentSettingsType The settings type to get setting for.
     * @return The ContentSetting for |contentSettingsType|.
     */
    public static int getDefaultContentSetting(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return WebsitePreferenceBridgeJni.get()
                .getDefaultContentSetting(browserContextHandle, contentSettingsType);
    }

    /**
     * @param setting New default ContentSetting to set for |contentSettingsType|.
     */
    public static void setDefaultContentSetting(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            int setting) {
        WebsitePreferenceBridgeJni.get()
                .setDefaultContentSetting(browserContextHandle, contentSettingsType, setting);
    }

    /**
     * Some Google-affiliated domains are not allowed to delete cookies for supervised accounts.
     *
     * @return Whether deleting cookies is disabled for |origin|.
     */
    public static boolean isCookieDeletionDisabled(
            BrowserContextHandle browserContextHandle, String origin) {
        return WebsitePreferenceBridgeJni.get()
                .isCookieDeletionDisabled(browserContextHandle, origin);
    }

    /**
     * @return Whether geolocation information access is set to be shared with all sites, by policy.
     */
    public static boolean isLocationAllowedByPolicy(BrowserContextHandle browserContextHandle) {
        return WebsitePreferenceBridgeJni.get().getLocationAllowedByPolicy(browserContextHandle);
    }

    /**
     * @return Whether location is enabled system-wide and the Chrome location setting is enabled.
     */
    public static boolean areAllLocationSettingsEnabled(BrowserContextHandle browserContextHandle) {
        return isContentSettingEnabled(browserContextHandle, getGeolocationType())
                && LocationUtils.getInstance().isSystemLocationSettingEnabled();
    }

    /**
     * @return Whether the camera permission is editable by the user.
     */
    public static boolean isContentSettingUserModifiable(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType) {
        return WebsitePreferenceBridgeJni.get()
                .isContentSettingUserModifiable(browserContextHandle, contentSettingsType);
    }

    /**
     * Returns the ContentSetting for a specific site. See
     * HostContentSettingsMap::GetContentSetting() for more details.
     */
    public static @ContentSetting int getContentSetting(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingType,
            GURL primaryUrl,
            GURL secondaryUrl) {
        return WebsitePreferenceBridgeJni.get()
                .getContentSetting(
                        browserContextHandle, contentSettingType, primaryUrl, secondaryUrl);
    }

    /** Returns the GeolocationSetting for a specific site. */
    public static GeolocationSetting getGeolocationSettingForOrigin(
            BrowserContextHandle browserContextHandle, String origin, String embedder) {
        assert PermissionsAndroidFeatureMap.isEnabled(
                PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION);
        return assumeNonNull(
                WebsitePreferenceBridgeJni.get()
                        .getPermissionSettingWithEmbargo(
                                browserContextHandle,
                                ContentSettingsType.GEOLOCATION_WITH_OPTIONS,
                                origin,
                                embedder)
                        .getGeolocationSetting());
    }

    /** Returns the content setting for a specific site. */
    public static @ContentSetting int getContentSettingWithEmbargo(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            String origin,
            String embedder) {
        return assumeNonNull(
                WebsitePreferenceBridgeJni.get()
                        .getPermissionSettingWithEmbargo(
                                browserContextHandle, contentSettingsType, origin, embedder)
                        .getContentSetting());
    }

    /** Returns the content setting for a specific site. */
    public static PermissionSetting getPermissionSettingWithEmbargo(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            String origin,
            String embedder) {
        return WebsitePreferenceBridgeJni.get()
                .getPermissionSettingWithEmbargo(
                        browserContextHandle, contentSettingsType, origin, embedder);
    }

    /** Sets the permission setting for a specific site. */
    public static void setPermissionSettingForOrigin(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingsType,
            String origin,
            String embedder,
            @ContentSetting int value) {
        WebsitePreferenceBridgeJni.get()
                .setPermissionSettingForOrigin(
                        browserContextHandle, contentSettingsType, origin, embedder, value);
    }

    /**
     * @return Whether the ContentSettings is global setting.
     */
    public static boolean isContentSettingGlobal(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingType,
            GURL primaryUrl,
            GURL secondaryUrl) {
        return WebsitePreferenceBridgeJni.get()
                .isContentSettingGlobal(
                        browserContextHandle, contentSettingType, primaryUrl, secondaryUrl);
    }

    /**
     * Sets the content setting for the default scope of the url that is appropriate for the given
     * contentSettingType. See HostContentSettingsMap::SetContentSettingDefaultScope() for more
     * details.
     */
    public static void setContentSettingDefaultScope(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingType,
            GURL primaryUrl,
            GURL secondaryUrl,
            @ContentSetting int setting) {
        WebsitePreferenceBridgeJni.get()
                .setContentSettingDefaultScope(
                        browserContextHandle,
                        contentSettingType,
                        primaryUrl,
                        secondaryUrl,
                        setting);
    }

    /**
     * Sets the ContentSetting for a specific pattern combination.Unless adding a custom-scoped
     * setting, most developers will want to use setContentSettingDefaultScope() instead. See
     * HostContentSettingsMap::SetContentSettingCustomScope() for more details.
     */
    public static void setContentSettingCustomScope(
            BrowserContextHandle browserContextHandle,
            @ContentSettingsType.EnumType int contentSettingType,
            String primaryPattern,
            String secondaryPattern,
            @ContentSetting int setting) {
        if (contentSettingType == ContentSettingsType.STORAGE_ACCESS) {
            // StorageAccess exceptions should always specify a primary pattern. The secondary
            // pattern might or not be empty depending if the exception is normal or embargoed.
            assert !primaryPattern.isEmpty() && !primaryPattern.equals(SITE_WILDCARD);
        } else if (secondaryPattern.equals(SITE_WILDCARD) || secondaryPattern.isEmpty()) {
            // The common case: the setting applies to the site wherever it appears.
        } else {
            // The exception is scoped to an embedder. Cookies are not the only setting that can
            // be, and a cookie exception scoped this way does not have to leave its primary
            // pattern as the wildcard: WebsitePermissionsFetcher builds a Website for the
            // (origin, embedder) pair precisely because native returns exceptions with both
            // patterns set. Such an exception has to be writable back with the pair it was read
            // with, since that is how resetting it removes the rule, so the only thing left to
            // require is that the pair names an origin at all.
            assert !primaryPattern.isEmpty();
        }

        WebsitePreferenceBridgeJni.get()
                .setContentSettingCustomScope(
                        browserContextHandle,
                        contentSettingType,
                        primaryPattern,
                        secondaryPattern,
                        setting);
    }

    /**
     * Returns whether the Android device supports adding exceptions for the javascript-optimizer
     * content-setting.
     */
    public static boolean canAddExceptionsForJavascriptOptimizerSetting() {
        return WebsitePreferenceBridgeJni.get().canAddExceptionsForJavascriptOptimizerSetting();
    }

    /**
     * Convert pattern to domain wildcard pattern. If fail to extract domain from the pattern,
     * return the original pattern.
     *
     * @param pattern The original pattern to be converted to domain wildcard pattern.
     * @return The domain wildcard pattern.
     */
    public static String toDomainWildcardPattern(String pattern) {
        return WebsitePreferenceBridgeJni.get().toDomainWildcardPattern(pattern);
    }

    /**
     * Convert pattern to host only pattern.
     *
     * @param pattern The original pattern to be converted to host only pattern.
     * @return The host only pattern.
     */
    public static String toHostOnlyPattern(String pattern) {
        return WebsitePreferenceBridgeJni.get().toHostOnlyPattern(pattern);
    }

    /** Return the ContentSettingSource for the given ProviderType. */
    public static @ContentSettingSource int getSettingSourceFromProviderType(
            @ProviderType.EnumType int providerType) {
        return WebsitePreferenceBridgeJni.get().getSettingSourceFromProviderType(providerType);
    }

    /** Records a linear UMA histogram for the given ContentSettingsType. */
    public static void recordContentSettingsHistogram(
            String histogramName, @ContentSettingsType.EnumType int contentSettingsType) {
        WebsitePreferenceBridgeJni.get()
                .recordContentSettingsHistogram(histogramName, contentSettingsType);
    }

    public static boolean hasHeuristicDataForTesting(
            BrowserContextHandle browserContextHandle, String origin, int type) {
        return WebsitePreferenceBridgeJni.get()
                .hasHeuristicDataForTesting(browserContextHandle, origin, type);
    }

    public static void recordHeuristicActionForTesting(
            BrowserContextHandle browserContextHandle, String origin, int type, int action) {
        WebsitePreferenceBridgeJni.get()
                .recordHeuristicActionForTesting(browserContextHandle, origin, type, action);
    }

    /** Resets notification settings for the given profile. */
    public static void resetNotificationsSettingsForTest(
            BrowserContextHandle browserContextHandle) {
        WebsitePreferenceBridgeJni.get().resetNotificationsSettingsForTest(browserContextHandle);
    }

    @NativeMethods
    public interface Natives {
        boolean isNotificationEmbargoedForOrigin(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String origin);

        void reportNotificationRevokedForOrigin(
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String origin,
                int newSettingValue);

        void clearBannerData(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String origin);

        void clearMediaLicenses(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String origin);

        void clearCookieData(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String path);

        void clearLocalStorageData(
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String path,
                StorageInfoClearedCallback callback);

        void clearSharedDictionary(
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String origin,
                @JniType("std::string") String topLevelSite,
                StorageInfoClearedCallback callback);

        void clearStorageData(
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String origin,
                StorageInfoClearedCallback callback);

        void getChosenObjects(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int type,
                List<ChosenObjectInfo> list);

        void resetNotificationsSettingsForTest(BrowserContextHandle browserContextHandle);

        void revokeObjectPermission(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int type,
                @JniType("std::string") String origin,
                @JniType("std::string") String object);

        boolean isContentSettingsPatternValid(@JniType("std::string") String pattern);

        boolean urlMatchesContentSettingsPattern(
                @JniType("std::string") String url, @JniType("std::string") String pattern);

        void fetchCookiesInfo(
                BrowserContextHandle browserContextHandle,
                Callback<Map<String, CookiesInfo>> callback);

        void fetchStorageInfo(
                BrowserContextHandle browserContextHandle, Callback<List<StorageInfo>> callback);

        void fetchSharedDictionaryInfo(
                BrowserContextHandle browserContextHandle,
                Callback<List<SharedDictionaryInfo>> callback);

        void fetchLocalStorageInfo(
                BrowserContextHandle browserContextHandle,
                Callback<Map<String, LocalStorageInfo>> callback,
                boolean includeImportant);

        void getOriginsForPermission(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                List<PermissionInfo> list,
                boolean managedOnly);

        PermissionSetting getPermissionSettingWithEmbargo(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                @JniType("std::string") String origin,
                @JniType("std::string") String embedder);

        void setPermissionSettingForOrigin(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                @JniType("std::string") String origin,
                @JniType("std::string") String embedder,
                @ContentSetting int value);

        boolean canAddExceptionsForJavascriptOptimizerSetting();

        void setGeolocationSettingForOrigin(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                @JniType("std::string") String origin,
                @JniType("std::string") String embedder,
                @ContentSetting int approximate,
                @ContentSetting int precise);

        void setEphemeralGrantForTesting( // IN-TEST
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                @JniType("GURL") GURL origin,
                @JniType("GURL") GURL embedder);

        void setGeolocationEphemeralGrantForTesting( // IN-TEST
                BrowserContextHandle browserContextHandle,
                @JniType("GURL") GURL origin,
                @JniType("GeolocationSetting") GeolocationSetting geolocationSetting);

        boolean hasHeuristicDataForTesting( // IN-TEST
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String origin,
                int type);

        void recordHeuristicActionForTesting( // IN-TEST
                BrowserContextHandle browserContextHandle,
                @JniType("std::string") String origin,
                int type,
                int action);

        boolean isDseOrigin(
                BrowserContextHandle browserContextHandle, @JniType("GURL") GURL origin);

        boolean getAdBlockingActivated(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String origin);

        boolean isContentSettingEnabled(
                BrowserContextHandle browserContextHandle, int contentSettingType);

        boolean isCookieDeletionDisabled(
                BrowserContextHandle browserContextHandle, @JniType("std::string") String origin);

        void setContentSettingEnabled(
                BrowserContextHandle browserContextHandle, int contentSettingType, boolean allow);

        void getContentSettingsExceptions(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingsType,
                List<ContentSettingException> list);

        @ContentSetting
        int getContentSetting(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType,
                @JniType("GURL") GURL primaryUrl,
                @JniType("GURL") GURL secondaryUrl);

        boolean isContentSettingGlobal(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType,
                @JniType("GURL") GURL primaryUrl,
                @JniType("GURL") GURL secondaryUrl);

        void setContentSettingDefaultScope(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType,
                @JniType("GURL") GURL primaryUrl,
                @JniType("GURL") GURL secondaryUrl,
                @ContentSetting int setting);

        void setContentSettingCustomScope(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType,
                @JniType("std::string") String primaryPattern,
                @JniType("std::string") String secondaryPattern,
                @ContentSetting int setting);

        @ContentSetting
        int getDefaultContentSetting(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType);

        void setDefaultContentSetting(
                BrowserContextHandle browserContextHandle,
                @ContentSettingsType.EnumType int contentSettingType,
                @ContentSetting int setting);

        boolean isContentSettingUserModifiable(
                BrowserContextHandle browserContextHandle, int contentSettingType);

        @ContentSettingSource
        int getDefaultContentSettingProviderSource(
                BrowserContextHandle browserContextHandle, int contentSettingType);

        @ContentSettingSource
        int getSettingSourceFromProviderType(@ProviderType.EnumType int providerType);

        boolean getLocationAllowedByPolicy(BrowserContextHandle browserContextHandle);

        @JniType("std::string")
        String toDomainWildcardPattern(@JniType("std::string") String pattern);

        @JniType("std::string")
        String toHostOnlyPattern(@JniType("std::string") String pattern);

        void recordContentSettingsHistogram(
                @JniType("std::string") String histogramName,
                @ContentSettingsType.EnumType int contentSettingsType);
    }
}
