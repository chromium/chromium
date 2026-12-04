// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.contacts_picker;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.Resources;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.provider.ContactsContract;
import android.provider.ContactsPickerSessionContract;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.Button;
import android.widget.ImageView;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.util.BitmapCache;
import org.chromium.components.browser_ui.util.ConversionUtils;
import org.chromium.components.browser_ui.util.GlobalDiscardableReferencePool;
import org.chromium.components.browser_ui.widget.RoundedIconGenerator;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListLayout;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListToolbar;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.content.browser.contacts.ContactsPickerProperties;
import org.chromium.content_public.browser.ContactsFetcher;
import org.chromium.content_public.browser.ContactsPicker;
import org.chromium.content_public.browser.ContactsPickerListener;
import org.chromium.payments.mojom.PaymentAddress;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.widget.OptimizedFrameLayout;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * A class for keeping track of common data associated with showing contact details in the contacts
 * picker, for example the RecyclerView.
 */
@NullMarked
public class PickerCategoryView extends OptimizedFrameLayout
        implements View.OnClickListener,
                RecyclerView.RecyclerListener,
                SelectionDelegate.SelectionObserver<ContactDetails>,
                SelectableListToolbar.SearchDelegate,
                TopView.SelectAllToggleCallback,
                CompressContactIconsWorkerTask.CompressContactIconsCallback {
    private static final String TAG = "PickerCategoryView";

    // These values are written to logs.  New enum values can be added, but existing
    // enums must never be renumbered or deleted and reused.
    private static final int ACTION_CANCEL = 0;
    private static final int ACTION_CONTACTS_SELECTED = 1;
    private static final int ACTION_BOUNDARY = 2;

    // Constants for the RoundedIconGenerator.
    private static final int ICON_SIZE_DP = 36;
    private static final int ICON_CORNER_RADIUS_DP = 20;
    private static final int ICON_TEXT_SIZE_DP = 12;

    private static boolean sSkipSystemPickerIntentForTesting;

    @VisibleForTesting
    public static void setSkipSystemPickerIntentForTesting(boolean skip) {
        sSkipSystemPickerIntentForTesting = skip;
        ResettersForTesting.register(() -> sSkipSystemPickerIntentForTesting = false);
    }

    // The dialog that owns us.
    private ContactsPickerDialog mDialog;

    // The view containing the RecyclerView and the toolbar, etc.
    private final SelectableListLayout<ContactDetails> mSelectableListLayout;

    // The window for the main Activity.
    private final WindowAndroid mWindowAndroid;

    // The callback to notify the listener of decisions reached in the picker.
    private ContactsPickerListener mListener;

    // The toolbar located at the top of the dialog.
    private final ContactsPickerToolbar mToolbar;

    // The RecyclerView showing the images.
    private final RecyclerView mRecyclerView;

    // The view at the top (showing the explanation and Select All checkbox).
    private @Nullable TopView mTopView;

    // The {@link PickerAdapter} for the RecyclerView.
    private final PickerAdapter mPickerAdapter;

    // The layout manager for the RecyclerView.
    private final LinearLayoutManager mLayoutManager;

    // A helper class to draw the icon for each contact.
    private final RoundedIconGenerator mIconGenerator;

    // The {@link SelectionDelegate} keeping track of which contacts are selected.
    private final SelectionDelegate<ContactDetails> mSelectionDelegate;

    // A cache for contact images, lazily created.
    private final ContactsBitmapCache mBitmapCache;

    // The search icon.
    private final ImageView mSearchButton;

    // Keeps track of the set of last selected contacts in the UI.
    @Nullable Set<ContactDetails> mPreviousSelection;

    // The Done text button that confirms the selection choice.
    private final Button mDoneButton;

    // Whether the picker is in multi-selection mode.
    private final boolean mMultiSelectionAllowed;

    // Whether the site is requesting names.
    private final boolean mSiteWantsNames;

    // Whether the site is requesting emails.
    private final boolean mSiteWantsEmails;

    // Whether the site is requesting telephone numbers.
    private final boolean mSiteWantsTel;

    // Whether the site is requesting addresses.
    private final boolean mSiteWantsAddresses;

    // Whether the site is requesting icons.
    private final boolean mSiteWantsIcons;

    /**
     * @param windowAndroid The Activity window the Contacts Picker is associated with.
     * @param adapter An uninitialized PickerAdapter for this dialog, which may contain
     *     embedder-specific behaviors. The PickerCategoryView will initialized it.
     * @param multiSelectionAllowed Whether the contacts picker should allow multiple items to be
     *     selected.
     * @param shouldIncludeNames Whether to allow sharing of names of contacts.
     * @param shouldIncludeEmails Whether to allow sharing of contact emails.
     * @param shouldIncludeTel Whether to allow sharing of contact telephone numbers.
     * @param shouldIncludeAddresses Whether to allow sharing of contact (physical) addresses.
     * @param shouldIncludeIcons Whether to allow sharing of contact icons.
     * @param formattedOrigin The origin receiving the contact details, formatted for display in the
     *     UI.
     * @param delegate A delegate listening for events from the toolbar.
     * @param contactsFetcher An instance of {@link ContactsFetcher} to query data.
     */
    @SuppressWarnings("unchecked") // mSelectableListLayout
    public PickerCategoryView(
            WindowAndroid windowAndroid,
            PickerAdapter adapter,
            boolean multiSelectionAllowed,
            boolean shouldIncludeNames,
            boolean shouldIncludeEmails,
            boolean shouldIncludeTel,
            boolean shouldIncludeAddresses,
            boolean shouldIncludeIcons,
            String formattedOrigin,
            ContactsPickerToolbar.ContactsToolbarDelegate delegate,
            @Nullable ContactsFetcher contactsFetcher) {
        super(assertNonNull(windowAndroid.getContext().get()), null);

        mWindowAndroid = windowAndroid;
        Context context = windowAndroid.getContext().get();
        mMultiSelectionAllowed = multiSelectionAllowed;
        mSiteWantsNames = shouldIncludeNames;
        mSiteWantsEmails = shouldIncludeEmails;
        mSiteWantsTel = shouldIncludeTel;
        mSiteWantsAddresses = shouldIncludeAddresses;
        mSiteWantsIcons = shouldIncludeIcons;

        mSelectionDelegate = new SelectionDelegate<>();
        if (!multiSelectionAllowed) mSelectionDelegate.setSingleSelectionMode();
        mSelectionDelegate.addObserver(this);

        Resources resources = context.getResources();
        int iconColor = context.getColor(R.color.default_favicon_background_color);
        mIconGenerator =
                new RoundedIconGenerator(
                        resources,
                        ICON_SIZE_DP,
                        ICON_SIZE_DP,
                        ICON_CORNER_RADIUS_DP,
                        iconColor,
                        ICON_TEXT_SIZE_DP);

        View root = LayoutInflater.from(context).inflate(R.layout.contacts_picker_dialog, this);
        mSelectableListLayout =
                (SelectableListLayout<ContactDetails>) root.findViewById(R.id.selectable_list);
        mSelectableListLayout.initializeEmptyView(R.string.contacts_picker_no_contacts_found);

        mPickerAdapter = adapter;
        mPickerAdapter.init(this, context, formattedOrigin, contactsFetcher);
        mRecyclerView = mSelectableListLayout.initializeRecyclerView(mPickerAdapter);
        int titleId =
                multiSelectionAllowed
                        ? R.string.contacts_picker_select_contacts
                        : R.string.contacts_picker_select_contact;
        if (ContactsPickerFeatureMap.shouldShowSystemContactsPicker()) {
            titleId =
                    multiSelectionAllowed
                            ? R.string.contacts_picker_share_contacts
                            : R.string.contacts_picker_share_contact;
        }
        mToolbar =
                (ContactsPickerToolbar)
                        mSelectableListLayout.initializeToolbar(
                                R.layout.contacts_picker_toolbar,
                                mSelectionDelegate,
                                titleId,
                                0,
                                0,
                                null,
                                false);
        mToolbar.setNavigationOnClickListener(this);
        mToolbar.initializeSearchView(this, R.string.contacts_picker_search, 0);
        mToolbar.setDelegate(delegate);
        mPickerAdapter.registerAdapterDataObserver(
                new RecyclerView.AdapterDataObserver() {
                    @Override
                    public void onChanged() {
                        updateSelectionState();
                    }
                });
        mSelectableListLayout.configureWideDisplayStyle();

        mSearchButton = mToolbar.findViewById(R.id.search);
        mSearchButton.setOnClickListener(this);
        if (ContactsPickerFeatureMap.shouldShowSystemContactsPicker()) {
            mSearchButton.setVisibility(GONE);
        }
        mDoneButton = mToolbar.findViewById(R.id.done);
        mDoneButton.setOnClickListener(this);

        mLayoutManager = new LinearLayoutManager(context);
        mRecyclerView.setHasFixedSize(true);
        mRecyclerView.setLayoutManager(mLayoutManager);

        mBitmapCache = new ContactsBitmapCache();
    }

    /**
     * Initializes the PickerCategoryView object.
     *
     * @param dialog The dialog showing us.
     * @param listener The listener who should be notified of actions.
     */
    @Initializer
    public void initialize(ContactsPickerDialog dialog, ContactsPickerListener listener) {
        mDialog = dialog;
        mListener = listener;

        mDialog.setOnCancelListener(
                dialog1 ->
                        executeAction(
                                ContactsPickerListener.ContactsPickerAction.CANCEL,
                                null,
                                ACTION_CANCEL));
        mDialog.setOnDismissListener(
                dialog1 -> {
                    onDialogDismissed();
                });

        mPickerAdapter.notifyDataSetChanged();
        if (ContactsPickerFeatureMap.shouldShowSystemContactsPicker()) {
            launchSystemPicker();
        }
    }

    public void onDialogDismissed() {
        ContactsPicker.onContactsPickerDismissed();
        mPickerAdapter.destroy();
    }

    public boolean siteWantsNames() {
        return mSiteWantsNames;
    }

    public boolean siteWantsEmails() {
        return mSiteWantsEmails;
    }

    public boolean siteWantsTel() {
        return mSiteWantsTel;
    }

    public boolean siteWantsAddresses() {
        return mSiteWantsAddresses;
    }

    public boolean siteWantsIcons() {
        return mSiteWantsIcons;
    }

    private void onStartSearch() {
        mDoneButton.setVisibility(GONE);

        // Showing the search clears current selection. Save it, so we can restore it after the
        // search has completed.
        mPreviousSelection = new HashSet<>(mSelectionDelegate.getSelectedItems());
        mSearchButton.setVisibility(GONE);
        mPickerAdapter.setSearchMode(true);
        mToolbar.showSearchView(true);
    }

    // SelectableListToolbar.SearchDelegate:

    @Override
    public void onEndSearch() {
        mPickerAdapter.setSearchString("");
        mPickerAdapter.setSearchMode(false);
        mToolbar.setNavigationOnClickListener(this);
        mDoneButton.setVisibility(VISIBLE);
        mSearchButton.setVisibility(VISIBLE);

        // Hiding the search view clears the selection. Save it first and restore to the old
        // selection, with the new item added during search.
        // TODO(finnur): This needs to be revisited after UX is finalized.
        HashSet<ContactDetails> selection = new HashSet<>();
        for (ContactDetails item : mSelectionDelegate.getSelectedItems()) {
            selection.add(item);
        }
        mToolbar.hideSearchView();
        assumeNonNull(mPreviousSelection);
        for (ContactDetails item : mPreviousSelection) {
            selection.add(item);
        }

        // Post a runnable to update the selection so that the update occurs after the search fully
        // finishes, ensuring the number roll shows the right number.
        Handler handler = assumeNonNull(getHandler());
        handler.post(() -> mSelectionDelegate.setSelectedItems(selection));
    }

    @Override
    public void onSearchTextChanged(String query) {
        mPickerAdapter.setSearchString(query);
    }

    // SelectionDelegate.SelectionObserver:

    @Override
    public void onSelectionStateChange(List<ContactDetails> selectedItems) {
        // Once a selection is made, drop out of search mode. Note: This function is also called
        // when entering search mode (with selectedItems then being 0 in size).
        if (mToolbar.isSearching() && selectedItems.size() > 0) {
            mToolbar.hideSearchView();
        }

        boolean allSelected = selectedItems.size() == mPickerAdapter.getItemCount() - 1;
        if (mTopView != null) mTopView.updateSelectAllCheckbox(allSelected);
    }

    // RecyclerView.RecyclerListener:

    @Override
    public void onViewRecycled(RecyclerView.ViewHolder holder) {
        ContactViewHolder bitmapHolder = (ContactViewHolder) holder;
        bitmapHolder.cancelIconRetrieval();
    }

    // TopView.SelectAllToggleCallback:

    @Override
    public void onSelectAllToggled(boolean allSelected) {
        if (allSelected) {
            mPreviousSelection = mSelectionDelegate.getSelectedItems();
            List<ContactDetails> allContacts = mPickerAdapter.getAllContacts();
            if (allContacts != null) {
                mSelectionDelegate.setSelectedItems(new HashSet<>(allContacts));
            }
            mListener.onContactsPickerUserAction(
                    ContactsPickerListener.ContactsPickerAction.SELECT_ALL,
                    /* contacts= */ null,
                    /* percentageShared= */ 0,
                    /* propertiesSiteRequested= */ 0,
                    /* propertiesUserRejected= */ 0);
        } else {
            mSelectionDelegate.setSelectedItems(new HashSet<>());
            mPreviousSelection = null;
            mListener.onContactsPickerUserAction(
                    ContactsPickerListener.ContactsPickerAction.UNDO_SELECT_ALL,
                    /* contacts= */ null,
                    /* percentageShared= */ 0,
                    /* propertiesSiteRequested= */ 0,
                    /* propertiesUserRejected= */ 0);
        }
    }

    // OnClickListener:

    @Override
    public void onClick(View view) {
        int id = view.getId();
        if (id == R.id.done) {
            prepareContactsSelected();
        } else if (id == R.id.search) {
            onStartSearch();
        } else {
            executeAction(ContactsPickerListener.ContactsPickerAction.CANCEL, null, ACTION_CANCEL);
        }
    }

    @RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
    private void launchSystemPicker() {
        if (sSkipSystemPickerIntentForTesting) {
            return;
        }

        Intent intent = new Intent(ContactsPickerSessionContract.ACTION_PICK_CONTACTS);
        // Pin the system picker so apps that register the same action can't receive the intent.
        List<ResolveInfo> handlers =
                PackageManagerUtils.queryIntentActivities(
                        intent,
                        PackageManager.MATCH_DEFAULT_ONLY | PackageManager.MATCH_SYSTEM_ONLY);
        if (handlers.isEmpty()) {
            Log.e(TAG, "No system contacts picker activity found.");
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () ->
                            executeAction(
                                    ContactsPickerListener.ContactsPickerAction.CANCEL,
                                    null,
                                    ACTION_CANCEL));
            return;
        }
        ActivityInfo picker = handlers.get(0).activityInfo;
        intent.setComponent(new ComponentName(picker.packageName, picker.name));
        intent.putExtra(Intent.EXTRA_USE_SYSTEM_CONTACTS_PICKER, true);
        ArrayList<String> requestedFields = new ArrayList<>();
        if (mSiteWantsNames) {
            requestedFields.add(ContactsContract.CommonDataKinds.StructuredName.CONTENT_ITEM_TYPE);
        }
        if (mSiteWantsEmails) {
            requestedFields.add(ContactsContract.CommonDataKinds.Email.CONTENT_ITEM_TYPE);
        }
        if (mSiteWantsTel) {
            requestedFields.add(ContactsContract.CommonDataKinds.Phone.CONTENT_ITEM_TYPE);
        }
        if (mSiteWantsAddresses) {
            requestedFields.add(
                    ContactsContract.CommonDataKinds.StructuredPostal.CONTENT_ITEM_TYPE);
        }
        if (mSiteWantsIcons) {
            requestedFields.add(ContactsContract.CommonDataKinds.Photo.CONTENT_ITEM_TYPE);
        }
        intent.putStringArrayListExtra(
                ContactsPickerSessionContract.EXTRA_PICK_CONTACTS_REQUESTED_DATA_FIELDS,
                requestedFields);

        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, mMultiSelectionAllowed);

        mWindowAndroid.showCancelableIntent(
                intent,
                (resultCode, data) -> {
                    if (resultCode != android.app.Activity.RESULT_OK || data == null) {
                        executeAction(
                                ContactsPickerListener.ContactsPickerAction.CANCEL,
                                null,
                                ACTION_CANCEL);
                        return;
                    }

                    Uri sessionUri = data.getData();
                    boolean isCorrectAuthority =
                            sessionUri != null
                                    && ContactsPickerSessionContract.AUTHORITY.equals(
                                            getAuthorityWithoutUserId(sessionUri.getAuthority()));
                    if (sessionUri == null
                            || !ContentResolver.SCHEME_CONTENT.equals(sessionUri.getScheme())
                            || !isCorrectAuthority) {
                        executeAction(
                                ContactsPickerListener.ContactsPickerAction.CANCEL,
                                null,
                                ACTION_CANCEL);
                        return;
                    }

                    WeakReference<PickerCategoryView> viewRef = new WeakReference<>(this);
                    int iconSize =
                            getContext()
                                    .getResources()
                                    .getDimensionPixelSize(R.dimen.contact_picker_icon_size);
                    SystemContactsWorkerTask.load(
                            getContext().getContentResolver(),
                            sessionUri,
                            iconSize,
                            (result) -> {
                                PickerCategoryView view = viewRef.get();
                                if (view == null) return;
                                for (Map.Entry<String, @Nullable Bitmap> entry :
                                        result.bitmaps.entrySet()) {
                                    view.getIconCache().putBitmap(entry.getKey(), entry.getValue());
                                }
                                view.onSystemContactsRetrieved(result.contacts);
                            });
                },
                null);
    }

    private void onSystemContactsRetrieved(List<ContactDetails> contacts) {
        if (contacts.isEmpty()) {
            executeAction(ContactsPickerListener.ContactsPickerAction.CANCEL, null, ACTION_CANCEL);
            return;
        }

        android.app.Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            executeAction(ContactsPickerListener.ContactsPickerAction.CANCEL, null, ACTION_CANCEL);
            return;
        }

        mPickerAdapter.updateContacts(contacts);
        updateSelectionState();

        try {
            mDialog.show();
        } catch (Exception e) {
            Log.e(TAG, "Failed to show ContactsPickerDialog", e);
            executeAction(ContactsPickerListener.ContactsPickerAction.CANCEL, null, ACTION_CANCEL);
        }
    }

    private static class ContactDetailsBuilder {
        public final String id;
        public String displayName = "";
        public final List<String> emails = new ArrayList<>();
        public final List<String> phoneNumbers = new ArrayList<>();
        public final List<PaymentAddress> addresses = new ArrayList<>();
        public byte @Nullable [] photoBytes;

        public ContactDetailsBuilder(String id, @Nullable String displayName) {
            this.id = id;
            if (displayName != null) this.displayName = displayName;
        }

        public ContactDetails build() {
            return new ContactDetails(id, displayName, emails, phoneNumbers, addresses);
        }
    }

    static class SystemContactsWorkerTask {
        public static class Result {
            public final List<ContactDetails> contacts;
            public final Map<String, @Nullable Bitmap> bitmaps;

            public Result(List<ContactDetails> contacts, Map<String, @Nullable Bitmap> bitmaps) {
                this.contacts = contacts;
                this.bitmaps = bitmaps;
            }
        }

        static class RawResult {
            public final List<ContactDetails> contacts;
            public final Map<String, byte @Nullable []> rawPhotos;

            public RawResult(
                    List<ContactDetails> contacts, Map<String, byte @Nullable []> rawPhotos) {
                this.contacts = contacts;
                this.rawPhotos = rawPhotos;
            }
        }

        private final ContentResolver mContentResolver;
        private final Uri mSessionUri;

        public SystemContactsWorkerTask(ContentResolver contentResolver, Uri sessionUri) {
            mContentResolver = contentResolver;
            mSessionUri = sessionUri;
        }

        /**
         * Loads contacts and decodes avatar bitmaps out-of-process.
         *
         * @param contentResolver The ContentResolver to query.
         * @param sessionUri The session URI to query.
         * @param iconSize The desired avatar thumbnail size.
         * @param callback The callback invoked on the UI thread when complete.
         */
        public static void load(
                ContentResolver contentResolver,
                Uri sessionUri,
                int iconSize,
                Callback<Result> callback) {
            ThreadUtils.assertOnUiThread();
            SystemContactsWorkerTask task =
                    new SystemContactsWorkerTask(contentResolver, sessionUri);
            PostTask.postTask(
                    TaskTraits.USER_VISIBLE_MAY_BLOCK,
                    () -> {
                        RawResult rawResult = task.queryRawContacts();
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> {
                                    task.decodeBitmapsAndComplete(rawResult, iconSize, callback);
                                });
                    });
        }

        RawResult queryRawContacts() {
            Map<String, ContactDetailsBuilder> builders = new LinkedHashMap<>();
            try (Cursor cursor = mContentResolver.query(mSessionUri, null, null, null, null)) {
                if (cursor == null) {
                    return new RawResult(Collections.emptyList(), Collections.emptyMap());
                }

                int idColumn = cursor.getColumnIndexOrThrow(ContactsContract.Data.CONTACT_ID);
                int mimetypeColumn = cursor.getColumnIndexOrThrow(ContactsContract.Data.MIMETYPE);
                int displayNameColumn =
                        cursor.getColumnIndexOrThrow(ContactsContract.Data.DISPLAY_NAME_PRIMARY);
                int data1Column = cursor.getColumnIndexOrThrow(ContactsContract.Data.DATA1);

                while (cursor.moveToNext()) {
                    if (Thread.currentThread().isInterrupted()) {
                        throw new InterruptedException();
                    }
                    String id = cursor.getString(idColumn);
                    String mimetype = cursor.getString(mimetypeColumn);
                    String displayName = cursor.getString(displayNameColumn);

                    if (id == null || mimetype == null) {
                        continue;
                    }

                    ContactDetailsBuilder builder = builders.get(id);
                    if (builder == null) {
                        builder = new ContactDetailsBuilder(id, displayName);
                        builders.put(id, builder);
                    }

                    if (mimetype.equals(ContactsContract.CommonDataKinds.Email.CONTENT_ITEM_TYPE)) {
                        String email = cursor.getString(data1Column);
                        if (email != null) builder.emails.add(email);
                    } else if (mimetype.equals(
                            ContactsContract.CommonDataKinds.Phone.CONTENT_ITEM_TYPE)) {
                        String phone = cursor.getString(data1Column);
                        if (phone != null) builder.phoneNumbers.add(phone);
                    } else if (mimetype.equals(
                            ContactsContract.CommonDataKinds.StructuredPostal.CONTENT_ITEM_TYPE)) {
                        int cityIdx =
                                cursor.getColumnIndex(
                                        ContactsContract.CommonDataKinds.StructuredPostal.CITY);
                        int countryIdx =
                                cursor.getColumnIndex(
                                        ContactsContract.CommonDataKinds.StructuredPostal.COUNTRY);
                        int formattedIdx =
                                cursor.getColumnIndex(
                                        ContactsContract.CommonDataKinds.StructuredPostal
                                                .FORMATTED_ADDRESS);
                        int postcodeIdx =
                                cursor.getColumnIndex(
                                        ContactsContract.CommonDataKinds.StructuredPostal.POSTCODE);
                        int regionIdx =
                                cursor.getColumnIndex(
                                        ContactsContract.CommonDataKinds.StructuredPostal.REGION);

                        String city = cityIdx != -1 ? cursor.getString(cityIdx) : "";
                        String country = countryIdx != -1 ? cursor.getString(countryIdx) : "";
                        String formattedAddress =
                                formattedIdx != -1 ? cursor.getString(formattedIdx) : "";
                        String postcode = postcodeIdx != -1 ? cursor.getString(postcodeIdx) : "";
                        String region = regionIdx != -1 ? cursor.getString(regionIdx) : "";

                        builder.addresses.add(
                                createAddress(city, country, formattedAddress, postcode, region));
                    } else if (mimetype.equals(
                            ContactsContract.CommonDataKinds.Photo.CONTENT_ITEM_TYPE)) {
                        int photoIdx =
                                cursor.getColumnIndex(ContactsContract.CommonDataKinds.Photo.PHOTO);
                        try {
                            byte @Nullable [] photo =
                                    photoIdx != -1 ? cursor.getBlob(photoIdx) : null;
                            // Cap the photo size at 1 MB to prevent OutOfMemoryErrors from
                            // malicious or excessively large blobs.
                            if (photo != null
                                    && photo.length
                                            <= ContactsPickerImageDecoder.MAX_IMAGE_SIZE_BYTES) {
                                builder.photoBytes = photo;
                            }
                        } catch (Exception e) {
                            Log.w(TAG, "Error reading contact photo blob", e);
                        }
                    }
                }
            } catch (Exception e) {
                Log.e(TAG, "Error querying system picker results", e);
                return new RawResult(Collections.emptyList(), Collections.emptyMap());
            }

            List<ContactDetails> contacts = new ArrayList<>();
            Map<String, byte @Nullable []> rawPhotos = new LinkedHashMap<>();
            for (ContactDetailsBuilder builder : builders.values()) {
                contacts.add(builder.build());
                rawPhotos.put(builder.id, builder.photoBytes);
            }
            return new RawResult(contacts, rawPhotos);
        }

        void decodeBitmapsAndComplete(
                RawResult rawResult, int iconSize, Callback<Result> callback) {
            ThreadUtils.assertOnUiThread();
            Map<String, @Nullable Bitmap> bitmaps = new LinkedHashMap<>();
            for (String id : rawResult.rawPhotos.keySet()) {
                bitmaps.put(id, null);
            }

            int decodesToPerform = 0;
            for (byte @Nullable [] photoBytes : rawResult.rawPhotos.values()) {
                if (photoBytes != null && photoBytes.length > 0) {
                    decodesToPerform++;
                }
            }

            if (decodesToPerform == 0) {
                callback.onResult(new Result(rawResult.contacts, bitmaps));
                return;
            }

            final List<ContactDetails> contacts = rawResult.contacts;
            AtomicInteger pendingDecodes = new AtomicInteger(decodesToPerform);
            for (Map.Entry<String, byte @Nullable []> entry : rawResult.rawPhotos.entrySet()) {
                byte @Nullable [] photoBytes = entry.getValue();
                if (photoBytes != null && photoBytes.length > 0) {
                    String contactId = entry.getKey();
                    ContactsPickerImageDecoder.decodeImage(
                            photoBytes,
                            iconSize,
                            (bitmap) -> {
                                bitmaps.put(contactId, bitmap);
                                if (pendingDecodes.decrementAndGet() == 0) {
                                    callback.onResult(new Result(contacts, bitmaps));
                                }
                            });
                }
            }
        }

        private PaymentAddress createAddress(
                String city,
                String country,
                String formattedAddress,
                String postcode,
                String region) {
            PaymentAddress address = new PaymentAddress();

            address.city = Objects.requireNonNullElse(city, "");
            address.country = Objects.requireNonNullElse(country, "");
            address.addressLine =
                    Objects.requireNonNullElse(new String[] {formattedAddress}, new String[] {});
            address.postalCode = Objects.requireNonNullElse(postcode, "");
            address.region = Objects.requireNonNullElse(region, "");

            // The other fields are required.
            address.dependentLocality = "";
            address.sortingCode = "";
            address.organization = "";
            address.recipient = "";
            address.phone = "";

            return address;
        }
    }

    // Simple getters and setters:

    SelectionDelegate<ContactDetails> getSelectionDelegate() {
        return mSelectionDelegate;
    }

    RoundedIconGenerator getIconGenerator() {
        return mIconGenerator;
    }

    ContactsBitmapCache getIconCache() {
        return mBitmapCache;
    }

    @Nullable ModalDialogManager getModalDialogManager() {
        return mWindowAndroid.getModalDialogManager();
    }

    void setTopView(TopView topView) {
        mTopView = topView;
    }

    boolean multiSelectionAllowed() {
        return mMultiSelectionAllowed;
    }

    private void updateSelectionState() {
        boolean filterChipsSelected = mTopView == null || mTopView.filterChipsChecked() > 0;
        mToolbar.setFilterChipsSelected(filterChipsSelected);
    }

    /** Formats the selected contacts before notifying the listeners. */
    private void prepareContactsSelected() {
        List<ContactDetails> selectedContacts;
        if (ContactsPickerFeatureMap.shouldShowSystemContactsPicker()) {
            selectedContacts = new ArrayList<>(mPickerAdapter.getAllContacts());
        } else {
            selectedContacts = mSelectionDelegate.getSelectedItemsAsList();
        }
        Collections.sort(selectedContacts);

        if (mSiteWantsIcons && PickerAdapter.includesIcons()) {
            // Fetch missing icons and compress them first.
            new CompressContactIconsWorkerTask(mBitmapCache, selectedContacts, this)
                    .executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
            return;
        }

        notifyContactsSelected(selectedContacts);
    }

    @Override
    public void iconsCompressed(List<ContactDetails> selectedContacts) {
        notifyContactsSelected(selectedContacts);
    }

    /**
     * @param isIncluded Whether the property was requested by the API.
     * @param isEnabled Whether the property was allowed to be shared by the user.
     * @param selected The property values that are currently selected.
     * @return The list of property values to share.
     */
    private <T> @Nullable List<T> getContactPropertyValues(
            boolean isIncluded, boolean isEnabled, List<T> selected) {
        if (!isIncluded) {
            // The property wasn't requested in the API so return null.
            return null;
        }

        if (!isEnabled) {
            // The user doesn't want to share this property, so return an empty array.
            return new ArrayList<>();
        }

        // Share whatever was selected.
        return selected;
    }

    /** Notifies any listeners that one or more contacts have been selected. */
    private void notifyContactsSelected(List<ContactDetails> selectedContacts) {
        List<ContactsPickerListener.Contact> contacts = new ArrayList<>();

        for (ContactDetails contactDetails : selectedContacts) {
            contacts.add(
                    new ContactsPickerListener.Contact(
                            getContactPropertyValues(
                                    mSiteWantsNames,
                                    PickerAdapter.includesNames(),
                                    contactDetails.getDisplayNames()),
                            getContactPropertyValues(
                                    mSiteWantsEmails,
                                    PickerAdapter.includesEmails(),
                                    contactDetails.getEmails()),
                            getContactPropertyValues(
                                    mSiteWantsTel,
                                    PickerAdapter.includesTelephones(),
                                    contactDetails.getPhoneNumbers()),
                            getContactPropertyValues(
                                    mSiteWantsAddresses,
                                    PickerAdapter.includesAddresses(),
                                    contactDetails.getAddresses()),
                            getContactPropertyValues(
                                    mSiteWantsIcons,
                                    PickerAdapter.includesIcons(),
                                    contactDetails.getIcons())));
        }

        executeAction(
                ContactsPickerListener.ContactsPickerAction.CONTACTS_SELECTED,
                contacts,
                ACTION_CONTACTS_SELECTED);
    }

    /**
     * Report back what the user selected in the dialog, report UMA and clean up.
     *
     * @param action The action taken.
     * @param contacts The contacts that were selected (if any).
     * @param umaId The UMA value to record with the action.
     */
    private void executeAction(
            @ContactsPickerListener.ContactsPickerAction int action,
            @Nullable List<ContactsPickerListener.Contact> contacts,
            int umaId) {
        int selectCount = contacts != null ? contacts.size() : 0;
        List<ContactDetails> allContacts = mPickerAdapter.getAllContacts();
        int contactCount = allContacts != null ? allContacts.size() : 0;
        int percentageShared = contactCount > 0 ? (100 * selectCount) / contactCount : 0;

        int propertiesSiteRequested = ContactsPickerProperties.PROPERTIES_NONE;
        int propertiesUserRejected = ContactsPickerProperties.PROPERTIES_NONE;
        if (mSiteWantsNames) {
            propertiesSiteRequested |= ContactsPickerProperties.PROPERTIES_NAMES;
            propertiesUserRejected |=
                    (!PickerAdapter.includesNames()
                            ? ContactsPickerProperties.PROPERTIES_NAMES
                            : ContactsPickerProperties.PROPERTIES_NONE);
        }
        if (mSiteWantsEmails) {
            propertiesSiteRequested |= ContactsPickerProperties.PROPERTIES_EMAILS;
            propertiesUserRejected |=
                    (!PickerAdapter.includesEmails()
                            ? ContactsPickerProperties.PROPERTIES_EMAILS
                            : ContactsPickerProperties.PROPERTIES_NONE);
        }
        if (mSiteWantsTel) {
            propertiesSiteRequested |= ContactsPickerProperties.PROPERTIES_TELS;
            propertiesUserRejected |=
                    (!PickerAdapter.includesTelephones()
                            ? ContactsPickerProperties.PROPERTIES_TELS
                            : ContactsPickerProperties.PROPERTIES_NONE);
        }
        if (mSiteWantsAddresses) {
            propertiesSiteRequested |= ContactsPickerProperties.PROPERTIES_ADDRESSES;
            propertiesUserRejected |=
                    (!PickerAdapter.includesAddresses()
                            ? ContactsPickerProperties.PROPERTIES_ADDRESSES
                            : ContactsPickerProperties.PROPERTIES_NONE);
        }
        if (mSiteWantsIcons) {
            propertiesSiteRequested |= ContactsPickerProperties.PROPERTIES_ICONS;
            propertiesUserRejected |=
                    (!PickerAdapter.includesIcons()
                            ? ContactsPickerProperties.PROPERTIES_ICONS
                            : ContactsPickerProperties.PROPERTIES_NONE);
        }

        mListener.onContactsPickerUserAction(
                action,
                contacts,
                percentageShared,
                propertiesSiteRequested,
                propertiesUserRejected);
        mDialog.dismiss();
        recordFinalUmaStats(
                umaId,
                contactCount,
                selectCount,
                percentageShared,
                propertiesSiteRequested,
                propertiesUserRejected);
    }

    /**
     * Record UMA statistics (what action was taken in the dialog and other performance stats).
     *
     * @param action The action the user took in the dialog.
     * @param contactCount The number of contacts in the contact list.
     * @param selectCount The number of contacts selected.
     * @param percentageShared The percentage shared (of the whole contact list).
     * @param propertiesRequested The properties (names/emails/tels) requested by the website.
     * @param propertiesRejected The properties (names/emails/tels) rejected by the user.
     */
    private void recordFinalUmaStats(
            int action,
            int contactCount,
            int selectCount,
            int percentageShared,
            int propertiesRequested,
            int propertiesRejected) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.ContactsPicker.DialogAction", action, ACTION_BOUNDARY);
        RecordHistogram.recordCount1MHistogram("Android.ContactsPicker.ContactCount", contactCount);
        RecordHistogram.recordCount1MHistogram("Android.ContactsPicker.SelectCount", selectCount);
        RecordHistogram.recordPercentageHistogram(
                "Android.ContactsPicker.SelectPercentage", percentageShared);
        RecordHistogram.recordEnumeratedHistogram(
                "Android.ContactsPicker.PropertiesRequested",
                propertiesRequested,
                ContactsPickerProperties.PROPERTIES_BOUNDARY);
        RecordHistogram.recordEnumeratedHistogram(
                "Android.ContactsPicker.PropertiesUserRejected",
                propertiesRejected,
                ContactsPickerProperties.PROPERTIES_BOUNDARY);
    }

    public SelectionDelegate<ContactDetails> getSelectionDelegateForTesting() {
        return mSelectionDelegate;
    }

    public @Nullable TopView getTopViewForTesting() {
        return mTopView;
    }

    /**
     * Strips the optional Android numeric user ID prefix from a content URI authority string (e.g.,
     * "0@com.android.contacts" -> "com.android.contacts"). Returns null if the user ID prefix is
     * present but is not a non-empty run of ASCII digits.
     */
    @VisibleForTesting
    static @Nullable String getAuthorityWithoutUserId(@Nullable String authority) {
        if (authority == null) {
            return null;
        }
        int end = authority.lastIndexOf('@');
        if (end == -1) {
            return authority;
        }
        if (end == 0) {
            return null;
        }
        for (int i = 0; i < end; i++) {
            char c = authority.charAt(i);
            if (c < '0' || c > '9') {
                return null;
            }
        }
        return authority.substring(end + 1);
    }

    // A wrapper around BitmapCache to keep track of contacts that don't have an icon.
    protected static class ContactsBitmapCache {
        public BitmapCache bitmapCache;
        public Set<String> noIconIds;

        public ContactsBitmapCache() {
            // Each image (on a Pixel 2 phone) is about 30-40K. Calculate a proportional amount of
            // the available memory, but cap it at 5MB.
            final long maxMemory =
                    ConversionUtils.bytesToKilobytes(Runtime.getRuntime().maxMemory());
            int iconCacheSizeKb = (int) (maxMemory / 8); // 1/8th of the available memory.
            bitmapCache =
                    new BitmapCache(
                            GlobalDiscardableReferencePool.getReferencePool(),
                            Math.min(iconCacheSizeKb, 5 * ConversionUtils.BYTES_PER_MEGABYTE));

            noIconIds = new HashSet<>();
        }

        public @Nullable Bitmap getBitmap(String id) {
            return bitmapCache.getBitmap(id);
        }

        public void putBitmap(String id, @Nullable Bitmap icon) {
            if (icon == null) {
                noIconIds.add(id);
            } else {
                bitmapCache.putBitmap(id, icon);
                noIconIds.remove(id);
            }
        }
    }
}
