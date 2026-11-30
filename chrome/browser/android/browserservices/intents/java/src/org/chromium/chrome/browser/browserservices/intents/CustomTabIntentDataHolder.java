// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.intents;

import android.app.PendingIntent;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.net.Network;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;
import android.util.Pair;
import android.widget.RemoteViews;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.browser.auth.AuthTabColorSchemeParams;
import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabColorSchemeParams;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetDecorationType;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetPosition;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetRoundedCornersPosition;
import androidx.browser.customtabs.CustomTabsIntent.CloseButtonPosition;
import androidx.browser.customtabs.CustomTabsIntent.OpenInBrowserState;
import androidx.browser.customtabs.CustomTabsIntent.ShareState;
import androidx.browser.trusted.TrustedWebActivityDisplayMode;
import androidx.core.os.ParcelCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.TitleVisibility;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.TwaDisclosureUi;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.util.WindowFeatures;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Stores Custom Tab specific information on behalf of {@link BrowserServicesIntentDataProvider}, in
 * a form that can be put into the saved instance state.
 */
@NullMarked
public class CustomTabIntentDataHolder implements Parcelable {
    public final @Nullable SessionHolder mSessionHolder;
    public final @Nullable String mClientPackageName;
    public final boolean mIsTrustedIntent;
    public final @Nullable Bundle mAnimationBundle;
    public final @Nullable Intent mKeepAliveServiceIntent;
    public final @Nullable Network mNetwork;
    public final boolean mIsOpenedByChrome;
    public final @CustomTabsUiType int mUiType;
    public final @TitleVisibility int mTitleVisibilityState;
    public final @Px int mInitialActivityHeight;
    public final @Px int mInitialActivityWidth;
    public final int mBreakPointDp;
    public final @Px int mPartialTabToolbarCornerRadius;
    public final @ActivityType int mActivityType;
    public final @CustomTabProfileType int mCustomTabMode;
    public final @Nullable String mMediaViewerUrl;
    public final boolean mEnableEmbeddedMediaExperience;
    public final boolean mIsFromMediaLauncherActivity;
    public final boolean mDisableStar;
    public final boolean mDisableDownload;
    public final @Nullable List<String> mTwaAdditionalOrigins;
    public final @Nullable TrustedWebActivityDisplayMode mTwaDisplayMode;
    public final List<TrustedWebActivityDisplayMode> mTwaDisplayOverrideMode;
    public final boolean mEnableUrlBarHiding;
    public final boolean mIsCloseButtonEnabled;
    // Stored as a Bitmap rather than a Drawable because Drawable is not Parcelable.
    public final @Nullable Bitmap mCloseButtonIcon;
    public @Nullable RemoteViews mRemoteViews;
    public final @ActivitySideSheetDecorationType int mSideSheetDecorationType;
    public final @ActivitySideSheetRoundedCornersPosition int mSideSheetRoundedCornersPosition;
    public int @Nullable [] mClickableViewIds;
    public @Nullable PendingIntent mRemoteViewsPendingIntent;
    public @Nullable PendingIntent mSecondaryToolbarSwipeUpPendingIntent;
    public final @OpenInBrowserState int mOpenInBrowserState;
    public final @Nullable String mTranslateLanguage;
    public final @Nullable String mAutoTranslateLanguage;
    public final int mDefaultOrientation;
    public final int @Nullable [] mGsaExperimentIds;
    public final boolean mIsPartialCustomTabFixedHeight;
    public final boolean mContentScrollMayResizeTab;
    public final boolean mInteractWithBackground;
    public final boolean mTabbedCctAllowedByEmbedder;
    public final boolean mTabbedCctEnabledByEmbedder;
    public final @Nullable String mTabbedCctAccountId;
    public final boolean mTabbedCctOpenTabSwitcher;
    public final boolean mDisableAppTabRetention;
    public final @Nullable String mAuthRedirectScheme;
    public final @Nullable String mAuthRedirectHost;
    public final @Nullable String mAuthRedirectPath;
    public final CustomTabColorSchemeParams mLightColorSchemeParams;
    public final CustomTabColorSchemeParams mDarkColorSchemeParams;
    public final AuthTabColorSchemeParams mLightAuthTabColorSchemeParams;
    public final AuthTabColorSchemeParams mDarkAuthTabColorSchemeParams;
    public final @ColorInt int mInitialBackgroundColor;
    public final List<CustomButtonParams> mCustomButtonParams;
    public final @ShareState int mShareState;
    public final boolean mDefaultShareMenuItem;
    public final boolean mOpenInBrowserButtonAllowed;
    public final List<Pair<String, PendingIntent>> mMenuEntries;
    public final @Nullable String mUrlToLoad;
    public final @Nullable Integer mTranslucentBackgroundColor;
    public final @Nullable String mClientPackageNameIdentitySharing;
    public final @TwaDisclosureUi int mTwaDisclosureUi;
    public final @CloseButtonPosition int mCloseButtonPosition;
    public final boolean mShowSideSheetMaximizeButton;
    public final @ActivitySideSheetPosition int mSideSheetPosition;
    public final List<CustomContentAction> mCustomContentActions;
    public final int mAndroidBrowserHelperVersion;
    public final @Nullable WindowFeatures mRequestedWindowFeatures;
    public final @Nullable Integer mIncognitoCctCallerId;
    public final int mColorScheme;
    public final @Nullable Integer mTimeoutMinutes;
    public final @Nullable PendingIntent mTimeoutPendingIntent;
    public @Nullable String mEmbedderTabId;
    public boolean mRestoreTab;
    public final @Nullable Integer mMaxResumptionTabs;
    public final @Nullable Long mResumptionTabTtlMs;
    public final @Nullable Integer mFedCmId;
    public final @Nullable Bundle mInternalExtras;

