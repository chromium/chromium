// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BitmapHelper;
import org.chromium.chrome.browser.browserservices.intents.WebappInfo;
import org.chromium.chrome.browser.customtabs.TwaOfflineDataProvider;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapps.WebApkDetailsForDefaultOfflinePage;
import org.chromium.content_public.browser.WebContents;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Provides access to more detail about webapks. */
@NullMarked
public class WebApkDataProvider {
    // Contains the details to return for an offline app when testing.
    private static @Nullable WebappInfo sWebappInfoForTesting;

    // Keeps track of the data needed for the custom offline page data.
    private static class OfflineData {
        private final String mName;
        private final String mIcon;

        private OfflineData(String name, String icon) {
            mName = name;
            mIcon = icon;
        }
    }

    public static void setWebappInfoForTesting(WebappInfo webappInfo) {
        sWebappInfoForTesting = webappInfo;
        ResettersForTesting.register(() -> sWebappInfoForTesting = null);
    }

    public static @Nullable WebappInfo getPartialWebappInfo(String url) {
        if (sWebappInfoForTesting != null) return sWebappInfoForTesting;

        Context appContext = ContextUtils.getApplicationContext();
        String packageName = WebApkValidator.queryFirstWebApkPackage(appContext, url);
        if (packageName == null) {
            return null;
        }

        return WebappInfo.create(
                WebApkIntentDataProviderFactory.create(
                        new Intent(),
                        packageName,
                        "",
                        WebApkConstants.ShortcutSource.UNKNOWN,
                        /* forceNavigation= */ false,
                        /* canUseSplashFromContentProvider= */ false,
                        /* shareData= */ null,
                        /* shareDataActivityClassName= */ null));
    }

    private static @Nullable OfflineData getOfflinePageInfoForPwa(String url) {
        WebappInfo webAppInfo = getPartialWebappInfo(url);
        if (webAppInfo == null) return null;

        String shortName = webAppInfo.shortName();
        if (shortName == null) shortName = "";

        // Encoding the image is marked as a slow method, but this call is intentional,
        // we're encoding only a single small icon (the app icon) and the code path is
        // triggered only when the device is offline. We therefore shouldn't bother
        // jumping through hoops to make it fast.
        String encodedIcon = webAppInfo.icon().encoded();

        OfflineData result = new OfflineData(shortName, encodedIcon);

        return result;
    }

    private static @Nullable OfflineData getOfflinePageInfoForTwa(String clientPackageName) {
        if (clientPackageName == null) return null;

        PackageManager packageManager = ContextUtils.getApplicationContext().getPackageManager();
        try {
            String name =
                    packageManager
                            .getApplicationLabel(
                                    packageManager.getApplicationInfo(
                                            clientPackageName, PackageManager.GET_META_DATA))
                            .toString();
            Drawable d = packageManager.getApplicationIcon(clientPackageName);
            Bitmap bitmap =
                    Bitmap.createBitmap(
                            d.getIntrinsicWidth(), d.getIntrinsicHeight(), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(bitmap);
            d.setBounds(0, 0, canvas.getWidth(), canvas.getHeight());
            d.draw(canvas);
            String icon = BitmapHelper.encodeBitmapAsString(bitmap);
            return new OfflineData(name, icon);
        } catch (PackageManager.NameNotFoundException e) {
            return null;
        }
    }

    private static boolean isWithinScope(
            String url, String initialUrl, @Nullable List<String> additionalOrigins) {
        Set<Origin> origins = new HashSet<>();
        origins.add(Origin.create(initialUrl));

        if (additionalOrigins != null) {
            for (String origin : additionalOrigins) {
                origins.add(Origin.create(origin));
            }
        }

        return origins.contains(Origin.create(url));
    }

    @CalledByNative
    public static @JniType("std::vector<std::string>") String @Nullable [] getOfflinePageInfo(
            @JniType("std::vector<int32_t>") int[] fields,
            @JniType("std::string") String url,
            @JniType("content::WebContents*") WebContents webContents) {
        OfflineData offlineData = null;
        TwaOfflineDataProvider twaProvider =
                TwaOfflineDataProvider.from(TabUtils.fromWebContents(webContents));
        if (twaProvider != null) {
            if (isWithinScope(
                    url,
                    twaProvider.getInitialUrlToLoad(),
                    twaProvider.getAdditionalTwaOrigins())) {
                offlineData = getOfflinePageInfoForTwa(twaProvider.getClientPackageName());
            }
        } else {
            offlineData = getOfflinePageInfoForPwa(url);
        }

        if (offlineData == null) return null;

        List<String> fieldValues = new ArrayList<>();
        for (int field : fields) {
            switch (field) {
                case WebApkDetailsForDefaultOfflinePage.SHORT_NAME:
                    fieldValues.add(offlineData.mName);
                    break;
                case WebApkDetailsForDefaultOfflinePage.ICON:
                    fieldValues.add("data:image/png;base64," + offlineData.mIcon);
                    break;
                default:
                    fieldValues.add("No such field: " + field);
                    break;
            }
        }
        return fieldValues.toArray(new String[0]);
    }
}
