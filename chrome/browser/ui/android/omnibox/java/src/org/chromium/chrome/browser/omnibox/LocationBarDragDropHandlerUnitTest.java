// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ContentProvider;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Build;
import android.os.Process;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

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
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowContentResolver;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.List;

/** Unit tests for {@link LocationBarDragDropHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
public class LocationBarDragDropHandlerUnitTest {
    private static class TestActivity extends Activity {
        private DragAndDropPermissions mPermissions;

        @Override
        public DragAndDropPermissions requestDragAndDropPermissions(DragEvent event) {
            return mPermissions;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private OmniboxStub mOmniboxStub;
    @Mock private LocationBarDataProvider mDataProvider;
    @Mock private Tab mTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private DragEvent mDragEvent;
    @Mock private ClipDescription mClipDescription;
    @Mock private ClipData mClipData;
    @Mock private ClipData.Item mClipDataItem;
    @Mock private DragAndDropPermissions mDragAndDropPermissions;
    @Mock private ContentProvider mContentProvider;
    @Mock private Intent mIntent;
    @Mock private PackageManager mPackageManager;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;
    @Captor private ArgumentCaptor<OmniboxLoadUrlParams> mLoadUrlParamsCaptor;

    private TestActivity mActivity;
    private LocationBarDragDropHandler mHandler;
    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mActivity.mPermissions = mDragAndDropPermissions;
        lenient().when(mDataProvider.getTab()).thenReturn(mTab);
        lenient().when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        mHandler = new LocationBarDragDropHandler(mOmniboxStub, mDataProvider);
    }

    /**
     * Installs an application context whose PackageManager resolves {@code authority} to a provider
     * declared by {@code packageName}.
     */
    private void setResolvedProviderPackage(String authority, String packageName) {
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.packageName = packageName;
        providerInfo.applicationInfo = new ApplicationInfo();
        providerInfo.applicationInfo.uid =
                packageName.equals(mContext.getPackageName())
                        ? Process.myUid()
                        : Process.myUid() + 1;
        when(mPackageManager.resolveContentProvider(eq(authority), anyInt()))
                .thenReturn(providerInfo);
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(mContext) {
                    @Override
                    public PackageManager getPackageManager() {
                        return mPackageManager;
                    }
                });
    }

    @Test
    public void testOnDrag_DragStarted_ValidMimeType() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        when(mClipDescription.getMimeTypeCount()).thenReturn(1);
        when(mClipDescription.getMimeType(0)).thenReturn("text/plain");

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    public void testOnDrag_DragStarted_ChromeInternalMimeType() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        when(mClipDescription.getMimeTypeCount()).thenReturn(1);
        when(mClipDescription.getMimeType(0)).thenReturn("chrome/tab");

        View view = new View(mContext);
        assertFalse(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    public void testOnDrag_DragStarted_InvalidMimeType() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        when(mClipDescription.getMimeTypeCount()).thenReturn(1);
        when(mClipDescription.getMimeType(0)).thenReturn("video/mp4");

        View view = new View(mContext);
        assertFalse(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    public void testOnDrag_DragStarted_TabDragWithUriList_Accepted() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST)).thenReturn(true);
        when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM))
                .thenReturn(false);
        when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER))
                .thenReturn(false);

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));
    }

    // The bookmark drag tests below stub hasMimeType() leniently: isAcceptableDrag() only queries
    // the MIME types it needs (e.g. the bookmark check short-circuits), so not every stub is used
    // in every case.
    // TODO(crbug.com/594906303): Add a test in the bookmark drop data tests that bookmark ClipData
    // never declares text/uri-list; the uri-list cases here guard the check order in case it does.

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testOnDrag_DragStarted_BookmarkItemDrag_FeatureDisabled_Rejected() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        View view = new View(mContext);
        lenient()
                .when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM))
                .thenReturn(true);

        // Bookmark item only.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(false);
        assertFalse(mHandler.onDrag(view, mDragEvent));

        // Bookmark item with text/uri-list: still rejected, so the bookmark check runs before the
        // uri-list early return.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(true);
        assertFalse(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testOnDrag_DragStarted_BookmarkItemDrag_FeatureEnabled_DefaultHandling() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        View view = new View(mContext);
        lenient()
                .when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM))
                .thenReturn(true);

        // Bookmark item only: no MIME type the omnibox accepts.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(false);
        assertFalse(mHandler.onDrag(view, mDragEvent));

        // Bookmark item with text/uri-list: accepted like any other uri-list drag.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(true);
        assertTrue(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testOnDrag_DragStarted_BookmarkFolderDrag_FeatureDisabled_Rejected() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        View view = new View(mContext);
        lenient()
                .when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER))
                .thenReturn(true);

        // Bookmark folder only.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(false);
        assertFalse(mHandler.onDrag(view, mDragEvent));

        // Bookmark folder with text/uri-list: still rejected, so the bookmark check runs before
        // the uri-list early return.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(true);
        assertFalse(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testOnDrag_DragStarted_BookmarkFolderDrag_FeatureEnabled_DefaultHandling() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(mDragEvent.getClipDescription()).thenReturn(mClipDescription);
        View view = new View(mContext);
        lenient()
                .when(mClipDescription.hasMimeType(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER))
                .thenReturn(true);

        // Bookmark folder only: no MIME type the omnibox accepts.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(false);
        assertFalse(mHandler.onDrag(view, mDragEvent));

        // Bookmark folder with text/uri-list: accepted like any other uri-list drag.
        lenient()
                .when(mClipDescription.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST))
                .thenReturn(true);
        assertTrue(mHandler.onDrag(view, mDragEvent));
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_FileUri() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri fileUri = Uri.parse("file:///path/to/file.txt");
        when(mClipDataItem.getUri()).thenReturn(fileUri);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));

        verify(mTab, never()).addObserver(any());
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals("file:///path/to/file.txt", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_FileUri_DefenseEnabled() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri fileUri = Uri.parse("file:///path/to/file.txt");
        when(mClipDataItem.getUri()).thenReturn(fileUri);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));

        verify(mOmniboxStub, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_ContentUriFromThisApp() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.fileprovider/downloads/report.csv");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        setResolvedProviderPackage("com.example.fileprovider", mContext.getPackageName());

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));

        verify(mOmniboxStub, never()).loadUrl(any());
        verify(mTab, never()).addObserver(any());
        verify(mDragAndDropPermissions).release();
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_UppercaseFileUri_DefenseEnabled() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri fileUri = Uri.parse("FILE:///path/to/file.txt");
        when(mClipDataItem.getUri()).thenReturn(fileUri);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));

        verify(mOmniboxStub, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_UppercaseContentUriFromThisApp() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("CONTENT://com.example.fileprovider/downloads/report.csv");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        setResolvedProviderPackage("com.example.fileprovider", mContext.getPackageName());

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));

        verify(mOmniboxStub, never()).loadUrl(any());
        verify(mTab, never()).addObserver(any());
        verify(mDragAndDropPermissions).release();
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_ContentUriFromThisApp_DefenseDisabled() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.fileprovider/downloads/report.csv");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        when(mContentProvider.getType(contentUri)).thenReturn("text/csv");
        ShadowContentResolver.registerProviderInternal(
                "com.example.fileprovider", mContentProvider);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertTrue(mHandler.onDrag(new View(mContext), mDragEvent));

        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(
                "content://com.example.fileprovider/downloads/report.csv",
                mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_ContentUri() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.provider/document.pdf");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        when(mContentProvider.getType(contentUri)).thenReturn("application/pdf");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));

        verify(mTab).addObserver(mTabObserverCaptor.capture());
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(
                "content://com.example.provider/document.pdf", mLoadUrlParamsCaptor.getValue().url);

        verify(mDragAndDropPermissions, never()).release();

        mTabObserverCaptor.getValue().onPageLoadFinished(mTab, new GURL(contentUri.toString()));

        verify(mDragAndDropPermissions).release();
        verify(mTab).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES,
        UiAndroidFeatures.DRAG_DROP_REQUIRES_URI_PERMISSIONS
    })
    public void testOnDrag_Drop_ContentUriWithoutPermissions_Rejected() {
        mActivity.mPermissions = null;
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.provider/document.pdf");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        when(mContentProvider.getType(contentUri)).thenReturn("application/pdf");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_ContentUri_LoadFailed() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.provider/document.pdf");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        when(mContentProvider.getType(contentUri)).thenReturn("application/pdf");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));

        verify(mTab).addObserver(mTabObserverCaptor.capture());

        mTabObserverCaptor.getValue().onPageLoadFailed(mTab, 0);

        verify(mDragAndDropPermissions).release();
        verify(mTab).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testOnDrag_Drop_ContentUri_TabDestroyed() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        Uri contentUri = Uri.parse("content://com.example.provider/document.pdf");
        when(mClipDataItem.getUri()).thenReturn(contentUri);

        when(mContentProvider.getType(contentUri)).thenReturn("application/pdf");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));

        verify(mTab).addObserver(mTabObserverCaptor.capture());

        mTabObserverCaptor.getValue().onDestroyed(mTab);

        verify(mDragAndDropPermissions).release();
    }

    @Test
    public void testIsAcceptableMimeType() {
        assertTrue(mHandler.isAcceptableMimeType("text/plain"));
        assertTrue(mHandler.isAcceptableMimeType("image/png"));
        assertTrue(mHandler.isAcceptableMimeType("application/pdf"));
        assertFalse(mHandler.isAcceptableMimeType("video/mp4"));
        assertFalse(mHandler.isAcceptableMimeType("text/uri-list"));
        assertFalse(mHandler.isAcceptableMimeType(null));
    }

    @Test
    public void testIsContentOrFileUri() {
        assertTrue(mHandler.isContentOrFileUri(Uri.parse("content://com.example/doc")));
        assertTrue(mHandler.isContentOrFileUri(Uri.parse("CONTENT://com.example/doc")));
        assertTrue(mHandler.isContentOrFileUri(Uri.parse("file:///path/to/file.txt")));
        assertTrue(mHandler.isContentOrFileUri(Uri.parse("FILE:///path/to/file.txt")));
        assertFalse(mHandler.isContentOrFileUri(Uri.parse("http://example.com")));
        assertFalse(mHandler.isContentOrFileUri(Uri.parse("https://example.com")));
        assertFalse(mHandler.isContentOrFileUri(Uri.parse("javascript:alert(1)")));
        assertFalse(mHandler.isContentOrFileUri(Uri.parse("data:text/html,sample_data")));
        assertFalse(mHandler.isContentOrFileUri(Uri.parse("chrome://flags")));
        assertFalse(mHandler.isContentOrFileUri(null));
        assertFalse(mHandler.isContentOrFileUri(Uri.EMPTY));
    }

    @Test
    public void testGetMimeType() {
        // Content URI
        Uri contentUri = Uri.parse("content://com.example.provider/doc");
        when(mContentProvider.getType(contentUri)).thenReturn("image/jpeg");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);
        assertEquals("image/jpeg", mHandler.getMimeType(mContext, contentUri));

        // File URI
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            assertEquals(
                    "text/html",
                    mHandler.getMimeType(mContext, Uri.parse("file:///path/to/file.html")));
        }
        assertEquals(
                "text/plain",
                mHandler.getMimeType(mContext, Uri.parse("file:///path/to/file.txt")));
        assertEquals(
                "image/png", mHandler.getMimeType(mContext, Uri.parse("file:///path/to/file.PNG")));
        assertNull(mHandler.getMimeType(mContext, Uri.parse("file:///path/to/file.unknown")));
        assertNull(mHandler.getMimeType(mContext, Uri.parse("file:///path/to/file")));

        // HTTP URI (unsupported scheme)
        assertNull(mHandler.getMimeType(mContext, Uri.parse("http://example.com/file.html")));
    }

    @Test
    public void testHasContentUri() {
        ClipData.Item item1 = mock(ClipData.Item.class);
        ClipData.Item item2 = mock(ClipData.Item.class);

        when(mClipData.getItemCount()).thenReturn(2);
        when(mClipData.getItemAt(0)).thenReturn(item1);
        when(mClipData.getItemAt(1)).thenReturn(item2);

        // No content URIs
        when(item1.getUri()).thenReturn(Uri.parse("file:///path/to/file.txt"));
        when(item2.getUri()).thenReturn(null);
        assertFalse(mHandler.hasContentUri(mClipData));

        // One content URI
        when(item2.getUri()).thenReturn(Uri.parse("content://com.example/doc"));
        assertTrue(mHandler.hasContentUri(mClipData));
    }

    @Test
    public void testGetFallbackMimeType() {
        when(mClipDescription.getMimeTypeCount()).thenReturn(2);
        when(mClipDescription.getMimeType(0)).thenReturn("text/uri-list");
        when(mClipDescription.getMimeType(1)).thenReturn("image/png");

        assertEquals("image/png", mHandler.getFallbackMimeType(mClipDescription));

        // No acceptable types
        when(mClipDescription.getMimeType(1)).thenReturn("video/mp4");
        assertNull(mHandler.getFallbackMimeType(mClipDescription));
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testFindUriToLoad() {
        ClipData.Item item1 = mock(ClipData.Item.class);
        ClipData.Item item2 = mock(ClipData.Item.class);

        when(mClipData.getItemCount()).thenReturn(2);
        when(mClipData.getItemAt(0)).thenReturn(item1);
        when(mClipData.getItemAt(1)).thenReturn(item2);

        // Item 1 is unacceptable, Item 2 is acceptable file
        Uri fileUri1 = Uri.parse("file:///path/to/video.mp4");
        Uri fileUri2 = Uri.parse("file:///path/to/image.png");
        when(item1.getUri()).thenReturn(fileUri1);
        when(item2.getUri()).thenReturn(fileUri2);

        assertEquals(fileUri2, mHandler.findUriToLoad(mContext, mClipData, mClipDescription));

        // Single item, getMimeType returns null, fallback to desc
        when(mClipData.getItemCount()).thenReturn(1);
        Uri contentUri = Uri.parse("content://com.example/doc");
        when(item1.getUri()).thenReturn(contentUri);
        when(mContentProvider.getType(contentUri)).thenReturn(null);
        ShadowContentResolver.registerProviderInternal("com.example", mContentProvider);

        when(mClipDescription.getMimeTypeCount()).thenReturn(2);
        when(mClipDescription.getMimeType(0)).thenReturn("text/uri-list");
        when(mClipDescription.getMimeType(1)).thenReturn("application/pdf");

        assertEquals(contentUri, mHandler.findUriToLoad(mContext, mClipData, mClipDescription));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testFindUriToLoad_SkipsContentUriFromThisApp() {
        Uri thisAppUri = Uri.parse("content://com.example.fileprovider/downloads/report.csv");
        Uri otherAppUri = Uri.parse("content://com.example.provider/document.pdf");
        ClipData clipData =
                new ClipData(
                        "clip",
                        new String[] {"text/csv", "application/pdf"},
                        new ClipData.Item(thisAppUri));
        clipData.addItem(new ClipData.Item(otherAppUri));

        when(mContentProvider.getType(otherAppUri)).thenReturn("application/pdf");
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);
        setResolvedProviderPackage("com.example.fileprovider", mContext.getPackageName());

        assertEquals(otherAppUri, mHandler.findUriToLoad(mContext, clipData, mClipDescription));
    }

    @Test
    public void testOnDrag_Drop_BrowsableIntent() {
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(mClipData);
        when(mClipData.getItemCount()).thenReturn(1);
        when(mClipData.getItemAt(0)).thenReturn(mClipDataItem);

        when(mClipDataItem.getUri()).thenReturn(null);
        when(mClipDataItem.getIntent()).thenReturn(mIntent);
        when(mIntent.hasCategory(Intent.CATEGORY_BROWSABLE)).thenReturn(true);
        Uri webUri = Uri.parse("https://www.example.com");
        when(mIntent.getData()).thenReturn(webUri);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        View view = new View(mContext);
        assertTrue(mHandler.onDrag(view, mDragEvent));

        verify(mTab, never()).addObserver(any());
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals("https://www.example.com/", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testOnDrag_Drop_UnsupportedBrowsableIntent() {
        Intent intent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("mailto:user@example.com"))
                        .addCategory(Intent.CATEGORY_BROWSABLE);
        ClipData clipData =
                new ClipData(
                        "url",
                        new String[] {ClipDescription.MIMETYPE_TEXT_URILIST},
                        new ClipData.Item(intent));

        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub, never()).loadUrl(any());
    }

    @Test
    public void testOnDrag_Drop_SkipsUnsupportedBrowsableIntent() {
        Intent mailIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("mailto:user@example.com"))
                        .addCategory(Intent.CATEGORY_BROWSABLE);
        Uri webUri = Uri.parse("https://www.example.com");
        Intent webIntent =
                new Intent(Intent.ACTION_VIEW, webUri).addCategory(Intent.CATEGORY_BROWSABLE);
        ClipData clipData =
                new ClipData(
                        "urls",
                        new String[] {ClipDescription.MIMETYPE_TEXT_URILIST},
                        new ClipData.Item(mailIntent));
        clipData.addItem(new ClipData.Item(webIntent));

        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertTrue(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals("https://www.example.com/", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testFindUriToLoad_AcceptsHttpBrowsableIntent() {
        Uri webUri = Uri.parse("http://www.example.com");
        Intent intent =
                new Intent(Intent.ACTION_VIEW, webUri).addCategory(Intent.CATEGORY_BROWSABLE);
        ClipData clipData =
                new ClipData(
                        "url",
                        new String[] {ClipDescription.MIMETYPE_TEXT_URILIST},
                        new ClipData.Item(intent));

        assertEquals(
                Uri.parse("http://www.example.com/"),
                mHandler.findUriToLoad(mContext, clipData, null));
    }

    @Test
    public void testFindUriToLoad_RejectsInvalidHttpBrowsableIntent() {
        Intent intent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("http://"))
                        .addCategory(Intent.CATEGORY_BROWSABLE);
        ClipData clipData =
                new ClipData(
                        "url",
                        new String[] {ClipDescription.MIMETYPE_TEXT_URILIST},
                        new ClipData.Item(intent));

        assertNull(mHandler.findUriToLoad(mContext, clipData, null));
    }

    @Test
    public void testFindUriToLoad_RejectsJavascriptUriWithFallbackMimeType() {
        Uri uri = Uri.parse("javascript:alert(1)");
        ClipData clipData =
                new ClipData("url", new String[] {"text/plain"}, new ClipData.Item(uri));
        ClipDescription desc = new ClipDescription("url", new String[] {"text/plain"});

        assertNull(mHandler.findUriToLoad(mContext, clipData, desc));
    }

    @Test
    public void testOnDrag_Drop_JavascriptUri_Rejected() {
        Uri uri = Uri.parse("javascript:alert(1)");
        ClipData clipData =
                new ClipData("url", new String[] {"text/plain"}, new ClipData.Item(uri));

        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mDragEvent.getClipDescription()).thenReturn(clipData.getDescription());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertFalse(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub, never()).loadUrl(any());
    }

    @Test
    public void testFindUriToLoad_RejectsDataUri() {
        Uri uri = Uri.parse("data:text/html,sample_data");
        ClipData clipData =
                new ClipData("data", new String[] {"text/html"}, new ClipData.Item(uri));
        ClipDescription desc = new ClipDescription("data", new String[] {"text/html"});

        assertNull(mHandler.findUriToLoad(mContext, clipData, desc));
    }

    @Test
    public void testFindUriToLoad_RejectsChromeAndAboutSchemes() {
        for (String urlStr :
                List.of(
                        "chrome://flags",
                        "chrome-native://bookmarks",
                        "about:blank",
                        "about:flags")) {
            Uri uri = Uri.parse(urlStr);
            ClipData clipData =
                    new ClipData("internal", new String[] {"text/plain"}, new ClipData.Item(uri));
            ClipDescription desc = new ClipDescription("internal", new String[] {"text/plain"});

            assertNull(
                    "Scheme should be rejected: " + urlStr,
                    mHandler.findUriToLoad(mContext, clipData, desc));
        }
    }

    @Test
    public void testFindUriToLoad_RejectsOtherDisallowedSchemes() {
        for (String urlStr :
                List.of(
                        "jar:file:///path.jar!/file.txt",
                        "blob:https://example.com/sample",
                        "intent:#Intent;action=VIEW;end")) {
            Uri uri = Uri.parse(urlStr);
            ClipData clipData =
                    new ClipData("disallowed", new String[] {"text/plain"}, new ClipData.Item(uri));
            ClipDescription desc = new ClipDescription("disallowed", new String[] {"text/plain"});

            assertNull(
                    "Scheme should be rejected: " + urlStr,
                    mHandler.findUriToLoad(mContext, clipData, desc));
        }
    }

    @Test
    public void testFindUriToLoad_RejectsUppercaseJavascriptUri() {
        Uri uri = Uri.parse("JAVASCRIPT:alert(1)");
        ClipData clipData =
                new ClipData("url", new String[] {"text/plain"}, new ClipData.Item(uri));
        ClipDescription desc = new ClipDescription("url", new String[] {"text/plain"});

        assertNull(mHandler.findUriToLoad(mContext, clipData, desc));
    }

    @Test
    public void testOnDrag_Drop_UppercaseContentUri_AcceptedWithPermissions() {
        Uri contentUri = Uri.parse("CONTENT://com.example.provider/document.pdf");
        ClipData clipData =
                new ClipData(
                        "doc", new String[] {"application/pdf"}, new ClipData.Item(contentUri));
        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mDragEvent.getClipDescription()).thenReturn(clipData.getDescription());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertTrue(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mTab).addObserver(any());
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(
                "CONTENT://com.example.provider/document.pdf", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testOnDrag_Drop_UppercaseFileUri_Accepted() {
        Uri fileUri = Uri.parse("FILE:///path/to/file.txt");
        ClipData clipData =
                new ClipData("file", new String[] {"text/plain"}, new ClipData.Item(fileUri));

        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mDragEvent.getClipDescription()).thenReturn(clipData.getDescription());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertTrue(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals("FILE:///path/to/file.txt", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testOnDrag_Drop_SkipsUnsupportedUriScheme() {
        Uri fileUri = Uri.parse("file:///path/to/file.txt");
        ClipData clipData =
                new ClipData(
                        "text",
                        new String[] {"text/plain"},
                        new ClipData.Item(Uri.parse("javascript:alert(1)")));
        clipData.addItem(new ClipData.Item(fileUri));

        when(mDragEvent.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(mDragEvent.getClipData()).thenReturn(clipData);
        when(mDragEvent.getClipDescription()).thenReturn(clipData.getDescription());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertTrue(mHandler.onDrag(new View(mContext), mDragEvent));
        verify(mOmniboxStub).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals("file:///path/to/file.txt", mLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testFindUriToLoad_FallbackMimeTypeOnlyForContentOrFile() {
        // Content URI with null getType() -> Uses fallback -> Accepted
        Uri contentUri = Uri.parse("content://com.example.provider/sample");
        when(mContentProvider.getType(contentUri)).thenReturn(null);
        ShadowContentResolver.registerProviderInternal("com.example.provider", mContentProvider);
        ClipData contentClip =
                new ClipData(
                        "doc", new String[] {"application/pdf"}, new ClipData.Item(contentUri));
        assertEquals(
                contentUri,
                mHandler.findUriToLoad(mContext, contentClip, contentClip.getDescription()));

        // File URI with no extension -> Uses fallback -> Accepted
        Uri fileUri = Uri.parse("file:///path/to/no_extension_file");
        ClipData fileClip =
                new ClipData("file", new String[] {"text/plain"}, new ClipData.Item(fileUri));
        assertEquals(
                fileUri, mHandler.findUriToLoad(mContext, fileClip, fileClip.getDescription()));

        // Non-content/file URI with null getMimeType() -> Fallback blocked -> Rejected
        Uri jsUri = Uri.parse("javascript:alert(1)");
        ClipData jsClip = new ClipData("js", new String[] {"text/plain"}, new ClipData.Item(jsUri));
        assertNull(mHandler.findUriToLoad(mContext, jsClip, jsClip.getDescription()));
    }

    @Test
    public void testFindUriToLoad_RejectsSchemelessOrMalformedUri() {
        for (String urlStr : List.of("//example.com", "relative/path/file.txt", "   ")) {
            Uri uri = Uri.parse(urlStr);
            ClipData clipData =
                    new ClipData("malformed", new String[] {"text/plain"}, new ClipData.Item(uri));
            ClipDescription desc = new ClipDescription("malformed", new String[] {"text/plain"});

            assertNull(
                    "Schemeless/malformed URI should be rejected: " + urlStr,
                    mHandler.findUriToLoad(mContext, clipData, desc));
        }
    }
}