    private CustomTabIntentDataHolder(Builder builder) {
        mSessionHolder = builder.mSessionHolder;
        mClientPackageName = builder.mClientPackageName;
        mIsTrustedIntent = builder.mIsTrustedIntent;
        mAnimationBundle = builder.mAnimationBundle;
        mKeepAliveServiceIntent = builder.mKeepAliveServiceIntent;
        mNetwork = builder.mNetwork;
        mIsOpenedByChrome = builder.mIsOpenedByChrome;
        mUiType = builder.mUiType;
        mTitleVisibilityState = builder.mTitleVisibilityState;
        mInitialActivityHeight = builder.mInitialActivityHeight;
        mInitialActivityWidth = builder.mInitialActivityWidth;
        mBreakPointDp = builder.mBreakPointDp;
        mPartialTabToolbarCornerRadius = builder.mPartialTabToolbarCornerRadius;
        mActivityType = builder.mActivityType;
        mCustomTabMode = builder.mCustomTabMode;
        mMediaViewerUrl = builder.mMediaViewerUrl;
        mEnableEmbeddedMediaExperience = builder.mEnableEmbeddedMediaExperience;
        mIsFromMediaLauncherActivity = builder.mIsFromMediaLauncherActivity;
        mDisableStar = builder.mDisableStar;
        mDisableDownload = builder.mDisableDownload;
        mTwaAdditionalOrigins = builder.mTwaAdditionalOrigins;
        mTwaDisplayMode = builder.mTwaDisplayMode;
        mTwaDisplayOverrideMode = builder.mTwaDisplayOverrideMode;
        mEnableUrlBarHiding = builder.mEnableUrlBarHiding;
        mIsCloseButtonEnabled = builder.mIsCloseButtonEnabled;
        mCloseButtonIcon = builder.mCloseButtonIcon;
        mRemoteViews = builder.mRemoteViews;
        mSideSheetDecorationType = builder.mSideSheetDecorationType;
        mSideSheetRoundedCornersPosition = builder.mSideSheetRoundedCornersPosition;
        mClickableViewIds = builder.mClickableViewIds;
        mRemoteViewsPendingIntent = builder.mRemoteViewsPendingIntent;
        mSecondaryToolbarSwipeUpPendingIntent = builder.mSecondaryToolbarSwipeUpPendingIntent;
        mOpenInBrowserState = builder.mOpenInBrowserState;
        mTranslateLanguage = builder.mTranslateLanguage;
        mAutoTranslateLanguage = builder.mAutoTranslateLanguage;
        mDefaultOrientation = builder.mDefaultOrientation;
        mGsaExperimentIds = builder.mGsaExperimentIds;
        mIsPartialCustomTabFixedHeight = builder.mIsPartialCustomTabFixedHeight;
        mContentScrollMayResizeTab = builder.mContentScrollMayResizeTab;
        mInteractWithBackground = builder.mInteractWithBackground;
        mTabbedCctAllowedByEmbedder = builder.mTabbedCctAllowedByEmbedder;
        mTabbedCctEnabledByEmbedder = builder.mTabbedCctEnabledByEmbedder;
        mTabbedCctAccountId = builder.mTabbedCctAccountId;
        mTabbedCctOpenTabSwitcher = builder.mTabbedCctOpenTabSwitcher;
        mDisableAppTabRetention = builder.mDisableAppTabRetention;
        mAuthRedirectScheme = builder.mAuthRedirectScheme;
        mAuthRedirectHost = builder.mAuthRedirectHost;
        mAuthRedirectPath = builder.mAuthRedirectPath;
        mLightColorSchemeParams = builder.mLightColorSchemeParams;
        mDarkColorSchemeParams = builder.mDarkColorSchemeParams;
        mLightAuthTabColorSchemeParams = builder.mLightAuthTabColorSchemeParams;
        mDarkAuthTabColorSchemeParams = builder.mDarkAuthTabColorSchemeParams;
        mInitialBackgroundColor = builder.mInitialBackgroundColor;
        mCustomButtonParams = builder.mCustomButtonParams;
        mShareState = builder.mShareState;
        mDefaultShareMenuItem = builder.mDefaultShareMenuItem;
        mOpenInBrowserButtonAllowed = builder.mOpenInBrowserButtonAllowed;
        mMenuEntries = builder.mMenuEntries;
        mUrlToLoad = builder.mUrlToLoad;
        mTranslucentBackgroundColor = builder.mTranslucentBackgroundColor;
        mClientPackageNameIdentitySharing = builder.mClientPackageNameIdentitySharing;
        mTwaDisclosureUi = builder.mTwaDisclosureUi;
        mCloseButtonPosition = builder.mCloseButtonPosition;
        mShowSideSheetMaximizeButton = builder.mShowSideSheetMaximizeButton;
        mSideSheetPosition = builder.mSideSheetPosition;
        mCustomContentActions = builder.mCustomContentActions;
        mAndroidBrowserHelperVersion = builder.mAndroidBrowserHelperVersion;
        mRequestedWindowFeatures = builder.mRequestedWindowFeatures;
        mIncognitoCctCallerId = builder.mIncognitoCctCallerId;
        mColorScheme = builder.mColorScheme;
        mTimeoutMinutes = builder.mTimeoutMinutes;
        mTimeoutPendingIntent = builder.mTimeoutPendingIntent;
        mEmbedderTabId = builder.mEmbedderTabId;
        mRestoreTab = builder.mRestoreTab;
        mMaxResumptionTabs = builder.mMaxResumptionTabs;
        mResumptionTabTtlMs = builder.mResumptionTabTtlMs;
        mFedCmId = builder.mFedCmId;
        mInternalExtras = builder.mInternalExtras;
    }

