// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static androidx.test.espresso.intent.Intents.intended;
import static androidx.test.espresso.intent.Intents.intending;
import static androidx.test.espresso.intent.Intents.times;
import static androidx.test.espresso.intent.matcher.IntentMatchers.anyIntent;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasAction;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasCategories;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasData;
import static androidx.test.espresso.intent.matcher.UriMatchers.hasHost;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.hasItem;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.app.Instrumentation.ActivityResult;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;

import androidx.test.espresso.intent.Intents;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.common.Referrer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/** Integration tests for {@link TabContextMenuItemDelegate}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "This class runs tests that create new activities.")
public class TabContextMenuItemDelegateTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mContextMenuCopyLinkObserver;
    @Mock private AdditionalNavigationParams mAdditionalNavigationParams;
    private WebPageStation mInitialPage;
    private ModalDialogManager mModalDialogManager;
    private TabContextMenuItemDelegate mContextMenuDelegate;

    @Before
    public void setUp() {
        mInitialPage = mActivityTestRule.startOnBlankPage();
        ChromeTabbedActivity cta = mInitialPage.getActivity();
        CriteriaHelper.pollUiThread(cta.getTabModelSelectorSupplier().get()::isTabStateInitialized);

        mModalDialogManager = cta.getModalDialogManager();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mModalDialogManager.dismissAllDialogs(
                                DialogDismissalCause.ACTIVITY_DESTROYED));
    }

    @Test
    @SmallTest
    public void testOpenInNewTabInGroup_NewGroup_NoCreationDialog() {
        openNewTabUsingContextMenu();

        assertFalse(mModalDialogManager.isShowing());
    }

    @Test
    @SmallTest
    public void testOpenInNewTabInGroup_ExistingGroup_ParityEnabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeTabbedActivity cta = mActivityTestRule.getActivity();
                    var tabModelSelector = cta.getTabModelSelectorSupplier().get();
                    var tabModel = tabModelSelector.getModel(false);
                    var tab = cta.getActivityTab();
                    tabModel.createSingleTabGroup(tab);
                });

        openNewTabUsingContextMenu();

        assertFalse(mModalDialogManager.isShowing());
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    public void testOpenInOtherWindow_ExistingWindow_ShowsDialog() {
        createContextMenuForCurrentTab();

        // Open a new window when there is only one existing window.
        mInitialPage
                .runOnUiThreadTo(
                        () ->
                                mContextMenuDelegate.openInOtherWindow(
                                        new GURL("about:blank"),
                                        new Referrer("about:blank", 0),
                                        /* isIncognito= */ false,
                                        /* preferNew= */ false,
                                        /* additionalNavigationParams= */ null))
                .reach(CtaPageStation.newGenericBuilder().inNewWindow());

        // Don't show instance picker dialog when there is only one other window.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mContextMenuDelegate.openInOtherWindow(
                            new GURL("about:blank"),
                            new Referrer("about:blank", 0),
                            /* isIncognito= */ false,
                            /* preferNew= */ false,
                            /* additionalNavigationParams= */ null);
                });
        assertFalse(
                "Dialog should not be visible when there is only one other window.",
                mModalDialogManager.isShowing());

        // Create a third window. The instance picker dialog should be shown when there are at least
        // two other windows.
        mInitialPage
                .startActivityTo(
                        MultiWindowTestHelper.createNewWindowIntent(mInitialPage.getActivity()))
                .reach(CtaPageStation.newGenericBuilder().inNewWindow());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mContextMenuDelegate.openInOtherWindow(
                            new GURL("about:blank"),
                            new Referrer("about:blank", 0),
                            /* isIncognito= */ false,
                            /* preferNew= */ false,
                            /* additionalNavigationParams= */ null);
                });
        assertTrue(
                "Dialog should be visible when there are at least two other windows.",
                mModalDialogManager.isShowing());
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    public void testOpenInOtherWindow_PreferNew_CreatesNewWindow() {
        createContextMenuForCurrentTab();

        mInitialPage
                .runOnUiThreadTo(
                        () ->
                                mContextMenuDelegate.openInOtherWindow(
                                        new GURL("about:blank"),
                                        new Referrer("about:blank", 0),
                                        /* isIncognito= */ false,
                                        /* preferNew= */ true,
                                        /* additionalNavigationParams= */ null))
                .reach(CtaPageStation.newGenericBuilder().inNewWindow());
    }

    @Test
    @SmallTest
    public void testOpenInDefaultBrowser_AddsCategoryBrowsable() {
        createContextMenuForCurrentTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onOpenInDefaultBrowser(
                                new GURL("https://example.com"));
                    });

            intended(
                    allOf(
                            hasAction(Intent.ACTION_VIEW),
                            hasCategories(hasItem(Intent.CATEGORY_BROWSABLE)),
                            hasData(hasHost("example.com"))));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    public void testOnReadLater_AddsToReadingList() {
        createContextMenuForCurrentTab();
        GURL testUrl = new GURL("https://example.com/sample_article");
        String testTitle = "Sample Article";

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mContextMenuDelegate.onReadLater(testUrl, testTitle);
                });

        CriteriaHelper.pollUiThread(
                () -> {
                    ChromeTabbedActivity cta = mActivityTestRule.getActivity();
                    BookmarkModel bookmarkModel =
                            BookmarkModel.getForProfile(
                                    cta.getActivityTab().getProfile().getOriginalProfile());
                    if (!bookmarkModel.isBookmarkModelLoaded()) {
                        return false;
                    }
                    BookmarkId readingListFolder = bookmarkModel.getDefaultReadingListFolder();
                    if (readingListFolder == null) {
                        return false;
                    }
                    for (BookmarkId id : bookmarkModel.getChildIds(readingListFolder)) {
                        BookmarkItem item = bookmarkModel.getBookmarkById(id);
                        if (item != null && item.getUrl().equals(testUrl)) {
                            return true;
                        }
                    }
                    return false;
                });
    }

    @Test
    @SmallTest
    public void testSendEmailMessage_Regular_LaunchesDirectly() {
        createContextMenuForCurrentTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onSendEmailMessage(
                                new GURL("mailto:test@example.com"));
                    });

            assertFalse(mModalDialogManager.isShowing());
            intended(
                    allOf(
                            hasAction(Intent.ACTION_VIEW),
                            hasData(Uri.parse("mailto:test@example.com"))));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    public void testSendEmailMessage_Incognito_ShowsLeaveIncognitoDialog() {
        createContextMenuForNewIncognitoTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            // Cancel the Leave Incognito dialog -> intent should not be fired.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onSendEmailMessage(
                                new GURL("mailto:test@example.com"));
                        assertTrue(mModalDialogManager.isShowing());
                        PropertyModel dialogModel = mModalDialogManager.getCurrentDialogForTest();
                        dialogModel
                                .get(ModalDialogProperties.CONTROLLER)
                                .onClick(dialogModel, ModalDialogProperties.ButtonType.NEGATIVE);
                        assertFalse(mModalDialogManager.isShowing());
                    });

            intended(hasData(Uri.parse("mailto:test@example.com")), times(0));

            // Confirm the Leave Incognito dialog -> intent should be fired.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onSendEmailMessage(
                                new GURL("mailto:test@example.com"));
                        assertTrue(mModalDialogManager.isShowing());
                        PropertyModel dialogModel = mModalDialogManager.getCurrentDialogForTest();
                        dialogModel
                                .get(ModalDialogProperties.CONTROLLER)
                                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
                        assertFalse(mModalDialogManager.isShowing());
                    });

            intended(
                    allOf(
                            hasAction(Intent.ACTION_VIEW),
                            hasData(Uri.parse("mailto:test@example.com"))));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    public void testSendTextMessage_Incognito_ShowsLeaveIncognitoDialog() {
        createContextMenuForNewIncognitoTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onSendTextMessage(new GURL("tel:1234567890"));
                        assertTrue(mModalDialogManager.isShowing());
                        PropertyModel dialogModel = mModalDialogManager.getCurrentDialogForTest();
                        dialogModel
                                .get(ModalDialogProperties.CONTROLLER)
                                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
                        assertFalse(mModalDialogManager.isShowing());
                    });

            intended(allOf(hasAction(Intent.ACTION_VIEW), hasData(Uri.parse("sms:1234567890"))));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    public void testCall_Incognito_ShowsLeaveIncognitoDialog() {
        createContextMenuForNewIncognitoTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onCall(new GURL("tel:1234567890"));
                        assertTrue(mModalDialogManager.isShowing());
                        PropertyModel dialogModel = mModalDialogManager.getCurrentDialogForTest();
                        dialogModel
                                .get(ModalDialogProperties.CONTROLLER)
                                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
                        assertFalse(mModalDialogManager.isShowing());
                    });

            intended(allOf(hasAction(Intent.ACTION_VIEW), hasData(Uri.parse("tel:1234567890"))));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    public void testAddToContacts_Incognito_ShowsLeaveIncognitoDialog() {
        createContextMenuForNewIncognitoTab();

        Intents.init();
        try {
            intending(anyIntent()).respondWith(new ActivityResult(Activity.RESULT_OK, null));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mContextMenuDelegate.onAddToContacts(new GURL("mailto:test@example.com"));
                        assertTrue(mModalDialogManager.isShowing());
                        PropertyModel dialogModel = mModalDialogManager.getCurrentDialogForTest();
                        dialogModel
                                .get(ModalDialogProperties.CONTROLLER)
                                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
                        assertFalse(mModalDialogManager.isShowing());
                    });

            intended(hasAction(Intent.ACTION_INSERT));
        } finally {
            Intents.release();
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testOpenInSplitView_FeatureDisabled() {
        createContextMenuForCurrentTab();
        Tab sourceTab = mInitialPage.getTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mContextMenuDelegate.supportsOpenInSplitView());
                    mContextMenuDelegate.onOpenInSplitView(
                            new GURL("about:blank"),
                            /* referrer= */ null,
                            mAdditionalNavigationParams);
                    assertNull(sourceTab.getSplitTabId());
                });

        verify(mAdditionalNavigationParams).destroy();
    }

    private void createContextMenuForCurrentTab() {
        createContextMenu(mInitialPage);
    }

    private void createContextMenuForNewIncognitoTab() {
        createContextMenu(mInitialPage.openNewIncognitoTabOrWindowFast());
    }

    private void createContextMenu(CtaPageStation pageStation) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeTabbedActivity cta = pageStation.getActivity();
                    mModalDialogManager = cta.getModalDialogManager();
                    var rootUiCoordinator = cta.getRootUiCoordinatorForTesting();
                    var tab = pageStation.getTab();
                    var tabModelSelector = cta.getTabModelSelectorSupplier().get();
                    var ephemeralTabCoordinatorSupplier =
                            rootUiCoordinator.getEphemeralTabCoordinatorSupplier();
                    Supplier<SnackbarManager> snackbarManagerSupplier =
                            () -> cta.getSnackbarManager();
                    Supplier<BottomSheetController> bottomSheetControllerSupplier =
                            () -> rootUiCoordinator.getBottomSheetController();
                    mContextMenuDelegate =
                            new TabContextMenuItemDelegate(
                                    cta,
                                    ActivityType.TABBED,
                                    tab,
                                    tabModelSelector,
                                    ephemeralTabCoordinatorSupplier,
                                    mContextMenuCopyLinkObserver,
                                    snackbarManagerSupplier,
                                    bottomSheetControllerSupplier,
                                    /* printingDelegate= */ null);
                });
        assertNotNull(mContextMenuDelegate);
    }

    private void openNewTabUsingContextMenu() {
        createContextMenuForCurrentTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mContextMenuDelegate.onOpenInNewTabInGroup(
                            new GURL("about:blank"),
                            new Referrer("about:blank", 0),
                            /* additionalNavigationParams= */ null);
                });
    }
}
