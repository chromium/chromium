// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.Matchers.hasItem;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.not;
import static org.hamcrest.Matchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerMediator.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.FAVICON_OR_FALLBACK;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ON_CLICK_LISTENER;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.SHOW_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.DISMISS_HANDLER;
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

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.text.Spanned;
import android.text.style.StyleSpan;

import androidx.annotation.Px;
import androidx.core.graphics.drawable.RoundedBitmapDrawable;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.password_manager.GetLoginMatchType;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FaviconOrFallback;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.ItemType;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.MorePasskeysProperties;
import org.chromium.chrome.browser.touch_to_fill.common.BottomSheetFocusHelper;
import org.chromium.chrome.browser.touch_to_fill.data.Credential;
import org.chromium.chrome.browser.touch_to_fill.data.CredentialBase;
import org.chromium.chrome.browser.touch_to_fill.data.WebauthnCredential;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.util.AvatarGenerator;
import org.chromium.components.favicon.IconType;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.image_fetcher.ImageDataFetchResult;
import org.chromium.components.image_fetcher.ImageFetchResult;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.ui.modelutil.ListModel;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.Collections;
import java.util.stream.Collectors;
import java.util.stream.StreamSupport;

/**
 * Controller tests verify that the Touch To Fill controller modifies the model if the API is used
 * properly.
 */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TOUCH_TO_FILL_PASSWORD_INPUT_PROTECTION)
public class TouchToFillControllerTest {
    private static final GURL TEST_URL = JUnitTestGURLs.EXAMPLE_URL;
    private static final String TEST_DISPLAY_ORIGIN = "login.example.org";
    private static final String TEST_SUBDOMAIN_URL = "https://subdomain.example.xyz";
    private static final Credential ANA =
            new Credential.Builder()
                    .setUsername("Ana")
                    .setPassword("S3cr3t")
                    .setFormattedUsername("Ana")
                    .setOriginUrl("https://m.a.xyz/")
                    .setDisplayName("m.a.xyz")
                    .setMatchType(GetLoginMatchType.PSL)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential BOB =
            new Credential.Builder()
                    .setUsername("Bob")
                    .setPassword("*****")
                    .setFormattedUsername("Bob")
                    .setOriginUrl(TEST_SUBDOMAIN_URL)
                    .setDisplayName("subdomain.example.xyz")
                    .setMatchType(GetLoginMatchType.PSL)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential CARL =
            new Credential.Builder()
                    .setUsername("Carl")
                    .setPassword("G3h3!m")
                    .setFormattedUsername("Carl")
                    .setOriginUrl(TEST_URL.getSpec())
                    .setDisplayName("example.xyz")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential CARL_BACKUP =
            new Credential.Builder()
                    .setUsername("Carl")
                    .setPassword("G3h3!m")
                    .setFormattedUsername("Carl")
                    .setOriginUrl(TEST_URL.getSpec())
                    .setDisplayName("example.xyz")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .setIsBackupCredential(true)
                    .build();
    private static final WebauthnCredential DINO =
            new WebauthnCredential("dinos.com", new byte[] {1}, new byte[] {2}, "dino@example.com");
    private static final @Px int DESIRED_FAVICON_SIZE = 64;
    private final Bitmap mBitmapFromImageFetcher =
            Bitmap.createBitmap(/* width= */ 1, /* height= */ 1, Bitmap.Config.ARGB_8888);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();
    @Mock private TouchToFillComponent.Delegate mMockDelegate;
    @Mock private LargeIconBridge mMockIconBridge;
    @Mock private BottomSheetFocusHelper mMockFocusHelper;

    // Can't be local, as it has to be initialized by initMocks.
    @Captor private ArgumentCaptor<LargeIconBridge.LargeIconCallback> mCallbackArgumentCaptor;

    private final TestImageFetcher mImageFetcher = spy(new TestImageFetcher());
    private final Context mContext = ContextUtils.getApplicationContext();
    private final TouchToFillPasswordManagerMediator mMediator =
            new TouchToFillPasswordManagerMediator();
    private final PropertyModel mModel =
            TouchToFillPasswordManagerProperties.createDefaultModel(mMediator::onDismissed);