    private CustomTabIntentDataHolder(Parcel in) {
        ClassLoader classLoader = getClass().getClassLoader();
        mSessionHolder = in.readTypedObject(SessionHolder.CREATOR);
        mClientPackageName = in.readString();
        mIsTrustedIntent = in.readBoolean();
        mAnimationBundle = in.readBundle(classLoader);
        mKeepAliveServiceIntent = in.readTypedObject(Intent.CREATOR);
        mNetwork = in.readTypedObject(Network.CREATOR);
        mIsOpenedByChrome = in.readBoolean();
        mUiType = in.readInt();
        mTitleVisibilityState = in.readInt();
        mInitialActivityHeight = in.readInt();
        mInitialActivityWidth = in.readInt();
        mBreakPointDp = in.readInt();
        mPartialTabToolbarCornerRadius = in.readInt();
        mActivityType = in.readInt();
        mCustomTabMode = in.readInt();
        mMediaViewerUrl = in.readString();
        mEnableEmbeddedMediaExperience = in.readBoolean();
        mIsFromMediaLauncherActivity = in.readBoolean();
        mDisableStar = in.readBoolean();
        mDisableDownload = in.readBoolean();
        mTwaAdditionalOrigins = in.createStringArrayList();
        mTwaDisplayMode = readTwaDisplayMode(in, classLoader);
        mTwaDisplayOverrideMode = readTwaDisplayOverrideMode(in);
        mEnableUrlBarHiding = in.readBoolean();
        mIsCloseButtonEnabled = in.readBoolean();
        mCloseButtonIcon = in.readTypedObject(Bitmap.CREATOR);
        mRemoteViews = in.readTypedObject(RemoteViews.CREATOR);
        mSideSheetDecorationType = in.readInt();
        mSideSheetRoundedCornersPosition = in.readInt();
        mClickableViewIds = in.createIntArray();
        mRemoteViewsPendingIntent = in.readTypedObject(PendingIntent.CREATOR);
        mSecondaryToolbarSwipeUpPendingIntent = in.readTypedObject(PendingIntent.CREATOR);
        mOpenInBrowserState = in.readInt();
        mTranslateLanguage = in.readString();
        mAutoTranslateLanguage = in.readString();
        mDefaultOrientation = in.readInt();
        mGsaExperimentIds = in.createIntArray();
        mIsPartialCustomTabFixedHeight = in.readBoolean();
        mContentScrollMayResizeTab = in.readBoolean();
        mInteractWithBackground = in.readBoolean();
        mTabbedCctAllowedByEmbedder = in.readBoolean();
        mTabbedCctEnabledByEmbedder = in.readBoolean();
        mTabbedCctAccountId = in.readString();
        mTabbedCctOpenTabSwitcher = in.readBoolean();
        mDisableAppTabRetention = in.readBoolean();
        mAuthRedirectScheme = in.readString();
        mAuthRedirectHost = in.readString();
        mAuthRedirectPath = in.readString();
        mLightColorSchemeParams = readColorSchemeParams(in, classLoader);
        mDarkColorSchemeParams = readColorSchemeParams(in, classLoader);
        mLightAuthTabColorSchemeParams = readAuthTabColorSchemeParams(in, classLoader);
        mDarkAuthTabColorSchemeParams = readAuthTabColorSchemeParams(in, classLoader);
        mInitialBackgroundColor = in.readInt();
        mCustomButtonParams =
                ParcelCompat.readParcelableList(
                        in, new ArrayList<>(), classLoader, CustomButtonParams.class);
        mShareState = in.readInt();
        mDefaultShareMenuItem = in.readBoolean();
        mOpenInBrowserButtonAllowed = in.readBoolean();
        mMenuEntries = readMenuEntries(in);
        mUrlToLoad = in.readString();
        mTranslucentBackgroundColor = (Integer) in.readValue(classLoader);
        mClientPackageNameIdentitySharing = in.readString();
        mTwaDisclosureUi = in.readInt();
        mCloseButtonPosition = in.readInt();
        mShowSideSheetMaximizeButton = in.readBoolean();
        mSideSheetPosition = in.readInt();
        mCustomContentActions = readCustomContentActions(in);
        mAndroidBrowserHelperVersion = in.readInt();
        Bundle windowFeaturesBundle = in.readBundle(classLoader);
        mRequestedWindowFeatures =
                windowFeaturesBundle != null ? new WindowFeatures(windowFeaturesBundle) : null;
        mIncognitoCctCallerId = (Integer) in.readValue(classLoader);
        mColorScheme = in.readInt();
        mTimeoutMinutes = readNullableInt(in);
        mTimeoutPendingIntent = in.readTypedObject(PendingIntent.CREATOR);
        mEmbedderTabId = in.readString();
        mRestoreTab = in.readBoolean();
        mMaxResumptionTabs = readNullableInt(in);
        mResumptionTabTtlMs = readNullableLong(in);
        mFedCmId = readNullableInt(in);
        mInternalExtras = in.readBundle(classLoader);
    }

