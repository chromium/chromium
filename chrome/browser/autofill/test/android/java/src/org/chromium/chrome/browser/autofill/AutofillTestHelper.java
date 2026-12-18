// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

import androidx.test.espresso.PerformException;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.util.HumanReadables;

import org.hamcrest.Matcher;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.autofill.PersonalDataManager.CreditCard;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.autofill.AddressNormalizer;
import org.chromium.components.autofill.AutofillProfile;
import org.chromium.components.autofill.AutofillSuggestion;
import org.chromium.components.autofill.IbanRecordType;
import org.chromium.components.autofill.PaymentsPayload;
import org.chromium.components.autofill.SubKeyRequester;
import org.chromium.components.autofill.SuggestionType;
import org.chromium.components.autofill.VirtualCardEnrollmentState;
import org.chromium.components.autofill.payments.BankAccount;
import org.chromium.components.autofill.payments.Ewallet;
import org.chromium.components.autofill.payments.Iban;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.url.GURL;

import java.util.Calendar;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.TimeoutException;

/** Helper class for testing AutofillProfiles. */
@JNINamespace("autofill")
public class AutofillTestHelper {
    private final CallbackHelper mOnPersonalDataChangedHelper = new CallbackHelper();
    private final Profile mProfile;

    /**
     * @deprecated Use {@link #AutofillTestHelper(Profile)} instead.
     */
    @Deprecated
    public AutofillTestHelper() {
        this(runOnUiThreadBlocking(ProfileManager::getLastUsedRegularProfile));
    }

    public AutofillTestHelper(Profile profile) {
        mProfile = Objects.requireNonNull(profile);
        registerDataObserver();
        setRequestTimeoutForTesting();
        setSyncServiceForTesting();
    }

    void setRequestTimeoutForTesting() {
        runOnUiThreadBlocking(
                () -> {
                    AddressNormalizer.setRequestTimeoutForTesting(0);
                    SubKeyRequester.setRequestTimeoutForTesting(0);
                });
    }

    /**
     * Return the {@link PersonalDataManager} associated with {@link
     * ProfileManager#getLastUsedRegularProfile()}.
     *
     * @deprecated Use {@link PersonalDataManagerFactory#getForProfile(Profile)} instead.
     */
    // TODO(crbug.com/592158878): Remove once remaining callers migrate to passing Profile.
    @Deprecated
    public static PersonalDataManager getPersonalDataManagerForLastUsedProfile() {
        return runOnUiThreadBlocking(
                () ->
                        PersonalDataManagerFactory.getForProfile(
                                ProfileManager.getLastUsedRegularProfile()));
    }

    /**
     * Return the {@link AutofillImageFetcher} associated with {@link
     * ProfileManager#getLastUsedRegularProfile()}.
     *
     * @deprecated Use {@link AutofillImageFetcherFactory#getForProfile(Profile)} instead.
     */
    // TODO(crbug.com/592158878): Remove once remaining callers migrate to passing Profile.
    @Deprecated
    public static AutofillImageFetcher getAutofillImageFetcherForLastUsedProfile() {
        return runOnUiThreadBlocking(
                () ->
                        AutofillImageFetcherFactory.getForProfile(
                                ProfileManager.getLastUsedRegularProfile()));
    }

    private PersonalDataManager getPersonalDataManager() {
        ThreadUtils.assertOnUiThread();
        return PersonalDataManagerFactory.getForProfile(mProfile);
    }

    private AutofillImageFetcher getAutofillImageFetcher() {
        ThreadUtils.assertOnUiThread();
        return AutofillImageFetcherFactory.getForProfile(mProfile);
    }

