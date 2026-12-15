// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.hamcrest.Matchers.instanceOf;
import static org.hamcrest.Matchers.is;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.base.test.util.CriteriaHelper.pollUiThread;
import static org.chromium.chrome.browser.autofill.AutofillTestHelper.createClickActionWithFlags;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ITEM_COLLECTION_INFO;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.ON_CLICK_LISTENER;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.CredentialProperties.SHOW_SUBMIT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.MANAGE_BUTTON_TEXT;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.ON_CLICK_HYBRID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.ON_CLICK_MANAGE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties.SHOW_HYBRID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.IMAGE_DRAWABLE_ID;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.SUBTITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties.TITLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.SHEET_ITEMS;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.VISIBLE;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_CREDENTIAL;
import static org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties.WEBAUTHN_ITEM_COLLECTION_INFO;

import static java.util.Arrays.asList;

import android.text.method.PasswordTransformationMethod;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.PayloadCallbackHelper;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.password_manager.GetLoginMatchType;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.FooterProperties;
import org.chromium.chrome.browser.touch_to_fill.TouchToFillPasswordManagerProperties.HeaderProperties;
import org.chromium.chrome.browser.touch_to_fill.common.FillableItemCollectionInfo;
import org.chromium.chrome.browser.touch_to_fill.data.Credential;
import org.chromium.chrome.browser.touch_to_fill.data.WebauthnCredential;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.webauthn.cred_man.CredManSupportProvider;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.atomic.AtomicBoolean;