    @Override
    public void writeToParcel(Parcel dest, int flags) {
        dest.writeTypedObject(mSessionHolder, flags);
        dest.writeString(mClientPackageName);
        dest.writeBoolean(mIsTrustedIntent);
        dest.writeBundle(mAnimationBundle);
        dest.writeTypedObject(mKeepAliveServiceIntent, flags);
        dest.writeTypedObject(mNetwork, flags);
        dest.writeBoolean(mIsOpenedByChrome);
        dest.writeInt(mUiType);
        dest.writeInt(mTitleVisibilityState);
        dest.writeInt(mInitialActivityHeight);
        dest.writeInt(mInitialActivityWidth);
        dest.writeInt(mBreakPointDp);
        dest.writeInt(mPartialTabToolbarCornerRadius);
        dest.writeInt(mActivityType);
        dest.writeInt(mCustomTabMode);
        dest.writeString(mMediaViewerUrl);
        dest.writeBoolean(mEnableEmbeddedMediaExperience);
        dest.writeBoolean(mIsFromMediaLauncherActivity);
        dest.writeBoolean(mDisableStar);
        dest.writeBoolean(mDisableDownload);
        dest.writeStringList(mTwaAdditionalOrigins);
        dest.writeBundle(mTwaDisplayMode != null ? mTwaDisplayMode.toBundle() : null);
        List<Bundle> twaDisplayOverrideBundles = new ArrayList<>(mTwaDisplayOverrideMode.size());
        for (TrustedWebActivityDisplayMode mode : mTwaDisplayOverrideMode) {
            twaDisplayOverrideBundles.add(mode.toBundle());
        }
        dest.writeTypedList(twaDisplayOverrideBundles);
        dest.writeBoolean(mEnableUrlBarHiding);
        dest.writeBoolean(mIsCloseButtonEnabled);
        dest.writeTypedObject(mCloseButtonIcon, flags);
        dest.writeTypedObject(mRemoteViews, flags);
        dest.writeInt(mSideSheetDecorationType);
        dest.writeInt(mSideSheetRoundedCornersPosition);
        dest.writeIntArray(mClickableViewIds);
        dest.writeTypedObject(mRemoteViewsPendingIntent, flags);
        dest.writeTypedObject(mSecondaryToolbarSwipeUpPendingIntent, flags);
        dest.writeInt(mOpenInBrowserState);
        dest.writeString(mTranslateLanguage);
        dest.writeString(mAutoTranslateLanguage);
        dest.writeInt(mDefaultOrientation);
        dest.writeIntArray(mGsaExperimentIds);
        dest.writeBoolean(mIsPartialCustomTabFixedHeight);
        dest.writeBoolean(mContentScrollMayResizeTab);
        dest.writeBoolean(mInteractWithBackground);
        dest.writeBoolean(mTabbedCctAllowedByEmbedder);
        dest.writeBoolean(mTabbedCctEnabledByEmbedder);
        dest.writeString(mTabbedCctAccountId);
        dest.writeBoolean(mTabbedCctOpenTabSwitcher);
        dest.writeBoolean(mDisableAppTabRetention);
        dest.writeString(mAuthRedirectScheme);
        dest.writeString(mAuthRedirectHost);
        dest.writeString(mAuthRedirectPath);
        writeColorSchemeParams(dest, mLightColorSchemeParams);
        writeColorSchemeParams(dest, mDarkColorSchemeParams);
        writeAuthTabColorSchemeParams(dest, mLightAuthTabColorSchemeParams);
        writeAuthTabColorSchemeParams(dest, mDarkAuthTabColorSchemeParams);
        dest.writeInt(mInitialBackgroundColor);
        dest.writeParcelableList(mCustomButtonParams, flags);
        dest.writeInt(mShareState);
        dest.writeBoolean(mDefaultShareMenuItem);
        dest.writeBoolean(mOpenInBrowserButtonAllowed);
        writeMenuEntries(dest, mMenuEntries, flags);
        dest.writeString(mUrlToLoad);
        dest.writeValue(mTranslucentBackgroundColor);
        dest.writeString(mClientPackageNameIdentitySharing);
        dest.writeInt(mTwaDisclosureUi);
        dest.writeInt(mCloseButtonPosition);
        dest.writeBoolean(mShowSideSheetMaximizeButton);
        dest.writeInt(mSideSheetPosition);
        writeCustomContentActions(dest, mCustomContentActions, flags);
        dest.writeInt(mAndroidBrowserHelperVersion);
        dest.writeBundle(
                mRequestedWindowFeatures != null ? mRequestedWindowFeatures.toBundle() : null);
        dest.writeValue(mIncognitoCctCallerId);
        dest.writeInt(mColorScheme);
        writeNullableInt(dest, mTimeoutMinutes);
        dest.writeTypedObject(mTimeoutPendingIntent, flags);
        dest.writeString(mEmbedderTabId);
        dest.writeBoolean(mRestoreTab);
        writeNullableInt(dest, mMaxResumptionTabs);
        writeNullableLong(dest, mResumptionTabTtlMs);
        writeNullableInt(dest, mFedCmId);
        dest.writeBundle(mInternalExtras);
    }

    @Override
    public int describeContents() {
        return 0;
    }

    public static final Parcelable.Creator<CustomTabIntentDataHolder> CREATOR =
            new Parcelable.Creator<>() {
                @Override
                public CustomTabIntentDataHolder createFromParcel(Parcel in) {
                    return new CustomTabIntentDataHolder(in);
                }

                @Override
                public CustomTabIntentDataHolder[] newArray(int size) {
                    return new CustomTabIntentDataHolder[size];
                }
            };

    /**
     * Returns the {@link CustomTabColorSchemeParams} for the given {@code colorScheme} (which must
     * be resolved to {@link CustomTabsIntent#COLOR_SCHEME_LIGHT} or {@link
     * CustomTabsIntent#COLOR_SCHEME_DARK}).
     */
    public CustomTabColorSchemeParams getColorSchemeParams(
            @CustomTabsIntent.ColorScheme int colorScheme) {
        if (colorScheme == CustomTabsIntent.COLOR_SCHEME_SYSTEM) {
            assert false
                    : "Color scheme passed to IntentDataProvider should not be "
                            + "COLOR_SCHEME_SYSTEM";
            colorScheme = CustomTabsIntent.COLOR_SCHEME_LIGHT;
        }
        return colorScheme == CustomTabsIntent.COLOR_SCHEME_DARK
                ? mDarkColorSchemeParams
                : mLightColorSchemeParams;
    }

    /**
     * Returns the {@link AuthTabColorSchemeParams} for the given {@code colorScheme} (which must be
     * resolved to {@link CustomTabsIntent#COLOR_SCHEME_LIGHT} or {@link
     * CustomTabsIntent#COLOR_SCHEME_DARK}).
     */
    public AuthTabColorSchemeParams getAuthTabColorSchemeParams(
            @CustomTabsIntent.ColorScheme int colorScheme) {
        if (colorScheme == CustomTabsIntent.COLOR_SCHEME_SYSTEM) {
            assert false
                    : "Color scheme passed to IntentDataProvider should not be "
                            + "COLOR_SCHEME_SYSTEM";
            colorScheme = CustomTabsIntent.COLOR_SCHEME_LIGHT;
        }
        return colorScheme == CustomTabsIntent.COLOR_SCHEME_DARK
                ? mDarkAuthTabColorSchemeParams
                : mLightAuthTabColorSchemeParams;
    }

    /** Updates the bottom bar {@link RemoteViews} and its associated click handling parameters. */
    public void updateRemoteViews(
            @Nullable RemoteViews remoteViews,
            int @Nullable [] clickableViewIds,
            @Nullable PendingIntent pendingIntent) {
        mRemoteViews = remoteViews;
        mClickableViewIds = clickableViewIds;
        mRemoteViewsPendingIntent = pendingIntent;
    }

    /**
     * Updates the {@link PendingIntent} sent when the user swipes up from the secondary toolbar.
     */
    public void setSecondaryToolbarSwipeUpPendingIntent(@Nullable PendingIntent pendingIntent) {
        mSecondaryToolbarSwipeUpPendingIntent = pendingIntent;
    }

