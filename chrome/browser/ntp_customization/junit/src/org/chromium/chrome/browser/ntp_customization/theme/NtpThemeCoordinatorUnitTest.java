// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.IMAGE_FROM_DISK;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.view.ContextThemeWrapper;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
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
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.BottomSheetDelegate;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpChromeColorsCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.BackgroundCollection;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CollectionImage;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridge;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridge.NativeNtpThemeCollectionBridge;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridgeJni;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionManager;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionsCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link NtpThemeCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemeCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetDelegate mBottomSheetDelegate;
    @Mock private Profile mProfile;
    @Mock private Runnable mDismissBottomSheet;
    @Mock private NtpThemeCollectionBridge.Natives mNtpThemeCollectionBridgeJniMock;
    @Mock private NtpCustomizationConfigManager mNtpCustomizationConfigManager;
    @Mock private Runnable mResetCustomizedThemeRunnable;
    @Mock private NtpThemeCollectionsCoordinator mNtpThemeCollectionsCoordinator;
    @Mock private ImageFetcher mImageFetcher;
    @Mock private ImageFetcher mNetworkImageFetcher;
    @Captor private ArgumentCaptor<Callback<Bitmap>> mBitmapCallbackCaptor;

    private static final String FILE_ID_HASH = "test_file_id_hash";

    private Context mContext;
    private NtpThemeCoordinator mCoordinator;
    private NtpThemeMediator mMediator;
    @Mock private ThemeBottomSheetObserver mMockObserver;

    private JniUniquePtr<NativeNtpThemeCollectionBridge> mNativeNtpThemeCollectionBridge;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpThemeCollectionBridgeJni.setInstanceForTesting(mNtpThemeCollectionBridgeJniMock);
        mNativeNtpThemeCollectionBridge = JniUniquePtr.createForTesting(1L);
        when(mNtpThemeCollectionBridgeJniMock.init(any(), any()))
                .thenReturn(mNativeNtpThemeCollectionBridge);
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
        NtpCustomizationUtils.setImageFetcherForTesting(mImageFetcher);
        NtpCustomizationUtils.setNetworkImageFetcherForTesting(mNetworkImageFetcher);

        mCoordinator =
                new NtpThemeCoordinator(
                        mContext, mBottomSheetDelegate, mProfile, mDismissBottomSheet);

        mMediator = spy(mCoordinator.getMediatorForTesting());
        mCoordinator.setMediatorForTesting(mMediator);
        mCoordinator.setNtpThemeCollectionsCoordinatorForTesting(mNtpThemeCollectionsCoordinator);
        mCoordinator.addThemeBottomSheetObserverForTesting(mMockObserver);
    }

    @After
    public void tearDown() {
        mNativeNtpThemeCollectionBridge.destroy();
    }

    @Test
    public void testConstructor() {
        assertNotNull(mCoordinator.getMediatorForTesting());
    }

    @Test
    public void testRegisterBottomSheetLayout() {
        verify(mBottomSheetDelegate).registerBottomSheetLayout(eq(THEME), any());
    }

    @Test
    public void testDestroy() {
        ArgumentCaptor<View> viewCaptor = ArgumentCaptor.forClass(View.class);
        verify(mBottomSheetDelegate).registerBottomSheetLayout(eq(THEME), viewCaptor.capture());
        NtpThemeBottomSheetView bottomSheetView = (NtpThemeBottomSheetView) viewCaptor.getValue();
        View imageFromDiskSection = bottomSheetView.getItemBySectionType(IMAGE_FROM_DISK);
        assertTrue(imageFromDiskSection.hasOnClickListeners());

        mCoordinator.destroy();

        // Destroying the bottom sheet view clears the section click listeners.
        assertFalse(imageFromDiskSection.hasOnClickListeners());
    }

    @Test
    public void testOnPreviewClosed() {
        verifyOnPreviewClosed(/* isImageSelected= */ false, /* isDifferentTheme= */ false);
        verifyOnPreviewClosed(/* isImageSelected= */ false, /* isDifferentTheme= */ true);
        verifyOnPreviewClosed(/* isImageSelected= */ true, /* isDifferentTheme= */ false);
        verifyOnPreviewClosed(/* isImageSelected= */ true, /* isDifferentTheme= */ true);
    }

    private void verifyOnPreviewClosed(boolean isImageSelected, boolean isDifferentTheme) {
        clearInvocations(mBottomSheetDelegate);
        clearInvocations(mDismissBottomSheet);
        clearInvocations(mMediator);

        mCoordinator.onPreviewClosed(isImageSelected, isDifferentTheme);

        if (isImageSelected) {
            verify(mBottomSheetDelegate).onNewColorSelected(eq(isDifferentTheme));
            verify(mDismissBottomSheet).run();
            verify(mMediator).updateTrailingIconVisibilityForSectionType(eq(IMAGE_FROM_DISK));
        } else {
            verify(mBottomSheetDelegate, never()).onNewColorSelected(anyBoolean());
            verify(mDismissBottomSheet, never()).run();
            verify(mMediator, never())
                    .updateTrailingIconVisibilityForSectionType(eq(IMAGE_FROM_DISK));
        }
    }

    @Test
    public void testOnChromeColorsClicked() {
        mCoordinator.setNtpChromeColorsCoordinatorForTesting(null);

        mCoordinator.getNtpThemeDelegateForTesting().onChromeColorsClicked();

        verify(mBottomSheetDelegate).showBottomSheet(eq(BottomSheetType.CHROME_COLORS));
        // Verifies NtpChromeColorsCoordinator is added to listen the NTP background
        // type change
        NtpChromeColorsCoordinator chromeColorsCoordinator =
                mCoordinator.getNtpChromeColorsCoordinatorForTesting();
        assertNotNull(chromeColorsCoordinator);
        assertTrue(mCoordinator.hasThemeBottomSheetObserverForTesting(chromeColorsCoordinator));
    }

    @Test
    public void testOnThemeCollectionsClicked() {
        mCoordinator.setNtpThemeCollectionsCoordinatorForTesting(null);
        List<BackgroundCollection> collections = new ArrayList<>();

        mCoordinator
                .getNtpThemeDelegateForTesting()
                .onThemeCollectionsClicked(mResetCustomizedThemeRunnable, collections);

        verify(mBottomSheetDelegate).showBottomSheet(eq(BottomSheetType.THEME_COLLECTIONS));
        // Verifies NtpThemeCollectionsCoordinator is added to listen the NTP background
        // type change
        NtpThemeCollectionsCoordinator themeCollectionsCoordinator =
                mCoordinator.getNtpThemeCollectionsCoordinatorForTesting();
        assertNotNull(themeCollectionsCoordinator);
        assertTrue(mCoordinator.hasThemeBottomSheetObserverForTesting(themeCollectionsCoordinator));
    }

    @Test
    public void testOnThemeImageSelectedCallback() {
        NtpThemeCollectionManager ntpThemeCollectionManager =
                mCoordinator.getNtpThemeManagerForTesting();
        mCoordinator.addThemeBottomSheetObserverForTesting(mNtpThemeCollectionsCoordinator);
        GURL url = new GURL("http://test.com");
        CollectionImage image = new CollectionImage("collection", url, url, new ArrayList<>(), url);
        ntpThemeCollectionManager.setThemeCollectionImage(image);

        ntpThemeCollectionManager.onCustomBackgroundImageUpdated(
                new CustomBackgroundInfo(
                        url,
                        "collection",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false));
        verify(mImageFetcher, never()).fetchImage(any(), any());
        verify(mNetworkImageFetcher).fetchImage(any(), mBitmapCallbackCaptor.capture());
        Bitmap bitmap =
                Bitmap.createBitmap(/* width= */ 1, /* height= */ 1, Bitmap.Config.ARGB_8888);
        mBitmapCallbackCaptor.getValue().onResult(bitmap);

        verify(mNtpThemeCollectionsCoordinator)
                .initializeBottomSheetContent(eq(BottomSheetType.SINGLE_THEME_COLLECTION));
        verify(mNtpThemeCollectionsCoordinator)
                .initializeBottomSheetContent(eq(BottomSheetType.THEME_COLLECTIONS));
        verify(mBottomSheetDelegate).onNewColorSelected(eq(true));
        verify(mMediator)
                .updateTrailingIconVisibilityForSectionType(NtpBackgroundType.THEME_COLLECTION);

        // Verifies that notifyBottomSheetBackgroundTypeChanged() is called and triggers
        // onBackgroundTypeChanged() for all registered observers
        verify(mMockObserver).onBackgroundTypeChanged();
        verify(mNtpThemeCollectionsCoordinator).onBackgroundTypeChanged();
    }

    @Test
    public void testInitializeBottomSheetContent() {
        mCoordinator.initializeBottomSheetContent(BottomSheetType.THEME_COLLECTIONS);
        verify(mNtpThemeCollectionsCoordinator)
                .initializeBottomSheetContent(BottomSheetType.THEME_COLLECTIONS);
    }

    @Test
    public void testNotifyBottomSheetBackgroundTypeChanged() {
        ThemeBottomSheetObserver observer1 = mock(ThemeBottomSheetObserver.class);
        ThemeBottomSheetObserver observer2 = mock(ThemeBottomSheetObserver.class);
        ThemeBottomSheetObserver observer3 = mock(ThemeBottomSheetObserver.class);

        mCoordinator.addThemeBottomSheetObserverForTesting(observer1);
        mCoordinator.addThemeBottomSheetObserverForTesting(observer2);
        mCoordinator.addThemeBottomSheetObserverForTesting(observer3);

        mCoordinator.notifyBottomSheetBackgroundTypeChanged();

        verify(observer1).onBackgroundTypeChanged();
        verify(observer2).onBackgroundTypeChanged();
        verify(observer3).onBackgroundTypeChanged();
    }

    @Test
    public void testOnChromeColorSelected() {
        NtpChromeColorsCoordinator mockChromeColorsCoordinator =
                mock(NtpChromeColorsCoordinator.class);
        mCoordinator.setNtpChromeColorsCoordinatorForTesting(mockChromeColorsCoordinator);
        mCoordinator.addThemeBottomSheetObserverForTesting(mockChromeColorsCoordinator);
        mCoordinator.onChromeColorSelected();

        verify(mMediator).onChromeColorSelected();
        // Verifies that notifyBottomSheetBackgroundTypeChanged() is called and triggers
        // onBackgroundTypeChanged() for all registered observers
        verify(mMockObserver).onBackgroundTypeChanged();
        verify(mockChromeColorsCoordinator).onBackgroundTypeChanged();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnImageSelectedForPreview_SyncEnabled() {
        testOnImageSelectedForPreviewImpl(FILE_ID_HASH);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnImageSelectedForPreview_SyncDisabled() {
        testOnImageSelectedForPreviewImpl(/* expectedFileIdHash= */ null);
    }

    private void testOnImageSelectedForPreviewImpl(@Nullable String expectedFileIdHash) {
        // A base name which the fallback for callers without a profile doesn't return.
        String profileBaseName = "Profile 1";
        when(mProfile.getBaseName()).thenReturn(profileBaseName);
        Context spyContext = spy(mContext);
        Resources spyResources = spy(mContext.getResources());
        when(spyContext.getResources()).thenReturn(spyResources);
        when(spyResources.getInteger(org.chromium.ui.R.integer.min_screen_width_bucket))
                .thenReturn(DeviceFormFactor.SCREEN_BUCKET_TABLET);

        NtpThemeCoordinator coordinator =
                new NtpThemeCoordinator(
                        spyContext, mBottomSheetDelegate, mProfile, mDismissBottomSheet);

        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        coordinator.onImageSelectedForPreview(bitmap, FILE_ID_HASH);

        ArgumentCaptor<NtpBackgroundDataBase> captor =
                ArgumentCaptor.forClass(NtpBackgroundDataBase.class);
        verify(mNtpCustomizationConfigManager)
                .onBackgroundDataChanged(eq(spyContext), captor.capture());
        assertTrue(captor.getValue() instanceof NtpBackgroundDataUploadImage);
        NtpBackgroundDataUploadImage uploadImage = (NtpBackgroundDataUploadImage) captor.getValue();
        assertEquals(expectedFileIdHash, uploadImage.getFileIdHash());
        assertEquals(profileBaseName, uploadImage.getProfileBaseName());
    }
}