    void setSyncServiceForTesting() {
        runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().setSyncService(mProfile));
    }

    AutofillProfile getProfile(final String guid) {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getProfile(guid));
    }

    List<AutofillProfile> getProfilesToSuggest() {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getProfilesToSuggest());
    }

    List<AutofillProfile> getProfilesForSettings() {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getProfilesForSettings());
    }

    String getProfileDescriptionForEditor(String guid) {
        return runOnUiThreadBlocking(
                () -> getPersonalDataManager().getProfileDescriptionForEditor(guid));
    }

    int getNumberOfProfilesForSettings() {
        return getProfilesForSettings().size();
    }

    public String setProfile(final AutofillProfile profile) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        String guid = runOnUiThreadBlocking(() -> getPersonalDataManager().setProfile(profile));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
        return guid;
    }

    public void deleteProfile(final String guid) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(() -> getPersonalDataManager().deleteProfile(guid));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    public CreditCard getCreditCard(final String guid) {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getCreditCard(guid));
    }

    List<CreditCard> getCreditCardsToSuggest() {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getCreditCardsToSuggest());
    }

    List<CreditCard> getCreditCardsForSettings() {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getCreditCardsForSettings());
    }

    int getNumberOfCreditCardsToSuggest() {
        return getCreditCardsToSuggest().size();
    }

    public int getNumberOfCreditCardsForSettings() {
        return getCreditCardsForSettings().size();
    }

    public String setCreditCard(final CreditCard card) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        String guid = runOnUiThreadBlocking(() -> getPersonalDataManager().setCreditCard(card));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
        return guid;
    }

    public void addServerCreditCard(final CreditCard card) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().addServerCreditCard(mProfile, card));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    public void addServerCreditCard(final CreditCard card, String nickname, int cardIssuer)
            throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(
                () ->
                        AutofillTestHelperJni.get()
                                .addServerCreditCardWithAdditionalFields(
                                        mProfile, card, nickname, cardIssuer));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    void deleteCreditCard(final String guid) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(() -> getPersonalDataManager().deleteCreditCard(guid));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    /**
     * Records the use of the profile associated with the specified {@code guid}.. Effectively
     * increments the use count of the profile and set its use date to the current time. Also logs
     * usage metrics.
     *
     * @param guid The GUID of the profile.
     */
    void recordAndLogProfileUse(final String guid) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(() -> getPersonalDataManager().recordAndLogProfileUse(guid));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    /**
     * Sets the use {@code count} and use {@code date} of the test profile associated with the
     * {@code guid}. This update is not saved to disk.
     *
     * @param guid The GUID of the profile to modify.
     * @param count The use count to assign to the profile. It should be non-negative.
     * @param daysSinceLastUsed The number of days since the profile was last used.
     */
    public void setProfileUseStatsForTesting(
            final String guid, final int count, final int daysSinceLastUsed)
            throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(
                () ->
                        AutofillTestHelperJni.get()
                                .setProfileUseStats(mProfile, guid, count, daysSinceLastUsed));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    /**
     * Get the use count of the test profile associated with the {@code guid}.
     *
     * @param guid The GUID of the profile to query.
     * @return The non-negative use count of the profile.
     */
    public int getProfileUseCountForTesting(final String guid) {
        return runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().getProfileUseCount(mProfile, guid));
    }

    /**
     * Get the use date of the test profile associated with the {@code guid}.
     *
     * @param guid The GUID of the profile to query.
     * @return A non-negative long representing the last use date of the profile. It represents an
     *     absolute point in coordinated universal time (UTC) represented as microseconds since the
     *     Windows epoch. For more details see the comment header in time.h.
     */
    public long getProfileUseDateForTesting(final String guid) {
        return runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().getProfileUseDate(mProfile, guid));
    }

    /**
     * Records the use of the credit card associated with the specified {@code guid}. Effectively
     * increments the use count of the credit card and sets its use date to the current time. Also
     * logs usage metrics.
     *
     * @param guid The GUID of the credit card.
     */
    public void recordAndLogCreditCardUse(final String guid) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(() -> getPersonalDataManager().recordAndLogCreditCardUse(guid));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    /**
     * Adds a credit card with predefined data about its usage. Always returns the GUID of the card.
     *
     * @param card Card added.
     * @param count The use count to assign to the credit card. It should be non-negative.
     * @param daysSinceLastUsed The number of days since the credit card was last used.
     */
    public String addCreditCardWithUseStatsForTesting(
            final CreditCard card, final int count, final int daysSinceLastUsed)
            throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        String guid =
                runOnUiThreadBlocking(
                        () ->
                                AutofillTestHelperJni.get()
                                        .addCreditCardWithUseStats(
                                                mProfile, card, count, daysSinceLastUsed));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
        return guid;
    }

    /**
     * Get the use count of the test credit card associated with the {@code guid}.
     *
     * @param guid The GUID of the credit card to query.
     * @return The non-negative use count of the credit card.
     */
    public int getCreditCardUseCountForTesting(final String guid) {
        return runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().getCreditCardUseCount(mProfile, guid));
    }

    /**
     * Get the use date of the test credit card associated with the {@code guid}.
     *
     * @param guid The GUID of the credit card to query.
     * @return A non-negative long representing the last use date of the credit card. It represents
     *     an absolute point in coordinated universal time (UTC) represented as microseconds since
     *     the Windows epoch. For more details see the comment header in time.h.
     */
    public long getCreditCardUseDateForTesting(final String guid) {
        return runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().getCreditCardUseDate(mProfile, guid));
    }

    /**
     * Get the current use date to be used in test to compare with credit card or profile use dates.
     *
     * @return A non-negative long representing the current date. It represents an absolute point in
     *     coordinated universal time (UTC) represented as microseconds since the Windows epoch. For
     *     more details see the comment header in time.h.
     */
    public long getCurrentDateForTesting() {
        return runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().getCurrentDate());
    }

    /**
     * Get a certain last use date to be used in tests with credit cards and profiles.
     *
     * @param days The number of days from today.
     * @return A non-negative long representing the time N days ago. It represents an absolute point
     *     in coordinated universal time (UTC) represented as microseconds since the Windows epoch.
     *     For more details see the comment header in time.h.
     */
    public long getDateNDaysAgoForTesting(final int days) {
        return runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().getDateNDaysAgo(days));
    }

    public void addServerIban(final Iban iban) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        runOnUiThreadBlocking(() -> getPersonalDataManager().addServerIbanForTest(iban));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
    }

    public Iban getIban(final String guid) {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getIban(guid));
    }

    Iban[] getIbansForSettings() throws TimeoutException {
        return runOnUiThreadBlocking(() -> getPersonalDataManager().getIbansForSettings());
    }

    public String addOrUpdateLocalIban(final Iban iban) throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        String guid =
                runOnUiThreadBlocking(() -> getPersonalDataManager().addOrUpdateLocalIban(iban));
        mOnPersonalDataChangedHelper.waitForCallback(callCount);
        return guid;
    }

    /**
     * Clears all local and server data, including server cards added via {@link
     * #addServerCreditCard(CreditCard)}}.
     */
    public void clearAllDataForTesting() throws TimeoutException {
        waitForPendingQueries();
        runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().clearServerData(mProfile));
        runOnUiThreadBlocking(() -> getAutofillImageFetcher().clearCachedImagesForTesting());
        // Clear remaining local profiles and cards.
        for (AutofillProfile profile : getProfilesForSettings()) {
            runOnUiThreadBlocking(() -> getPersonalDataManager().deleteProfile(profile.getGUID()));
        }
        for (CreditCard card : getCreditCardsForSettings()) {
            if (card.getIsLocal()) {
                runOnUiThreadBlocking(
                        () -> getPersonalDataManager().deleteCreditCard(card.getGUID()));
            }
        }
        for (Iban iban : getIbansForSettings()) {
            if (iban.getRecordType() != IbanRecordType.SERVER_IBAN) {
                runOnUiThreadBlocking(() -> getPersonalDataManager().deleteIban(iban.getGuid()));
            }
        }
        waitForPendingQueries();
    }

    /** Returns the YYYY value of the year after the current year. */
    public static String nextYear() {
        return String.valueOf(Calendar.getInstance().get(Calendar.YEAR) + 1);
    }

    /** Returns the YY value of the year after the current year. */
    public static String twoDigitNextYear() {
        return nextYear().substring(2);
    }

    /** Creates a simple {@link CreditCard}. */
    public static CreditCard createLocalCreditCard(
            String name, String number, String month, String year) {
        return new CreditCard("", false, true, name, number, "", month, year, "", 0, "", "");
    }

    /** Creates a virtual credit card. */
    public static CreditCard createVirtualCreditCard(
            String name,
            String number,
            String month,
            String year,
            String network,
            int iconId,
            String cardNameForAutofillDisplay,
            String obfuscatedLastFourDigits) {
        return new CreditCard(
                /* guid= */ "",
                /* isUserConfirmed= */ false,
                /* isLocal= */ false,
                /* isVirtual= */ true,
                /* name= */ name,
                /* number= */ number,
                /* networkAndLastFourDigits= */ "",
                /* month= */ month,
                /* year= */ year,
                /* basicCardIssuerNetwork= */ network,
                /* issuerIconDrawableId= */ iconId,
                /* billingAddressId= */ "",
                /* serverId= */ "",
                /* instrumentId= */ 0,
                /* cardLabel= */ "",
                /* nickname= */ "",
                /* cardArtUrl= */ new GURL(""),
                /* virtualCardEnrollmentState= */ VirtualCardEnrollmentState.ENROLLED,
                /* productDescription= */ "",
                /* cardNameForAutofillDisplay= */ cardNameForAutofillDisplay,
                /* obfuscatedLastFourDigits= */ obfuscatedLastFourDigits,
                /* cvc= */ "",
                /* issuerId= */ "",
                /* benefitSource= */ "",
                /* productTermsUrl= */ null);
    }

    public static CreditCard createCreditCard(
            String name,
            String number,
            String month,
            String year,
            boolean isLocal,
            String nameForAutofillDisplay,
            String obfuscatedLastFourDigits,
            int iconId,
            String network) {
        return new CreditCard(
                /* guid= */ "",
                /* isUserConfirmed= */ false,
                /* isLocal= */ isLocal,
                /* isVirtual= */ false,
                /* name= */ name,
                /* number= */ number,
                /* networkAndLastFourDigits= */ "",
                /* month= */ month,
                year,
                /* basicCardIssuerNetwork= */ network,
                /* issuerIconDrawableId= */ iconId,
                /* billingAddressId= */ "",
                /* serverId= */ "",
                /* instrumentId= */ 0,
                /* cardLabel= */ "",
                /* nickname= */ "",
                /* cardArtUrl= */ null,
                /* virtualCardEnrollmentState= */ VirtualCardEnrollmentState.UNSPECIFIED,
                /* productDescription= */ "",
                /* cardNameForAutofillDisplay= */ nameForAutofillDisplay,
                /* obfuscatedLastFourDigits= */ obfuscatedLastFourDigits,
                /* cvc= */ "",
                /* issuerId= */ "",
                /* benefitSource= */ "",
                /* productTermsUrl= */ null);
    }

    /**
     * Creates a new {@code AutofillSuggestion} object using a builder pattern.
     *
     * @param label The main label of the suggestion.
     * @param secondaryLabel The secondary label of the suggestion.
     * @param subLabel The sublabel of the suggestion.
     * @param secondarySubLabel The secondary sublabel of the suggestion.
     * @param labelContentDescription The message to be announced for the main label of the
     *     suggestion.
     * @param suggestionType Type of the suggestion.
     * @param customIconUrl The {@link GURL} for the custom icon.
     * @param iconId The resource ID for the icon associated with the suggestion.
     * @param applyDeactivatedStyle Whether to apply deactivated style to the suggestion.
     * @param shouldDisplayTermsAvailable Whether to display terms message with the suggestion.
     * @param guid The payment method identifier associated with the suggestion.
     * @return A newly created, {@code AutofillSuggestion} object.
     */
    public static AutofillSuggestion createCreditCardSuggestion(
            String label,
            String secondaryLabel,
            String subLabel,
            String secondarySubLabel,
            String labelContentDescription,
            @SuggestionType int suggestionType,
            GURL customIconUrl,
            int iconId,
            boolean applyDeactivatedStyle,
            boolean shouldDisplayTermsAvailable,
            String guid) {
        PaymentsPayload payload =
                new PaymentsPayload(labelContentDescription, shouldDisplayTermsAvailable, guid);
        return new AutofillSuggestion.Builder()
                .setLabel(label)
                .setSecondaryLabel(secondaryLabel)
                .setSubLabel(subLabel)
                .setSecondarySubLabel(secondarySubLabel)
                .setSuggestionType(suggestionType)
                .setCustomIconUrl(customIconUrl)
                .setIconId(iconId)
                .setApplyDeactivatedStyle(applyDeactivatedStyle)
                .setPayload(payload)
                .build();
    }

    public static void addMaskedBankAccount(BankAccount bankAccount) {
        runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().addMaskedBankAccount(bankAccount));
    }

    public static void addEwallet(Ewallet ewallet) {
        runOnUiThreadBlocking(() -> AutofillTestHelperJni.get().addEwallet(ewallet));
    }

    private void registerDataObserver() {
        try {
            runOnUiThreadBlocking(
                    () ->
                            getPersonalDataManager()
                                    .registerDataObserver(
                                            mOnPersonalDataChangedHelper::notifyCalled));
            waitForPendingQueries();
        } catch (TimeoutException e) {
            throw new AssertionError(e);
        }
    }

    private void waitForPendingQueries() throws TimeoutException {
        int callCount = mOnPersonalDataChangedHelper.getCallCount();
        while (runOnUiThreadBlocking(
                () -> AutofillTestHelperJni.get().hasPendingPersonalDataManagerQueries(mProfile))) {
            mOnPersonalDataChangedHelper.waitForCallback(callCount);
            callCount = mOnPersonalDataChangedHelper.getCallCount();
        }
    }

    // Sends click event at the center of the `view` with the provided `flags`.
    public static ViewAction createClickActionWithFlags(int flags, boolean expectClickToSucceed) {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayed();
            }

            @Override
            public String getDescription() {
                return "simulate click through another UI surface";
            }

            @Override
            public void perform(UiController uiController, View view) {
                if (!singleTouchView(view, flags) && expectClickToSucceed) {
                    throw new PerformException.Builder()
                            .withActionDescription(this.getDescription())
                            .withViewDescription(HumanReadables.describe(view))
                            .withCause(new RuntimeException("Couldn't click the view"))
                            .build();
                }
                uiController.loopMainThreadUntilIdle();
            }
        };
    }

    public static ViewAction createClickActionWithFlags(int flags) {
        return createClickActionWithFlags(flags, true);
    }

    // Sends click event at the center of the `view` with the provided `flags`.
    private static boolean singleTouchView(View view, int flags) {
        int[] windowXY = new int[2];
        view.getLocationInWindow(windowXY);
        windowXY[0] += view.getWidth() / 2;
        windowXY[1] += view.getHeight() / 2;

        long downTime = SystemClock.uptimeMillis();
        View rootView = view.getRootView();
        if (!TouchCommon.dispatchTouchEvent(
                rootView,
                getMotionEventWithFlags(
                        downTime,
                        MotionEvent.ACTION_DOWN,
                        flags,
                        windowXY[0],
                        windowXY[1],
                        InputDevice.SOURCE_CLASS_POINTER))) {
            return false;
        }

        return TouchCommon.dispatchTouchEvent(
                rootView,
                getMotionEventWithFlags(
                        downTime,
                        MotionEvent.ACTION_UP,
                        flags,
                        windowXY[0],
                        windowXY[1],
                        InputDevice.SOURCE_CLASS_POINTER));
    }

    // Sends click event at the center of the `view` with the provided `flags`.
    public static boolean singleMouseClickView(View view) {
        int[] windowXY = new int[2];
        view.getLocationInWindow(windowXY);
        windowXY[0] += view.getWidth() / 2;
        windowXY[1] += view.getHeight() / 2;

        long downTime = SystemClock.uptimeMillis();
        View rootView = view.getRootView();
        if (!TouchCommon.dispatchTouchEvent(
                rootView,
                getMotionEvent(
                        downTime, MotionEvent.ACTION_DOWN, windowXY, InputDevice.SOURCE_MOUSE))) {
            return false;
        }

        return TouchCommon.dispatchTouchEvent(
                rootView,
                getMotionEvent(
                        downTime, MotionEvent.ACTION_UP, windowXY, InputDevice.SOURCE_MOUSE));
    }

    private static MotionEvent getMotionEvent(
            long downTime, int action, int[] windowXY, int device) {
        return getMotionEventWithFlags(downTime, action, 0x0, windowXY[0], windowXY[1], device);
    }

    private static MotionEvent getMotionEventWithFlags(
            long downTime, int action, int flags, int x, int y, int device) {
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id = 0;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = x;
        coords.y = y;
        coords.pressure = 1.0f;
        coords.size = 1.0f;
        return MotionEvent.obtain(
                /* downTime= */ downTime,
                /* eventTime= */ SystemClock.uptimeMillis(),
                /* action= */ action,
                /* pointerCount= */ 1,
                new MotionEvent.PointerProperties[] {props},
                new MotionEvent.PointerCoords[] {coords},
                /* metaState= */ 0,
                /* buttonState= */ 0,
                /* xPrecision= */ 1.0f,
                /* yPrecision= */ 1.0f,
                /* deviceId= */ 0,
                /* edgeFlags= */ 0,
                /* source= */ device,
                /* flags= */ flags);
    }

    @NativeMethods
    interface Natives {
        long getDateNDaysAgo(int days);

        void addServerCreditCard(@JniType("Profile*") Profile profile, CreditCard card);

        void addServerCreditCardWithAdditionalFields(
                @JniType("Profile*") Profile profile,
                CreditCard card,
                @JniType("std::u16string") String nickname,
                int cardIssuer);

        void setProfileUseStats(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") String guid,
                int count,
                int daysSinceLastUsed);

        int getProfileUseCount(
                @JniType("Profile*") Profile profile, @JniType("std::string") String guid);

        long getProfileUseDate(
                @JniType("Profile*") Profile profile, @JniType("std::string") String guid);

        @JniType("std::string")
        String addCreditCardWithUseStats(
                @JniType("Profile*") Profile profile,
                CreditCard card,
                int count,
                int daysSinceLastUsed);

        int getCreditCardUseCount(
                @JniType("Profile*") Profile profile, @JniType("std::string") String guid);

        long getCreditCardUseDate(
                @JniType("Profile*") Profile profile, @JniType("std::string") String guid);

        long getCurrentDate();

        void clearServerData(@JniType("Profile*") Profile profile);

        boolean hasPendingPersonalDataManagerQueries(@JniType("Profile*") Profile profile);

        void setSyncService(@JniType("Profile*") Profile profile);

        void addMaskedBankAccount(BankAccount bankAccount);

        void addEwallet(@JniType("autofill::Ewallet") Ewallet ewallet);
    }
}