/**
 * View tests for the Touch To Fill component ensure that model changes are reflected in the sheet.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@DisableFeatures(ChromeFeatureList.BOTTOM_SHEET_ON_DESKTOP_WINDOWING)
public class TouchToFillPasswordManagerViewTest {
    private static final Credential ANA =
            new Credential.Builder()
                    .setUsername("Ana")
                    .setPassword("S3cr3t")
                    .setFormattedUsername("Ana")
                    .setOriginUrl("")
                    .setDisplayName("example.xyz")
                    .setMatchType(GetLoginMatchType.EXACT)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential NO_ONE =
            new Credential.Builder()
                    .setUsername("")
                    .setPassword("***")
                    .setFormattedUsername("No Username")
                    .setOriginUrl("m.example.xyz")
                    .setDisplayName("m.example.xyz")
                    .setMatchType(GetLoginMatchType.PSL)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential BOB =
            new Credential.Builder()
                    .setUsername("Bob")
                    .setPassword("***")
                    .setFormattedUsername("Bob")
                    .setOriginUrl("mobile.example.xyz")
                    .setDisplayName("mobile.example.xyz")
                    .setMatchType(GetLoginMatchType.PSL)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final WebauthnCredential CAM =
            new WebauthnCredential("example.net", new byte[] {1}, new byte[] {2}, "Cam");
    private static final Credential NIK =
            new Credential.Builder()
                    .setUsername("Nik")
                    .setPassword("***")
                    .setFormattedUsername("Nik")
                    .setOriginUrl("group.xyz")
                    .setDisplayName("group.xyz")
                    .setMatchType(GetLoginMatchType.AFFILIATED)
                    .setLastUsedMsSinceEpoch(0)
                    .build();
    private static final Credential NIK_BACKUP =
            new Credential.Builder()
                    .setUsername("Nik")
                    .setPassword("***")
                    .setFormattedUsername("Nik")
                    .setOriginUrl("group.xyz")
                    .setDisplayName("group.xyz")
                    .setMatchType(GetLoginMatchType.AFFILIATED)
                    .setLastUsedMsSinceEpoch(0)
                    .setIsBackupCredential(true)
                    .build();

    @Rule
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private final AtomicBoolean mManageButtonClicked = new AtomicBoolean(false);
    private final AtomicBoolean mHybridButtonClicked = new AtomicBoolean(false);
    private final AtomicBoolean mMorePasskeysClicked = new AtomicBoolean(false);
    private final PayloadCallbackHelper<Integer> mDismissHandler = new PayloadCallbackHelper<>();
    private final PayloadCallbackHelper<Credential> mCredentialCallback =
            new PayloadCallbackHelper<>();
    private final FillableItemCollectionInfo mItemCollectionInfo =
            new FillableItemCollectionInfo(1, 1);

    private PropertyModel mModel;
    private TouchToFillPasswordManagerView mTouchToFillView;
    private BottomSheetController mBottomSheetController;
    private BottomSheetTestSupport mSheetTestSupport;
    private WebPageStation mPage;

    @Before
    public void setUp() throws InterruptedException {
        mPage = mActivityTestRule.startOnBlankPage();
        mBottomSheetController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
        mSheetTestSupport = new BottomSheetTestSupport(mBottomSheetController);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel =
                            TouchToFillPasswordManagerProperties.createDefaultModel(
                                    mDismissHandler::notifyCalled);
                    mTouchToFillView =
                            new TouchToFillPasswordManagerView(
                                    getActivity(), mBottomSheetController);
                    TouchToFillPasswordManagerCoordinator.setUpModelChangeProcessors(
                            mModel, mTouchToFillView);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThread(
                () -> {
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(false);
                });
    }

    @Test
    @MediumTest
    public void testInitializesHomeScreen() {
        assertNotNull(mTouchToFillView.getSheetItemListView());
        assertNotNull(mTouchToFillView.getSheetItemListView().getAdapter());
    }

    @Test
    @MediumTest
    public void testUsesBuiltInHandlebar() {
        assertTrue(mTouchToFillView.showHandlebar());

        ViewGroup contentView = (ViewGroup) mTouchToFillView.getContentView();
        assertEquals(1, contentView.getChildCount());
        RecyclerView sheetItemList = mTouchToFillView.getSheetItemListView();
        assertEquals(sheetItemList, contentView.getChildAt(0));
        MarginLayoutParams listParams = (MarginLayoutParams) sheetItemList.getLayoutParams();
        assertEquals(
                getActivity()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.ttf_drag_handlebar_margin),
                listParams.topMargin);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        View handlebar = getActivity().findViewById(R.id.handlebar);
        assertNotNull(handlebar);
        assertEquals(View.VISIBLE, handlebar.getVisibility());
        int handlebarHeight = handlebar.getMeasuredHeight();
        assertTrue(handlebarHeight > 0);
        View contentContainer = getActivity().findViewById(R.id.bottom_sheet_content);
        MarginLayoutParams containerParams =
                (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(handlebarHeight, containerParams.topMargin);
    }

    @Test
    @MediumTest
    public void testVisibilityChangedByModel() {
        // After setting the visibility to true, the view should exist and be visible.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        assertThat(mTouchToFillView.getContentView().isShown(), is(true));

        // After hiding the view, the view should still exist but be invisible.
        ThreadUtils.runOnUiThreadBlocking(() -> mModel.set(VISIBLE, false));
        pollUiThread(() -> getBottomSheetState() == BottomSheetController.SheetState.HIDDEN);
        assertThat(mTouchToFillView.getContentView().isShown(), is(false));
    }

    @Test
    @MediumTest
    public void testTitlePropagatesToView() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    TITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_uniform_title))
                                                            .with(
                                                                    SUBTITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_subtitle_submission,
                                                                                    "www.example.org"))
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView title =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_title);

        assertThat(
                title.getText(),
                is(getActivity().getString(R.string.touch_to_fill_sheet_uniform_title)));
    }

    @Test
    @MediumTest
    public void testManageButtonTextPropagatesToView() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    TITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_uniform_title))
                                                            .with(
                                                                    SUBTITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_subtitle_submission,
                                                                                    "www.example.org"))
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView manageButtonText =
                mTouchToFillView
                        .getContentView()
                        .findViewById(R.id.touch_to_fill_sheet_manage_passwords);

        assertThat(
                manageButtonText.getText(),
                is(getActivity().getString(R.string.manage_passwords_and_passkeys)));
    }

    @Test
    @MediumTest
    public void testSecureSubtitleUrlDisplayed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(SUBTITLE, "www.example.org")
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView subtitle =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_subtitle);

        assertThat(subtitle.getText().toString(), is("www.example.org"));
    }

    @Test
    @MediumTest
    public void testNonSecureSubtitleUrlDisplayed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    SUBTITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_subtitle_not_secure,
                                                                                    "m.example.org"))
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView subtitle =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_subtitle);

        assertThat(subtitle.getText().toString(), is("m.example.org (not secure)"));
    }

    @Test
    @MediumTest
    public void testSubmissionSubtitleUrlDisplayed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    SUBTITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_subtitle_submission,
                                                                                    "m.example.org"))
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView subtitle =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_subtitle);

        assertThat(subtitle.getText().toString(), is("You'll sign in to m.example.org"));
    }

    @Test
    @MediumTest
    public void testNonSecureSubmissionSubtitleUrlDisplayed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    SUBTITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_subtitle_insecure_submission,
                                                                                    "m.example.org"))
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView subtitle =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_subtitle);

        assertThat(
                subtitle.getText().toString(), is("You'll sign in to m.example.org (not secure)"));
    }

    @Test
    @MediumTest
    public void testSubtitleWithMarkupDisplayedAsText() {
        String subtitleWithMarkup = "You'll sign in to about:blank#<br><b>login.example.org</b>";
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel header =
                            new PropertyModel.Builder(HeaderProperties.ALL_KEYS)
                                    .with(SUBTITLE, subtitleWithMarkup)
                                    .with(
                                            IMAGE_DRAWABLE_ID,
                                            R.drawable.touch_to_fill_default_header_image)
                                    .build();
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    header),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView subtitle =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_sheet_subtitle);

        assertThat(subtitle.getText().toString(), is(subtitleWithMarkup));
    }

    @Test
    @MediumTest
    public void testCredentialsChangedByModel() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS).add(buildCredentialItem(ANA, mItemCollectionInfo));
                    mTouchToFillView.setVisible(true);
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(NO_ONE, mItemCollectionInfo),
                                            buildCredentialItem(BOB, mItemCollectionInfo),
                                            buildCredentialItem(NIK, mItemCollectionInfo)));
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        pollUiThread(() -> Criteria.checkThat(getCredentials().getChildCount(), is(4)));

        assertThat(getCredentialOriginAt(0).getVisibility(), is(View.GONE));
        assertThat(getCredentialNameAt(0).getText(), is(ANA.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(0).getText(), is(ANA.getPassword()));
        assertThat(
                getCredentialPasswordOrContextAt(0).getTransformationMethod(),
                instanceOf(PasswordTransformationMethod.class));
        assertThat(getCredentialOriginAt(1).getVisibility(), is(View.VISIBLE));
        assertThat(getCredentialOriginAt(1).getText(), is("m.example.xyz"));
        assertThat(getCredentialNameAt(1).getText(), is(NO_ONE.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(1).getText(), is(NO_ONE.getPassword()));
        assertThat(
                getCredentialPasswordOrContextAt(1).getTransformationMethod(),
                instanceOf(PasswordTransformationMethod.class));
        assertThat(getCredentialOriginAt(2).getVisibility(), is(View.VISIBLE));
        assertThat(getCredentialOriginAt(2).getText(), is("mobile.example.xyz"));
        assertThat(getCredentialNameAt(2).getText(), is(BOB.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(2).getText(), is(BOB.getPassword()));
        assertThat(
                getCredentialPasswordOrContextAt(2).getTransformationMethod(),
                instanceOf(PasswordTransformationMethod.class));
        assertThat(getCredentialOriginAt(3).getVisibility(), is(View.VISIBLE));
        assertThat(getCredentialOriginAt(3).getText(), is("group.xyz"));
        assertThat(getCredentialNameAt(3).getText(), is(NIK.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(3).getText(), is(NIK.getPassword()));
        assertThat(
                getCredentialPasswordOrContextAt(3).getTransformationMethod(),
                instanceOf(PasswordTransformationMethod.class));
    }

    @Test
    @MediumTest
    @DisabledTest(message = "b/516254354 the test is flaky.")
    public void testCredentialsAreClickable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));

        TouchCommon.singleClickView(getCredentials().getChildAt(0));

        assertThat(mCredentialCallback.getOnlyPayloadBlocking(), is(ANA));
    }

    @Test
    @MediumTest
    public void testSingleCredentialHasClickableButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, false),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        assertNotNull(getCredentials().getChildAt(1));

        TouchCommon.singleClickView(getCredentials().getChildAt(1));

        assertThat(mCredentialCallback.getOnlyPayloadBlocking(), is(ANA));
    }

    @Test
    @MediumTest
    @DisableFeatures({ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID})
    public void testCredentialClicksThroughObscuringSurfacesAreProcessed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, false),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        assertNotNull(getCredentials().getChildAt(1));

        waitForView(withId(R.id.username))
                .performViewAction(createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        assertThat(mCredentialCallback.getOnlyPayloadBlocking(), is(ANA));
    }

    @Test
    @MediumTest
    @DisableFeatures({ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID})
    public void testButtonClicksThroughObscuringSurfacesAreProcessed() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, false),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        assertNotNull(getCredentials().getChildAt(1));

        waitForView(withId(R.id.touch_to_fill_button_title))
                .performViewAction(createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        assertThat(mCredentialCallback.getOnlyPayloadBlocking(), is(ANA));
    }

    @Test
    @MediumTest
    @EnableFeatures({ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID})
    public void testClicksThroughObscuringSurfacesAreIgnoredWhenFeatureIsEnabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, false),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        assertNotNull(getCredentials().getChildAt(1));

        waitForView(withId(R.id.username))
                .performViewAction(createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        waitForView(withId(R.id.username))
                .performViewAction(
                        createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED));
        waitForView(withId(R.id.touch_to_fill_button_title))
                .performViewAction(createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        waitForView(withId(R.id.touch_to_fill_button_title))
                .performViewAction(
                        createClickActionWithFlags(MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED));
        assertThat(mCredentialCallback.getCallCount(), is(0));
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288483
    public void testButtonTitleWithoutAutoSubmission() {
        final boolean showSubmitButton = false;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, showSubmitButton),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        TextView title =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_button_title);

        assertThat(title.getText(), is(getActivity().getString(R.string.touch_to_fill_continue)));
    }

    @Test
    @MediumTest
    public void testButtonTitle() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        TextView title =
                mTouchToFillView.getContentView().findViewById(R.id.touch_to_fill_button_title);

        assertThat(title.getText(), is(getActivity().getString(R.string.touch_to_fill_signin)));
    }

    @Test
    @MediumTest
    public void testManagePasswordsIsClickable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // Swipe the sheet up to it's full state.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mSheetTestSupport.setSheetState(SheetState.FULL, false));

        TextView manageButton =
                mTouchToFillView
                        .getContentView()
                        .findViewById(R.id.touch_to_fill_sheet_manage_passwords);
        TouchCommon.singleClickView(manageButton);

        pollUiThread(mManageButtonClicked::get);
    }

    @Test
    @MediumTest
    public void testDismissesWhenHidden() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        ThreadUtils.runOnUiThreadBlocking(() -> mModel.set(VISIBLE, false));
        pollUiThread(() -> getBottomSheetState() == BottomSheetController.SheetState.HIDDEN);
        assertThat(
                mDismissHandler.getOnlyPayloadBlocking(),
                is(BottomSheetController.StateChangeReason.NONE));
    }

    @Test
    @MediumTest
    public void testPasswordCredentialAccessibilityDescription() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(
                                                    ANA, new FillableItemCollectionInfo(1, 1)),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        String label =
                getActivity()
                        .getString(
                                R.string
                                        .touch_to_fill_password_credential_accessibility_description_with_url,
                                ANA.getFormattedUsername(),
                                ANA.getDisplayName());
        assertEquals(
                getCredentials().getChildAt(0).getContentDescription(),
                getActivity()
                        .getString(R.string.touch_to_fill_a11y_item_collection_info, label, 1, 1));
    }

    @Test
    @MediumTest
    public void testRecoveryPasswordCredentialAccessibilityDescription() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(
                                                    NIK, new FillableItemCollectionInfo(1, 2)),
                                            buildCredentialItem(
                                                    NIK_BACKUP,
                                                    new FillableItemCollectionInfo(2, 2)),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(1));
        String expectedLabel =
                getActivity()
                        .getString(
                                R.string
                                        .touch_to_fill_recovery_password_credential_accessibility_description_with_url,
                                NIK_BACKUP.getFormattedUsername(),
                                NIK_BACKUP.getDisplayName());
        assertEquals(
                getCredentials().getChildAt(1).getContentDescription(),
                getActivity()
                        .getString(
                                R.string.touch_to_fill_a11y_item_collection_info,
                                expectedLabel,
                                2,
                                2));
    }

    @Test
    @MediumTest
    public void testPasskeyCredentialAccessibilityDescription() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildWebAuthnCredentialItem(
                                                    CAM, new FillableItemCollectionInfo(1, 1)),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        String label =
                getActivity()
                        .getString(
                                R.string.touch_to_fill_passkey_credential_accessibility_description,
                                CAM.getUsername());
        assertEquals(
                getCredentials().getChildAt(0).getContentDescription(),
                getActivity()
                        .getString(R.string.touch_to_fill_a11y_item_collection_info, label, 1, 1));
    }

    @Test
    @MediumTest
    public void testCredentialAccessibilityDescriptionWithNoCollectionInfo() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, null),
                                            buildWebAuthnCredentialItem(CAM, null),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));
        assertEquals(
                getCredentials().getChildAt(0).getContentDescription(),
                getActivity()
                        .getString(
                                R.string
                                        .touch_to_fill_password_credential_accessibility_description_with_url,
                                ANA.getFormattedUsername(),
                                ANA.getDisplayName()));

        assertNotNull(getCredentials().getChildAt(1));
        assertEquals(
                getCredentials().getChildAt(1).getContentDescription(),
                getActivity()
                        .getString(
                                R.string.touch_to_fill_passkey_credential_accessibility_description,
                                CAM.getUsername()));
    }

    @Test
    @MediumTest
    public void testSheetStartsInFullHeightForAccessibility() {
        // Enabling the accessibility settings.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // The sheet should be expanded to full height.
        pollUiThread(() -> getBottomSheetState() == BottomSheetController.SheetState.FULL);
    }

    @Test
    @MediumTest
    public void testSheetStartsWithHalfHeight() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // The sheet should be expanded to half height if possible, the half height state is
        // disabled on small screens.
        @BottomSheetController.SheetState
        int desiredState =
                mBottomSheetController.isSmallScreen()
                        ? BottomSheetController.SheetState.FULL
                        : BottomSheetController.SheetState.HALF;
        pollUiThread(() -> getBottomSheetState() == desiredState);
    }

    @Test
    @MediumTest
    public void testSheetScrollabilityDependsOnState() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS).add(buildCredentialItem(ANA, mItemCollectionInfo));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // The sheet should be expanded to half height and suppress scrolling.
        RecyclerView recyclerView = mTouchToFillView.getSheetItemListView();
        assertEquals(!mBottomSheetController.isSmallScreen(), recyclerView.isLayoutSuppressed());

        // Expand the sheet to the full height and scrolling .
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSheetTestSupport.setSheetState(
                                BottomSheetController.SheetState.FULL, false));
        BottomSheetTestSupport.waitForState(
                mBottomSheetController, BottomSheetController.SheetState.FULL);

        assertFalse(recyclerView.isLayoutSuppressed());
    }

    @Test
    @MediumTest
    public void testHybridPropertyShowsHybridButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            new MVCListAdapter.ListItem(
                                                    TouchToFillPasswordManagerProperties.ItemType
                                                            .HEADER,
                                                    new PropertyModel.Builder(
                                                                    HeaderProperties.ALL_KEYS)
                                                            .with(
                                                                    TITLE,
                                                                    getActivity()
                                                                            .getString(
                                                                                    R.string
                                                                                            .touch_to_fill_sheet_uniform_title))
                                                            .with(SUBTITLE, "www.example.org")
                                                            .with(
                                                                    IMAGE_DRAWABLE_ID,
                                                                    R.drawable
                                                                            .touch_to_fill_default_header_image)
                                                            .build()),
                                            buildFooterItem(true)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        TextView hybridButtonText =
                mTouchToFillView
                        .getContentView()
                        .findViewById(R.id.touch_to_fill_sheet_use_passkeys_other_device);

        assertThat(
                hybridButtonText.getText(),
                is(getActivity().getString(R.string.touch_to_fill_use_device_passkey)));
    }

    @Test
    @MediumTest
    public void testHybridButtonIsClickable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(ANA, mItemCollectionInfo),
                                            buildConfirmationButton(ANA, true),
                                            buildFooterItem(true)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSheetTestSupport.setSheetState(SheetState.FULL, false));

        TextView hybridButton =
                mTouchToFillView
                        .getContentView()
                        .findViewById(R.id.touch_to_fill_sheet_use_passkeys_other_device);
        TouchCommon.singleClickView(hybridButton);

        pollUiThread(mHybridButtonClicked::get);
    }

    @Test
    @MediumTest
    public void testMorePasskeysButtonIsClickable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildMorePasskeysItem(),
                                            buildFooterItem(/* showHybrid= */ false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mSheetTestSupport.setSheetState(SheetState.FULL, false));

        TextView morePasskeysItem =
                mTouchToFillView.getContentView().findViewById(R.id.more_passkeys_label);
        TouchCommon.singleClickView(morePasskeysItem);

        pollUiThread(mMorePasskeysClicked::get);
    }

    @Test
    @MediumTest
    public void testPasskeyCredentialSubheader() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildWebAuthnCredentialItem(
                                                    CAM, new FillableItemCollectionInfo(1, 1)),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });

        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertNotNull(getCredentials().getChildAt(0));

        assertThat(
                getCredentialPasswordOrContextAt(0).getText(),
                is(
                        getActivity()
                                .getString(
                                        R.string.touch_to_fill_sheet_passkey_credential_context)));

        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ null, /* overrideForcesGpm= */ TriState.NOT_SET);
    }

    @Test
    @MediumTest
    public void testDisplaysRecoverySubtitleNotExactMatch() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel.get(SHEET_ITEMS)
                            .addAll(
                                    asList(
                                            buildCredentialItem(
                                                    NIK, new FillableItemCollectionInfo(1, 2)),
                                            buildCredentialItem(
                                                    NIK_BACKUP,
                                                    new FillableItemCollectionInfo(2, 2)),
                                            buildFooterItem(false)));
                    mModel.set(VISIBLE, true);
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        assertThat(mTouchToFillView.getContentView().isShown(), is(true));

        assertThat(getCredentials().getChildCount(), is(3));
        assertThat(getCredentialOriginAt(0).getVisibility(), is(View.VISIBLE));
        assertThat(getCredentialOriginAt(0).getText(), is("group.xyz"));
        assertThat(getCredentialNameAt(0).getText(), is(NIK.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(0).getText(), is(NIK.getPassword()));

        assertThat(getCredentialOriginAt(1).getVisibility(), is(View.GONE));
        assertThat(getCredentialRecoveryLabelAt(1).getVisibility(), is(View.VISIBLE));
        assertThat(getCredentialNameAt(1).getText(), is(NIK.getFormattedUsername()));
        assertThat(getCredentialPasswordOrContextAt(1).getText(), is(NIK.getPassword()));
    }

    private ChromeActivity getActivity() {
        return mActivityTestRule.getActivity();
    }

    private @SheetState int getBottomSheetState() {
        return mBottomSheetController.getSheetState();
    }

    private RecyclerView getCredentials() {
        return mTouchToFillView.getContentView().findViewById(R.id.sheet_item_list);
    }

    private TextView getCredentialNameAt(int index) {
        return getCredentials().getChildAt(index).findViewById(R.id.username);
    }

    private TextView getCredentialPasswordOrContextAt(int index) {
        return getCredentials().getChildAt(index).findViewById(R.id.password_or_context);
    }

    private TextView getCredentialOriginAt(int index) {
        return getCredentials().getChildAt(index).findViewById(R.id.credential_origin);
    }

    private TextView getCredentialRecoveryLabelAt(int index) {
        return getCredentials().getChildAt(index).findViewById(R.id.recovery_password_label);
    }

    private MVCListAdapter.ListItem buildCredentialItem(
            Credential credential, FillableItemCollectionInfo collectionInfo) {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.CREDENTIAL,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.CredentialProperties.ALL_KEYS)
                        .with(CREDENTIAL, credential)
                        .with(ON_CLICK_LISTENER, mCredentialCallback::notifyCalled)
                        .with(SHOW_SUBMIT_BUTTON, false)
                        .with(ITEM_COLLECTION_INFO, collectionInfo)
                        .build());
    }

    private MVCListAdapter.ListItem buildWebAuthnCredentialItem(
            WebauthnCredential credential, FillableItemCollectionInfo collectionInfo) {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.WEBAUTHN_CREDENTIAL,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.WebAuthnCredentialProperties
                                        .ALL_KEYS)
                        .with(WEBAUTHN_CREDENTIAL, credential)
                        .with(WEBAUTHN_ITEM_COLLECTION_INFO, collectionInfo)
                        .build());
    }

    private MVCListAdapter.ListItem buildConfirmationButton(
            Credential credential, boolean showSubmitButton) {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.FILL_BUTTON,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.CredentialProperties.ALL_KEYS)
                        .with(CREDENTIAL, credential)
                        .with(ON_CLICK_LISTENER, mCredentialCallback::notifyCalled)
                        .with(SHOW_SUBMIT_BUTTON, showSubmitButton)
                        .build());
    }

    private MVCListAdapter.ListItem buildMorePasskeysItem() {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.MORE_PASSKEYS,
                new PropertyModel.Builder(
                                TouchToFillPasswordManagerProperties.MorePasskeysProperties
                                        .ALL_KEYS)
                        .with(
                                TouchToFillPasswordManagerProperties.MorePasskeysProperties
                                        .ON_CLICK,
                                () -> mMorePasskeysClicked.set(true))
                        .with(
                                TouchToFillPasswordManagerProperties.MorePasskeysProperties.TITLE,
                                "More Passkeys")
                        .build());
    }

    private MVCListAdapter.ListItem buildFooterItem(boolean showHybrid) {
        return new MVCListAdapter.ListItem(
                TouchToFillPasswordManagerProperties.ItemType.FOOTER,
                new PropertyModel.Builder(FooterProperties.ALL_KEYS)
                        .with(
                                MANAGE_BUTTON_TEXT,
                                mActivityTestRule
                                        .getActivity()
                                        .getString(R.string.manage_passwords_and_passkeys))
                        .with(ON_CLICK_MANAGE, () -> mManageButtonClicked.set(true))
                        .with(SHOW_HYBRID, showHybrid)
                        .with(ON_CLICK_HYBRID, () -> mHybridButtonClicked.set(true))
                        .build());
    }
}