    /** Clears resumption state so a reparented tab neither restores nor overwrites saved state. */
    public void clearResumptionExtras() {
        mEmbedderTabId = null;
        mRestoreTab = false;
    }

    private static @Nullable TrustedWebActivityDisplayMode readTwaDisplayMode(
            Parcel in, @Nullable ClassLoader classLoader) {
        Bundle bundle = in.readBundle(classLoader);
        if (bundle == null) return null;
        try {
            return TrustedWebActivityDisplayMode.fromBundle(bundle);
        } catch (Throwable e) {
            return null;
        }
    }

    private static List<TrustedWebActivityDisplayMode> readTwaDisplayOverrideMode(Parcel in) {
        List<Bundle> bundles = in.createTypedArrayList(Bundle.CREATOR);
        if (bundles == null) return List.of();
        List<TrustedWebActivityDisplayMode> modes = new ArrayList<>(bundles.size());
        for (Bundle bundle : bundles) {
            try {
                modes.add(TrustedWebActivityDisplayMode.fromBundle(bundle));
            } catch (Throwable e) {
                // If the given value isn't a valid display mode, skip it.
            }
        }
        return modes;
    }

    private static void writeColorSchemeParams(Parcel dest, CustomTabColorSchemeParams params) {
        dest.writeValue(params.toolbarColor);
        dest.writeValue(params.secondaryToolbarColor);
        dest.writeValue(params.navigationBarColor);
        dest.writeValue(params.navigationBarDividerColor);
    }

    private static CustomTabColorSchemeParams readColorSchemeParams(
            Parcel in, @Nullable ClassLoader classLoader) {
        CustomTabColorSchemeParams.Builder builder = new CustomTabColorSchemeParams.Builder();
        Integer toolbarColor = (Integer) in.readValue(classLoader);
        if (toolbarColor != null) builder.setToolbarColor(toolbarColor);
        Integer secondaryToolbarColor = (Integer) in.readValue(classLoader);
        if (secondaryToolbarColor != null) builder.setSecondaryToolbarColor(secondaryToolbarColor);
        Integer navigationBarColor = (Integer) in.readValue(classLoader);
        if (navigationBarColor != null) builder.setNavigationBarColor(navigationBarColor);
        Integer navigationBarDividerColor = (Integer) in.readValue(classLoader);
        if (navigationBarDividerColor != null) {
            builder.setNavigationBarDividerColor(navigationBarDividerColor);
        }
        return builder.build();
    }

    private static void writeAuthTabColorSchemeParams(
            Parcel dest, AuthTabColorSchemeParams params) {
        dest.writeValue(params.getToolbarColor());
        dest.writeValue(params.getNavigationBarColor());
        dest.writeValue(params.getNavigationBarDividerColor());
    }

    private static AuthTabColorSchemeParams readAuthTabColorSchemeParams(
            Parcel in, @Nullable ClassLoader classLoader) {
        AuthTabColorSchemeParams.Builder builder = new AuthTabColorSchemeParams.Builder();
        Integer toolbarColor = (Integer) in.readValue(classLoader);
        if (toolbarColor != null) builder.setToolbarColor(toolbarColor);
        Integer navigationBarColor = (Integer) in.readValue(classLoader);
        if (navigationBarColor != null) builder.setNavigationBarColor(navigationBarColor);
        Integer navigationBarDividerColor = (Integer) in.readValue(classLoader);
        if (navigationBarDividerColor != null) {
            builder.setNavigationBarDividerColor(navigationBarDividerColor);
        }
        return builder.build();
    }

    private static void writeMenuEntries(
            Parcel dest, List<Pair<String, PendingIntent>> entries, int flags) {
        dest.writeInt(entries.size());
        for (Pair<String, PendingIntent> entry : entries) {
            dest.writeString(entry.first);
            dest.writeTypedObject(entry.second, flags);
        }
    }

    private static List<Pair<String, PendingIntent>> readMenuEntries(Parcel in) {
        int size = in.readInt();
        if (size <= 0) return List.of();
        List<Pair<String, PendingIntent>> entries = new ArrayList<>(size);
        for (int i = 0; i < size; i++) {
            String title = in.readString();
            PendingIntent pendingIntent = in.readTypedObject(PendingIntent.CREATOR);
            if (title == null || pendingIntent == null) continue;
            entries.add(new Pair<>(title, pendingIntent));
        }
        return Collections.unmodifiableList(entries);
    }

    private static void writeCustomContentActions(
            Parcel dest, List<CustomContentAction> actions, int flags) {
        dest.writeInt(actions.size());
        for (CustomContentAction action : actions) {
            dest.writeInt(action.getId());
            dest.writeString(action.getLabel());
            dest.writeTypedObject(action.getPendingIntent(), flags);
            dest.writeInt(action.getTargetType());
        }
    }

    private static List<CustomContentAction> readCustomContentActions(Parcel in) {
        int size = in.readInt();
        if (size <= 0) return List.of();
        List<CustomContentAction> actions = new ArrayList<>(size);
        for (int i = 0; i < size; i++) {
            int id = in.readInt();
            String label = in.readString();
            PendingIntent pendingIntent = in.readTypedObject(PendingIntent.CREATOR);
            int targetType = in.readInt();
            if (label == null || pendingIntent == null) continue;
            try {
                actions.add(
                        new CustomContentAction.Builder(id, label, pendingIntent, targetType)
                                .build());
            } catch (IllegalArgumentException e) {
                // Skip invalid custom content actions.
            }
        }
        return Collections.unmodifiableList(actions);
    }

    private static void writeNullableInt(Parcel dest, @Nullable Integer value) {
        if (value == null) {
            dest.writeBoolean(false);
        } else {
            dest.writeBoolean(true);
            dest.writeInt(value);
        }
    }

    private static @Nullable Integer readNullableInt(Parcel in) {
        if (!in.readBoolean()) return null;
        return in.readInt();
    }

    private static void writeNullableLong(Parcel dest, @Nullable Long value) {
        if (value == null) {
            dest.writeBoolean(false);
        } else {
            dest.writeBoolean(true);
            dest.writeLong(value);
        }
    }

    private static @Nullable Long readNullableLong(Parcel in) {
        if (!in.readBoolean()) return null;
        return in.readLong();
    }

