// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.CLOSE_BUTTON_POSITION_DEFAULT;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.BUNDLE_ENTER_ANIMATION_RESOURCE;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.BUNDLE_EXIT_ANIMATION_RESOURCE;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.BUNDLE_PACKAGE_NAME;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.EXTRA_UI_TYPE;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.getClientPackageNameFromSessionOrCallingActivity;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.isTrustedCustomTab;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.Drawable;
import android.os.Bundle;

import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.ColorProvider;
import org.chromium.chrome.browser.browserservices.intents.CustomTabIntentDataHolder;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.CustomTabsFeatureUsage.CustomTabsFeature;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.components.browser_ui.widget.TintedDrawable;

/**
 * A model class that parses the incoming intent for incognito Custom Tabs specific customization
 * data.
 *
 * <p>Lifecycle: is activity-scoped, i.e. one instance per CustomTabActivity instance. Must be
 * re-created when color scheme changes, which happens automatically since color scheme change leads
 * to activity re-creation.
 */
@NullMarked
public class IncognitoCustomTabIntentDataProvider extends BrowserServicesIntentDataProvider {
    private final Intent mIntent;
    private final CustomTabIntentDataHolder mDataHolder;
    private final ColorProvider mColorProvider;
    private final Drawable mCloseButtonIcon;

    /** Constructs a {@link IncognitoCustomTabIntentDataProvider}. */
    public IncognitoCustomTabIntentDataProvider(Intent intent, Context context, int colorScheme) {
        this(intent, context, colorScheme, /* dataHolder= */ null);
    }

    /** Constructs a {@link IncognitoCustomTabIntentDataProvider}. */
    public IncognitoCustomTabIntentDataProvider(
            Intent intent,
            Context context,
            int colorScheme,
            @Nullable CustomTabIntentDataHolder dataHolder) {
        assert intent != null;
        mIntent = intent;

        if (dataHolder != null) {
            mDataHolder = dataHolder;
        } else {
            var builder = new CustomTabIntentDataHolder.Builder();
            builder.setActivityType(ActivityType.CUSTOM_TAB);
            builder.setCustomTabMode(CustomTabProfileType.INCOGNITO);
            builder.setDisableDownload(true);

            var session = SessionHolder.getSessionHolderFromIntent(intent);
            builder.setSessionHolder(session);
            builder.setClientPackageName(
                    getClientPackageNameFromSessionOrCallingActivity(intent, session));
            builder.setIsTrustedIntent(isTrustedCustomTab(intent, session));
            builder.setAnimationBundle(
                    IntentUtils.safeGetBundleExtra(
                            intent, CustomTabsIntent.EXTRA_EXIT_ANIMATION_BUNDLE));
            builder.setIsOpenedByChrome(IntentHandler.wasIntentSenderChrome(intent));

            int intentVisibilityState =
                    IntentUtils.safeGetIntExtra(
                            intent,
                            CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE,
                            CustomTabsIntent.NO_TITLE);
            builder.setTitleVisibilityState(
                    BrowserServicesIntentDataProvider.customTabIntentTitleBarVisibility(
                            intentVisibilityState, false));
            int uiType = getUiType(intent);
            builder.setUiType(uiType);
            builder.setIsCloseButtonEnabled(true);
            builder.setDefaultShareMenuItem(
                    IntentUtils.safeGetBooleanExtra(
                            intent, CustomTabsIntent.EXTRA_DEFAULT_SHARE_MENU_ITEM, false));
            builder.setUrlToLoad(IntentHandler.getUrlFromIntent(intent));
            builder.setRequestedWindowFeatures(
                    CustomTabIntentDataProvider.extractRequestedWindowFeatures(intent, uiType));
            if (IntentUtils.safeHasExtra(intent, IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID)) {
                builder.setIncognitoCctCallerId(
                        IntentUtils.safeGetIntExtra(
                                intent,
                                IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID,
                                IncognitoCctCallerId.OTHER_CHROME_FEATURES));
            }
            if (isIntentFromChrome(intent)) {
                int fedCmId = IntentUtils.safeGetIntExtra(intent, IntentHandler.EXTRA_FEDCM_ID, -1);
                if (fedCmId != -1) {
                    builder.setFedCmId(fedCmId);
                }
            }
            CustomTabIntentDataProvider.populateColorSchemeAndTimeoutExtras(builder, intent);
            builder.setInternalExtras(
                    CustomTabsConnection.getInstance().extractInternalExtras(intent));

            mDataHolder = builder.build();
        }
        assert isOffTheRecord();

        mColorProvider = new IncognitoCustomTabColorProvider(context);
        assert mDataHolder.mCloseButtonIcon == null;
        mCloseButtonIcon = TintedDrawable.constructTintedDrawable(context, R.drawable.btn_close);

        if (dataHolder == null) {
            logFeatureUsage(intent);
        }
    }

