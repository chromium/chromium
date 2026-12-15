// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.chromium.components.webapk.lib.common.WebApkConstants.WEBAPK_PACKAGE_PREFIX;
import static org.chromium.webapk.lib.common.WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME;
import static org.chromium.webapk.lib.common.WebApkConstants.WEBAPK_ID_PREFIX;

import android.content.Intent;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.intents.WebappInfo;
import org.chromium.chrome.browser.browserservices.intents.WebappIntentUtils;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.ui.util.ColorUtils;

/** Displays a webapp in a nearly UI-less Chrome (InfoBars still appear). */
@NullMarked
public class WebappActivity extends BaseCustomTabActivity {
    public static final String WEBAPP_SCHEME = "webapp";

    private static @Nullable BrowserServicesIntentDataProvider sIntentDataProviderForTesting;

    @Override
    protected @Nullable BrowserServicesIntentDataProvider buildIntentDataProvider(
            Intent intent, @CustomTabsIntent.ColorScheme int colorScheme) {
        if (intent == null) return null;

        if (sIntentDataProviderForTesting != null) {
            return sIntentDataProviderForTesting;
        }

        String webApkPackageName = WebappIntentUtils.getWebApkPackageName(intent);
        if (TextUtils.isEmpty(webApkPackageName) && getIntentDataProvider() != null) {
            WebApkExtras webApkExtras = getIntentDataProvider().getWebApkExtras();
            if (webApkExtras != null && !TextUtils.isEmpty(webApkExtras.webApkPackageName)) {
                webApkPackageName = webApkExtras.webApkPackageName;
                intent.putExtra(EXTRA_WEBAPK_PACKAGE_NAME, webApkPackageName);
            }
        }

        // Fail closed when a WebAPK-targeted launch is missing EXTRA_WEBAPK_PACKAGE_NAME rather
        // than falling back to the homescreen-shortcut provider factory.
        if (TextUtils.isEmpty(webApkPackageName) && isWebApkTarget(intent)) {
            return null;
        }

        if (TextUtils.isEmpty(IntentUtils.safeGetStringExtra(intent, WebappConstants.EXTRA_URL))
                && intent.getData() != null) {
            intent.putExtra(WebappConstants.EXTRA_URL, intent.getDataString());
        }

        return TextUtils.isEmpty(webApkPackageName)
                ? WebappIntentDataProviderFactory.create(intent)
                : WebApkIntentDataProviderFactory.create(intent);
    }

    private boolean isWebApkTarget(Intent intent) {
        if (this instanceof SameTaskWebApkActivity) {
            return true;
        }
        String id = WebappIntentUtils.getIdForHomescreenShortcut(intent);
        if (id != null && id.startsWith(WEBAPK_ID_PREFIX)) {
            return true;
        }
        Uri data = intent.getData();
        if (data == null || !WEBAPP_SCHEME.equalsIgnoreCase(data.getScheme())) {
            return false;
        }
        String authority = data.getAuthority();
        return authority != null && authority.startsWith(WEBAPK_ID_PREFIX);
    }

    public static void setIntentDataProviderForTesting(
            BrowserServicesIntentDataProvider intentDataProvider) {
        sIntentDataProviderForTesting = intentDataProvider;
        ResettersForTesting.register(() -> sIntentDataProviderForTesting = null);
    }

    @Override
    public boolean shouldPreferLightweightFre(Intent intent) {
        // We cannot get WebAPK package name from BrowserServicesIntentDataProvider because
        // {@link WebappActivity#performPreInflationStartup()} may not have been called yet.
        String webApkPackageName =
                IntentUtils.safeGetStringExtra(intent, EXTRA_WEBAPK_PACKAGE_NAME);

        // Use the lightweight FRE for unbound WebAPKs.
        return webApkPackageName != null && !webApkPackageName.startsWith(WEBAPK_PACKAGE_PREFIX);
    }

    @Override
    public void onStopWithNative() {
        super.onStopWithNative();
        getFullscreenManager().exitPersistentFullscreenMode();
    }

    @Override
    public boolean onMenuOrKeyboardAction(
            int id,
            boolean fromMenu,
            @Nullable Bundle menuItemData,
            @Nullable MotionEventInfo triggeringMotion) {
        // Disable creating bookmark.
        if (id == R.id.bookmark_this_page_id) {
            return true;
        }
        if (id == R.id.open_in_browser_id) {
            getCustomTabActivityNavigationController().openCurrentUrlInBrowser();
            if (fromMenu) {
                RecordUserAction.record("WebappMenuOpenInChrome");
            } else {
                RecordUserAction.record("Webapp.NotificationOpenInChrome");
            }
            return true;
        }
        return super.onMenuOrKeyboardAction(id, fromMenu, menuItemData, triggeringMotion);
    }

    @Override
    protected @Nullable Drawable getBackgroundDrawable() {
        if (BaseCustomTabActivity.isWindowInitiallyTranslucent(this)) {
            return null;
        }
        BrowserServicesIntentDataProvider intentDataProvider = getIntentDataProvider();
        if (intentDataProvider != null) {
            WebappInfo webappInfo = WebappInfo.create(intentDataProvider);
            if (webappInfo != null && intentDataProvider.getWebappExtras() != null) {
                int backgroundColor =
                        ColorUtils.getOpaqueColor(
                                webappInfo.backgroundColorFallbackToDefault(this));
                return new ColorDrawable(backgroundColor);
            }
        }
        return super.getBackgroundDrawable();
    }

    @Override
    protected LaunchCauseMetrics createLaunchCauseMetrics() {
        return new WebappLaunchCauseMetrics(
                this,
                getWebappActivityCoordinator() == null
                        ? null
                        : getWebappActivityCoordinator().getWebappInfo());
    }
}