    public static final class Builder {
        private @Nullable SessionHolder mSessionHolder;
        private @Nullable String mClientPackageName;
        private boolean mIsTrustedIntent;
        private @Nullable Bundle mAnimationBundle;
        private @Nullable Intent mKeepAliveServiceIntent;
        private @Nullable Network mNetwork;
        private boolean mIsOpenedByChrome;
        private @CustomTabsUiType int mUiType;
        private @TitleVisibility int mTitleVisibilityState;
        private @Px int mInitialActivityHeight;
        private @Px int mInitialActivityWidth;
        private int mBreakPointDp;
        private @Px int mPartialTabToolbarCornerRadius;
        private @ActivityType int mActivityType;
        private @CustomTabProfileType int mCustomTabMode = CustomTabProfileType.REGULAR;
        private @Nullable String mMediaViewerUrl;
        private boolean mEnableEmbeddedMediaExperience;
        private boolean mIsFromMediaLauncherActivity;
        private boolean mDisableStar;
        private boolean mDisableDownload;
        private @Nullable List<String> mTwaAdditionalOrigins;
        private @Nullable TrustedWebActivityDisplayMode mTwaDisplayMode;
        private List<TrustedWebActivityDisplayMode> mTwaDisplayOverrideMode = List.of();
        private boolean mEnableUrlBarHiding;
        private boolean mIsCloseButtonEnabled;
        private @Nullable Bitmap mCloseButtonIcon;
        private @Nullable RemoteViews mRemoteViews;
        private @ActivitySideSheetDecorationType int mSideSheetDecorationType;
        private @ActivitySideSheetRoundedCornersPosition int mSideSheetRoundedCornersPosition;
        private int @Nullable [] mClickableViewIds;
        private @Nullable PendingIntent mRemoteViewsPendingIntent;
        private @Nullable PendingIntent mSecondaryToolbarSwipeUpPendingIntent;
        private @OpenInBrowserState int mOpenInBrowserState;
        private @Nullable String mTranslateLanguage;
        private @Nullable String mAutoTranslateLanguage;
        private int mDefaultOrientation;
        private int @Nullable [] mGsaExperimentIds;
        private boolean mIsPartialCustomTabFixedHeight;
        private boolean mContentScrollMayResizeTab;
        private boolean mInteractWithBackground;
        private boolean mTabbedCctAllowedByEmbedder;
        private boolean mTabbedCctEnabledByEmbedder;
        private @Nullable String mTabbedCctAccountId;
        private boolean mTabbedCctOpenTabSwitcher;
        private boolean mDisableAppTabRetention;
        private @Nullable String mAuthRedirectScheme;
        private @Nullable String mAuthRedirectHost;
        private @Nullable String mAuthRedirectPath;
        private CustomTabColorSchemeParams mLightColorSchemeParams =
                new CustomTabColorSchemeParams.Builder().build();
        private CustomTabColorSchemeParams mDarkColorSchemeParams =
                new CustomTabColorSchemeParams.Builder().build();
        private AuthTabColorSchemeParams mLightAuthTabColorSchemeParams =
                new AuthTabColorSchemeParams.Builder().build();
        private AuthTabColorSchemeParams mDarkAuthTabColorSchemeParams =
                new AuthTabColorSchemeParams.Builder().build();
        private @ColorInt int mInitialBackgroundColor = Color.TRANSPARENT;
        private List<CustomButtonParams> mCustomButtonParams = List.of();
        private @ShareState int mShareState = CustomTabsIntent.SHARE_STATE_DEFAULT;
        private boolean mDefaultShareMenuItem;
        private boolean mOpenInBrowserButtonAllowed;
        private List<Pair<String, PendingIntent>> mMenuEntries = List.of();
        private @Nullable String mUrlToLoad;
        private @Nullable Integer mTranslucentBackgroundColor;
        private @Nullable String mClientPackageNameIdentitySharing;
        private @TwaDisclosureUi int mTwaDisclosureUi = TwaDisclosureUi.DEFAULT;
        private @CloseButtonPosition int mCloseButtonPosition =
                CustomTabsIntent.CLOSE_BUTTON_POSITION_DEFAULT;
        private boolean mShowSideSheetMaximizeButton;
        private @ActivitySideSheetPosition int mSideSheetPosition =
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_END;
        private List<CustomContentAction> mCustomContentActions = List.of();
        private int mAndroidBrowserHelperVersion;
        private @Nullable WindowFeatures mRequestedWindowFeatures;
        private @Nullable Integer mIncognitoCctCallerId;
        private int mColorScheme = CustomTabsIntent.COLOR_SCHEME_SYSTEM;
        private @Nullable Integer mTimeoutMinutes;
        private @Nullable PendingIntent mTimeoutPendingIntent;
        private @Nullable String mEmbedderTabId;
        private boolean mRestoreTab;
        private @Nullable Integer mMaxResumptionTabs;
        private @Nullable Long mResumptionTabTtlMs;
        private @Nullable Integer mFedCmId;
        private @Nullable Bundle mInternalExtras;

        public Builder setSessionHolder(@Nullable SessionHolder sessionHolder) {
            mSessionHolder = sessionHolder;
            return this;
        }

        public Builder setClientPackageName(@Nullable String clientPackageName) {
            mClientPackageName = clientPackageName;
            return this;
        }

        public Builder setIsTrustedIntent(boolean isTrustedIntent) {
            mIsTrustedIntent = isTrustedIntent;
            return this;
        }

        public Builder setAnimationBundle(@Nullable Bundle animationBundle) {
            mAnimationBundle = animationBundle;
            return this;
        }

        public Builder setKeepAliveServiceIntent(@Nullable Intent keepAliveServiceIntent) {
            mKeepAliveServiceIntent = keepAliveServiceIntent;
            return this;
        }

        public Builder setNetwork(@Nullable Network network) {
            mNetwork = network;
            return this;
        }

        public Builder setIsOpenedByChrome(boolean isOpenedByChrome) {
            mIsOpenedByChrome = isOpenedByChrome;
            return this;
        }

        public Builder setUiType(@CustomTabsUiType int uiType) {
            mUiType = uiType;
            return this;
        }

