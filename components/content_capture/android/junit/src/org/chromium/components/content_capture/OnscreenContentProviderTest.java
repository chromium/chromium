// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.content_capture;

import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.Build;
import android.view.View;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentMatcher;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.content_capture.ContentCaptureMetadataProto.ContentCaptureMetadata;
import org.chromium.content_public.browser.WebContents;

/** Unit tests for {@link OnscreenContentProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.R)
public class OnscreenContentProviderTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OnscreenContentProvider.Natives mOnscreenContentProviderJni;
    @Mock private PlatformContentCaptureController mMockController;
    @Mock private Context mContext;
    @Mock private WebContents mWebContents;
    @Mock private ContentCaptureConsumer mConsumer;

    @Mock
    private JniUniquePtr<OnscreenContentProvider.NativeOnscreenContentProviderAndroid>
            mNativeProvider;

    private final View mView = new View(ContextUtils.getApplicationContext());
    private OnscreenContentProvider mProvider;

    @Before
    public void setUp() {
        OnscreenContentProviderJni.setInstanceForTesting(mOnscreenContentProviderJni);
        ReflectionHelpers.setStaticField(
                PlatformContentCaptureController.class,
                "sContentCaptureController",
                mMockController);
        mProvider = new OnscreenContentProvider(mContext, mView, mWebContents);
    }

    @After
    public void tearDown() {
        // Reset the singleton to avoid leaking state
        ReflectionHelpers.setStaticField(
                PlatformContentCaptureController.class, "sContentCaptureController", null);
    }

    @Test
    public void testDidUpdateSensitivityScore() {
        String url = "https://example.com";
        float sensitivityScore = 0.5f;

        ReflectionHelpers.callInstanceMethod(
                mProvider,
                "didUpdateSensitivityScore",
                ReflectionHelpers.ClassParameter.from(String.class, url),
                ReflectionHelpers.ClassParameter.from(float.class, sensitivityScore));

        verify(mMockController).shareData(eq(url), any(ContentCaptureMetadata.class));
    }

    @Test
    public void testDidUpdateLanguageDetails() {
        final String url = "https://example.com/page/es";
        final String detectedLanguage = "es";
        final float languageConfidence = 0.98f;
        ReflectionHelpers.callInstanceMethod(
                mProvider,
                "didUpdateLanguageDetails",
                ReflectionHelpers.ClassParameter.from(String.class, url),
                ReflectionHelpers.ClassParameter.from(String.class, detectedLanguage),
                ReflectionHelpers.ClassParameter.from(float.class, languageConfidence));

        ArgumentMatcher<ContentCaptureMetadata> metadataMatcher =
                new ArgumentMatcher<ContentCaptureMetadata>() {
                    @Override
                    public boolean matches(ContentCaptureMetadata argument) {
                        boolean languageMatch =
                                argument.getDetectedLanguage().equals(detectedLanguage);
                        boolean confidenceMatch =
                                argument.getLanguageConfidence() == languageConfidence;
                        boolean defaultSensitivity = argument.getSensitivityScore() == 0.0f;

                        return languageMatch && confidenceMatch && defaultSensitivity;
                    }

                    @Override
                    public String toString() {
                        return String.format(
                                "ContentCaptureMetadata(lang=%s, conf=%f)",
                                detectedLanguage, languageConfidence);
                    }
                };

        verify(mMockController).shareData(eq(url), argThat(metadataMatcher));
    }

    @Test
    public void testOnWebContentsChanged_nullWebContents_passesNullToNative() {
        // Arrange: add a consumer, which creates the native provider for mWebContents.
        when(mOnscreenContentProviderJni.init(mProvider, mWebContents)).thenReturn(mNativeProvider);
        mProvider.addConsumer(mConsumer);

        // Act: report that there is no WebContents anymore.
        mProvider.onWebContentsChanged(null);

        // Assert: null reaches the native provider, which detaches from the previous WebContents.
        verify(mOnscreenContentProviderJni).onWebContentsChanged(mNativeProvider, null);
    }

    @Test
    public void testNullWebContents_doesNotCreateNativeProvider() {
        // Arrange: create a provider without a WebContents.
        OnscreenContentProvider provider =
                new OnscreenContentProvider(mContext, mView, /* webContents= */ null);

        // Act: add a consumer, which creates the native provider if there is a WebContents.
        provider.addConsumer(mConsumer);

        // Assert: the native provider requires a WebContents, so it is not created.
        verify(mOnscreenContentProviderJni, never()).init(any(), any());
    }

    @Test
    public void testOnWebContentsChanged_firstWebContents_createsNativeProvider() {
        // Arrange: create a provider without a WebContents and add a consumer. The native provider
        // requires a WebContents, so it is not created yet.
        OnscreenContentProvider provider =
                new OnscreenContentProvider(mContext, mView, /* webContents= */ null);
        provider.addConsumer(mConsumer);

        // Act: report the first WebContents.
        provider.onWebContentsChanged(mWebContents);

        // Assert: the native provider is created for that WebContents.
        verify(mOnscreenContentProviderJni).init(provider, mWebContents);
    }

    @Test
    public void testOnWebContentsChanged_noConsumer_doesNotCreateNativeProvider() {
        // Arrange: create a provider without a WebContents. It has no consumer.
        OnscreenContentProvider provider =
                new OnscreenContentProvider(mContext, mView, /* webContents= */ null);
        assertTrue(provider.getConsumersForTesting().isEmpty());

        // Act: report the first WebContents.
        provider.onWebContentsChanged(mWebContents);

        // Assert: without a consumer, the native provider is not created.
        verify(mOnscreenContentProviderJni, never()).init(any(), any());
    }

    @Test
    public void testOnWebContentsChanged_afterDestroy_doesNotCreateNativeProvider() {
        // Arrange: create a provider without a WebContents, add a consumer, then destroy the
        // provider.
        OnscreenContentProvider provider =
                new OnscreenContentProvider(mContext, mView, /* webContents= */ null);
        provider.addConsumer(mConsumer);
        provider.destroy();

        // Act: report a WebContents.
        provider.onWebContentsChanged(mWebContents);

        // Assert: a destroyed provider does not create the native provider.
        verify(mOnscreenContentProviderJni, never()).init(any(), any());
    }
}
