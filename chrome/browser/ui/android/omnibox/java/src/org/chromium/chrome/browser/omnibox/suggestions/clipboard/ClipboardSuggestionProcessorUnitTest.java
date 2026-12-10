// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.clipboard;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.view.ContextThemeWrapper;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.UrlBarEditingTextStateProvider;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxImageSupplier;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteUIContext;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionHost;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties;
import org.chromium.chrome.browser.omnibox.suggestions.basic.BasicSuggestionProcessor.BookmarkState;
import org.chromium.chrome.browser.omnibox.suggestions.basic.SuggestionViewProperties;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.ByteArrayOutputStream;
import java.util.function.Supplier;

/** Tests for {@link ClipboardSuggestionProcessor}. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ClipboardSuggestionProcessorUnitTest {
    private static final GURL TEST_URL = JUnitTestGURLs.EXAMPLE_URL;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SuggestionHost mSuggestionHost;
    @Mock private OmniboxImageSupplier mImageSupplier;
    @Mock private UrlBarEditingTextStateProvider mTextProvider;
    @Mock private Supplier<Tab> mTabSupplier;
    @Mock private Supplier<ShareDelegate> mShareDelegateSupplier;
    @Mock private BookmarkState mBookmarkState;
    @Mock private OmniboxActionDelegate mActionDelegate;

    private final AutocompleteInput mInput = new AutocompleteInput();
    private Context mContext;
    private ClipboardSuggestionProcessor mProcessor;
    private AutocompleteMatch mSuggestion;
    private PropertyModel mModel;
    private Bitmap mBitmap;
    private OmniboxResourceProvider mResourceProvider;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mBitmap = Bitmap.createBitmap(10, 5, Bitmap.Config.ARGB_8888);
        mResourceProvider = new OmniboxResourceProvider(mContext, BrandedColorScheme.APP_DEFAULT);

        AutocompleteUIContext uiContext =
                new AutocompleteUIContext(
                        mContext,
                        mResourceProvider,
                        mSuggestionHost,
                        mTextProvider,
                        mImageSupplier,
                        mBookmarkState,
                        mTabSupplier,
                        mShareDelegateSupplier,
                        ObservableSuppliers.createNonNull(ControlsPosition.TOP),
                        mActionDelegate);
        mProcessor = new ClipboardSuggestionProcessor(uiContext);
    }

    /** Create clipboard suggestion for test, and click the reveal button. */
    private void createClipboardSuggestionAndClickReveal(int type, GURL url) {
        createClipboardSuggestion(type, url, null);

        // Click reveal button
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
    }

    /** Create clipboard suggestion for test, and click the reveal button. */
    private void createClipboardSuggestionAndClickReveal(
            int type, GURL url, byte[] clipboardImageData) {
        createClipboardSuggestion(type, url, clipboardImageData);

        // Click reveal button
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
    }

    /** Create clipboard suggestion for test. */
    private void createClipboardSuggestion(int type, GURL url) {
        createClipboardSuggestion(type, url, null);
    }

    /** Create clipboard suggestion for test. */
    private void createClipboardSuggestion(int type, GURL url, byte[] clipboardImageData) {
        mSuggestion =
                AutocompleteMatchBuilder.searchWithType(type)
                        .setIsSearch(type != OmniboxSuggestionType.CLIPBOARD_URL)
                        .setUrl(url)
                        .setClipboardImageData(clipboardImageData)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
    }

    private byte[] createPngBytes(int width, int height) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        assertTrue(bitmap.compress(Bitmap.CompressFormat.PNG, 100, baos));
        return baos.toByteArray();
    }

    @Test
    public void clipboardSuggestion_identifyUrlSuggestion() {
        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_URL, GURL.emptyGURL());
        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.URL,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
        assertEquals(0, mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));

        mSuggestion =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.CLIPBOARD_URL)
                        .setIsSearch(false)
                        .setUrl(TEST_URL)
                        .setDisplayText("https://www.example.com/some/path")
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        assertEquals(
                "https://www.example.com".length(),
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_TEXT, GURL.emptyGURL());
        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
        assertEquals(0, mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL());
        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
        assertEquals(0, mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
    }

    @Test
    public void clipboardSuggestion_showsFaviconWhenAvailable() {
        final ArgumentCaptor<Callback<Drawable>> callback = MockitoHelper.callbackCaptor();
        createClipboardSuggestionAndClickReveal(OmniboxSuggestionType.CLIPBOARD_URL, TEST_URL);
        OmniboxDrawableState icon1 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon1);

        verify(mImageSupplier).fetchFavicon(eq(TEST_URL), callback.capture());
        callback.getValue().onResult(new BitmapDrawable(mContext.getResources(), mBitmap));
        OmniboxDrawableState icon2 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon2);

        assertNotEquals(icon1, icon2);
        assertEquals(mBitmap, ((BitmapDrawable) icon2.drawable).getBitmap());
    }

    @Test
    public void clipboardSuggestion_showsFallbackIconWhenNoFaviconIsAvailable() {
        final ArgumentCaptor<Callback<Drawable>> callback = MockitoHelper.callbackCaptor();
        createClipboardSuggestionAndClickReveal(OmniboxSuggestionType.CLIPBOARD_URL, TEST_URL);
        OmniboxDrawableState icon1 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon1);

        verify(mImageSupplier).fetchFavicon(eq(TEST_URL), callback.capture());
        callback.getValue().onResult(null);
        OmniboxDrawableState icon2 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon2);

        assertEquals(icon1, icon2);
    }

    @Test
    public void clipboardSuggestion_showsThumbnailWhenAvailable() {
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        assertTrue(mBitmap.compress(Bitmap.CompressFormat.PNG, 100, baos));
        byte[] bitmapData = baos.toByteArray();
        createClipboardSuggestionAndClickReveal(
                OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL(), bitmapData);
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);

        // Since |icon| is Bitmap -> PNG -> Bitmap, the image changed, we just check the size to
        // make sure they are same.
        assertEquals(mBitmap.getWidth(), ((BitmapDrawable) icon.drawable).getBitmap().getWidth());
        assertEquals(mBitmap.getHeight(), ((BitmapDrawable) icon.drawable).getBitmap().getHeight());
    }

    @Test
    public void clipboardSuggestion_thumbnailShouldResizeIfTooLarge() {
        int size =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_suggestion_decoration_image_size);

        Bitmap largeBitmap = Bitmap.createBitmap(size * 2, size * 2, Bitmap.Config.ARGB_8888);
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        assertTrue(largeBitmap.compress(Bitmap.CompressFormat.PNG, 100, baos));
        byte[] bitmapData = baos.toByteArray();
        createClipboardSuggestionAndClickReveal(
                OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL(), bitmapData);
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);

        assertEquals(size, ((BitmapDrawable) icon.drawable).getBitmap().getWidth());
        assertEquals(size, ((BitmapDrawable) icon.drawable).getBitmap().getHeight());
    }

    @Test
    public void clipboardSuggestion_thumbnailShouldResizeNonPowerOfTwo() {
        int size =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_suggestion_decoration_image_size);

        createClipboardSuggestionAndClickReveal(
                OmniboxSuggestionType.CLIPBOARD_IMAGE,
                GURL.emptyGURL(),
                createPngBytes(size * 3, size * 3));
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);

        Bitmap resultBitmap = ((BitmapDrawable) icon.drawable).getBitmap();
        assertEquals(size, resultBitmap.getWidth());
        assertEquals(size, resultBitmap.getHeight());
    }

    @Test
    public void clipboardSuggestion_thumbnailShouldResizeNonSquare() {
        int size =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_suggestion_decoration_image_size);

        createClipboardSuggestionAndClickReveal(
                OmniboxSuggestionType.CLIPBOARD_IMAGE,
                GURL.emptyGURL(),
                createPngBytes(size * 4, size * 2));
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);

        Bitmap resultBitmap = ((BitmapDrawable) icon.drawable).getBitmap();
        assertEquals(size, resultBitmap.getWidth());
        assertEquals(size / 2, resultBitmap.getHeight());
    }

    @Test
    public void clipboardSuggestion_invalidImageDataShowsFallbackIcon() {
        createClipboardSuggestion(
                OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL(), new byte[] {1, 2, 3, 4});
        OmniboxDrawableState fallbackIcon = mModel.get(BaseSuggestionViewProperties.ICON);

        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        assertEquals(fallbackIcon, mModel.get(BaseSuggestionViewProperties.ICON));
    }

    @Test
    public void clipboardSuggestion_revealButton() {
        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_URL, GURL.emptyGURL());
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_TEXT, GURL.emptyGURL());
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL());
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
    }

    @Test
    public void clipboardSuggestion_noContentByDefault() {
        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_URL, GURL.emptyGURL());
        SuggestionSpannable textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_TEXT, GURL.emptyGURL());
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL());
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());
    }

    @Test
    public void clipboardSuggestion_revealAndConcealButton() {
        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_URL, GURL.emptyGURL());
        SuggestionSpannable textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        // Click reveal button
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertNotEquals(0, textLine2.length());

        // Click conceal button
        mProcessor.concealButtonClickHandler(mSuggestion, mModel);
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_TEXT, GURL.emptyGURL());
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        // Click reveal button
        mProcessor.revealButtonClickHandler(mSuggestion, mModel);
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertNotEquals(0, textLine2.length());

        // Click conceal button
        mProcessor.concealButtonClickHandler(mSuggestion, mModel);
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());

        createClipboardSuggestion(OmniboxSuggestionType.CLIPBOARD_IMAGE, GURL.emptyGURL());
        textLine2 = mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT);
        assertEquals(0, textLine2.length());
        // Image suggestions never have content in the text line 2.
    }
}
