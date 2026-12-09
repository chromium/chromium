// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.ImageView;
import android.widget.TextView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentRecyclerViewAdapter.FuseboxAttachmentType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Unit tests for {@link FuseboxAttachmentViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxAttachmentViewBinderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Drawable mDrawable;
    @Mock private Tab mTab;

    private ActivityController<TestActivity> mActivityController;
    private FuseboxAttachmentView mView;
    private Context mContext;
    private FuseboxAttachmentViewBinder mBinder;
    private Bitmap mTabFavicon;
    private @Nullable
            PropertyModelChangeProcessor<PropertyModel, FuseboxAttachmentView, PropertyKey>
            mMcp;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        Activity activity = mActivityController.get();
        mView =
                (FuseboxAttachmentView)
                        LayoutInflater.from(activity)
                                .inflate(R.layout.fusebox_attachment_layout, /* root= */ null);
        mView.setLayoutParams(new LayoutParams(100, 100));
        var resourceProvider =
                new OmniboxResourceProvider(
                        activity, BrandedColorScheme.APP_DEFAULT, tab -> mTabFavicon);
        mBinder = new FuseboxAttachmentViewBinder(resourceProvider);
        mContext = mView.getContext();
    }

    @After
    public void tearDown() {
        if (mMcp != null) {
            mMcp.destroy();
            mMcp = null;
        }
        mActivityController.close();
    }

    private static PropertyModel buildModel(
            @FuseboxAttachmentType int type,
            @Nullable Drawable thumbnail,
            String title,
            @Nullable Tab tab,
            boolean isUploadComplete) {
        return new PropertyModel.Builder(FuseboxAttachmentProperties.ALL_KEYS)
                .with(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, isUploadComplete)
                .with(FuseboxAttachmentProperties.TAB, tab)
                .with(FuseboxAttachmentProperties.THUMBNAIL, thumbnail)
                .with(FuseboxAttachmentProperties.TITLE, title)
                .with(FuseboxAttachmentProperties.TYPE, type)
                .build();
    }

    private void bindModel(PropertyModel model) {
        bindModel(model, mView);
    }

    private void bindModel(PropertyModel model, FuseboxAttachmentView view) {
        if (mMcp != null) {
            mMcp.destroy();
        }
        mMcp = PropertyModelChangeProcessor.create(model, view, mBinder::bind);
    }

    private FuseboxAttachmentView inflateImageView() {
        FuseboxAttachmentView imageView =
                (FuseboxAttachmentView)
                        LayoutInflater.from(mActivityController.get())
                                .inflate(
                                        R.layout.fusebox_image_attachment_layout, /* root= */ null);
        imageView.setLayoutParams(new LayoutParams(100, 100));
        return imageView;
    }

    @Test
    public void testSetThumbnail() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "Test",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(model);
        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        assertEquals(mDrawable, imageView.getDrawable());
    }

    @Test
    public void testSetTitle_emptyString() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);
        TextView textView = mView.findViewById(R.id.attachment_title);
        bindModel(model);
        assertEquals(View.INVISIBLE, textView.getVisibility());
        model.set(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, true);
        assertEquals(View.VISIBLE, textView.getVisibility());
    }

    @Test
    public void testSetTitle() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "My Attachment",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(model);
        TextView textView = mView.findViewById(R.id.attachment_title);
        assertEquals("My Attachment", textView.getText());
    }

    @Test
    public void testSetTitle_startsComplete_titleShown() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "file name",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(model);
        TextView textView = mView.findViewById(R.id.attachment_title);
        assertEquals("file name", textView.getText());
        assertEquals(View.VISIBLE, textView.getVisibility());
    }

    @Test
    public void testSetDescription_withTitle() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "My Title",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(model);

        TextView title = mView.findViewById(R.id.attachment_title);
        assertEquals("My Title", title.getText());
    }

    @Test
    public void testSetThumbnail_fallbackWhenNull() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL,
                        /* thumbnail= */ null,
                        "Test",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(model);
        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        assertNotNull(imageView.getDrawable());
    }

    @Test
    public void testUploadPending() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "Test",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);
        bindModel(model);

        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        View spinner = mView.findViewById(R.id.attachment_spinner);
        TextView textView = mView.findViewById(R.id.attachment_title);

        assertEquals(View.INVISIBLE, imageView.getVisibility());
        assertEquals(View.VISIBLE, spinner.getVisibility());
        assertEquals(View.INVISIBLE, textView.getVisibility());

        model.set(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, true);

        assertEquals(View.GONE, spinner.getVisibility());
        assertEquals(View.VISIBLE, imageView.getVisibility());
        assertEquals(View.VISIBLE, textView.getVisibility());
    }

    @Test
    public void testWidthDoesNotChangeDuringUpload() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "A title that should certainly be longer than the max attachment chip title"
                                + " width",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);
        bindModel(model);

        mView.setLayoutParams(
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        mView.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
        int initialWidth = mView.getMeasuredWidth();

        model.set(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, true);

        mView.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
        int finalWidth = mView.getMeasuredWidth();

        assertEquals(initialWidth, finalWidth);
    }

    @Test
    public void testSuggestedTab_noSpinner() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_TAB,
                        /* thumbnail= */ null,
                        "Title",
                        mTab,
                        /* isUploadComplete= */ true);
        bindModel(model);

        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        View spinner = mView.findViewById(R.id.attachment_spinner);

        assertEquals(View.VISIBLE, imageView.getVisibility());
        assertEquals(View.GONE, spinner.getVisibility());
    }

    @Test
    public void testTabUploadComplete_refreshesLoadedFavicon() {
        mTabFavicon = null;
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_TAB,
                        /* thumbnail= */ null,
                        "Title",
                        mTab,
                        /* isUploadComplete= */ false);
        bindModel(model);

        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        assertEquals(View.INVISIBLE, imageView.getVisibility());
        assertNull(imageView.getDrawable());

        Bitmap loadedFavicon = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        mTabFavicon = loadedFavicon;
        model.set(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, true);

        assertEquals(View.VISIBLE, imageView.getVisibility());
        Drawable updated = imageView.getDrawable();
        assertTrue(updated instanceof BitmapDrawable);
        assertNotEquals(R.drawable.ic_globe_24dp, shadowOf(updated).getCreatedFromResId());
    }

    @Test
    public void testColorScheme_skipsThumbnailWhilePendingAndUpdatesWhenComplete() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "File",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);
        bindModel(model);

        ImageView imageView = mView.findViewById(R.id.attachment_thumbnail);
        model.set(FuseboxAttachmentProperties.COLOR_SCHEME, BrandedColorScheme.INCOGNITO);
        assertNull(imageView.getDrawable());

        model.set(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE, true);
        assertNotNull(imageView.getDrawable());

        model.set(FuseboxAttachmentProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT);
        assertNotNull(imageView.getDrawable());
    }

    @Test
    public void testGetThumbnailDrawable_File_ReturnsPaperclipIcon() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "File",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertNotNull(thumbnail);
        assertEquals(R.drawable.ic_attach_file_24dp, shadowOf(thumbnail).getCreatedFromResId());
    }

    @Test
    public void testGetThumbnailDrawable_ImageWithThumb_ReturnsThumb() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "Image",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertEquals(mDrawable, thumbnail);
    }

    @Test
    public void testGetThumbnailDrawable_ImageNoThumb_ReturnsNull() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        /* thumbnail= */ null,
                        "Image",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertNull(thumbnail);
    }

    @Test
    public void testGetThumbnailDrawable_Pdf_ReturnsPdfIcon() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_PDF,
                        /* thumbnail= */ null,
                        "Pdf",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertNotNull(thumbnail);
        assertEquals(R.drawable.ic_attach_pdf_24dp, shadowOf(thumbnail).getCreatedFromResId());
    }

    @Test
    public void testGetThumbnailDrawable_TabWithFavicon_ReturnsFavicon() {
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        mTabFavicon = bitmap;
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_TAB,
                        /* thumbnail= */ null,
                        "Title",
                        mTab,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertTrue(thumbnail instanceof BitmapDrawable);
        assertSame(bitmap, ((BitmapDrawable) thumbnail).getBitmap());
    }

    @Test
    public void testGetThumbnailDrawable_TabNoFavicon_ReturnsGlobeIcon() {
        mTabFavicon = null;
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_TAB,
                        /* thumbnail= */ null,
                        "Title",
                        mTab,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertNotNull(thumbnail);
        assertEquals(R.drawable.ic_globe_24dp, shadowOf(thumbnail).getCreatedFromResId());
    }

    @Test
    public void testGetThumbnailDrawable_Drive_ReturnsThumb() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_DRIVE,
                        mDrawable,
                        "Test Doc",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);

        Drawable thumbnail = mBinder.getThumbnailDrawable(model, mContext);

        assertEquals(mDrawable, thumbnail);
    }

    @Test
    public void testRemoveButtonContentDescription_pdfWithTitle() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_PDF,
                        /* thumbnail= */ null,
                        "  report.pdf  ",
                        /* tab= */ null,
                        /* isUploadComplete= */ false);
        bindModel(model);

        assertEquals(
                mContext.getString(R.string.acc_remove_attachment_with_title, "report.pdf"),
                mView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_tabWithTitle() {
        PropertyModel model =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_TAB,
                        /* thumbnail= */ null,
                        "Wikipedia",
                        mTab,
                        /* isUploadComplete= */ true);
        bindModel(model);

        assertEquals(
                mContext.getString(R.string.acc_remove_attachment_with_title, "Wikipedia"),
                mView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_emptyOrBlankTitle_fallsBackToGeneric() {
        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "",
                        /* tab= */ null,
                        /* isUploadComplete= */ true));
        assertEquals(
                mContext.getString(R.string.acc_remove_attachment),
                mView.getRemoveButton().getContentDescription());

        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "   ",
                        /* tab= */ null,
                        /* isUploadComplete= */ true));
        assertEquals(
                mContext.getString(R.string.acc_remove_attachment),
                mView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_imageWithTitle() {
        FuseboxAttachmentView imageView = inflateImageView();
        PropertyModel galleryModel =
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "photo.jpg",
                        /* tab= */ null,
                        /* isUploadComplete= */ true);
        bindModel(galleryModel, imageView);

        assertEquals(
                mContext.getString(R.string.acc_remove_attachment_with_title, "photo.jpg"),
                imageView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_imageEmptyOrBlankTitle_fallsBackToImageLabel() {
        FuseboxAttachmentView imageView = inflateImageView();
        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "   ",
                        /* tab= */ null,
                        /* isUploadComplete= */ true),
                imageView);
        assertEquals(
                mContext.getString(R.string.acc_remove_image_attachment),
                imageView.getRemoveButton().getContentDescription());

        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL,
                        /* thumbnail= */ null,
                        "   ",
                        /* tab= */ null,
                        /* isUploadComplete= */ true));
        assertEquals(
                mContext.getString(R.string.acc_remove_image_attachment),
                mView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_recycledFileViewResetsToFallback() {
        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "report.pdf",
                        /* tab= */ null,
                        /* isUploadComplete= */ true));
        assertEquals(
                mContext.getString(R.string.acc_remove_attachment_with_title, "report.pdf"),
                mView.getRemoveButton().getContentDescription());

        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_FILE,
                        /* thumbnail= */ null,
                        "",
                        /* tab= */ null,
                        /* isUploadComplete= */ true));
        assertEquals(
                mContext.getString(R.string.acc_remove_attachment),
                mView.getRemoveButton().getContentDescription());
    }

    @Test
    public void testRemoveButtonContentDescription_recycledImageViewResetsToFallback() {
        FuseboxAttachmentView imageView = inflateImageView();
        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "photo.jpg",
                        /* tab= */ null,
                        /* isUploadComplete= */ true),
                imageView);
        assertEquals(
                mContext.getString(R.string.acc_remove_attachment_with_title, "photo.jpg"),
                imageView.getRemoveButton().getContentDescription());

        bindModel(
                buildModel(
                        FuseboxAttachmentType.ATTACHMENT_IMAGE,
                        mDrawable,
                        "",
                        /* tab= */ null,
                        /* isUploadComplete= */ true),
                imageView);
        assertEquals(
                mContext.getString(R.string.acc_remove_image_attachment),
                imageView.getRemoveButton().getContentDescription());
    }
}
