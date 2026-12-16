// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.FAVICON_OR_FALLBACK;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ITEM_COLLECTION_INFO;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ON_CLICK_LISTENER;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.SHOW_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.MANAGE_BUTTON_TEXT;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.ON_CLICK_HYBRID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.ON_CLICK_MANAGE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.SHOW_HYBRID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.AVATAR;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.IMAGE_DRAWABLE_ID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.SUBTITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.TITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.SHEET_ITEMS;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.VISIBLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.ON_WEBAUTHN_CLICK_LISTENER;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.SHOW_WEBAUTHN_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_FAVICON_OR_FALLBACK;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_ITEM_COLLECTION_INFO;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.StyleSpan;

import androidx.annotation.Px;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.password_manager.PasswordManagerResourceProviderFactory;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FaviconOrFallback;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.MorePasskeysProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties;
import org.chromium.chrome.browser.touch_to_fill.common.BottomSheetFocusHelper;
import org.chromium.chrome.browser.touch_to_fill.common.FillableItemCollectionInfo;
import org.chromium.chrome.browser.touch_to_fill.data.Credential;
import org.chromium.chrome.browser.touch_to_fill.data.CredentialBase;
import org.chromium.chrome.browser.touch_to_fill.data.WebauthnCredential;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.util.AvatarGenerator;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.ui.modelutil.ListModel;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Contains the logic for the TouchToFill component. It sets the state of the model and reacts to
 * events like clicks.
 */