    @Before
    public void setUp() {
        mMediator.initialize(
                mContext,
                mMockDelegate,
                mModel,
                mImageFetcher,
                mMockIconBridge,
                DESIRED_FAVICON_SIZE,
                mMockFocusHelper);
    }

    @Test
    public void testCreatesValidDefaultModel() {
        assertNotNull(mModel.get(SHEET_ITEMS));
        assertNotNull(mModel.get(DISMISS_HANDLER));
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testShowCredentialsWithMultipleEntries() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ true,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + 2 credentials + footer.
        assertThat(
                itemList.get(itemList.size() - 1).model.get(MANAGE_BUTTON_TEXT),
                is(mContext.getString(R.string.manage_passwords)));

        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(mContext.getString(R.string.touch_to_fill_sheet_uniform_title)));
        assertThat(
                itemList.get(0).model.get(SUBTITLE),
                is(
                        mContext.getString(
                                R.string.touch_to_fill_sheet_subtitle_submission,
                                TEST_DISPLAY_ORIGIN)));
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(ANA));
        assertNotNull(itemList.get(1).model.get(ON_CLICK_LISTENER));

        assertThat(itemList.get(2).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(2).model.get(CREDENTIAL), is(CARL));
        assertNotNull(itemList.get(2).model.get(ON_CLICK_LISTENER));
        assertThat(itemList.get(0).model.get(IMAGE_DRAWABLE_ID), is(R.drawable.ic_vpn_key_blue));
    }

    @Test
    public void testShowCredentialsWithSingleEntry() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + 1 credential + Button + Footer.
        assertThat(
                itemList.get(itemList.size() - 1).model.get(MANAGE_BUTTON_TEXT),
                is(mContext.getString(R.string.manage_passwords)));

        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(mContext.getString(R.string.touch_to_fill_sheet_uniform_title)));
        assertThat(itemList.get(0).model.get(SUBTITLE), is(TEST_DISPLAY_ORIGIN));
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(ANA));
        assertNotNull(itemList.get(1).model.get(ON_CLICK_LISTENER));

        assertThat(itemList.get(2).type, is(ItemType.FILL_BUTTON));
        assertThat(itemList.get(2).model.get(SHOW_SUBMIT_BUTTON), is(false));
    }

    @Test
    public void testShowCredentialsWithSingleWebAuthnEntry() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(DINO),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + 1 credential + Button + Footer.
        assertThat(
                itemList.get(itemList.size() - 1).model.get(MANAGE_BUTTON_TEXT),
                is(mContext.getString(R.string.manage_passkeys)));

        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(mContext.getString(R.string.touch_to_fill_sheet_title_passkey)));

        assertThat(itemList.get(1).type, is(ItemType.WEBAUTHN_CREDENTIAL));
        assertThat(itemList.get(1).model.get(WEBAUTHN_CREDENTIAL), is(DINO));
        assertNotNull(itemList.get(1).model.get(ON_WEBAUTHN_CLICK_LISTENER));

        assertThat(itemList.get(2).type, is(ItemType.FILL_BUTTON));
        assertThat(itemList.get(2).model.get(SHOW_WEBAUTHN_SUBMIT_BUTTON), is(false));
    }

    @Test
    public void testShowCredentialsWithWebAuthnAndPasswordEntries() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(DINO, ANA),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        // Header + 1 webauthn credential + 1 password credential + Footer.
        assertThat(itemList.size(), is(4));
        assertThat(
                itemList.get(itemList.size() - 1).model.get(MANAGE_BUTTON_TEXT),
                is(mContext.getString(R.string.manage_passwords_and_passkeys)));

        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(mContext.getString(R.string.touch_to_fill_sheet_title_password_or_passkey)));

        assertThat(itemList.get(1).type, is(ItemType.WEBAUTHN_CREDENTIAL));
        assertThat(itemList.get(1).model.get(WEBAUTHN_CREDENTIAL), is(DINO));
        assertNotNull(itemList.get(1).model.get(ON_WEBAUTHN_CLICK_LISTENER));

        assertThat(itemList.get(2).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(2).model.get(CREDENTIAL), is(ANA));
        assertNotNull(itemList.get(2).model.get(ON_CLICK_LISTENER));
    }

    @Test
    public void testShowCredentialsToSubmit() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ true,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + 1 credential + Button + Footer.
        assertThat(
                itemList.get(itemList.size() - 1).model.get(MANAGE_BUTTON_TEXT),
                is(mContext.getString(R.string.manage_passwords)));

        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(mContext.getString(R.string.touch_to_fill_sheet_uniform_title)));
        assertThat(
                itemList.get(0).model.get(SUBTITLE),
                is(
                        mContext.getString(
                                R.string.touch_to_fill_sheet_subtitle_submission,
                                TEST_DISPLAY_ORIGIN)));

        assertThat(itemList.get(2).type, is(ItemType.FILL_BUTTON));
        assertThat(itemList.get(2).model.get(SHOW_SUBMIT_BUTTON), is(true));
    }

    @Test
    public void testShowCredentialsSetsCredentialListAndRequestsFavicons() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(5)); // Header + 3 Credentials + Footer.
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(ANA));
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(nullValue()));
        assertThat(itemList.get(2).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(2).model.get(CREDENTIAL), is(CARL));
        assertThat(itemList.get(2).model.get(FAVICON_OR_FALLBACK), is(nullValue()));
        assertThat(itemList.get(3).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(3).model.get(CREDENTIAL), is(BOB));
        assertThat(itemList.get(3).model.get(FAVICON_OR_FALLBACK), is(nullValue()));

        verify(mMockIconBridge)
                .getLargeIconForStringUrl(eq(CARL.getOriginUrl()), eq(DESIRED_FAVICON_SIZE), any());
        verify(mMockIconBridge)
                .getLargeIconForStringUrl(eq(ANA.getOriginUrl()), eq(DESIRED_FAVICON_SIZE), any());
        verify(mMockIconBridge)
                .getLargeIconForStringUrl(eq(BOB.getOriginUrl()), eq(DESIRED_FAVICON_SIZE), any());
    }

    @Test
    public void testShowSheetForOneSharedCredential() {
        Credential sharedCredentials =
                new Credential.Builder()
                        .setUsername("Ana")
                        .setPassword("S3cr3t")
                        .setFormattedUsername("Ana")
                        .setOriginUrl("https://m.a.xyz/")
                        .setDisplayName("m.a.xyz")
                        .setMatchType(GetLoginMatchType.PSL)
                        .setLastUsedMsSinceEpoch(0)
                        .setIsShared(true)
                        .setSenderName("Sender Name")
                        .setSenderProfileImageUrl(new GURL("https://sender-profile-image.xyz/"))
                        .build();
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(sharedCredentials),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ true,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        // Header + 1 credential + Button + Footer.
        assertThat(itemList.size(), is(4));
        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(
                        mContext.getResources()
                                .getQuantityString(
                                        R.plurals.touch_to_fill_sheet_shared_passwords_title, 1)));
        Spanned subtitle = (Spanned) itemList.get(0).model.get(SUBTITLE);
        assertThat(
                subtitle.toString(),
                is(
                        mContext.getString(
                                R.string.touch_to_fill_sheet_shared_passwords_one_password_subtitle,
                                "Sender Name",
                                TEST_DISPLAY_ORIGIN)));
        // Only the sender name is bold.
        StyleSpan[] bold = subtitle.getSpans(0, subtitle.length(), StyleSpan.class);
        assertThat(bold.length, is(1));
        assertThat(bold[0].getStyle(), is(Typeface.BOLD));
        assertThat(
                subtitle.subSequence(subtitle.getSpanStart(bold[0]), subtitle.getSpanEnd(bold[0]))
                        .toString(),
                is("Sender Name"));
        RobolectricUtil.runAllBackgroundAndUi();
        mImageFetcher.answerWithBitmap();
        RobolectricUtil.runAllBackgroundAndUi();

        // This value is chosen randomly for the test
        final int avatarImgeSizePx = 80;
        Bitmap expectedBitmap =
                AvatarGenerator.makeRoundAvatar(
                                mContext.getResources(), mBitmapFromImageFetcher, avatarImgeSizePx)
                        .getBitmap();

        assertTrue(
                expectedBitmap.sameAs(
                        ((RoundedBitmapDrawable) itemList.get(0).model.get(AVATAR)).getBitmap()));
    }

    @Test
    public void testShowSheetForMultipleSharedCredentials() {
        Credential sharedCredential1 =
                new Credential.Builder()
                        .setUsername("Ana")
                        .setPassword("S3cr3t")
                        .setFormattedUsername("Ana")
                        .setOriginUrl("https://m.a.xyz/")
                        .setDisplayName("m.a.xyz")
                        .setMatchType(GetLoginMatchType.PSL)
                        .setLastUsedMsSinceEpoch(0)
                        .setIsShared(true)
                        .setSenderName("Sender Name")
                        .setSenderProfileImageUrl(new GURL("https://sender-profile-image.xyz/"))
                        .build();
        Credential sharedCredential2 =
                new Credential.Builder()
                        .setUsername("Bob")
                        .setPassword("S3cr3t")
                        .setFormattedUsername("Ana")
                        .setOriginUrl("https://m.a.xyz/")
                        .setDisplayName("m.a.xyz")
                        .setMatchType(GetLoginMatchType.PSL)
                        .setLastUsedMsSinceEpoch(0)
                        .setIsShared(true)
                        .setSenderName("Sender Name")
                        .setSenderProfileImageUrl(new GURL("https://sender-profile-image.xyz/"))
                        .build();
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(sharedCredential1, sharedCredential2),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ true,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        // Header + 2 credentials + Footer.
        assertThat(itemList.size(), is(4));
        assertThat(itemList.get(0).type, is(ItemType.HEADER));
        assertThat(
                itemList.get(0).model.get(TITLE),
                is(
                        mContext.getResources()
                                .getQuantityString(
                                        R.plurals.touch_to_fill_sheet_shared_passwords_title, 2)));
        assertThat(
                itemList.get(0).model.get(SUBTITLE),
                is(
                        mContext.getString(
                                R.string
                                        .touch_to_fill_sheet_shared_passwords_multiple_passwords_subtitle,
                                TEST_DISPLAY_ORIGIN)));
    }

    @Test
    public void testFetchFaviconUpdatesModel() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Collections.singletonList(CARL),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + Credential + Continue Button + Footer.
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(CARL));
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(nullValue()));

        // ANA and CARL both have TEST_URL as their origin URL
        verify(mMockIconBridge)
                .getLargeIconForStringUrl(
                        eq(TEST_URL.getSpec()),
                        eq(DESIRED_FAVICON_SIZE),
                        mCallbackArgumentCaptor.capture());
        LargeIconBridge.LargeIconCallback callback = mCallbackArgumentCaptor.getValue();
        Bitmap bitmap =
                Bitmap.createBitmap(
                        DESIRED_FAVICON_SIZE, DESIRED_FAVICON_SIZE, Bitmap.Config.ARGB_8888);
        callback.onLargeIconAvailable(bitmap, 333, true, IconType.FAVICON);
        FaviconOrFallback iconData = itemList.get(1).model.get(FAVICON_OR_FALLBACK);
        assertThat(iconData.mIcon, is(bitmap));
        assertThat(iconData.mUrl, is(TEST_URL.getSpec()));
        assertThat(iconData.mIconSize, is(DESIRED_FAVICON_SIZE));
        assertThat(iconData.mFallbackColor, is(333));
        assertThat(iconData.mIsFallbackColorDefault, is(true));
        assertThat(iconData.mIconType, is(IconType.FAVICON));
    }

    @Test
    public void testNoFaviconForBackupCredential() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(CARL, CARL_BACKUP),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + 2 credentials + Footer.
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(CARL));
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(nullValue()));

        assertThat(itemList.get(2).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(2).model.get(CREDENTIAL), is(CARL_BACKUP));
        assertThat(itemList.get(2).model.get(FAVICON_OR_FALLBACK), is(nullValue()));

        // CARL and CARL_BACKUP both have TEST_URL as their origin URL
        verify(mMockIconBridge)
                .getLargeIconForStringUrl(
                        eq(TEST_URL.getSpec()),
                        eq(DESIRED_FAVICON_SIZE),
                        mCallbackArgumentCaptor.capture());
        LargeIconBridge.LargeIconCallback callback = mCallbackArgumentCaptor.getValue();
        Bitmap bitmap =
                Bitmap.createBitmap(
                        DESIRED_FAVICON_SIZE, DESIRED_FAVICON_SIZE, Bitmap.Config.ARGB_8888);
        callback.onLargeIconAvailable(bitmap, 333, true, IconType.FAVICON);

        // The main credential should still get a favicon
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(notNullValue()));

        // The backup credentials shouldn't get one, since it displays the history icon instead.
        assertThat(itemList.get(2).model.get(FAVICON_OR_FALLBACK), is(nullValue()));
    }

    @Test
    public void testShowCredentialsFormatPslOrigins() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        assertThat(mModel.get(SHEET_ITEMS).size(), is(4)); // Header + 2 Credentials + Footer.
        assertThat(mModel.get(SHEET_ITEMS).get(1).type, is(ItemType.CREDENTIAL));
        assertThat(mModel.get(SHEET_ITEMS).get(2).type, is(ItemType.CREDENTIAL));
    }

    @Test
    public void testClearsCredentialListWhenShowingAgain() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Collections.singletonList(ANA),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + Credential + Continue Button + Footer.
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(ANA));
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(nullValue()));

        // Showing the sheet a second time should replace all changed credentials.
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Collections.singletonList(BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.size(), is(4)); // Header + Credential + Continue Button + Footer.
        assertThat(itemList.get(1).type, is(ItemType.CREDENTIAL));
        assertThat(itemList.get(1).model.get(CREDENTIAL), is(BOB));
        assertThat(itemList.get(1).model.get(FAVICON_OR_FALLBACK), is(nullValue()));
    }

    @Test
    public void testShowCredentialsSetsVisibile() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        assertThat(mModel.get(VISIBLE), is(true));
    }

    @Test
    public void testCallsCallbackAndHidesOnSelectingItemDoesNotRecordIndexForSingleCredential() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        assertThat(mModel.get(VISIBLE), is(true));
        assertNotNull(mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER).onResult(ANA);
        verify(mMockDelegate).onCredentialSelected(ANA);
        assertThat(mModel.get(VISIBLE), is(false));
        assertThat(
                RecordHistogram.getHistogramTotalCountForTesting(
                        TouchToFillPasswordManagerMediator.UMA_TOUCH_TO_FILL_CREDENTIAL_INDEX),
                is(0));
    }

    @Test
    public void testCallsCallbackAndHidesOnSelectingItem() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        assertThat(mModel.get(VISIBLE), is(true));
        assertNotNull(mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER).onResult(CARL);
        verify(mMockDelegate).onCredentialSelected(CARL);
        assertThat(mModel.get(VISIBLE), is(false));
        assertThat(
                RecordHistogram.getHistogramValueCountForTesting(
                        TouchToFillPasswordManagerMediator.UMA_TOUCH_TO_FILL_CREDENTIAL_INDEX, 1),
                is(1));
    }

    @Test
    public void testIgnoresCredentialSelectionUntilInputThresholdPasses() {
        showSheetWithCredentials(
                /* showMorePasskeys= */ false, /* showHybridPasskeyOption= */ false, ANA);
        Callback<Credential> onClick = mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER);
        assertThat(mModel.get(VISIBLE), is(true));

        onClick.onResult(ANA);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS - 1);
        onClick.onResult(ANA);
        verify(mMockDelegate, never()).onCredentialSelected(any());
        // An accepted tap would have hidden the sheet.
        assertThat(mModel.get(VISIBLE), is(true));

        // The threshold is now reached exactly, so taps are processed.
        mFakeTimeTestRule.advanceMillis(1);
        onClick.onResult(ANA);
        verify(mMockDelegate).onCredentialSelected(ANA);
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testIgnoresWebAuthnCredentialSelectionUntilInputThresholdPasses() {
        showSheetWithCredentials(
                /* showMorePasskeys= */ false, /* showHybridPasskeyOption= */ false, DINO);
        Callback<WebauthnCredential> onClick =
                mModel.get(SHEET_ITEMS).get(1).model.get(ON_WEBAUTHN_CLICK_LISTENER);
        assertThat(mModel.get(VISIBLE), is(true));

        onClick.onResult(DINO);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS - 1);
        onClick.onResult(DINO);
        verify(mMockDelegate, never()).onWebAuthnCredentialSelected(any());
        // An accepted tap would have hidden the sheet.
        assertThat(mModel.get(VISIBLE), is(true));

        // The threshold is now reached exactly, so taps are processed.
        mFakeTimeTestRule.advanceMillis(1);
        onClick.onResult(DINO);
        verify(mMockDelegate).onWebAuthnCredentialSelected(DINO);
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testIgnoresFooterAndMorePasskeysUntilInputThresholdPasses() {
        showSheetWithCredentials(
                /* showMorePasskeys= */ true, /* showHybridPasskeyOption= */ true, ANA);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        PropertyModel footer = itemList.get(itemList.size() - 1).model;
        assertThat(mModel.get(VISIBLE), is(true));

        itemList.get(2).model.get(MorePasskeysProperties.ON_CLICK).run();
        footer.get(ON_CLICK_MANAGE).run();
        footer.get(ON_CLICK_HYBRID).run();
        verifyNoInteractions(mMockDelegate);
        // An accepted tap would have hidden the sheet.
        assertThat(mModel.get(VISIBLE), is(true));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        footer.get(ON_CLICK_MANAGE).run();
        verify(mMockDelegate).onManagePasswordsSelected(/* passkeysShown= */ false);
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TOUCH_TO_FILL_PASSWORD_INPUT_PROTECTION)
    public void testProcessesImmediateSelectionWhenInputProtectionDisabled() {
        showSheetWithCredentials(
                /* showMorePasskeys= */ false, /* showHybridPasskeyOption= */ false, ANA);

        mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER).onResult(ANA);
        verify(mMockDelegate).onCredentialSelected(ANA);
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testShowingAgainRestartsInputProtection() {
        showSheetWithCredentials(
                /* showMorePasskeys= */ false, /* showHybridPasskeyOption= */ false, ANA);
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        showSheetWithCredentials(
                /* showMorePasskeys= */ false, /* showHybridPasskeyOption= */ false, ANA);

        mModel.get(SHEET_ITEMS).get(1).model.get(ON_CLICK_LISTENER).onResult(ANA);
        verify(mMockDelegate, never()).onCredentialSelected(any());
        assertThat(mModel.get(VISIBLE), is(true));
    }

    @Test
    public void testCallsDelegateAndHidesOnDismiss() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        mMediator.onDismissed(BottomSheetController.StateChangeReason.BACK_PRESS);
        verify(mMockDelegate).onDismissed();
        assertThat(mModel.get(VISIBLE), is(false));
        assertThat(
                RecordHistogram.getHistogramValueCountForTesting(
                        TouchToFillPasswordManagerMediator.UMA_TOUCH_TO_FILL_DISMISSAL_REASON,
                        BottomSheetController.StateChangeReason.BACK_PRESS),
                is(1));
    }

    @Test
    public void testHidesWhenSelectingManagePasswords() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(
                itemList.get(itemList.size() - 1).model.get(ON_CLICK_MANAGE), is(notNullValue()));
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        itemList.get(itemList.size() - 1).model.get(ON_CLICK_MANAGE).run();
        verify(mMockDelegate).onManagePasswordsSelected(/* passkeysShown= */ false);
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testManagePasswordsWithPasskeysShown() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(DINO),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(
                itemList.get(itemList.size() - 1).model.get(ON_CLICK_MANAGE), is(notNullValue()));
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        itemList.get(itemList.size() - 1).model.get(ON_CLICK_MANAGE).run();
        verify(mMockDelegate).onManagePasswordsSelected(/* passkeysShown= */ true);
    }

    @Test
    public void testAddsTheBottomSheetHelperToObserveTheSheet() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, DINO),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ false);

        verify(mMockFocusHelper).registerForOneTimeUse();
    }

    @Test
    public void testHybridPasskeysShown() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ true);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.get(itemList.size() - 1).model.get(SHOW_HYBRID), is(true));
    }

    @Test
    public void testHidesWhenSelectingHybridSignin() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, CARL, BOB),
                /* showMorePasskeys= */ false,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ true);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(
                itemList.get(itemList.size() - 1).model.get(ON_CLICK_HYBRID), is(notNullValue()));
        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        itemList.get(itemList.size() - 1).model.get(ON_CLICK_HYBRID).run();
        verify(mMockDelegate).onHybridSignInSelected();
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testSelectPasskeyShownAndRan() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA),
                /* showMorePasskeys= */ true,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ true);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.get(2).type, is(ItemType.MORE_PASSKEYS));
        PropertyModel model = itemList.get(2).model;
        assertThat(
                model.get(MorePasskeysProperties.TITLE),
                is(mContext.getString(R.string.touch_to_fill_select_passkey)));
        Runnable onMorePasskeysItemRunnable = model.get(MorePasskeysProperties.ON_CLICK);
        assertThat(onMorePasskeysItemRunnable, is(notNullValue()));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        onMorePasskeysItemRunnable.run();
        verify(mMockDelegate).onShowMorePasskeysSelected();
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testMorePasskeysShownAndRan() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA, DINO),
                /* showMorePasskeys= */ true,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ true);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(itemList.get(3).type, is(ItemType.MORE_PASSKEYS));
        PropertyModel model = itemList.get(3).model;
        assertThat(
                model.get(MorePasskeysProperties.TITLE),
                is(mContext.getString(R.string.touch_to_fill_more_passkeys)));

        Runnable onMorePasskeysItemRunnable = model.get(MorePasskeysProperties.ON_CLICK);
        assertThat(onMorePasskeysItemRunnable, is(notNullValue()));

        mFakeTimeTestRule.advanceMillis(POTENTIALLY_UNINTENDED_INPUT_THRESHOLD_MS);
        onMorePasskeysItemRunnable.run();
        verify(mMockDelegate).onShowMorePasskeysSelected();
        assertThat(mModel.get(VISIBLE), is(false));
    }

    @Test
    public void testHidesConfirmationWhenMorePasskeysShown() {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(ANA),
                /* showMorePasskeys= */ true,
                /* triggerSubmission= */ false,
                /* showHybridPasskeyOption= */ true);
        ListModel<MVCListAdapter.ListItem> itemList = mModel.get(SHEET_ITEMS);
        assertThat(
                StreamSupport.stream(itemList.spliterator(), false)
                        .map((item) -> item.type)
                        .collect(Collectors.toList()),
                not(hasItem(ItemType.FILL_BUTTON)));
    }

    private void showSheetWithCredentials(
            boolean showMorePasskeys,
            boolean showHybridPasskeyOption,
            CredentialBase... credentials) {
        mMediator.showCredentials(
                TEST_URL,
                TEST_DISPLAY_ORIGIN,
                true,
                Arrays.asList(credentials),
                showMorePasskeys,
                /* triggerSubmission= */ false,
                showHybridPasskeyOption);
    }

    class TestImageFetcher extends ImageFetcher.ImageFetcherForTesting {
        private Callback<Bitmap> mCallback;

        private void answerWithBitmap() {
            mCallback.onResult(mBitmapFromImageFetcher);
            mCallback = null;
        }

        @Override
        public void fetchImage(final ImageFetcher.Params params, Callback<Bitmap> callback) {
            mCallback = callback;
        }

        @Override
        public void fetchImageWithRequestMetadata(
                final ImageFetcher.Params params, Callback<ImageFetchResult> callback) {}

        @Override
        public void fetchGif(
                final ImageFetcher.Params params, Callback<ImageDataFetchResult> callback) {}

        @Override
        public void clear() {}

        @Override
        public @ImageFetcherConfig int getConfig() {
            return ImageFetcherConfig.IN_MEMORY_ONLY;
        }

        @Override
        public void destroy() {}
    }
}
