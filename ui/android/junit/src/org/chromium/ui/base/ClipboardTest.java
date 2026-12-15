// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import static android.content.ClipDescription.MIMETYPE_TEXT_HTML;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.base.ClipboardImpl.CHROME_WEB_CUSTOM_DATA_MIME_TYPE;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.ContentProvider;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Build;
import android.os.PersistableBundle;
import android.os.Process;
import android.os.TransactionTooLargeException;
import android.provider.OpenableColumns;
import android.text.SpannableString;
import android.text.style.RelativeSizeSpan;
import android.view.textclassifier.TextClassifier;
import android.widget.TextView;

import androidx.annotation.StringRes;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowContentResolver;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.ui.R;
import org.chromium.ui.base.Clipboard.ClipboardUriMetadata;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileWriter;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Tests logic in the Clipboard class. */
@RunWith(BaseRobolectricTestRunner.class)
public class ClipboardTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Context mMockContext;
    @Mock private PackageManager mMockPm;
    @Mock private ClipDescription mMockClipDescription;
    @Mock private ClipboardManager mMockClipboardManager;
    @Mock private Clipboard.Natives mMockClipboardNatives;
    @Mock private ContentResolver mMockContentResolver;
    @Mock private AssetFileDescriptor mMockAssetFileDescriptor;
    @Captor private ArgumentCaptor<ClipData> mClipDataCaptor;

    private static final String PLAIN_TEXT = "plain";
    private static final String HTML_TEXT = "<span style=\"color: red;\">HTML</span>";
    private Uri mTempImageUri;
    private ClipboardImpl mClipboard;
    private Context mRealContext;
    private String mPackageName;
    private final Set<Uri> mMockFileUris = new HashSet<>();

    @Before
    public void setup() {
        mTempImageUri = Uri.parse("content://tmp/test/image.jpg");
        ClipboardImpl.setSkipImageMimeTypeCheckForTesting(true);
        mClipboard = (ClipboardImpl) Clipboard.getInstance();

        mRealContext = ContextUtils.getApplicationContext();
        mPackageName = mRealContext.getPackageName();

        when(mMockContext.getPackageName()).thenReturn(mPackageName);
        when(mMockContext.getPackageManager()).thenReturn(mMockPm);
        when(mMockContext.getContentResolver()).thenReturn(mRealContext.getContentResolver());
        when(mMockContext.getResources()).thenReturn(mRealContext.getResources());
        when(mMockContext.getString(anyInt()))
                .thenAnswer(inv -> mRealContext.getString((Integer) inv.getArgument(0)));
        ContextUtils.initApplicationContextForTests(mMockContext);

        ProviderInfo info = createProviderInfo(mPackageName, Process.myUid());
        when(mMockPm.resolveContentProvider(eq(mPackageName), anyInt())).thenReturn(info);
    }

    @After
    public void tearDown() {
        ToastManager.resetForTesting();
        ShadowToast.reset();
        Clipboard.resetForTesting();
        ClipboardTextDataProvider.clearForTesting();
        ContextUtils.initApplicationContextForTests(mRealContext);
    }

    @Test
    public void testClipDataToHtmlText() {
        Clipboard clipboard = Clipboard.getInstance();

        // HTML text
        ClipData html = ClipData.newHtmlText("html", PLAIN_TEXT, HTML_TEXT);
        assertEquals(HTML_TEXT, clipboard.clipDataToHtmlText(html));

        // Plain text without span
        ClipData plainTextNoSpan = ClipData.newPlainText("plain", PLAIN_TEXT);
        assertNull(clipboard.clipDataToHtmlText(plainTextNoSpan));

        // Plain text with span
        SpannableString spanned = new SpannableString(PLAIN_TEXT);
        spanned.setSpan(new RelativeSizeSpan(2f), 0, 5, 0);
        ClipData plainTextSpan = ClipData.newPlainText("plain", spanned);
        assertNotNull(clipboard.clipDataToHtmlText(plainTextSpan));

        // Intent
        Intent intent = new Intent(Intent.ACTION_GET_CONTENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        ClipData intentClip = ClipData.newIntent("intent", intent);
        assertNull(clipboard.clipDataToHtmlText(intentClip));
    }

    @Test
    public void testClipboardSetImage() {
        Clipboard clipboard = Clipboard.getInstance();

        // simple set a null, check if there is no crash.
        clipboard.setImageUri(null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(clipboard.getImageUri());

        // Set actually data.
        clipboard.setImageUri(mTempImageUri);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(mTempImageUri, clipboard.getImageUri());
    }

    @Test
    public void testClipboardCopyUrlToClipboard() {
        Clipboard clipboard = Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(clipboardManager);

        GURL url = JUnitTestGURLs.SEARCH_URL;
        clipboard.copyUrlToClipboard(url);

        ArgumentCaptor<ClipData> clipCaptor = ArgumentCaptor.forClass(ClipData.class);
        verify(clipboardManager).setPrimaryClip(clipCaptor.capture());
        assertEquals("url", clipCaptor.getValue().getDescription().getLabel());
        assertEquals(url.getSpec(), clipCaptor.getValue().getItemAt(0).getText());
    }

    @Test
    public void testClipboardCopyUrlToClipboardNoException() {
        Clipboard clipboard = Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(clipboardManager);

        doThrow(SecurityException.class).when(clipboardManager).setPrimaryClip(any(ClipData.class));
        GURL url = JUnitTestGURLs.SEARCH_URL;
        clipboard.copyUrlToClipboard(url);

        ArgumentCaptor<ClipData> clipCaptor = ArgumentCaptor.forClass(ClipData.class);
        verify(clipboardManager).setPrimaryClip(clipCaptor.capture());
        assertEquals("url", clipCaptor.getValue().getDescription().getLabel());
        assertEquals(url.getSpec(), clipCaptor.getValue().getItemAt(0).getText());
    }

    @Test
    public void testClipboardCopyUrlsToClipboard_singleUrl() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        GURL url = JUnitTestGURLs.SEARCH_URL;
        mClipboard.copyUrlsToClipboard(List.of(url), /* isSensitive= */ false, "Link copied");

        verify(mMockClipboardManager).setPrimaryClip(mClipDataCaptor.capture());
        ClipData clip = mClipDataCaptor.getValue();
        assertEquals("url", clip.getDescription().getLabel());
        assertEquals(1, clip.getItemCount());
        assertEquals(url.getSpec(), clip.getItemAt(0).getText());
        assertNull(clip.getDescription().getExtras());
    }

    @Test
    public void testClipboardCopyUrlsToClipboard_sensitive() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        mClipboard.copyUrlsToClipboard(
                List.of(JUnitTestGURLs.SEARCH_URL), /* isSensitive= */ true, "Link copied");
        mClipboard.copyUrlsToClipboard(
                List.of(JUnitTestGURLs.SEARCH_URL, JUnitTestGURLs.EXAMPLE_URL),
                /* isSensitive= */ true,
                "Links copied");

        verify(mMockClipboardManager, Mockito.times(2)).setPrimaryClip(mClipDataCaptor.capture());
        for (ClipData clip : mClipDataCaptor.getAllValues()) {
            PersistableBundle extras = clip.getDescription().getExtras();
            assertNotNull(extras);
            assertTrue(extras.getBoolean(ClipDescription.EXTRA_IS_SENSITIVE));
        }
    }

    @Test
    @Config(shadows = ShadowToast.class)
    public void testClipboardCopyUrlsToClipboard_toast() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        mClipboard.copyUrlsToClipboard(
                List.of(JUnitTestGURLs.SEARCH_URL),
                /* isSensitive= */ false,
                /* toastText= */ null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(ShadowToast.getLatestToast());

        mClipboard.copyUrlsToClipboard(
                List.of(JUnitTestGURLs.SEARCH_URL, JUnitTestGURLs.EXAMPLE_URL),
                /* isSensitive= */ false,
                "Links copied");
        RobolectricUtil.runAllBackgroundAndUi();
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.S_V2) {
            assertNotNull(ShadowToast.getLatestToast());
            TextView view = (TextView) ShadowToast.getLatestToast().getView();
            assertEquals("Links copied", view.getText().toString());
        } else {
            assertNull(ShadowToast.getLatestToast());
        }
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)
    public void testClipboardCopyUrlsToClipboard_multipleUrls() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        GURL url1 = JUnitTestGURLs.SEARCH_URL;
        GURL url2 = JUnitTestGURLs.EXAMPLE_URL;
        mClipboard.copyUrlsToClipboard(
                List.of(url1, url2), /* isSensitive= */ false, "Links copied");

        verify(mMockClipboardManager).setPrimaryClip(mClipDataCaptor.capture());
        ClipData clip = mClipDataCaptor.getValue();
        assertEquals("urls", clip.getDescription().getLabel());
        assertTrue(clip.getDescription().hasMimeType("text/uri-list"));
        assertTrue(clip.getDescription().hasMimeType("text/plain"));
        assertEquals(1, clip.getItemCount());
        assertEquals(url1.getSpec() + "\n" + url2.getSpec(), clip.getItemAt(0).getText());
        assertNull(clip.getDescription().getExtras());

        when(mMockClipboardManager.getPrimaryClip()).thenReturn(clip);
        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(clip.getDescription());
        assertTrue(mClipboard.hasUrl());
        verify(mMockClipboardManager, never()).getPrimaryClip();
        assertEquals(url1.getSpec(), mClipboard.getUrl());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)
    public void testHasUrl_allowsExternalSingleUriListClip() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        ClipData clip =
                new ClipData(
                        "url",
                        new String[] {"text/uri-list", "text/plain"},
                        new ClipData.Item(JUnitTestGURLs.EXAMPLE_URL.getSpec()));
        ClipDescription description = spy(clip.getDescription());
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            doReturn(ClipDescription.CLASSIFICATION_COMPLETE)
                    .when(description)
                    .getClassificationStatus();
            doReturn(1.0f).when(description).getConfidenceScore(TextClassifier.TYPE_URL);
        }
        lenient().when(mMockClipboardManager.getPrimaryClip()).thenReturn(clip);
        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(description);
        assertTrue(mClipboard.hasUrl());
    }

    @Test
    public void testHasCoercedTextCanGetUrl() {
        Clipboard clipboard = Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(clipboardManager);

        ClipDescription clipDescription =
                new ClipDescription("url", new String[] {"text/x-moz-url"});
        when(clipboardManager.getPrimaryClipDescription()).thenReturn(clipDescription);

        assertTrue(clipboard.hasCoercedText());
    }

    private ClipData createTwoFilesClipData() {
        String file1 = "content://0@tmp/test/file1.jpg";
        String file2 = "content://tmp/test/file2.txt";
        registerMockFileUri(file1);
        registerMockFileUri(file2);
        ClipData clipData = ClipData.newPlainText("label", "text");
        clipData.addItem(new ClipData.Item(Uri.parse(file1)));
        clipData.addItem(new ClipData.Item(Uri.parse(file2)));
        return clipData;
    }

    private void assertTwoFilesReturned(String[][] filenames) {
        assertEquals(2, filenames.length);
        assertEquals(2, filenames[0].length);
        assertEquals("content://0@tmp/test/file1.jpg", filenames[0][0]);
        assertEquals("", filenames[0][1]);
        assertEquals(2, filenames[1].length);
        assertEquals("content://tmp/test/file2.txt", filenames[1][0]);
        assertEquals("", filenames[1][1]);
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testClipboardGetFilenames() {
        Clipboard clipboard = Clipboard.getInstance();
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(mMockClipboardManager);

        ClipData clipData = ClipData.newPlainText("label", "text");
        when(mMockClipboardManager.getPrimaryClip()).thenReturn(clipData);
        when(mMockClipboardManager.getPrimaryClipDescription())
                .thenReturn(clipData.getDescription());
        assertFalse(clipboard.hasFilenames());
        assertEquals(0, clipboard.getFilenames().length);

        ContentResolver cr = ContextUtils.getApplicationContext().getContentResolver();
        String file1 = "content://tmp/test/file1.jpg";
        registerMockFileUri(file1);
        clipData = ClipData.newUri(cr, "label", Uri.parse(file1));
        when(mMockClipboardManager.getPrimaryClip()).thenReturn(clipData);
        when(mMockClipboardManager.getPrimaryClipDescription())
                .thenReturn(clipData.getDescription());
        assertTrue(clipboard.hasFilenames());
        String[][] filenames = clipboard.getFilenames();
        assertEquals(1, filenames.length);
        assertEquals(2, filenames[0].length);
        assertEquals("content://tmp/test/file1.jpg", filenames[0][0]);
        assertEquals("", filenames[0][1]);

        clipData = createTwoFilesClipData();
        when(mMockClipboardManager.getPrimaryClip()).thenReturn(clipData);
        when(mMockClipboardManager.getPrimaryClipDescription())
                .thenReturn(clipData.getDescription());
        assertTrue(clipboard.hasFilenames());
        assertTwoFilesReturned(clipboard.getFilenames());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testClipboardGetFilenames_DefenseEnabled() {
        Clipboard clipboard = Clipboard.getInstance();
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(mMockClipboardManager);

        ClipData clipData = createTwoFilesClipData();
        when(mMockClipboardManager.getPrimaryClip()).thenReturn(clipData);
        when(mMockClipboardManager.getPrimaryClipDescription())
                .thenReturn(clipData.getDescription());

        // Allowed.
        ProviderInfo otherAppInfo = createProviderInfo("com.other.app", Process.myUid() + 1);
        when(mMockPm.resolveContentProvider(eq("tmp"), anyInt())).thenReturn(otherAppInfo);
        assertTrue(clipboard.hasFilenames());
        assertTwoFilesReturned(clipboard.getFilenames());

        // Rejected.
        ProviderInfo ownAppInfo = createProviderInfo(mPackageName, Process.myUid());
        when(mMockPm.resolveContentProvider(eq("tmp"), anyInt())).thenReturn(ownAppInfo);
        assertFalse(clipboard.hasFilenames());
        assertEquals(0, clipboard.getFilenames().length);
    }

    private static ProviderInfo createProviderInfo(String packageName, int uid) {
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.packageName = packageName;
        providerInfo.applicationInfo = new ApplicationInfo();
        providerInfo.applicationInfo.uid = uid;
        return providerInfo;
    }

    @Test
    public void testClipboardSetFilenames() {
        Clipboard clipboard = Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        ((ClipboardImpl) clipboard).overrideClipboardManagerForTesting(clipboardManager);

        String file1 = "content://tmp/test/file1.jpg";
        String file2 = "content://tmp/test/file2.txt";
        clipboard.setFilenames(new String[] {file1, file2});

        ArgumentCaptor<ClipData> clipCaptor = ArgumentCaptor.forClass(ClipData.class);
        verify(clipboardManager).setPrimaryClip(clipCaptor.capture());
        assertEquals(2, clipCaptor.getValue().getItemCount());
        assertEquals(file1, clipCaptor.getValue().getItemAt(0).getUri().toString());
        assertEquals(file2, clipCaptor.getValue().getItemAt(1).getUri().toString());
    }

    @Test
    public void testSetClipboardTextWithCustomData() {
        ClipboardImpl clipboard = (ClipboardImpl) Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        clipboard.overrideClipboardManagerForTesting(clipboardManager);

        Map<String, String> textData = new HashMap<>();
        textData.put(ClipDescription.MIMETYPE_TEXT_PLAIN, PLAIN_TEXT);
        textData.put(ClipDescription.MIMETYPE_TEXT_HTML, HTML_TEXT);
        final String customDataMimeType = ClipboardImpl.CHROME_WEB_CUSTOM_DATA_MIME_TYPE;
        final String customDataValue = "custom data";
        textData.put(customDataMimeType, customDataValue);

        clipboard.setClipboardText(textData);

        ArgumentCaptor<ClipData> clipCaptor = ArgumentCaptor.forClass(ClipData.class);
        verify(clipboardManager).setPrimaryClip(clipCaptor.capture());
        ClipData clipData = clipCaptor.getValue();
        assertNotNull(clipData);

        ClipDescription description = clipData.getDescription();
        PersistableBundle extras = description.getExtras();

        assertTrue(
                "Missing HTML MIME type",
                description.hasMimeType(ClipDescription.MIMETYPE_TEXT_HTML));
        assertTrue(
                "Missing custom MIME type: " + customDataMimeType,
                description.hasMimeType(customDataMimeType));

        assertEquals(PLAIN_TEXT, clipData.getItemAt(0).getText().toString());
        assertEquals(HTML_TEXT, clipData.getItemAt(0).getHtmlText());

        assertEquals(1, clipData.getItemCount());
        assertNotNull(extras);
        assertEquals(customDataValue, extras.getString(customDataMimeType));

        when(clipboardManager.getPrimaryClip()).thenReturn(clipData);
        when(clipboardManager.getPrimaryClipDescription()).thenReturn(description);
        assertEquals(customDataValue, clipboard.getCustomClipData(customDataMimeType));
    }

    @Test
    public void testSetClipboardTextPlainTextData() {
        ClipboardImpl clipboard = (ClipboardImpl) Clipboard.getInstance();
        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        clipboard.overrideClipboardManagerForTesting(clipboardManager);

        Map<String, String> textData = new HashMap<>();
        textData.put(ClipDescription.MIMETYPE_TEXT_PLAIN, PLAIN_TEXT);

        clipboard.setClipboardText(textData);

        ArgumentCaptor<ClipData> clipCaptor = ArgumentCaptor.forClass(ClipData.class);
        verify(clipboardManager).setPrimaryClip(clipCaptor.capture());
        ClipData clipData = clipCaptor.getValue();

        assertEquals(1, clipData.getItemCount());
        assertEquals(PLAIN_TEXT, clipData.getItemAt(0).getText().toString());
        assertNull(clipData.getItemAt(0).getHtmlText());
    }

    @Test
    @Config(shadows = ShadowToast.class)
    public void setTextWithNotification() {
        Clipboard.getInstance().setText("label", "text", false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(ShadowToast.getLatestToast());

        Clipboard.getInstance().setText("label", "text", true);
        RobolectricUtil.runAllBackgroundAndUi();
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.S_V2) {
            assertNotNull(ShadowToast.getLatestToast());
            assertTextFromLatestToast(R.string.copied);
        } else {
            assertNull(ShadowToast.getLatestToast());
        }
    }

    @Test
    @Config(shadows = ShadowToast.class)
    public void setImageWithNotification() {
        Clipboard.getInstance().setImageUri(mTempImageUri, false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(ShadowToast.getLatestToast());

        Clipboard.getInstance().setImageUri(mTempImageUri, true);
        RobolectricUtil.runAllBackgroundAndUi();
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.S_V2) {
            assertNotNull(ShadowToast.getLatestToast());
            assertTextFromLatestToast(R.string.image_copied);
        } else {
            assertNull(ShadowToast.getLatestToast());
        }
    }

    @Test
    @Config(shadows = ShadowToast.class)
    public void setImageWithFailedNotification() {
        Clipboard.getInstance().setImageUri(null, false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(ShadowToast.getLatestToast());
        assertTextFromLatestToast(R.string.copy_to_clipboard_failure_message);
    }

    @Test
    @EnableFeatures({UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT})
    public void testGetHtmlTextOversized() throws Exception {
        Context mockContext = Mockito.mock(Context.class);
        ContentResolver cr = Mockito.mock(ContentResolver.class);
        when(mockContext.getContentResolver()).thenReturn(cr);
        when(mockContext.getPackageManager()).thenReturn(mMockPm);
        ContextUtils.initApplicationContextForTests(mockContext);

        ClipboardManager clipboardManager = Mockito.mock(ClipboardManager.class);
        ClipboardImpl clipboard = new ClipboardImpl(clipboardManager);
        Clipboard.setInstanceForTesting(clipboard);

        Uri uri = Uri.parse("content://tmp/test/oversized.html");
        ClipDescription desc =
                new ClipDescription("label", new String[] {"text/html", "text/plain"});
        ClipData clipData = Mockito.mock(ClipData.class);
        when(clipData.getDescription()).thenReturn(desc);
        when(clipData.getItemCount()).thenReturn(1);

        ClipData.Item item = Mockito.mock(ClipData.Item.class);
        when(item.getHtmlText()).thenReturn(null);
        when(item.getText()).thenReturn("Huge Content");
        when(item.getUri()).thenReturn(uri);
        when(clipData.getItemAt(0)).thenReturn(item);

        when(clipboardManager.getPrimaryClip()).thenReturn(clipData);

        when(cr.getStreamTypes(uri, "text/html")).thenReturn(new String[] {"text/html"});
        AssetFileDescriptor assetFileDescriptor = Mockito.mock(AssetFileDescriptor.class);
        when(cr.openTypedAssetFileDescriptor(uri, "text/html", null))
                .thenReturn(assetFileDescriptor);

        final String oversizedHtml = "<html><body>Huge Content</body></html>";
        File file = File.createTempFile("oversized", "html");
        file.deleteOnExit();
        try (FileWriter writer = new FileWriter(file)) {
            writer.write(oversizedHtml);
        }
        when(assetFileDescriptor.createInputStream()).thenReturn(new FileInputStream(file));

        assertEquals(oversizedHtml, clipboard.getHTMLText());
    }

    @Test
    public void testSetClipboardTextCoercesPlainText() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);
        mClipboard.setClipboardText(
                Map.of(ClipDescription.MIMETYPE_TEXT_HTML, "<b>Hello World</b>"));

        verify(mMockClipboardManager).setPrimaryClip(mClipDataCaptor.capture());
        ClipData clipData = mClipDataCaptor.getValue();
        assertEquals("<b>Hello World</b>", clipData.getItemAt(0).getHtmlText());
        assertEquals("Hello World", clipData.getItemAt(0).getText().toString());
    }

    @Test
    @EnableFeatures({UiAndroidFeatures.CLIPBOARD_OVERSIZED_PAYLOAD_PROVIDER})
    public void testSetPrimaryClipOversizedFallbackHtmlOnly() {
        mockPrimaryClipTransactionTooLarge(1);

        mClipboard.setHTMLText(HTML_TEXT, PLAIN_TEXT);

        verify(mMockClipboardManager, Mockito.times(2)).setPrimaryClip(mClipDataCaptor.capture());

        // Second attempt has inline text and HTML stored in ClipboardTextDataProvider URI.
        ClipData secondClip = mClipDataCaptor.getAllValues().get(1);
        assertEquals(PLAIN_TEXT, secondClip.getItemAt(0).getText().toString());
        assertNull(secondClip.getItemAt(0).getHtmlText());
        assertNotNull(secondClip.getItemAt(0).getUri());
    }

    @Test
    @EnableFeatures({UiAndroidFeatures.CLIPBOARD_OVERSIZED_PAYLOAD_PROVIDER})
    public void testSetPrimaryClipOversizedFallbackBothToUri() {
        mockPrimaryClipTransactionTooLarge(2);

        mClipboard.setHTMLText(HTML_TEXT, PLAIN_TEXT);

        verify(mMockClipboardManager, Mockito.times(3)).setPrimaryClip(mClipDataCaptor.capture());

        // Third attempt has both text and HTML offloaded to ClipboardTextDataProvider URI.
        ClipData thirdClip = mClipDataCaptor.getAllValues().get(2);
        assertNull(thirdClip.getItemAt(0).getText());
        assertNull(thirdClip.getItemAt(0).getHtmlText());
        assertNotNull(thirdClip.getItemAt(0).getUri());
    }

    private void mockPrimaryClipTransactionTooLarge(int failureCount) {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);
        var stub = Mockito.doThrow(new RuntimeException(new TransactionTooLargeException()));
        for (int i = 1; i < failureCount; i++) {
            stub = stub.doThrow(new RuntimeException(new TransactionTooLargeException()));
        }
        stub.doNothing().when(mMockClipboardManager).setPrimaryClip(any(ClipData.class));
    }

    private static class FakeFileContentProvider extends ContentProvider {
        private final Set<Uri> mRegisteredUris;

        FakeFileContentProvider(Set<Uri> registeredUris) {
            mRegisteredUris = registeredUris;
        }

        @Override
        public boolean onCreate() {
            return true;
        }

        @Override
        public Cursor query(
                Uri uri,
                String[] projection,
                String selection,
                String[] selectionArgs,
                String sortOrder) {
            if (!mRegisteredUris.contains(uri)) return null;
            MatrixCursor cursor =
                    new MatrixCursor(
                            new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE});
            cursor.addRow(new Object[] {null, 0L});
            return cursor;
        }

        @Override
        public String getType(Uri uri) {
            return null;
        }

        @Override
        public Uri insert(Uri uri, ContentValues values) {
            return null;
        }

        @Override
        public int delete(Uri uri, String selection, String[] selectionArgs) {
            return 0;
        }

        @Override
        public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
            return 0;
        }
    }

    private void registerMockFileUri(String uriString) {
        Uri uri = Uri.parse(uriString);
        String authority = uri.getAuthority();
        mMockFileUris.add(uri);
        FakeFileContentProvider provider = new FakeFileContentProvider(mMockFileUris);
        ProviderInfo providerInfo = new ProviderInfo();
        int atIndex = authority.lastIndexOf('@');
        providerInfo.authority = atIndex == -1 ? authority : authority.substring(atIndex + 1);
        provider.attachInfo(mRealContext, providerInfo);
        ShadowContentResolver.registerProviderInternal(authority, provider);
    }

    private void assertTextFromLatestToast(@StringRes int strRes) {
        TextView textView = (TextView) ShadowToast.getLatestToast().getView();
        String actualText = textView == null ? "" : textView.getText().toString();

        assertEquals(
                "Text for toast shown does not match.",
                ContextUtils.getApplicationContext().getString(strRes),
                actualText);
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)
    public void testClipDataToHtmlText_ConfusedDeputy_AllowsLegitimateOwnAppUri() throws Exception {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);
        when(mMockContext.getContentResolver()).thenReturn(mMockContentResolver);

        // Setup a mock HTML payload and its ContentProvider URI.
        final String expectedHtml = "<b><p>Oversized HTML</p></b>";
        Uri legitimateUri = Uri.parse("content://" + mPackageName + "/oversized_html");

        when(mMockContentResolver.getStreamTypes(legitimateUri, MIMETYPE_TEXT_HTML))
                .thenReturn(new String[] {MIMETYPE_TEXT_HTML});
        when(mMockContentResolver.openTypedAssetFileDescriptor(
                        legitimateUri, MIMETYPE_TEXT_HTML, /* opts= */ null))
                .thenReturn(mMockAssetFileDescriptor);

        File tempFile = File.createTempFile("clipboard_test", ".html");
        tempFile.deleteOnExit();
        try (FileWriter writer = new FileWriter(tempFile)) {
            writer.write(expectedHtml);
        }
        when(mMockAssetFileDescriptor.createInputStream())
                .thenReturn(new FileInputStream(tempFile));

        // Setup last copied metadata for the URI.
        final long currentClipboardTimestamp = 123456789L;
        ClipboardTextDataProvider.storeLastCopiedMetadata(
                new ClipboardUriMetadata(legitimateUri, currentClipboardTimestamp));

        // Setup a clip description with the same timestamp.
        ClipDescription description =
                new ClipDescription("label", new String[] {MIMETYPE_TEXT_HTML});
        ClipDescription spyDescription = spy(description);
        when(spyDescription.getTimestamp()).thenReturn(currentClipboardTimestamp);

        ClipData clipData =
                new ClipData(spyDescription, new ClipData.Item(null, null, legitimateUri));
        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(spyDescription);

        assertEquals(expectedHtml, mClipboard.clipDataToHtmlText(clipData));
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_TEXT)
    public void testClipDataToHtmlText_ConfusedDeputy_RejectsOnTimestampMismatch() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);

        Uri uri = Uri.parse("content://" + mPackageName + "/oversized_html");
        final long originalTimestamp = 1000L;
        ClipboardTextDataProvider.storeLastCopiedMetadata(
                new ClipboardUriMetadata(uri, originalTimestamp));

        // Simulate a timestamp mismatch.
        final long newerClipboardTimestamp = 2000L;
        ClipDescription description =
                new ClipDescription("label", new String[] {MIMETYPE_TEXT_HTML});
        ClipDescription spyDescription = spy(description);
        when(spyDescription.getTimestamp()).thenReturn(newerClipboardTimestamp);

        ClipData clipData = new ClipData(spyDescription, new ClipData.Item(null, null, uri));
        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(spyDescription);

        assertNull(mClipboard.clipDataToHtmlText(clipData));
        assertNull(ClipboardTextDataProvider.getLastCopiedMetadata());
    }

    @Test
    @EnableFeatures({UiAndroidFeatures.CLIPBOARD_OVERSIZED_PAYLOAD_PROVIDER})
    public void testSetPrimaryClipOversizedOffloadsWebCustomData() {
        mockPrimaryClipTransactionTooLarge(1);

        assertTrue(
                mClipboard.setClipboardText(
                        Map.of(
                                MIMETYPE_TEXT_HTML,
                                HTML_TEXT,
                                CHROME_WEB_CUSTOM_DATA_MIME_TYPE,
                                "custom")));

        verify(mMockClipboardManager, Mockito.times(2)).setPrimaryClip(mClipDataCaptor.capture());
        ClipData clip = mClipDataCaptor.getValue();
        assertNull(clip.getItemAt(0).getHtmlText());
        assertNotNull(clip.getItemAt(0).getUri());
        assertFalse(
                clip.getDescription().getExtras().containsKey(CHROME_WEB_CUSTOM_DATA_MIME_TYPE));
    }

    @Test
    public void testOperationsDoNotThrowWhenClipboardManagerThrows() {
        mClipboard.overrideClipboardManagerForTesting(mMockClipboardManager);
        when(mMockClipboardManager.getPrimaryClipDescription()).thenThrow(new RuntimeException());
        when(mMockClipboardManager.getPrimaryClip()).thenThrow(new RuntimeException());
        doThrow(new RuntimeException()).when(mMockClipboardManager).setPrimaryClip(any());

        assertNull(mClipboard.getCoercedText());
        assertNull(mClipboard.getCustomClipData(CHROME_WEB_CUSTOM_DATA_MIME_TYPE));
        assertFalse(mClipboard.setClipboardText(Map.of(MIMETYPE_TEXT_HTML, HTML_TEXT)));
    }

    @Test
    public void testOnPrimaryClipChangedIgnoresPreExistingAndDuplicateClipTimestamps() {
        ClipboardJni.setInstanceForTesting(mMockClipboardNatives);
        long nativeClipboard = 0x1234L;
        long initialTimestamp = 1000L;
        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(mMockClipDescription);
        when(mMockClipDescription.getTimestamp()).thenReturn(initialTimestamp);
        when(mMockClipboardNatives.getLastModifiedTimeToJavaTime(nativeClipboard)).thenReturn(0L);

        ClipboardImpl clipboard = new ClipboardImpl(mMockClipboardManager);
        clipboard.setNativePtr(nativeClipboard);

        // A delayed callback (e.g., Android 12+ TextClassifier update) for the clip that was
        // already present when native attached must not spuriously bump the sequence number.
        clipboard.onPrimaryClipChanged();
        verify(mMockClipboardNatives, never()).getLastModifiedTimeToJavaTime(nativeClipboard);
        verify(mMockClipboardNatives, never()).clearLocalOnlyFormats(nativeClipboard);
        verify(mMockClipboardNatives, never()).onPrimaryClipChanged(nativeClipboard);

        // Regaining window focus still invalidates native when native's last-modified time lags
        // behind the clip timestamp.
        clipboard.onWindowFocusChanged(true);
        verify(mMockClipboardNatives).clearLocalOnlyFormats(nativeClipboard);
        verify(mMockClipboardNatives)
                .onPrimaryClipTimestampInvalidated(nativeClipboard, initialTimestamp);

        clearInvocations(mMockClipboardNatives);

        // A genuinely newer clip notifies native once; a duplicate callback with the same
        // timestamp is ignored even if native's last-modified time has not advanced.
        long newerTimestamp = 2000L;
        when(mMockClipDescription.getTimestamp()).thenReturn(newerTimestamp);
        clipboard.onPrimaryClipChanged();
        verify(mMockClipboardNatives).clearLocalOnlyFormats(nativeClipboard);
        verify(mMockClipboardNatives).onPrimaryClipChanged(nativeClipboard);

        clearInvocations(mMockClipboardNatives);

        clipboard.onPrimaryClipChanged();
        verify(mMockClipboardNatives, never()).getLastModifiedTimeToJavaTime(nativeClipboard);
        verify(mMockClipboardNatives, never()).clearLocalOnlyFormats(nativeClipboard);
        verify(mMockClipboardNatives, never()).onPrimaryClipChanged(nativeClipboard);
    }

    @Test
    public void testOnPrimaryClipChangedWithNullDescriptionNotifiesUnavailable() {
        ClipboardJni.setInstanceForTesting(mMockClipboardNatives);
        long nativeClipboard = 0x1234L;
        when(mMockClipboardNatives.getLastModifiedTimeToJavaTime(nativeClipboard))
                .thenReturn(1000L);

        ClipboardImpl clipboard = new ClipboardImpl(mMockClipboardManager);
        clipboard.setNativePtr(nativeClipboard);

        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(null);
        clipboard.onPrimaryClipChanged();
        verify(mMockClipboardNatives).onPrimaryClipUnavailable(nativeClipboard, true);
        verify(mMockClipboardNatives, never()).onPrimaryClipChanged(nativeClipboard);
        verify(mMockClipboardNatives, never()).clearLocalOnlyFormats(nativeClipboard);

        when(mMockClipboardManager.getPrimaryClipDescription()).thenReturn(mMockClipDescription);
        when(mMockClipDescription.getTimestamp()).thenReturn(1500L);
        clipboard.onWindowFocusChanged(true);
        verify(mMockClipboardNatives).clearLocalOnlyFormats(nativeClipboard);
        verify(mMockClipboardNatives).onPrimaryClipTimestampInvalidated(nativeClipboard, 1500L);
    }
}