@NullMarked
class TouchToFillPasswordManagerMediator {
    private static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "shared_password_android_avatars",
                    """
                    semantics {
                        sender: "Shared password notification"
                        description:
                            "Downloads sender profile images for the notification about "
                            "received passwords in the password-selection sheet."
                        trigger:
                            "The password-selection sheet displays received credentials whose "
                            "sharing notification has not yet been shown."
                        data:
                            "Sender profile image URLs stored with the received credentials. "
                            "Passwords and usernames are not sent by this image request."
                        destination: GOOGLE_OWNED_SERVICE
                        static_content: true
                        user_data { type: SENSITIVE_URL }
                        internal { contacts { owners: "chrome/browser/touch_to_fill/password_manager/android/OWNERS" } }
                        last_reviewed: "2026-11-17"
                    }
                    policy {
                        cookies_allowed: NO
                        setting:
                            "There is no separate password-sharing or avatar setting. Users "
                            "can stop receiving new shared passwords by turning off password "
                            "synchronization or signing out. Avatar requests can still use "
                            "credentials received previously."
                        chrome_policy { SyncDisabled { SyncDisabled: true } }
                        chrome_policy {
                            SyncTypesListDisabled {
                                SyncTypesListDisabled: { entries: "passwords" }
                            }
                        }
                        chrome_policy {
                            PasswordSharingEnabled {
                                policy_options { mode: MANDATORY }
                                PasswordSharingEnabled: false
                            }
                        }
                    }
                    """);

    static final String UMA_TOUCH_TO_FILL_DISMISSAL_REASON =
            "PasswordManager.TouchToFill.DismissalReason";
    static final String UMA_TOUCH_TO_FILL_CREDENTIAL_INDEX =
            "PasswordManager.TouchToFill.CredentialIndex";
    // Taps that arrive sooner than this after the sheet is shown are potentially unintended.
    static final long POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS = 500;

    private @MonotonicNonNull Context mContext;
    private @MonotonicNonNull TouchToFillComponent.Delegate mDelegate;
    private @MonotonicNonNull PropertyModel mModel;
    private @MonotonicNonNull LargeIconBridge mLargeIconBridge;
    private @Px int mDesiredIconSize;
    private @MonotonicNonNull List<CredentialBase> mCredentials;
    private @MonotonicNonNull BottomSheetFocusHelper mBottomSheetFocusHelper;
    private @MonotonicNonNull ImageFetcher mImageFetcher;
    private long mShowTimeMs;

    void initialize(
            Context context,
            TouchToFillComponent.Delegate delegate,
            PropertyModel model,
            ImageFetcher imageFetcher,
            LargeIconBridge largeIconBridge,
            @Px int desiredIconSize,
            BottomSheetFocusHelper bottomSheetFocusHelper) {
        assert delegate != null;
        mContext = context;
        mDelegate = delegate;
        mModel = model;
        mImageFetcher = imageFetcher;
        mLargeIconBridge = largeIconBridge;
        mDesiredIconSize = desiredIconSize;
        mBottomSheetFocusHelper = bottomSheetFocusHelper;
    }

    void showCredentials(
            GURL url,
            String displayOrigin,
            boolean isOriginSecure,
            List<CredentialBase> credentials,
            boolean showMorePasskeys,
            boolean triggerSubmission,
            boolean showHybridPasskeyOption) {
        assert credentials != null;
        assert mModel != null;
        assert mContext != null;
        assert mLargeIconBridge != null;
        assert mBottomSheetFocusHelper != null;

        ListModel<ListItem> sheetItems = mModel.get(SHEET_ITEMS);
        assumeNonNull(sheetItems);
        sheetItems.clear();

        final PropertyModel headerModel =
                new PropertyModel.Builder(HeaderProperties.ALL_KEYS)
                        .with(TITLE, getTitle(credentials))
                        .with(
                                SUBTITLE,
                                getSubtitle(
                                        displayOrigin,
                                        isOriginSecure,
                                        triggerSubmission,
                                        credentials))
                        // TODO(crbug.com/40278443): Use the TTF resource provider instead
                        // and use a 32dp icon.
                        .with(
                                IMAGE_DRAWABLE_ID,
                                PasswordManagerResourceProviderFactory.create()
                                        .getPasswordManagerIcon())
                        .build();
        sheetItems.add(
                new ListItem(TouchToFillPasswordManagerProperties.ItemType.HEADER, headerModel));

        List<Credential> passwordsThatRequireNotification =
                getSharedPasswordsThatRequireNotification(credentials);
        if (!passwordsThatRequireNotification.isEmpty()) {
            Set<GURL> avatarUrls = new HashSet<>();
            for (Credential credential : passwordsThatRequireNotification) {
                avatarUrls.add(credential.getSenderProfileImageUrl());
            }
            // Set a placeholder until the avatar images are loaded.
            headerModel.set(
                    AVATAR,
                    AppCompatResources.getDrawable(mContext, R.drawable.logo_avatar_anonymous));
            new GenerateAvatarTask(avatarUrls)
                    .fetchInBackground(
                            (roundedAvatarImage) -> {
                                if (roundedAvatarImage != null) {
                                    headerModel.set(AVATAR, roundedAvatarImage);
                                }
                            });
        }

        int fillableItemsTotal = credentials.size();
        int fillableItemPosition = 0;

        mCredentials = credentials;
        for (CredentialBase credential : credentials) {
            if (credential instanceof WebauthnCredential) {
                final PropertyModel model =
                        createWebAuthnModel(
                                (WebauthnCredential) credential,
                                new FillableItemCollectionInfo(
                                        ++fillableItemPosition, fillableItemsTotal));
                sheetItems.add(
                        new ListItem(
                                TouchToFillPasswordManagerProperties.ItemType.WEBAUTHN_CREDENTIAL,
                                model));
                if (shouldCreateConfirmationButton(credentials, showMorePasskeys)) {
                    sheetItems.add(
                            new ListItem(
                                    TouchToFillPasswordManagerProperties.ItemType.FILL_BUTTON,
                                    model));
                }
                requestWebAuthnIconOrFallbackImage(model, url);
            } else {
                assert credential instanceof Credential;
                Credential passwordCredential = (Credential) credential;
                final PropertyModel model =
                        createModel(
                                passwordCredential,
                                triggerSubmission,
                                new FillableItemCollectionInfo(
                                        ++fillableItemPosition, fillableItemsTotal));
                sheetItems.add(
                        new ListItem(
                                TouchToFillPasswordManagerProperties.ItemType.CREDENTIAL, model));
                if (shouldCreateConfirmationButton(credentials, showMorePasskeys)) {
                    sheetItems.add(
                            new ListItem(
                                    TouchToFillPasswordManagerProperties.ItemType.FILL_BUTTON,
                                    model));
                }
                if (!passwordCredential.isBackupCredential()) {
                    // Backup credentials display the history icon instead.
                    requestIconOrFallbackImage(model, url);
                }
            }
        }

        if (showMorePasskeys) {
            String morePasskeyTitle =
                    webAuthnCredentialCount(credentials) == 0
                            ? mContext.getString(R.string.touch_to_fill_select_passkey)
                            : mContext.getString(R.string.touch_to_fill_more_passkeys);
            sheetItems.add(
                    new ListItem(
                            TouchToFillPasswordManagerProperties.ItemType.MORE_PASSKEYS,
                            new PropertyModel.Builder(MorePasskeysProperties.ALL_KEYS)
                                    .with(
                                            MorePasskeysProperties.ON_CLICK,
                                            this::onSelectedMorePasskeys)
                                    .with(MorePasskeysProperties.TITLE, morePasskeyTitle)
                                    .build()));
        }

        sheetItems.add(
                new ListItem(
                        TouchToFillPasswordManagerProperties.ItemType.FOOTER,
                        new PropertyModel.Builder(FooterProperties.ALL_KEYS)
                                .with(ON_CLICK_MANAGE, this::onManagePasswordSelected)
                                .with(MANAGE_BUTTON_TEXT, getManageButtonText(credentials))
                                .with(ON_CLICK_HYBRID, this::onHybridSignInSelected)
                                .with(SHOW_HYBRID, showHybridPasskeyOption)
                                .build()));

        mBottomSheetFocusHelper.registerForOneTimeUse();
        mShowTimeMs = TimeUtils.elapsedRealtimeMillis();
        mModel.set(VISIBLE, true);
    }

    private String getTitle(List<CredentialBase> credentials) {
        assert mContext != null;
        int sharedPasswordsRequireNotificationCount =
                getSharedPasswordsThatRequireNotification(credentials).size();
        if (sharedPasswordsRequireNotificationCount > 0) {
            return mContext.getResources()
                    .getQuantityString(
                            R.plurals.touch_to_fill_sheet_shared_passwords_title,
                            sharedPasswordsRequireNotificationCount);
        }
        if (webAuthnCredentialCount(credentials) > 0) {
            return (passwordCredentialCount(credentials) > 0)
                    ? mContext.getString(R.string.touch_to_fill_sheet_title_password_or_passkey)
                    : mContext.getString(R.string.touch_to_fill_sheet_title_passkey);
        }

        return mContext.getString(R.string.touch_to_fill_sheet_uniform_title);
    }

    private CharSequence getSubtitle(
            String displayOrigin,
            boolean isOriginSecure,
            boolean triggerSubmission,
            List<CredentialBase> credentials) {
        assert mContext != null;
        List<Credential> sharedCredentials = getSharedPasswordsThatRequireNotification(credentials);
        if (sharedCredentials.size() == 1) {
            SpannableString senderName =
                    new SpannableString(sharedCredentials.get(0).getSenderName());
            senderName.setSpan(
                    new StyleSpan(Typeface.BOLD),
                    0,
                    senderName.length(),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            // Unlike getString(), expandTemplate() keeps the span of the
            // sender name.
            return TextUtils.expandTemplate(
                    mContext.getString(
                            R.string.touch_to_fill_sheet_shared_passwords_one_password_subtitle,
                            "^1",
                            "^2"),
                    senderName,
                    displayOrigin);
        }
        if (sharedCredentials.size() > 1) {
            return mContext.getString(
                    R.string.touch_to_fill_sheet_shared_passwords_multiple_passwords_subtitle,
                    displayOrigin);
        }

        if (triggerSubmission) {
            return mContext.getString(
                    isOriginSecure
                            ? R.string.touch_to_fill_sheet_subtitle_submission
                            : R.string.touch_to_fill_sheet_subtitle_insecure_submission,
                    displayOrigin);
        } else {
            return isOriginSecure
                    ? displayOrigin
                    : mContext.getString(
                            R.string.touch_to_fill_sheet_subtitle_not_secure, displayOrigin);
        }
    }

    private int webAuthnCredentialCount(List<CredentialBase> credentials) {
        int count = 0;
        for (CredentialBase credential : credentials) {
            if (credential instanceof WebauthnCredential) {
                count++;
            }
        }
        return count;
    }

    private int passwordCredentialCount(List<CredentialBase> credentials) {
        int count = 0;
        for (CredentialBase credential : credentials) {
            if (credential instanceof Credential) {
                count++;
            }
        }
        return count;
    }

    private String getManageButtonText(List<CredentialBase> credentials) {
        assert mContext != null;
        if (webAuthnCredentialCount(credentials) == 0) {
            return mContext.getString(R.string.manage_passwords);
        }

        if (passwordCredentialCount(credentials) > 0) {
            return mContext.getString(R.string.manage_passwords_and_passkeys);
        }

        return mContext.getString(R.string.manage_passkeys);
    }

    private void requestIconOrFallbackImage(PropertyModel credentialModel, GURL url) {
        assert mLargeIconBridge != null;
        Credential credential = credentialModel.get(CREDENTIAL);
        assumeNonNull(credential);
        final String iconOrigin = getIconOrigin(credential.getOriginUrl(), url);

        final LargeIconCallback setIcon =
                (icon, fallbackColor, hasDefaultColor, type) -> {
                    credentialModel.set(
                            FAVICON_OR_FALLBACK,
                            new FaviconOrFallback(
                                    iconOrigin,
                                    icon,
                                    fallbackColor,
                                    hasDefaultColor,
                                    type,
                                    mDesiredIconSize));
                };
        final LargeIconCallback setIconOrRetry =
                (icon, fallbackColor, hasDefaultColor, type) -> {
                    if (icon == null && iconOrigin.equals(credential.getOriginUrl())) {
                        mLargeIconBridge.getLargeIconForUrl(url, mDesiredIconSize, setIcon);
                        return; // Unlikely but retry for exact path if there is no icon for the
                        // origin.
                    }
                    setIcon.onLargeIconAvailable(icon, fallbackColor, hasDefaultColor, type);
                };
        mLargeIconBridge.getLargeIconForStringUrl(iconOrigin, mDesiredIconSize, setIconOrRetry);
    }

    private void requestWebAuthnIconOrFallbackImage(PropertyModel credentialModel, GURL url) {
        assert mLargeIconBridge != null;
        // WebAuthn credentials have already been filtered to match the current site's URL.
        final String iconOrigin = url.getSpec();

        final LargeIconCallback setIcon =
                (icon, fallbackColor, hasDefaultColor, type) -> {
                    credentialModel.set(
                            WEBAUTHN_FAVICON_OR_FALLBACK,
                            new FaviconOrFallback(
                                    iconOrigin,
                                    icon,
                                    fallbackColor,
                                    hasDefaultColor,
                                    type,
                                    mDesiredIconSize));
                };
        final LargeIconCallback setIconOrRetry =
                (icon, fallbackColor, hasDefaultColor, type) -> {
                    if (icon == null) {
                        mLargeIconBridge.getLargeIconForUrl(url, mDesiredIconSize, setIcon);
                        return; // Unlikely but retry for exact path if there is no icon for the
                        // origin.
                    }
                    setIcon.onLargeIconAvailable(icon, fallbackColor, hasDefaultColor, type);
                };
        mLargeIconBridge.getLargeIconForStringUrl(iconOrigin, mDesiredIconSize, setIconOrRetry);
    }

    private String getIconOrigin(String credentialOrigin, GURL siteUrl) {
        final Origin o = Origin.create(credentialOrigin);
        // TODO(crbug.com/40661767): assert o != null as soon as credential Origin must be valid.
        return o != null && !o.uri().isOpaque() ? credentialOrigin : siteUrl.getSpec();
    }

    private void reportCredentialSelection(int index) {
        assert mCredentials != null;
        if (mCredentials.size() > 1) {
            // We only record this histogram in case multiple credentials were shown to the user.
            // Otherwise the single credential case where position should always be 0 will dominate
            // the recording.
            RecordHistogram.recordCount100Histogram(UMA_TOUCH_TO_FILL_CREDENTIAL_INDEX, index);
        }
    }

    private void onSelectedCredential(Credential credential) {
        if (!shouldInputBeProcessed()) return;
        assert mModel != null;
        assert mCredentials != null;
        assert mDelegate != null;
        mModel.set(VISIBLE, false);
        reportCredentialSelection(mCredentials.indexOf(credential));
        mDelegate.onCredentialSelected(credential);
    }

    private void onSelectedWebAuthnCredential(WebauthnCredential credential) {
        if (!shouldInputBeProcessed()) return;
        assert mModel != null;
        assert mCredentials != null;
        assert mDelegate != null;
        mModel.set(VISIBLE, false);
        reportCredentialSelection(mCredentials.indexOf(credential));
        mDelegate.onWebAuthnCredentialSelected(credential);
    }

    private void onSelectedMorePasskeys() {
        if (!shouldInputBeProcessed()) return;
        assert mModel != null;
        assert mDelegate != null;
        mModel.set(VISIBLE, false);
        // TODO(crbug.com/40070194): add metrics
        mDelegate.onShowMorePasskeysSelected();
    }

    public void onDismissed(@StateChangeReason int reason) {
        assert mModel != null;
        assert mDelegate != null;
        if (!mModel.get(VISIBLE)) return; // Dismiss only if not dismissed yet.
        mModel.set(VISIBLE, false);
        RecordHistogram.recordEnumeratedHistogram(
                UMA_TOUCH_TO_FILL_DISMISSAL_REASON,
                reason,
                BottomSheetController.StateChangeReason.MAX_VALUE + 1);
        mDelegate.onDismissed();
    }

    private void onManagePasswordSelected() {
        if (!shouldInputBeProcessed()) return;
        assert mModel != null;
        assert mCredentials != null;
        assert mDelegate != null;
        mModel.set(VISIBLE, false);
        boolean passkeysShown = (webAuthnCredentialCount(mCredentials) > 0);
        mDelegate.onManagePasswordsSelected(passkeysShown);
    }

    private void onHybridSignInSelected() {
        if (!shouldInputBeProcessed()) return;
        assert mModel != null;
        assert mDelegate != null;
        mModel.set(VISIBLE, false);
        mDelegate.onHybridSignInSelected();
    }

    /**
     * @param credentials The available credentials. Show the confirmation for a lone credential.
     * @return True if a confirmation button should be shown at the end of the bottom sheet.
     */
    private boolean shouldCreateConfirmationButton(
            List<CredentialBase> credentials, boolean shouldShowMorePasskeys) {
        if (shouldShowMorePasskeys) return false;
        return credentials.size() == 1;
    }

    private PropertyModel createModel(
            Credential credential,
            boolean triggerSubmission,
            FillableItemCollectionInfo itemCollectionInfo) {
        return new PropertyModel.Builder(CredentialProperties.ALL_KEYS)
                .with(CREDENTIAL, credential)
                .with(ON_CLICK_LISTENER, this::onSelectedCredential)
                .with(SHOW_SUBMIT_BUTTON, triggerSubmission)
                .with(ITEM_COLLECTION_INFO, itemCollectionInfo)
                .build();
    }

    private PropertyModel createWebAuthnModel(
            WebauthnCredential credential, FillableItemCollectionInfo itemCollectionInfo) {
        return new PropertyModel.Builder(WebAuthnCredentialProperties.ALL_KEYS)
                .with(WEBAUTHN_CREDENTIAL, credential)
                .with(ON_WEBAUTHN_CLICK_LISTENER, this::onSelectedWebAuthnCredential)
                .with(SHOW_WEBAUTHN_SUBMIT_BUTTON, false)
                .with(WEBAUTHN_ITEM_COLLECTION_INFO, itemCollectionInfo)
                .build();
    }

    // Returns a list of the credentials that have been received via the password sharing feature,
    // for which the user hasn't been notified yet.
    private static List<Credential> getSharedPasswordsThatRequireNotification(
            List<CredentialBase> credentials) {
        // TODO(http://crbug.com/40944605) : Add render test for a bottom sheet with shared
        // passwords
        // after the UI is complete.
        List<Credential> sharedCredentials = new ArrayList<>();
        for (CredentialBase credential : credentials) {
            if (credential instanceof Credential) {
                Credential passwordCredential = (Credential) credential;
                if (passwordCredential.isShared()
                        && !passwordCredential.isSharingNotificationDisplayed()) {
                    sharedCredentials.add(passwordCredential);
                }
            }
        }
        return sharedCredentials;
    }

    private boolean shouldInputBeProcessed() {
        if (!ChromeFeatureList.isEnabled(
                ChromeFeatureList.TOUCH_TO_FILL_PASSWORD_INPUT_PROTECTION)) {
            return true;
        }
        return TimeUtils.elapsedRealtimeMillis() - mShowTimeMs
                >= POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS;
    }

    class GenerateAvatarTask {
        private final Set<GURL> mUrls;
        private int mRemainingImagesCount;
        private final List<Bitmap> mAvatarImages = Collections.synchronizedList(new ArrayList<>());
        private @MonotonicNonNull Callback<@Nullable Drawable> mDoneCallback;

        GenerateAvatarTask(Set<GURL> avatarUrls) {
            mUrls = avatarUrls;
            mRemainingImagesCount = avatarUrls.size();
        }

        void fetchInBackground(Callback<@Nullable Drawable> doneCallback) {
            mDoneCallback = doneCallback;
            PostTask.postTask(TaskTraits.USER_VISIBLE, this::fetchAllUrls);
        }

        private void fetchAllUrls() {
            assert mImageFetcher != null;
            for (GURL url : mUrls) {
                mImageFetcher.fetchImage(
                        ImageFetcher.Params.create(
                                url,
                                ImageFetcher.PASSWORD_BOTTOM_SHEET_CLIENT_NAME,
                                TRAFFIC_ANNOTATION),
                        this::onImageFetched);
            }
        }

        private void onImageFetched(@Nullable Bitmap image) {
            if (image != null) {
                mAvatarImages.add(image);
            }
            if (--mRemainingImagesCount == 0) {
                PostTask.postTask(TaskTraits.UI_USER_VISIBLE, this::onAllImagesFetched);
            }
        }

        private void onAllImagesFetched() {
            ThreadUtils.assertOnUiThread();
            assert mContext != null;
            Callback<@Nullable Drawable> doneCallback = mDoneCallback;
            assumeNonNull(doneCallback);
            if (mAvatarImages.isEmpty()) {
                doneCallback.onResult(null);
                return;
            }
            doneCallback.onResult(
                    AvatarGenerator.makeRoundAvatar(
                            mContext.getResources(),
                            mAvatarImages,
                            mContext.getResources()
                                    .getDimensionPixelSize(R.dimen.touch_to_fill_avatar)));
        }
    }
}