        public Builder setTitleVisibilityState(@TitleVisibility int titleVisibilityState) {
            mTitleVisibilityState = titleVisibilityState;
            return this;
        }

        public Builder setInitialActivityHeight(@Px int initialActivityHeight) {
            mInitialActivityHeight = initialActivityHeight;
            return this;
        }

        public Builder setInitialActivityWidth(@Px int initialActivityWidth) {
            mInitialActivityWidth = initialActivityWidth;
            return this;
        }

        public Builder setBreakPointDp(int breakPointDp) {
            mBreakPointDp = breakPointDp;
            return this;
        }

        public Builder setPartialTabToolbarCornerRadius(@Px int partialTabToolbarCornerRadius) {
            mPartialTabToolbarCornerRadius = partialTabToolbarCornerRadius;
            return this;
        }

        public Builder setActivityType(@ActivityType int activityType) {
            mActivityType = activityType;
            return this;
        }

        public Builder setCustomTabMode(@CustomTabProfileType int customTabMode) {
            mCustomTabMode = customTabMode;
            return this;
        }

        public Builder setMediaViewerUrl(@Nullable String mediaViewerUrl) {
            mMediaViewerUrl = mediaViewerUrl;
            return this;
        }

        public Builder setEnableEmbeddedMediaExperience(boolean enableEmbeddedMediaExperience) {
            mEnableEmbeddedMediaExperience = enableEmbeddedMediaExperience;
            return this;
        }

        public Builder setIsFromMediaLauncherActivity(boolean isFromMediaLauncherActivity) {
            mIsFromMediaLauncherActivity = isFromMediaLauncherActivity;
            return this;
        }

        public Builder setDisableStar(boolean disableStar) {
            mDisableStar = disableStar;
            return this;
        }

        public Builder setDisableDownload(boolean disableDownload) {
            mDisableDownload = disableDownload;
            return this;
        }

        public Builder setTwaAdditionalOrigins(@Nullable List<String> twaAdditionalOrigins) {
            mTwaAdditionalOrigins = twaAdditionalOrigins;
            return this;
        }

        public Builder setTwaDisplayMode(@Nullable TrustedWebActivityDisplayMode twaDisplayMode) {
            mTwaDisplayMode = twaDisplayMode;
            return this;
        }

        public Builder setTwaDisplayOverrideMode(
                List<TrustedWebActivityDisplayMode> twaDisplayOverrideMode) {
            mTwaDisplayOverrideMode = twaDisplayOverrideMode;
            return this;
        }

        public Builder setEnableUrlBarHiding(boolean enableUrlBarHiding) {
            mEnableUrlBarHiding = enableUrlBarHiding;
            return this;
        }

        public Builder setIsCloseButtonEnabled(boolean isCloseButtonEnabled) {
            mIsCloseButtonEnabled = isCloseButtonEnabled;
            return this;
        }

        public Builder setCloseButtonIcon(@Nullable Bitmap closeButtonIcon) {
            mCloseButtonIcon = closeButtonIcon;
            return this;
        }

        public Builder setRemoteViews(@Nullable RemoteViews remoteViews) {
            mRemoteViews = remoteViews;
            return this;
        }

        public Builder setSideSheetDecorationType(
                @ActivitySideSheetDecorationType int sideSheetDecorationType) {
            mSideSheetDecorationType = sideSheetDecorationType;
            return this;
        }

        public Builder setSideSheetRoundedCornersPosition(
                @ActivitySideSheetRoundedCornersPosition int sideSheetRoundedCornersPosition) {
            mSideSheetRoundedCornersPosition = sideSheetRoundedCornersPosition;
            return this;
        }

        public Builder setClickableViewIds(int @Nullable [] clickableViewIds) {
            mClickableViewIds = clickableViewIds;
            return this;
        }

        public Builder setRemoteViewsPendingIntent(
                @Nullable PendingIntent remoteViewsPendingIntent) {
            mRemoteViewsPendingIntent = remoteViewsPendingIntent;
            return this;
        }

        public Builder setSecondaryToolbarSwipeUpPendingIntent(
                @Nullable PendingIntent secondaryToolbarSwipeUpPendingIntent) {
            mSecondaryToolbarSwipeUpPendingIntent = secondaryToolbarSwipeUpPendingIntent;
            return this;
        }

        public Builder setOpenInBrowserState(@OpenInBrowserState int openInBrowserState) {
            mOpenInBrowserState = openInBrowserState;
            return this;
        }

        public Builder setTranslateLanguage(@Nullable String translateLanguage) {
            mTranslateLanguage = translateLanguage;
            return this;
        }

        public Builder setAutoTranslateLanguage(@Nullable String autoTranslateLanguage) {
            mAutoTranslateLanguage = autoTranslateLanguage;
            return this;
        }

        public Builder setDefaultOrientation(int defaultOrientation) {
            mDefaultOrientation = defaultOrientation;
            return this;
        }

        public Builder setGsaExperimentIds(int @Nullable [] gsaExperimentIds) {
            mGsaExperimentIds = gsaExperimentIds;
            return this;
        }

        public Builder setIsPartialCustomTabFixedHeight(boolean isPartialCustomTabFixedHeight) {
            mIsPartialCustomTabFixedHeight = isPartialCustomTabFixedHeight;
            return this;
        }

        public Builder setContentScrollMayResizeTab(boolean contentScrollMayResizeTab) {
            mContentScrollMayResizeTab = contentScrollMayResizeTab;
            return this;
        }

        public Builder setInteractWithBackground(boolean interactWithBackground) {
            mInteractWithBackground = interactWithBackground;
            return this;
        }

        public Builder setTabbedCctAllowedByEmbedder(boolean tabbedCctAllowedByEmbedder) {
            mTabbedCctAllowedByEmbedder = tabbedCctAllowedByEmbedder;
            return this;
        }

        public Builder setTabbedCctEnabledByEmbedder(boolean tabbedCctEnabledByEmbedder) {
            mTabbedCctEnabledByEmbedder = tabbedCctEnabledByEmbedder;
            return this;
        }

        public Builder setTabbedCctAccountId(@Nullable String tabbedCctAccountId) {
            mTabbedCctAccountId = tabbedCctAccountId;
            return this;
        }

