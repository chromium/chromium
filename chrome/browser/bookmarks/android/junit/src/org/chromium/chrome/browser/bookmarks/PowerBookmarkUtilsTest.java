// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.res.Resources;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.CommerceSubscription;
import org.chromium.components.commerce.core.IdentifierType;
import org.chromium.components.commerce.core.ManagementType;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.commerce.core.ShoppingService.ProductInfo;
import org.chromium.components.commerce.core.SubscriptionType;
import org.chromium.components.power_bookmarks.PowerBookmarkMeta;
import org.chromium.components.power_bookmarks.ProductPrice;
import org.chromium.components.power_bookmarks.ShoppingSpecifics;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.JUnitTestGURLs;

/** Tests for {@link PowerBookmarkUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PowerBookmarkUtilsTest {
    private static final long BOOKMARK_ID = 42L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJni;
    @Mock private PriceTrackingUtils.Natives mPriceTrackingUtilsJni;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJni;
    @Mock private ShoppingService mShoppingService;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private Profile mProfile;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Callback<Boolean> mCallback;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;

    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mPriceTrackingCallbackCaptor;

    private Resources mResources;

    @Before
    public void setUp() {
        mResources = ContextUtils.getApplicationContext().getResources();
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJni);
        PriceTrackingUtilsJni.setInstanceForTesting(mPriceTrackingUtilsJni);
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJni);
    }

    private void stubTabWithProductInfo(ProductInfo info) {
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(mProfile).when(mTab).getProfile();
        doReturn(JUnitTestGURLs.EXAMPLE_URL).when(mTab).getUrl();
        doReturn(mShoppingService).when(mShoppingServiceFactoryJni).getForProfile(mProfile);
        doReturn(info)
                .when(mShoppingService)
                .getAvailableProductInfoForUrl(JUnitTestGURLs.EXAMPLE_URL);
    }

    private static ProductInfo createProductInfo(Long productClusterId) {
        return new ProductInfo(
                "Title",
                JUnitTestGURLs.URL_1,
                productClusterId,
                /* offerId= */ 456L,
                "USD",
                100L,
                "US",
                /* previousAmountMicros= */ null);
    }

    private void setPriceTrackingEnabled(BookmarkId bookmarkId, boolean enabled) {
        PowerBookmarkUtils.setPriceTrackingEnabledWithSnackbars(
                bookmarkId,
                enabled,
                mSnackbarManager,
                mResources,
                mProfile,
                mCallback,
                mPriceDropNotificationManager);
    }

    private void assertSnackbar(Snackbar snackbar, int expectedTextResId, int expectedUmaId) {
        assertEquals(mResources.getString(expectedTextResId), snackbar.getTextForTesting());
        assertEquals(expectedUmaId, snackbar.getIdentifierForTesting());
        assertFalse(snackbar.getDefaultLines());
    }

    @Test
    public void testIsShoppingListItem_eligibleWithShoppingSpecifics() {
        doReturn(true).when(mCommerceFeatureUtilsJni).isShoppingListEligible(anyLong());
        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(ShoppingSpecifics.getDefaultInstance())
                        .build();
        assertTrue(PowerBookmarkUtils.isShoppingListItem(mShoppingService, meta));
    }

    @Test
    public void testIsShoppingListItem_falseBranches() {
        PowerBookmarkMeta shoppingMeta =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(ShoppingSpecifics.getDefaultInstance())
                        .build();

        doReturn(false).when(mCommerceFeatureUtilsJni).isShoppingListEligible(anyLong());
        assertFalse(PowerBookmarkUtils.isShoppingListItem(mShoppingService, shoppingMeta));

        doReturn(true).when(mCommerceFeatureUtilsJni).isShoppingListEligible(anyLong());
        assertFalse(PowerBookmarkUtils.isShoppingListItem(mShoppingService, null));
        assertFalse(
                PowerBookmarkUtils.isShoppingListItem(
                        mShoppingService, PowerBookmarkMeta.getDefaultInstance()));
    }

    @Test
    public void testIsPriceTrackingEligible_nullTabOrWebContents() {
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(null));

        doReturn(null).when(mTab).getWebContents();
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
    }

    @Test
    public void testIsPriceTrackingEligible_testingOverride() {
        doReturn(mWebContents).when(mTab).getWebContents();

        PowerBookmarkUtils.setPriceTrackingEligibleForTesting(true);
        assertTrue(PowerBookmarkUtils.isPriceTrackingEligible(mTab));

        PowerBookmarkUtils.setPriceTrackingEligibleForTesting(false);
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
        verify(mTab, never()).getProfile();

        PowerBookmarkUtils.setPriceTrackingEligibleForTesting(null);
        doReturn(mProfile).when(mTab).getProfile();
        doReturn(null).when(mShoppingServiceFactoryJni).getForProfile(mProfile);
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
        verify(mTab).getProfile();
    }

    @Test
    public void testIsPriceTrackingEligible_nullShoppingService() {
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(mProfile).when(mTab).getProfile();
        doReturn(null).when(mShoppingServiceFactoryJni).getForProfile(mProfile);
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
    }

    @Test
    public void testIsPriceTrackingEligible_nullProductInfo() {
        stubTabWithProductInfo(null);
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
    }

    @Test
    public void testIsPriceTrackingEligible_nullProductClusterId() {
        stubTabWithProductInfo(createProductInfo(/* productClusterId= */ null));
        assertFalse(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
    }

    @Test
    public void testIsPriceTrackingEligible_validProductClusterId() {
        stubTabWithProductInfo(createProductInfo(/* productClusterId= */ 123L));
        assertTrue(PowerBookmarkUtils.isPriceTrackingEligible(mTab));
    }

    @Test
    public void testCreateCommerceSubscriptionForPowerBookmarkMeta() {
        ShoppingSpecifics specifics =
                ShoppingSpecifics.newBuilder()
                        .setProductClusterId(123)
                        .setOfferId(456)
                        .setCountryCode("us")
                        .setLocale("en-US")
                        .setCurrentPrice(ProductPrice.newBuilder().setAmountMicros(100).build())
                        .build();
        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder().setShoppingSpecifics(specifics).build();
        CommerceSubscription subscription =
                PowerBookmarkUtils.createCommerceSubscriptionForPowerBookmarkMeta(meta);

        Assert.assertEquals(IdentifierType.PRODUCT_CLUSTER_ID, subscription.idType);
        Assert.assertEquals(ManagementType.USER_MANAGED, subscription.managementType);
        Assert.assertEquals("123", subscription.id);
        Assert.assertEquals("456", subscription.userSeenOffer.offerId);
        Assert.assertEquals(100L, subscription.userSeenOffer.userSeenPrice);
        Assert.assertEquals("us", subscription.userSeenOffer.countryCode);
        Assert.assertEquals("en-US", subscription.userSeenOffer.locale);
    }

    @Test
    public void testCreateCommerceSubscriptionForShoppingSpecifics() {
        ShoppingSpecifics specifics =
                ShoppingSpecifics.newBuilder()
                        .setProductClusterId(123)
                        .setOfferId(456)
                        .setCountryCode("us")
                        .setLocale("en-US")
                        .setCurrentPrice(ProductPrice.newBuilder().setAmountMicros(100).build())
                        .build();
        CommerceSubscription subscription =
                PowerBookmarkUtils.createCommerceSubscriptionForShoppingSpecifics(specifics);

        Assert.assertEquals(IdentifierType.PRODUCT_CLUSTER_ID, subscription.idType);
        Assert.assertEquals(ManagementType.USER_MANAGED, subscription.managementType);
        Assert.assertEquals("123", subscription.id);
        Assert.assertEquals("456", subscription.userSeenOffer.offerId);
        Assert.assertEquals(100L, subscription.userSeenOffer.userSeenPrice);
        Assert.assertEquals("us", subscription.userSeenOffer.countryCode);
        Assert.assertEquals("en-US", subscription.userSeenOffer.locale);
    }

    @Test
    public void testCreateCommerceSubscriptionForShoppingSpecifics_unsigned64BitIds() {
        ShoppingSpecifics specifics =
                ShoppingSpecifics.newBuilder()
                        .setProductClusterId(-1L)
                        .setOfferId(Long.MIN_VALUE)
                        .setCountryCode("us")
                        .setLocale("en-US")
                        .setCurrentPrice(ProductPrice.newBuilder().setAmountMicros(250).build())
                        .build();
        CommerceSubscription subscription =
                PowerBookmarkUtils.createCommerceSubscriptionForShoppingSpecifics(specifics);

        assertEquals(SubscriptionType.PRICE_TRACK, subscription.type);
        assertEquals(IdentifierType.PRODUCT_CLUSTER_ID, subscription.idType);
        assertEquals(ManagementType.USER_MANAGED, subscription.managementType);
        assertEquals("18446744073709551615", subscription.id);
        assertEquals("9223372036854775808", subscription.userSeenOffer.offerId);
    }

    @Test
    public void testSetPriceTrackingEnabledWithSnackbars_nullBookmarkId() {
        setPriceTrackingEnabled(/* bookmarkId= */ null, /* enabled= */ true);

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();
        assertSnackbar(
                snackbar,
                R.string.price_tracking_error_snackbar,
                Snackbar.UMA_PRICE_TRACKING_FAILURE);
        assertNull(snackbar.getController());
        assertNull(snackbar.getActionText());

        verify(mCallback).onResult(false);
        verify(mPriceDropNotificationManager, never()).createNotificationChannel();
        verify(mPriceTrackingUtilsJni, never())
                .setPriceTrackingStateForBookmark(
                        any(), anyLong(), anyBoolean(), any(), anyBoolean());
    }

    @Test
    public void testSetPriceTrackingEnabledWithSnackbars_enableAndDisableSuccess() {
        BookmarkId bookmarkId = new BookmarkId(BOOKMARK_ID, BookmarkType.NORMAL);

        setPriceTrackingEnabled(bookmarkId, /* enabled= */ true);
        verify(mPriceDropNotificationManager).createNotificationChannel();
        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(BOOKMARK_ID),
                        eq(true),
                        mPriceTrackingCallbackCaptor.capture(),
                        eq(false));
        mPriceTrackingCallbackCaptor.getValue().onResult(true);
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertSnackbar(
                mSnackbarCaptor.getValue(),
                R.string.price_tracking_enabled_snackbar,
                Snackbar.UMA_PRICE_TRACKING_SUCCESS);
        assertNull(mSnackbarCaptor.getValue().getController());
        verify(mCallback).onResult(true);

        setPriceTrackingEnabled(bookmarkId, /* enabled= */ false);
        verify(mPriceDropNotificationManager, times(2)).createNotificationChannel();
        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(BOOKMARK_ID),
                        eq(false),
                        mPriceTrackingCallbackCaptor.capture(),
                        eq(false));
        mPriceTrackingCallbackCaptor.getValue().onResult(true);
        verify(mSnackbarManager, times(2)).showSnackbar(mSnackbarCaptor.capture());
        assertSnackbar(
                mSnackbarCaptor.getValue(),
                R.string.price_tracking_disabled_snackbar,
                Snackbar.UMA_PRICE_TRACKING_SUCCESS);
        assertNull(mSnackbarCaptor.getValue().getController());
        verify(mCallback, times(2)).onResult(true);
    }

    @Test
    public void testSetPriceTrackingEnabledWithSnackbars_failureAndRetry() {
        BookmarkId bookmarkId = new BookmarkId(BOOKMARK_ID, BookmarkType.NORMAL);
        setPriceTrackingEnabled(bookmarkId, /* enabled= */ true);

        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(BOOKMARK_ID),
                        eq(true),
                        mPriceTrackingCallbackCaptor.capture(),
                        eq(false));

        mPriceTrackingCallbackCaptor.getValue().onResult(false);
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar errorSnackbar = mSnackbarCaptor.getValue();
        assertSnackbar(
                errorSnackbar,
                R.string.price_tracking_error_snackbar,
                Snackbar.UMA_PRICE_TRACKING_FAILURE);
        assertEquals(
                mResources.getString(R.string.price_tracking_error_snackbar_action),
                errorSnackbar.getActionText());
        assertNotNull(errorSnackbar.getController());
        verify(mCallback).onResult(false);

        // Trigger retry via snackbar action controller and verify retry succeeds.
        errorSnackbar.getController().onAction(null);
        verify(mPriceDropNotificationManager, times(2)).createNotificationChannel();
        verify(mPriceTrackingUtilsJni, times(2))
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(BOOKMARK_ID),
                        eq(true),
                        mPriceTrackingCallbackCaptor.capture(),
                        eq(false));

        mPriceTrackingCallbackCaptor.getValue().onResult(true);
        verify(mSnackbarManager, times(2)).showSnackbar(mSnackbarCaptor.capture());
        assertSnackbar(
                mSnackbarCaptor.getValue(),
                R.string.price_tracking_enabled_snackbar,
                Snackbar.UMA_PRICE_TRACKING_SUCCESS);
        verify(mCallback).onResult(true);
    }
}