    private static @CustomTabsUiType int getUiType(Intent intent) {
        if (isForPopup(intent)) return CustomTabsUiType.POPUP;

        return CustomTabsUiType.DEFAULT;
    }

    private static boolean isIncognitoRequested(Intent intent) {
        return IntentUtils.safeGetBooleanExtra(
                intent, BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false);
    }

    private static boolean isForPopup(Intent intent) {
        final int requestedUiType =
                IntentUtils.safeGetIntExtra(intent, EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT);
        return (isIntentFromChrome(intent) && (requestedUiType == CustomTabsUiType.POPUP));
    }

    private static boolean isIntentFromThirdPartyAllowed() {
        return ChromeFeatureList.sCctIncognitoAvailableToThirdParty.isEnabled();
    }

    private static boolean isIntentFromChrome(Intent intent) {
        return IntentHandler.wasIntentSenderChrome(intent);
    }

    /**
     * Logs the usage of intents of all CCT features to a large enum histogram in order to track
     * usage by apps.
     *
     * @param intent The intent used to launch the CCT.
     */
    private void logFeatureUsage(Intent intent) {
        CustomTabsFeatureUsage featureUsage = new CustomTabsFeatureUsage();

        // Ordering: Log all the features ordered by enum, when they apply.
        if (mCloseButtonIcon != null) featureUsage.log(CustomTabsFeature.EXTRA_CLOSE_BUTTON_ICON);
        if (getCloseButtonPosition() != CLOSE_BUTTON_POSITION_DEFAULT) {
            featureUsage.log(CustomTabsFeature.EXTRA_CLOSE_BUTTON_POSITION);
        }
        if (mDataHolder.mAnimationBundle != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_EXIT_ANIMATION_BUNDLE);
        }
        featureUsage.log(CustomTabsFeature.EXTRA_OPEN_NEW_INCOGNITO_TAB);
        if (getClientPackageName() != null) featureUsage.log(CustomTabsFeature.CTF_PACKAGE_NAME);
        if (IntentUtils.safeHasExtra(intent, IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_CALLING_ACTIVITY_PACKAGE);
        }
        if (isPartialHeightCustomTab()) featureUsage.log(CustomTabsFeature.CTF_PARTIAL);
        if (mDataHolder.mIsOpenedByChrome) featureUsage.log(CustomTabsFeature.CTF_SENT_BY_CHROME);
        if (mDataHolder.mDefaultShareMenuItem) {
            featureUsage.log(CustomTabsFeature.EXTRA_DEFAULT_SHARE_MENU_ITEM);
        }
        if (mDataHolder.mTitleVisibilityState != CustomTabsIntent.NO_TITLE) {
            featureUsage.log(CustomTabsFeature.EXTRA_TITLE_VISIBILITY_STATE);
        }
    }

    public static void addIncognitoExtrasForChromeFeatures(
            Intent intent, @IncognitoCctCallerId int chromeCallerId) {
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        intent.putExtra(IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID, chromeCallerId);
    }

    @Override
    public @IncognitoCctCallerId int getFeatureIdForMetricsCollection() {
        if (mDataHolder.mIsOpenedByChrome) {
            assert mDataHolder.mIncognitoCctCallerId != null
                    : "Intent coming from Chrome features should add the extra "
                            + "IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID.";

            @IncognitoCctCallerId
            int incognitoCctChromeClientId =
                    mDataHolder.mIncognitoCctCallerId != null
                            ? mDataHolder.mIncognitoCctCallerId
                            : IncognitoCctCallerId.OTHER_CHROME_FEATURES;

            boolean isValidEntry =
                    (incognitoCctChromeClientId > IncognitoCctCallerId.OTHER_CHROME_FEATURES
                            && incognitoCctChromeClientId < IncognitoCctCallerId.NUM_ENTRIES);
            assert isValidEntry : "Invalid EXTRA_INCOGNITO_CCT_CALLER_ID value!";
            if (!isValidEntry) {
                incognitoCctChromeClientId = IncognitoCctCallerId.OTHER_CHROME_FEATURES;
            }
            return incognitoCctChromeClientId;
        } else if (mDataHolder.mIsTrustedIntent) {
            return IncognitoCctCallerId.GOOGLE_APPS;
        } else {
            return IncognitoCctCallerId.OTHER_APPS;
        }
    }

    public static boolean isValidIncognitoIntent(Intent intent, boolean recordMetrics) {
        if (!isIncognitoRequested(intent)) return false;
        var session = SessionHolder.getSessionHolderFromIntent(intent);
        if (isIntentFromThirdPartyAllowed()
                && getClientPackageNameFromSessionOrCallingActivity(intent, session) != null) {
            return true;
        }
        boolean isTrusted = isTrustedCustomTab(intent, session);
        if (recordMetrics) {
            RecordHistogram.recordBooleanHistogram(
                    "CustomTabs.IncognitoCCTCallerIsTrusted", isTrusted);
        }
        return isTrusted;
    }

    public @Nullable String getSendersPackageName() {
        return mDataHolder.mClientPackageName;
    }

    @Override
    public @ActivityType int getActivityType() {
        assert mDataHolder.mActivityType == ActivityType.CUSTOM_TAB;
        return mDataHolder.mActivityType;
    }

    @Override
    public Intent getIntent() {
        return mIntent;
    }

    @Override
    public @Nullable SessionHolder getSession() {
        return mDataHolder.mSessionHolder;
    }

    @Override
    public boolean shouldAnimateOnFinish() {
        return mDataHolder.mAnimationBundle != null
                && mDataHolder.mAnimationBundle.getString(BUNDLE_PACKAGE_NAME) != null;
    }

    @Override
    public @Nullable String getClientPackageName() {
        return mDataHolder.mClientPackageName;
    }

    @Override
    public int getAnimationEnterRes() {
        return shouldAnimateOnFinish()
                ? assumeNonNull(mDataHolder.mAnimationBundle)
                        .getInt(BUNDLE_ENTER_ANIMATION_RESOURCE)
                : 0;
    }

    @Override
    public int getAnimationExitRes() {
        return shouldAnimateOnFinish()
                ? assumeNonNull(mDataHolder.mAnimationBundle).getInt(BUNDLE_EXIT_ANIMATION_RESOURCE)
                : 0;
    }

    @Override
    public boolean isTrustedIntent() {
        return mDataHolder.mIsTrustedIntent;
    }

    @Override
    public @Nullable String getUrlToLoad() {
        return mDataHolder.mUrlToLoad;
    }

    @Override
    public boolean shouldEnableUrlBarHiding() {
        assert !mDataHolder.mEnableUrlBarHiding;
        return mDataHolder.mEnableUrlBarHiding;
    }

    @Override
    public ColorProvider getColorProvider() {
        return mColorProvider;
    }

    @Override
    public @Nullable Drawable getCloseButtonDrawable() {
        return mCloseButtonIcon;
    }

    @Override
    public boolean shouldShowShareMenuItem() {
        return mDataHolder.mDefaultShareMenuItem;
    }

    @Override
    public @TitleVisibility int getTitleVisibilityState() {
        return mDataHolder.mTitleVisibilityState;
    }

    @Override
    public boolean isOpenedByChrome() {
        return mDataHolder.mIsOpenedByChrome;
    }

    @Override
    public boolean shouldShowStarButton() {
        assert !mDataHolder.mDisableStar;
        return !mDataHolder.mDisableStar;
    }

    @Override
    public boolean shouldShowDownloadButton() {
        assert mDataHolder.mDisableDownload;
        return !mDataHolder.mDisableDownload;
    }

    @Override
    public @CustomTabProfileType int getCustomTabMode() {
        assert mDataHolder.mCustomTabMode == CustomTabProfileType.INCOGNITO;
        return mDataHolder.mCustomTabMode;
    }

    @Override
    public @CustomTabsUiType int getUiType() {
        return mDataHolder.mUiType;
    }

    @Override
    public boolean isCloseButtonEnabled() {
        return mDataHolder.mIsCloseButtonEnabled;
    }

    @Override
    public @Nullable WindowFeatures getRequestedWindowFeatures() {
        if (getUiType() != CustomTabsUiType.POPUP) {
            return null;
        }
        return mDataHolder.mRequestedWindowFeatures != null
                ? mDataHolder.mRequestedWindowFeatures
                : new WindowFeatures();
    }

    @Override
    public CustomTabIntentDataHolder getCustomTabIntentDataHolder() {
        return mDataHolder;
    }

    @Override
    public @Nullable Integer getTimeoutMinutes() {
        return mDataHolder.mTimeoutMinutes;
    }

    @Override
    public @Nullable PendingIntent getTimeoutPendingIntent() {
        return mDataHolder.mTimeoutPendingIntent;
    }

    @Override
    public @Nullable Integer getFedCmId() {
        return mDataHolder.mFedCmId;
    }

    @Override
    public @Nullable Bundle getInternalExtras() {
        return mDataHolder.mInternalExtras;
    }
}