        public Builder setTabbedCctOpenTabSwitcher(boolean tabbedCctOpenTabSwitcher) {
            mTabbedCctOpenTabSwitcher = tabbedCctOpenTabSwitcher;
            return this;
        }

        public Builder setDisableAppTabRetention(boolean disableAppTabRetention) {
            mDisableAppTabRetention = disableAppTabRetention;
            return this;
        }

        public Builder setAuthRedirectScheme(@Nullable String authRedirectScheme) {
            mAuthRedirectScheme = authRedirectScheme;
            return this;
        }

        public Builder setAuthRedirectHost(@Nullable String authRedirectHost) {
            mAuthRedirectHost = authRedirectHost;
            return this;
        }

        public Builder setAuthRedirectPath(@Nullable String authRedirectPath) {
            mAuthRedirectPath = authRedirectPath;
            return this;
        }

        public Builder setLightColorSchemeParams(
                CustomTabColorSchemeParams lightColorSchemeParams) {
            mLightColorSchemeParams = lightColorSchemeParams;
            return this;
        }

        public Builder setDarkColorSchemeParams(CustomTabColorSchemeParams darkColorSchemeParams) {
            mDarkColorSchemeParams = darkColorSchemeParams;
            return this;
        }

        public Builder setLightAuthTabColorSchemeParams(
                AuthTabColorSchemeParams lightAuthTabColorSchemeParams) {
            mLightAuthTabColorSchemeParams = lightAuthTabColorSchemeParams;
            return this;
        }

        public Builder setDarkAuthTabColorSchemeParams(
                AuthTabColorSchemeParams darkAuthTabColorSchemeParams) {
            mDarkAuthTabColorSchemeParams = darkAuthTabColorSchemeParams;
            return this;
        }

        public Builder setInitialBackgroundColor(@ColorInt int initialBackgroundColor) {
            mInitialBackgroundColor = initialBackgroundColor;
            return this;
        }

        public Builder setCustomButtonParams(List<CustomButtonParams> customButtonParams) {
            mCustomButtonParams = customButtonParams;
            return this;
        }

        public Builder setShareState(@ShareState int shareState) {
            mShareState = shareState;
            return this;
        }

        public Builder setDefaultShareMenuItem(boolean defaultShareMenuItem) {
            mDefaultShareMenuItem = defaultShareMenuItem;
            return this;
        }

        public Builder setOpenInBrowserButtonAllowed(boolean openInBrowserButtonAllowed) {
            mOpenInBrowserButtonAllowed = openInBrowserButtonAllowed;
            return this;
        }

        public Builder setMenuEntries(List<Pair<String, PendingIntent>> menuEntries) {
            mMenuEntries = List.copyOf(menuEntries);
            return this;
        }

        public Builder setUrlToLoad(@Nullable String urlToLoad) {
            mUrlToLoad = urlToLoad;
            return this;
        }

        public Builder setTranslucentBackgroundColor(@Nullable Integer translucentBackgroundColor) {
            mTranslucentBackgroundColor = translucentBackgroundColor;
            return this;
        }

        public Builder setClientPackageNameIdentitySharing(
                @Nullable String clientPackageNameIdentitySharing) {
            mClientPackageNameIdentitySharing = clientPackageNameIdentitySharing;
            return this;
        }

        public Builder setTwaDisclosureUi(@TwaDisclosureUi int twaDisclosureUi) {
            mTwaDisclosureUi = twaDisclosureUi;
            return this;
        }

        public Builder setCloseButtonPosition(@CloseButtonPosition int closeButtonPosition) {
            mCloseButtonPosition = closeButtonPosition;
            return this;
        }

        public Builder setShowSideSheetMaximizeButton(boolean showSideSheetMaximizeButton) {
            mShowSideSheetMaximizeButton = showSideSheetMaximizeButton;
            return this;
        }

        public Builder setSideSheetPosition(@ActivitySideSheetPosition int sideSheetPosition) {
            mSideSheetPosition = sideSheetPosition;
            return this;
        }

        public Builder setCustomContentActions(List<CustomContentAction> customContentActions) {
            mCustomContentActions = List.copyOf(customContentActions);
            return this;
        }

        public Builder setAndroidBrowserHelperVersion(int androidBrowserHelperVersion) {
            mAndroidBrowserHelperVersion = androidBrowserHelperVersion;
            return this;
        }

        public Builder setRequestedWindowFeatures(
                @Nullable WindowFeatures requestedWindowFeatures) {
            mRequestedWindowFeatures = requestedWindowFeatures;
            return this;
        }

        public Builder setIncognitoCctCallerId(@Nullable Integer incognitoCctCallerId) {
            mIncognitoCctCallerId = incognitoCctCallerId;
            return this;
        }

        public Builder setColorScheme(int colorScheme) {
            mColorScheme = colorScheme;
            return this;
        }

        public Builder setTimeoutMinutes(@Nullable Integer timeoutMinutes) {
            mTimeoutMinutes = timeoutMinutes;
            return this;
        }

        public Builder setTimeoutPendingIntent(@Nullable PendingIntent timeoutPendingIntent) {
            mTimeoutPendingIntent = timeoutPendingIntent;
            return this;
        }

        public Builder setEmbedderTabId(@Nullable String embedderTabId) {
            mEmbedderTabId = embedderTabId;
            return this;
        }

        public Builder setRestoreTab(boolean restoreTab) {
            mRestoreTab = restoreTab;
            return this;
        }

        public Builder setMaxResumptionTabs(@Nullable Integer maxResumptionTabs) {
            mMaxResumptionTabs = maxResumptionTabs;
            return this;
        }

        public Builder setResumptionTabTtlMs(@Nullable Long resumptionTabTtlMs) {
            mResumptionTabTtlMs = resumptionTabTtlMs;
            return this;
        }

        public Builder setFedCmId(@Nullable Integer fedCmId) {
            mFedCmId = fedCmId;
            return this;
        }

        public Builder setInternalExtras(@Nullable Bundle internalExtras) {
            mInternalExtras = internalExtras;
            return this;
        }

        public CustomTabIntentDataHolder build() {
            return new CustomTabIntentDataHolder(this);
        }
    }
}
