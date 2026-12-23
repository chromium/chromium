// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/lazy_load.js';

import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {AutofillAiWalletNoticeFunnelEvents, loadTimeData, MetricsBrowserProxyImpl} from 'chrome://settings/settings.js';
import type {CrButtonElement, CrInputElement, SettingsAutofillAiAddOrEditDialogElement} from 'chrome://settings/lazy_load.js';
import {EntityDataManagerProxyImpl, EntityTypeName} from 'chrome://settings/lazy_load.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestEntityDataManagerProxy} from './test_entity_data_manager_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
// clang-format on

const AttributeTypeDataType = chrome.autofillPrivate.AttributeTypeDataType;
type DateValue = chrome.autofillPrivate.DateValue;

suite('AutofillAiAddOrEditDialogUiTest', function() {
  let dialog: SettingsAutofillAiAddOrEditDialogElement;
  let entityDataManager: TestEntityDataManagerProxy;
  let testEntityInstance: chrome.autofillPrivate.EntityInstance;
  let testAttributeTypes: chrome.autofillPrivate.AttributeType[];

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isAutofillRegionalizedPrivatePassesUxRefineEnabled: false,
      mustShowEquallyWeightedButtonsForPrivatePasses: false,
    });

    entityDataManager = new TestEntityDataManagerProxy();
    EntityDataManagerProxyImpl.setInstance(entityDataManager);

    testEntityInstance = {
      type: {
        typeName: 2,
        typeNameAsString: 'Vehicle',
        addEntityTypeString: 'Add vehicle',
        editEntityTypeString: 'Edit vehicle',
        deleteEntityTypeString: 'Delete vehicle',
        supportsWalletStorage: true,
        passType: chrome.autofillPrivate.EntityPassType.PUBLIC_PASS,
      },
      attributeInstances: [
        {
          type: {
            typeName: 10,
            typeNameAsString: 'Make',
            dataType: AttributeTypeDataType.STRING,
          },
          value: 'Toyota',
        },
        {
          type: {
            typeName: 13,
            typeNameAsString: 'Owner',
            dataType: AttributeTypeDataType.STRING,
          },
          value: 'Mark Nolan',
        },
        {
          type: {
            typeName: 16,
            typeNameAsString: 'VIN',
            dataType: AttributeTypeDataType.STRING,
          },
          value: 'ABCDE123',
        },
      ],
      guid: 'e4bbe384-ee63-45a4-8df3-713a58fdc181',
      nickname: 'My car',
    };
    testAttributeTypes = [
      {
        typeName: 10,
        typeNameAsString: 'Make',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 11,
        typeNameAsString: 'Model',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 12,
        typeNameAsString: 'Year',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 13,
        typeNameAsString: 'Owner',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 14,
        typeNameAsString: 'Plate number',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 15,
        typeNameAsString: 'Plate state',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 16,
        typeNameAsString: 'VIN',
        dataType: AttributeTypeDataType.STRING,
      },
    ];
    entityDataManager.setGetAllAttributeTypesForEntityTypeNameResponse(
        testAttributeTypes);
    entityDataManager.setGetAccountInfoResponse({
      email: 'test@example.com',
      isSyncEnabledForAutofillProfiles: true,
      isEligibleForAddressAccountStorage: true,
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
  });

  interface AddOrEditParamsInterface {
    // Whether the add or edit dialog should be confirmed or cancelled.
    confirmed: boolean;
    // True if the user is adding an entity instance, false if the user is
    // editing an entity instance.
    add: boolean;
    // Whether the public pass Wallet disclosure notice feature is enabled.
    enableWalletDisclosureNotice?: boolean;
    // The details returned by `getDetailsForUpsertPass` when the disclosure
    // notice feature is enabled.
    upsertPassDetails?: chrome.autofillPrivate.UpsertPassDetails|null;
    // The title of the test.
    title: string;
  }

  const addOrEditEntityInstanceParams: AddOrEditParamsInterface[] = [
    {confirmed: true, add: true, title: 'AddEntityInstanceConfirmed'},
    {
      confirmed: true,
      add: true,
      enableWalletDisclosureNotice: true,
      upsertPassDetails: {
        legalMessageLines: [],
        contextToken: 'test-context-token',
      },
      title: 'AddEntityInstanceConfirmed_WithWalletDisclosureDetails',
    },
    {
      confirmed: true,
      add: true,
      enableWalletDisclosureNotice: true,
      upsertPassDetails: null,
      title: 'AddEntityInstanceConfirmed_WithoutWalletDisclosureDetails',
    },
    {confirmed: true, add: false, title: 'EditEntityInstanceConfirmed'},
    {confirmed: false, add: true, title: 'AddEntityInstanceCancelled'},
    {confirmed: false, add: false, title: 'EditEntityInstanceCancelled'},
  ];

  addOrEditEntityInstanceParams.forEach((params) => {
    test(params.title, async function() {
      loadTimeData.overrideValues({
        enableWalletDisclosureNoticePublicPass:
            !!params.enableWalletDisclosureNotice,
      });
      entityDataManager.setGetDetailsForUpsertPassResponse(
          params.upsertPassDetails ?? null);

      const newAttributeInstanceValue = 'BMW';
      let expectedEntityInstance: chrome.autofillPrivate.EntityInstance;

      // Populate the dialog's entity instance and title and set expectations.
      if (params.add) {
        expectedEntityInstance = {
          type: testEntityInstance.type,
          attributeInstances: [
            {
              type: {
                typeName: 10,
                typeNameAsString: 'Make',
                dataType: AttributeTypeDataType.STRING,
              },
              value: newAttributeInstanceValue,
            },
          ],
          guid: '',
          nickname: '',
        };

        dialog.entityInstance = {
          type: testEntityInstance.type,
          attributeInstances: [],
          guid: '',
          nickname: '',
        };
        dialog.dialogTitle = testEntityInstance.type.addEntityTypeString;
      } else {
        expectedEntityInstance = structuredClone(testEntityInstance);
        expectedEntityInstance.attributeInstances[0]!.value =
            newAttributeInstanceValue;

        dialog.entityInstance = structuredClone(testEntityInstance);
        dialog.dialogTitle = testEntityInstance.type.editEntityTypeString;
      }
      document.body.appendChild(dialog);
      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      // Verify that the dialog title is correct.
      const dialogTitle =
          dialog.shadowRoot.querySelector<HTMLElement>('div[slot="title"]');
      assertTrue(
          dialogTitle!.textContent.includes(
              params.add ? 'Add vehicle' : 'Edit vehicle'));

      // Edit first field.
      const firstAttributeInstanceField =
          dialog.shadowRoot.querySelector<CrInputElement>(
              '#attribute-instance-field');
      assertTrue(!!firstAttributeInstanceField);
      firstAttributeInstanceField.value = newAttributeInstanceValue;
      await microtasksFinished();

      if (params.confirmed) {
        // Verify that the entity instance was changed.
        const saveButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
        assertTrue(!!saveButton);

        // Expect storedInWallet to be set if supportsWalletStorage is true
        // and only when new entities.
        if (params.add && testEntityInstance.type.supportsWalletStorage) {
          if (params.enableWalletDisclosureNotice) {
            if (params.upsertPassDetails) {
              expectedEntityInstance.storedInWallet = true;
              expectedEntityInstance.contextToken =
                  params.upsertPassDetails.contextToken;
            } else {
              expectedEntityInstance.storedInWallet = false;
            }
          } else {
            expectedEntityInstance.storedInWallet = true;
          }
        }

        const dialogConfirmedPromise =
            eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
                'autofill-ai-add-or-edit-done', dialog);
        saveButton.click();

        const dialogConfirmedEvent = await dialogConfirmedPromise;
        await microtasksFinished();

        assertFalse(dialog.$.dialog.getNative().open);
        assertDeepEquals(expectedEntityInstance, dialogConfirmedEvent.detail);
      } else {
        // Verify that the entity instance was not changed.
        const cancelButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.cancel-button');
        assertTrue(!!cancelButton);
        const dialogCancelledPromise =
            eventToPromise('cancel', dialog.$.dialog);
        cancelButton.click();

        await dialogCancelledPromise;
        assertFalse(dialog.$.dialog.getNative().open);
      }
    });
  });

  test('AddOrEditEntityInstanceValidationError', async function() {
    dialog.entityInstance = testEntityInstance;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    // The validation error should not be visible yet and the save button
    // should be enabled.
    const validationError =
        dialog.shadowRoot.querySelector<HTMLElement>('#validation-error-top');
    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    assertTrue(!!validationError);
    assertTrue(!!saveButton);
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);

    // Simulate that the user writes only one whitespace (' ') character in all
    // fields.
    const attributeInstanceFields =
        dialog.shadowRoot.querySelectorAll<CrInputElement>(
            '#attribute-instance-field');
    assertTrue(!!attributeInstanceFields);
    attributeInstanceFields.forEach(
        (attributeInstanceField: CrInputElement) =>
            attributeInstanceField.value = ' ');
    await microtasksFinished();
    attributeInstanceFields[0]!.dispatchEvent(new Event('input'));
    await microtasksFinished();

    // All fields are empty, but the save button was not clicked yet, so there
    // is no validation error.
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);

    saveButton.click();
    await microtasksFinished();
    // All fields are empty and the save button was clicked, so the validation
    // error should be visible and the save button should be disabled.
    assertTrue(isVisible(validationError));
    assertTrue(saveButton.disabled);

    attributeInstanceFields[0]!.value = 'something';
    await microtasksFinished();
    attributeInstanceFields[0]!.dispatchEvent(new Event('input'));
    await microtasksFinished();

    // One field is not empty, so the validation error should not be visible
    // anymore and the save button should be enabled.
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);
  });

  test('RequiredFieldsValidation', async function() {
    document.documentElement.lang = 'en';
    const requiredAttributes = [testAttributeTypes[0]!];

    entityDataManager.setGetRequiredAttributeTypesForEntityTypeNameResponse(
        requiredAttributes);

    // Initialize empty dialog to ensure that none of the fields are filled.
    dialog.entityInstance = {
      type: testEntityInstance.type,
      attributeInstances: [],
      guid: '',
      nickname: '',
    };
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    const validationError =
        dialog.shadowRoot.querySelector<HTMLElement>('#validation-error-top');
    const inputs = dialog.shadowRoot.querySelectorAll<CrInputElement>(
        '#attribute-instance-field');

    // Helper to simulate input.
    const simulateInput = async (inputIndex: number, value: string) => {
      const input = inputs[inputIndex]!;
      input.value = value;
      input.fire('value-changed', {value: value});
      input.dispatchEvent(new Event('input', {bubbles: true, composed: true}));
      await microtasksFinished();
    };

    // Empty Form.
    saveButton!.click();
    await microtasksFinished();

    // Both required fields are empty.
    assertTrue(
        saveButton!.disabled,
        'Should be disabled when required fields are empty');
    assertTrue(isVisible(validationError));

    // Fill non-required field.
    await simulateInput(1, 'Corolla');

    // Still invalid.
    assertTrue(
        saveButton!.disabled,
        'Should stay disabled if only non-required field is filled');
    assertTrue(isVisible(validationError));

    // Index 0 is required and empty.
    assertTrue(inputs[0]!.invalid, 'Required field should be marked invalid');
    // Index 1 is not required.
    assertFalse(
        inputs[1]!.invalid, 'Optional field should not be marked invalid');
    // Verify error message.
    assertTrue(
        validationError!.innerText.includes('Make'),
        'Error message should explicitly list missing field names');

    // Fill the required field.
    await simulateInput(0, 'Toyota');

    // Valid!
    assertFalse(saveButton!.disabled, 'Should be enabled');
    assertFalse(isVisible(validationError));
    assertFalse(
        inputs[0]!.invalid, 'Required field should be valid after input');
  });

  test('FooterVisibleForEligibleEntityWithEmail', async function() {
    const userEmail = 'test@example.com';
    entityDataManager.setGetAccountInfoResponse({
      email: userEmail,
      isSyncEnabledForAutofillProfiles: true,
      isEligibleForAddressAccountStorage: true,
    });

    // Use an eligible private pass entity to test the generic wallet notice.
    const newEntity = structuredClone(testEntityInstance);
    newEntity.guid = '';
    newEntity.type.typeName = 0;
    newEntity.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newEntity;
    loadTimeData.overrideValues({
      saveInfoToWalletSettingsAccountNotice:
          'Save to $1. You can $2 in $3 for $4.',
      autofillAiManageYourInfo: 'manage your info',
      managePrivatePassesUrl: 'https://support.google.com/wallet',
      googleWalletTitle: 'Google Wallet',
    });

    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertFalse(footer.hidden, 'Footer should be visible for eligible entity');
  });

  test('FooterVisibleForIneligibleEntity', async function() {
    entityDataManager.setGetAccountInfoResponse({
      email: 'test@example.com',
      isSyncEnabledForAutofillProfiles: true,
      isEligibleForAddressAccountStorage: true,
    });

    // Create ineligible entity.
    const ineligibleEntity = structuredClone(testEntityInstance);
    ineligibleEntity.type.supportsWalletStorage = false;
    ineligibleEntity.guid = '';

    dialog.entityInstance = ineligibleEntity;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertFalse(
        footer.hidden, 'Footer should be visible for ineligible entity');
    assertTrue(footer.innerText.includes('Your info is saved to your device'));
  });

  test('FooterShowsPrivatePassNoticeWhenUxRefineEnabled', async function() {
    entityDataManager.setGetAccountInfoResponse({
      email: 'test@example.com',
      isSyncEnabledForAutofillProfiles: true,
      isEligibleForAddressAccountStorage: true,
    });

    // A new private pass entity eligible for Wallet storage shows the private
    // pass notice when the UX refine flag is on.
    const newEntity = structuredClone(testEntityInstance);
    newEntity.guid = '';
    newEntity.type.typeName = 0;
    newEntity.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newEntity;
    loadTimeData.overrideValues({
      isAutofillRegionalizedPrivatePassesUxRefineEnabled: true,
      saveInfoToWalletPrivatePassAccountNotice:
          'Save your info in $1. You can control $2 for $3.',
      googleWalletTitle: 'Google Wallet',
      autofillAiHowThisInfoIsUsedAcrossGoogle:
          'how this info is used across Google',
      autofillAiPrivacyPolicy: 'Privacy Policy',
      managePrivatePassesUrl: 'https://support.google.com/wallet',
    });

    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertFalse(footer.hidden);
    assertTrue(footer.innerText.includes('Google Wallet'));
    assertTrue(footer.innerText.includes('test@example.com'));
    // The notice and the Privacy Policy link are separate paragraphs.
    const paragraphs = footer.querySelectorAll<HTMLElement>(':scope > div');
    assertEquals(2, paragraphs.length);
    const noticeLinks = paragraphs[0]!.querySelectorAll<HTMLAnchorElement>('a');
    assertEquals(1, noticeLinks.length);
    assertEquals('https://support.google.com/wallet', noticeLinks[0]!.href);
    assertEquals('_blank', noticeLinks[0]!.target);
    assertEquals(
        'how this info is used across Google', noticeLinks[0]!.textContent);
    const privacyPolicyLinks =
        paragraphs[1]!.querySelectorAll<HTMLAnchorElement>('a');
    assertEquals(1, privacyPolicyLinks.length);
    assertEquals(
        'https://policies.google.com/privacy', privacyPolicyLinks[0]!.href);
    assertEquals('_blank', privacyPolicyLinks[0]!.target);
    assertEquals('Privacy Policy', privacyPolicyLinks[0]!.textContent.trim());
    assertEquals('Privacy Policy', paragraphs[1]!.textContent.trim());
  });

  test('AsyncSave_ShowsSpinnerAndDisablesButton', async function() {
    loadTimeData.overrideValues({enableAutofillAiWalletPrivatePasses: true});

    // Disable auto-resolve to test the pending state
    entityDataManager.setAutoResolveSave(false);

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');

    // Initialize empty dialog to ensure that none of the fields are filled.
    dialog.entityInstance = {
      type: testEntityInstance.type,
      attributeInstances: [{type: testAttributeTypes[0]!, value: 'Test Value'}],
      guid: '',
      nickname: '',
    };
    dialog.entityInstance.type.supportsWalletStorage = true;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    const spinner = dialog.shadowRoot.querySelector<HTMLElement>('.spinner');

    assertTrue(!!saveButton);
    assertTrue(!!spinner);

    assertFalse(isVisible(spinner));
    assertTrue(saveButton.innerText.includes('Save'));

    saveButton.click();
    await microtasksFinished();

    // The proxy should hold the promise in pending state.
    assertTrue(isVisible(spinner));
    assertEquals(
        getComputedStyle(saveButton).color,
        getComputedStyle(spinner).backgroundColor);

    entityDataManager.resolveSave();

    // Verify Dialog closes.
    await microtasksFinished();
    assertFalse(dialog.$.dialog.getNative().open);
  });

  test('StandaloneWalletIconWithGradient', async function() {
    loadTimeData.overrideValues({
      isAutofillAiWalletPassBranding2026Enabled: true,
      autofillEnableGradientGoogleLogos: true,
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
    const newPrivatePass = structuredClone(testEntityInstance);
    newPrivatePass.guid = '';
    newPrivatePass.type.supportsWalletStorage = true;
    newPrivatePass.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newPrivatePass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const standaloneIconImg = dialog.shadowRoot.querySelector<HTMLImageElement>(
        '.title-icon-container-standalone img');
    // .title-icon-container-standalone is only present in Google Chrome
    // branded builds.
    if (standaloneIconImg) {
      assertTrue(standaloneIconImg.srcset.includes(
          'IDR_AUTOFILL_GOOGLE_WALLET_ICON_WITH_GRADIENT'));
    }
  });

  test('StandaloneWalletIconWithoutGradient', async function() {
    loadTimeData.overrideValues({
      isAutofillAiWalletPassBranding2026Enabled: true,
      autofillEnableGradientGoogleLogos: false,
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
    const newPrivatePass = structuredClone(testEntityInstance);
    newPrivatePass.guid = '';
    newPrivatePass.type.supportsWalletStorage = true;
    newPrivatePass.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newPrivatePass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const standaloneIconImg = dialog.shadowRoot.querySelector<HTMLImageElement>(
        '.title-icon-container-standalone img');
    // .title-icon-container-standalone is only present in Google Chrome
    // branded builds.
    if (standaloneIconImg) {
      assertTrue(
          standaloneIconImg.srcset.includes('IDR_AUTOFILL_GOOGLE_WALLET_ICON'));
      assertFalse(standaloneIconImg.srcset.includes(
          'IDR_AUTOFILL_GOOGLE_WALLET_ICON_WITH_GRADIENT'));
    }
  });

  test('WalletLogoWithGradient', async function() {
    loadTimeData.overrideValues({
      isAutofillAiWalletPassBranding2026Enabled: false,
      autofillEnableGradientGoogleLogos: true,
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
    const newPrivatePass = structuredClone(testEntityInstance);
    newPrivatePass.guid = '';
    newPrivatePass.type.supportsWalletStorage = true;
    newPrivatePass.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newPrivatePass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const brandingImage = dialog.shadowRoot.querySelector('#branding-image');
    // `#branding-image` is only present in Google Chrome branded builds.
    if (brandingImage) {
      const source = brandingImage.querySelector('source');
      const img = brandingImage.querySelector('img');
      assertTrue(!!source);
      assertTrue(!!img);
      assertTrue(source.srcset.includes(
          'IDR_AUTOFILL_GOOGLE_WALLET_WITH_GRADIENT_DARK'));
      assertTrue(
          img.srcset.includes('IDR_AUTOFILL_GOOGLE_WALLET_WITH_GRADIENT'));
    }
  });

  test('WalletLogoWithoutGradient', async function() {
    loadTimeData.overrideValues({
      isAutofillAiWalletPassBranding2026Enabled: false,
      autofillEnableGradientGoogleLogos: false,
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
    const newPrivatePass = structuredClone(testEntityInstance);
    newPrivatePass.guid = '';
    newPrivatePass.type.supportsWalletStorage = true;
    newPrivatePass.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = newPrivatePass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const brandingImage = dialog.shadowRoot.querySelector('#branding-image');
    // `#branding-image` is only present in Google Chrome branded builds.
    if (brandingImage) {
      const source = brandingImage.querySelector('source');
      const img = brandingImage.querySelector('img');
      assertTrue(!!source);
      assertTrue(!!img);
      assertTrue(source.srcset.includes('IDR_AUTOFILL_GOOGLE_WALLET_DARK'));
      assertFalse(source.srcset.includes(
          'IDR_AUTOFILL_GOOGLE_WALLET_WITH_GRADIENT_DARK'));
      assertTrue(img.srcset.includes('IDR_AUTOFILL_GOOGLE_WALLET'));
      assertFalse(
          img.srcset.includes('IDR_AUTOFILL_GOOGLE_WALLET_WITH_GRADIENT'));
    }
  });

  interface ConsentStringNamesParamsInterface {
    // Whether `enableAutofillAiWalletPrivatePasses` is enabled.
    enableAutofillAiWalletPrivatePasses: boolean;
    // Whether `isAutofillRegionalizedPrivatePassesUxRefineEnabled` is enabled.
    isAutofillRegionalizedPrivatePassesUxRefineEnabled?: boolean;
    // The pass type of the entity being added.
    passType: chrome.autofillPrivate.EntityPassType;
    // Whether the entity type supports Wallet storage.
    supportsWalletStorage: boolean;
    // The expected `consentStringNames` on the saved entity, or undefined if
    // it should be left unset.
    expectedConsentStringNames?: string[];
    // The title of the test.
    title: string;
  }

  const consentStringNamesParams: ConsentStringNamesParamsInterface[] = [
    // Tests that saving a new private pass to Wallet records the private-pass
    // notice and privacy policy strings when
    // `isAutofillRegionalizedPrivatePassesUxRefineEnabled` is on.
    {
      enableAutofillAiWalletPrivatePasses: true,
      isAutofillRegionalizedPrivatePassesUxRefineEnabled: true,
      passType: chrome.autofillPrivate.EntityPassType.PRIVATE_PASS,
      supportsWalletStorage: true,
      expectedConsentStringNames: [
        'googleWalletTitle',
        'autofillAiHowThisInfoIsUsedAcrossGoogle',
        'saveInfoToWalletPrivatePassAccountNotice',
        'autofillAiPrivacyPolicy',
      ],
      title: 'ConsentStringNames_NewPrivatePass_UxRefineEnabled',
    },
    // Tests that saving a new private pass to Wallet records the settings
    // account notice strings regardless of
    // `enableAutofillAiWalletPrivatePasses`.
    {
      enableAutofillAiWalletPrivatePasses: true,
      passType: chrome.autofillPrivate.EntityPassType.PRIVATE_PASS,
      supportsWalletStorage: true,
      expectedConsentStringNames: [
        'googleWalletTitle',
        'autofillAiManageYourInfo',
        'saveInfoToWalletSettingsAccountNotice',
      ],
      title: 'ConsentStringNames_NewPrivatePass_WalletPrivatePassesEnabled',
    },
    {
      enableAutofillAiWalletPrivatePasses: false,
      passType: chrome.autofillPrivate.EntityPassType.PRIVATE_PASS,
      supportsWalletStorage: true,
      expectedConsentStringNames: [
        'googleWalletTitle',
        'autofillAiManageYourInfo',
        'saveInfoToWalletSettingsAccountNotice',
      ],
      title: 'ConsentStringNames_NewPrivatePass_WalletPrivatePassesDisabled',
    },
    // Tests that saving a new public pass to Wallet omits `consentStringNames`
    // because public passes use `contextToken` instead.
    {
      enableAutofillAiWalletPrivatePasses: true,
      passType: chrome.autofillPrivate.EntityPassType.PUBLIC_PASS,
      supportsWalletStorage: true,
      title: 'ConsentStringNames_NewPublicPass',
    },
    // Tests that saving a local-only private pass omits `consentStringNames`.
    {
      enableAutofillAiWalletPrivatePasses: true,
      passType: chrome.autofillPrivate.EntityPassType.PRIVATE_PASS,
      supportsWalletStorage: false,
      title: 'ConsentStringNames_LocalSave',
    },
  ];

  consentStringNamesParams.forEach((params) => {
    test(params.title, async function() {
      loadTimeData.overrideValues({
        enableAutofillAiWalletPrivatePasses:
            params.enableAutofillAiWalletPrivatePasses,
        enableWalletDisclosureNoticePublicPass: false,
        isAutofillRegionalizedPrivatePassesUxRefineEnabled:
            !!params.isAutofillRegionalizedPrivatePassesUxRefineEnabled,
      });

      // Recreate the dialog after overriding `loadTimeData` since
      // `enableSavePrivatePassesToWallet_` is read on construction.
      dialog =
          document.createElement('settings-autofill-ai-add-or-edit-dialog');
      const newEntity = structuredClone(testEntityInstance);
      newEntity.guid = '';
      newEntity.type.passType = params.passType;
      newEntity.type.supportsWalletStorage = params.supportsWalletStorage;
      dialog.entityInstance = newEntity;
      document.body.appendChild(dialog);

      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
      assertTrue(!!footer);
      assertFalse(footer.hidden);

      const saveButton =
          dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
      assertTrue(!!saveButton);
      const dialogConfirmedPromise =
          eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
              'autofill-ai-add-or-edit-done', dialog);
      saveButton.click();

      const dialogConfirmedEvent = await dialogConfirmedPromise;
      await microtasksFinished();

      assertEquals(
          params.supportsWalletStorage,
          dialogConfirmedEvent.detail.storedInWallet);
      assertDeepEquals(
          params.expectedConsentStringNames,
          dialogConfirmedEvent.detail.consentStringNames);
    });
  });

  // Tests that a Wallet-eligible private pass falls back to a local save
  // without `consentStringNames` when no account email is available.
  test('PrivatePass_WithoutEmail_SavesLocally', async function() {
    loadTimeData.overrideValues({
      enableAutofillAiWalletPrivatePasses: true,
    });
    entityDataManager.setGetAccountInfoResponse(undefined);

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
    const newEntity = structuredClone(testEntityInstance);
    newEntity.guid = '';
    newEntity.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    newEntity.type.supportsWalletStorage = true;
    dialog.entityInstance = newEntity;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertTrue(footer.hidden);

    const saveButton =
        dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
    assertTrue(!!saveButton);
    const dialogConfirmedPromise =
        eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
            'autofill-ai-add-or-edit-done', dialog);
    saveButton.click();

    const dialogConfirmedEvent = await dialogConfirmedPromise;
    await microtasksFinished();

    assertFalse(dialogConfirmedEvent.detail.storedInWallet!);
    assertEquals(undefined, dialogConfirmedEvent.detail.consentStringNames);
  });

  // Tests that both the cancel and save buttons are styled as tonal for a
  // private pass when `mustShowEquallyWeightedButtonsForPrivatePasses` is
  // `true`.
  test('EquallyWeightedButtonsForPrivatePassWhenEnabled', async function() {
    loadTimeData.overrideValues({
      mustShowEquallyWeightedButtonsForPrivatePasses: true,
    });

    const privatePass = structuredClone(testEntityInstance);
    privatePass.type.passType =
        chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
    dialog.entityInstance = privatePass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const cancelButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.cancel-button');
    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    assertTrue(!!cancelButton);
    assertTrue(!!saveButton);
    assertTrue(cancelButton.classList.contains('tonal-button'));
    assertTrue(saveButton.classList.contains('tonal-button'));
    assertEquals(
        getComputedStyle(saveButton).backgroundColor,
        getComputedStyle(cancelButton).backgroundColor);
    assertEquals(
        getComputedStyle(saveButton).color,
        getComputedStyle(cancelButton).color);
  });

  // Tests that the cancel and save buttons are not styled as tonal for a
  // private pass when `mustShowEquallyWeightedButtonsForPrivatePasses` is
  // `false`.
  test(
      'EquallyWeightedButtonsNotShownForPrivatePassWhenDisabled',
      async function() {
        loadTimeData.overrideValues({
          mustShowEquallyWeightedButtonsForPrivatePasses: false,
        });

        const privatePass = structuredClone(testEntityInstance);
        privatePass.type.passType =
            chrome.autofillPrivate.EntityPassType.PRIVATE_PASS;
        dialog.entityInstance = privatePass;
        document.body.appendChild(dialog);

        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const cancelButton =
            dialog.shadowRoot.querySelector<CrButtonElement>('.cancel-button');
        const saveButton =
            dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
        assertTrue(!!cancelButton);
        assertTrue(!!saveButton);
        assertFalse(cancelButton.classList.contains('tonal-button'));
        assertFalse(saveButton.classList.contains('tonal-button'));
        assertNotEquals(
            getComputedStyle(saveButton).backgroundColor,
            getComputedStyle(cancelButton).backgroundColor);
      });

  // Tests that the cancel and save buttons are not styled as tonal for a
  // public pass even when `mustShowEquallyWeightedButtonsForPrivatePasses`
  // is `true`.
  test('EquallyWeightedButtonsNotShownForPublicPass', async function() {
    loadTimeData.overrideValues({
      mustShowEquallyWeightedButtonsForPrivatePasses: true,
    });

    const publicPass = structuredClone(testEntityInstance);
    publicPass.type.passType =
        chrome.autofillPrivate.EntityPassType.PUBLIC_PASS;
    dialog.entityInstance = publicPass;
    document.body.appendChild(dialog);

    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const cancelButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.cancel-button');
    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    assertTrue(!!cancelButton);
    assertTrue(!!saveButton);
    assertFalse(cancelButton.classList.contains('tonal-button'));
    assertFalse(saveButton.classList.contains('tonal-button'));
  });
});

suite('AutofillAiAddOrEditDialogSelectElementUiTest', function() {
  let dialog: SettingsAutofillAiAddOrEditDialogElement;
  let entityDataManager: TestEntityDataManagerProxy;
  let testEntityInstance: chrome.autofillPrivate.EntityInstance;
  let testAttributeTypes: chrome.autofillPrivate.AttributeType[];
  let testCountryAttributeInstance: chrome.autofillPrivate.AttributeInstance;
  let testDateAttributeInstance: chrome.autofillPrivate.AttributeInstance;

  async function simulateCountryChange(
      countrySelect: HTMLSelectElement, newCountryCode: string) {
    countrySelect.value = newCountryCode;
    countrySelect.dispatchEvent(new CustomEvent('change'));
    await microtasksFinished();
  }

  function simulateSelectChange(select: HTMLSelectElement, value: string) {
    select.value = value;
    select.dispatchEvent(new CustomEvent('change'));
  }

  function simulateDateChange(
      monthSelect: HTMLSelectElement, daySelect: HTMLSelectElement,
      yearSelect: HTMLSelectElement, newDate: DateValue) {
    simulateSelectChange(monthSelect, newDate.month);
    simulateSelectChange(daySelect, newDate.day);
    simulateSelectChange(yearSelect, newDate.year);
    return microtasksFinished();
  }

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.documentElement.lang = 'en';

    entityDataManager = new TestEntityDataManagerProxy();
    EntityDataManagerProxyImpl.setInstance(entityDataManager);

    testCountryAttributeInstance = {
      type: {
        typeName: 1,
        typeNameAsString: 'Country',
        dataType: AttributeTypeDataType.COUNTRY,
      },
      value: 'Germany',
    };
    testDateAttributeInstance = {
      type: {
        typeName: 2,
        typeNameAsString: 'Issue date',
        dataType: AttributeTypeDataType.DATE,
      },
      value: {
        month: '5',
        day: '20',
        year: '2025',
      },
    };

    // For easier testing, the test entity instance has no attributes. The tests
    // will populate the attributes they need.
    testEntityInstance = {
      type: {
        typeName: 1,
        typeNameAsString: 'Passport',
        addEntityTypeString: 'Add passport',
        editEntityTypeString: 'Edit passport',
        deleteEntityTypeString: 'Delete passport',
        supportsWalletStorage: false,
        passType: chrome.autofillPrivate.EntityPassType.PRIVATE_PASS,
      },
      attributeInstances: [],
      guid: 'e4bbe384-ee63-45a4-8df3-713a58fdc181',
      nickname: 'My passport',
    };
    testAttributeTypes = [
      {
        typeName: 0,
        typeNameAsString: 'Name',
        dataType: AttributeTypeDataType.STRING,
      },
      {
        typeName: 1,
        typeNameAsString: 'Country',
        dataType: AttributeTypeDataType.COUNTRY,
      },
      {
        typeName: 2,
        typeNameAsString: 'Issue date',
        dataType: AttributeTypeDataType.DATE,
      },
    ];
    entityDataManager.setGetAllAttributeTypesForEntityTypeNameResponse(
        testAttributeTypes);

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
  });

  interface AddOrEditEntityInstanceCountryParamsInterface {
    // True if the user is adding an entity instance, false if the user is
    // editing an entity instance.
    add: boolean;
    // If true, the country is changed. This param should always be true for
    // adding.
    changeCountry: boolean;
    // The title of the test.
    title: string;
  }

  const addOrEditEntityInstanceCountryParams:
      AddOrEditEntityInstanceCountryParamsInterface[] = [
        {add: true, changeCountry: true, title: 'AddEntityInstanceCountry'},
        {
          add: false,
          changeCountry: true,
          title: 'EditEntityInstanceCountry',
        },
        {
          add: false,
          changeCountry: false,
          title: 'EditEntityInstanceDontChangeCountry',
        },
      ];

  addOrEditEntityInstanceCountryParams.forEach((params) => {
    test(params.title, async function() {
      // Set up the test.
      const oldCountryCode = 'DE';
      const newCountryCode = 'CH';
      if (!params.add) {
        testEntityInstance.attributeInstances.push(
            testCountryAttributeInstance);
      }
      dialog.entityInstance = structuredClone(testEntityInstance);
      document.body.appendChild(dialog);
      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      // Retrieve the country selector.
      const countrySelect =
          dialog.shadowRoot.querySelector<HTMLSelectElement>('#country-select');
      assertTrue(!!countrySelect);
      if (params.add) {
        assertEquals('', countrySelect.value);
        assertTrue(countrySelect.textContent.includes('Select'));
      } else {
        assertEquals(oldCountryCode, countrySelect.value);
        assertTrue(countrySelect.textContent.includes('Germany'));
      }

      if (params.changeCountry) {
        await simulateCountryChange(countrySelect, newCountryCode);
      }

      // Confirm the dialog and verify that the new country code is saved.
      const saveButton =
          dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
      assertTrue(!!saveButton);

      const dialogConfirmedPromise =
          eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
              'autofill-ai-add-or-edit-done', dialog);
      saveButton.click();

      const dialogConfirmedEvent = await dialogConfirmedPromise;
      await microtasksFinished();

      const expectedEntityInstance = structuredClone(testEntityInstance);
      expectedEntityInstance.attributeInstances = [{
        type: {
          typeName: 1,
          typeNameAsString: 'Country',
          dataType: AttributeTypeDataType.COUNTRY,
        },
        value: params.changeCountry ? newCountryCode : oldCountryCode,
      }];

      assertDeepEquals(expectedEntityInstance, dialogConfirmedEvent.detail);
    });
  });

  interface AddOrEditEntityInstanceDateParamsInterface {
    // True if the user is adding an entity instance, false if the user is
    // editing an entity instance.
    add: boolean;
    // If true, the date is changed. This param should always be true for
    // adding.
    changeDate: boolean;
    // The title of the test.
    title: string;
  }

  const addOrEditEntityInstanceDateParams:
      AddOrEditEntityInstanceDateParamsInterface[] = [
        {add: true, changeDate: true, title: 'AddEntityInstanceDate'},
        {
          add: false,
          changeDate: true,
          title: 'EditEntityInstanceDate',
        },
        {
          add: false,
          changeDate: false,
          title: 'EditEntityInstanceDontChangeDate',
        },
      ];

  addOrEditEntityInstanceDateParams.forEach((params) => {
    test(params.title, async function() {
      // Set up the test.
      const oldDate: DateValue = testDateAttributeInstance.value as DateValue;
      const newDate: DateValue = {
        month: '3',
        day: '25',
        year: '2024',
      };
      if (!params.add) {
        testEntityInstance.attributeInstances.push(testDateAttributeInstance);
      }
      dialog.entityInstance = structuredClone(testEntityInstance);
      document.body.appendChild(dialog);
      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      // Retrieve the date selectors.
      const monthSelect =
          dialog.shadowRoot.querySelector<HTMLSelectElement>('#month-select');
      const daySelect =
          dialog.shadowRoot.querySelector<HTMLSelectElement>('#day-select');
      const yearSelect =
          dialog.shadowRoot.querySelector<HTMLSelectElement>('#year-select');
      assertTrue(!!monthSelect);
      assertTrue(!!daySelect);
      assertTrue(!!yearSelect);

      if (params.add) {
        assertEquals('', monthSelect.value);
        assertEquals('', daySelect.value);
        assertEquals('', yearSelect.value);
        assertTrue(monthSelect.textContent.includes('MM'));
        assertTrue(daySelect.textContent.includes('DD'));
        assertTrue(yearSelect.textContent.includes('YYYY'));
      } else {
        assertEquals(oldDate.month, monthSelect.value);
        assertEquals(oldDate.day, daySelect.value);
        assertEquals(oldDate.year, yearSelect.value);
        assertTrue(monthSelect.textContent.includes('Mar'));
        assertTrue(daySelect.textContent.includes(oldDate.day));
        assertTrue(yearSelect.textContent.includes(oldDate.year));
      }

      if (params.changeDate) {
        await simulateDateChange(monthSelect, daySelect, yearSelect, newDate);
      }

      // Confirm the dialog and verify that the new date is saved.
      const saveButton =
          dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
      assertTrue(!!saveButton);

      const dialogConfirmedPromise =
          eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
              'autofill-ai-add-or-edit-done', dialog);
      saveButton.click();

      const dialogConfirmedEvent = await dialogConfirmedPromise;
      await microtasksFinished();

      const expectedEntityInstance = structuredClone(testEntityInstance);
      expectedEntityInstance.attributeInstances = [{
        type: {
          typeName: 2,
          typeNameAsString: 'Issue date',
          dataType: AttributeTypeDataType.DATE,
        },
        value: params.changeDate ? newDate : oldDate,
      }];

      assertDeepEquals(expectedEntityInstance, dialogConfirmedEvent.detail);
    });
  });

  const dateOrderParams = [
    {
      locale: 'en-US',
      expectedIds: ['month-select', 'day-select', 'year-select'],
      title: 'DateSelectorOrder_EnUs',
    },
    {
      locale: 'en-GB',
      expectedIds: ['day-select', 'month-select', 'year-select'],
      title: 'DateSelectorOrder_EnGb',
    },
    {
      locale: 'ja',
      expectedIds: ['year-select', 'month-select', 'day-select'],
      title: 'DateSelectorOrder_Ja',
    },
    {
      locale: 'zh-CN-u-ca-chinese',
      expectedIds: ['year-select', 'month-select', 'day-select'],
      title: 'DateSelectorOrder_ZhCnChineseCalendar',
    },
  ];

  dateOrderParams.forEach((params) => {
    test(params.title, async function() {
      const originalLang = document.documentElement.lang;
      document.documentElement.lang = params.locale;
      try {
        dialog.entityInstance = structuredClone(testEntityInstance);
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const selectIds =
            Array
                .from(dialog.shadowRoot.querySelectorAll<HTMLSelectElement>(
                    '.date-field select'))
                .map(select => select.id);
        assertDeepEquals(params.expectedIds, selectIds);
      } finally {
        document.documentElement.lang = originalLang;
      }
    });
  });

  test('DateSelectorOrder_KillSwitchDisabled', async function() {
    const originalLang = document.documentElement.lang;
    const originalFlag =
        loadTimeData.getBoolean('autofillAiOrderDateDropdownsByLocale');
    document.documentElement.lang = 'en-GB';
    loadTimeData.overrideValues({autofillAiOrderDateDropdownsByLocale: false});
    try {
      dialog.entityInstance = structuredClone(testEntityInstance);
      document.body.appendChild(dialog);
      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      const selectIds =
          Array
              .from(dialog.shadowRoot.querySelectorAll<HTMLSelectElement>(
                  '.date-field select'))
              .map(select => select.id);
      assertDeepEquals(
          ['month-select', 'day-select', 'year-select'], selectIds);
    } finally {
      document.documentElement.lang = originalLang;
      loadTimeData.overrideValues(
          {autofillAiOrderDateDropdownsByLocale: originalFlag});
    }
  });

  test('EditEntityInstanceExistingYearOutOfBounds', async function() {
    // Set up the test.
    (testDateAttributeInstance.value as DateValue).year = '1800';
    testEntityInstance.attributeInstances.push(testDateAttributeInstance);
    dialog.entityInstance = structuredClone(testEntityInstance);
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    // Retrieve the year selector.
    const yearSelect =
        dialog.shadowRoot.querySelector<HTMLSelectElement>('#year-select');
    assertTrue(!!yearSelect);

    // Check that the out of bounds year is pre-selected.
    assertEquals('1800', yearSelect.value);
    // Simulate that changing to a year that is in bounds works.
    simulateSelectChange(yearSelect, '2000');
    await microtasksFinished();
    assertEquals('2000', yearSelect.value);

    // Simulate that changing back to the already existing year (that is out of
    // bounds) works.
    simulateSelectChange(yearSelect, '1800');
    await microtasksFinished();
    assertEquals('1800', yearSelect.value);
  });

  test('AddOrEditEntityInstanceCountryValidationError', async function() {
    testEntityInstance.attributeInstances.push(testCountryAttributeInstance);
    dialog.entityInstance = testEntityInstance;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    // The validation error should not be visible yet and the save button
    // should be enabled.
    const validationError =
        dialog.shadowRoot.querySelector<HTMLElement>('#validation-error-top');
    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    assertTrue(!!validationError);
    assertTrue(!!saveButton);
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);

    // Simulate that the user clears the country field.
    const countrySelect =
        dialog.shadowRoot.querySelector<HTMLSelectElement>('#country-select');
    assertTrue(!!countrySelect);
    await simulateCountryChange(countrySelect, '');

    // All fields are empty, but the save button was not clicked yet, so there
    // is no validation error.
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);

    saveButton.click();
    await microtasksFinished();
    // All fields are empty and the save button was clicked, so the validation
    // error should be visible and the save button should be disabled.
    assertTrue(isVisible(validationError));
    assertTrue(saveButton.disabled);

    await simulateCountryChange(countrySelect, 'DE');

    // One field is not empty, so the validation error should not be visible
    // anymore and the save button should be enabled.
    assertFalse(isVisible(validationError));
    assertFalse(saveButton.disabled);
  });

  test('AddOrEditEntityInstanceDateValidationError', async function() {
    testEntityInstance.attributeInstances.push(testDateAttributeInstance);
    dialog.entityInstance = testEntityInstance;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    // The invalid label and validation errors should not be visible yet, and
    // the save button should be enabled.
    const dateSelectLabel =
        dialog.shadowRoot.querySelector<HTMLElement>('#date-select-label');
    const invalidDateSelectLabel = dialog.shadowRoot.querySelector<HTMLElement>(
        '#invalid-date-select-label');
    const dateValidationError =
        dialog.shadowRoot.querySelector<HTMLElement>('#date-validation-error');
    const regularValidationError =
        dialog.shadowRoot.querySelector<HTMLElement>('#validation-error-top');
    const saveButton =
        dialog.shadowRoot.querySelector<CrButtonElement>('.action-button');
    assertTrue(!!dateSelectLabel);
    assertTrue(!!invalidDateSelectLabel);
    assertTrue(!!dateValidationError);
    assertTrue(!!saveButton);
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    // Simulate that the user introduces an invalid date (30th of February).
    const invalidDate = {month: '2', day: '30', year: '2022'};
    const monthSelect =
        dialog.shadowRoot.querySelector<HTMLSelectElement>('#month-select');
    const daySelect =
        dialog.shadowRoot.querySelector<HTMLSelectElement>('#day-select');
    const yearSelect =
        dialog.shadowRoot.querySelector<HTMLSelectElement>('#year-select');
    assertTrue(!!monthSelect);
    assertTrue(!!daySelect);
    assertTrue(!!yearSelect);
    await simulateDateChange(monthSelect, daySelect, yearSelect, invalidDate);

    // The date is invalid, but the save button was not clicked yet, so there
    // is no validation error.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    // Simulate that the user clears the date field.
    await simulateDateChange(
        monthSelect, daySelect, yearSelect, {month: '', day: '', year: ''});

    // All fields are empty, but the save button was not clicked yet, so there
    // is no validation error.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    saveButton.click();
    await microtasksFinished();

    // All fields are empty and the save button was clicked, so the regular
    // validation error should be visible and the save button should be
    // disabled. The date validation error and the invalid select label should
    // not be visible.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertTrue(isVisible(regularValidationError));
    assertTrue(saveButton.disabled);

    await simulateDateChange(
        monthSelect, daySelect, yearSelect,
        {month: '3', day: '17', year: '2024'});

    // One field is not empty, so no validation errors
    // should be visible anymore and the save button should be enabled.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    // Populate the name field and completely clear the date field.
    const nameField = dialog.shadowRoot.querySelector<CrInputElement>(
        '#attribute-instance-field');
    assertTrue(!!nameField);
    nameField.value = 'John Doe';
    await microtasksFinished();
    await simulateDateChange(
        monthSelect, daySelect, yearSelect, {month: '', day: '', year: ''});

    // One field is not empty, so no validation errors
    // should be visible and the save button should be enabled.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    await simulateDateChange(
        monthSelect, daySelect, yearSelect,
        {month: '2', day: '', year: '2020'});

    // The date is incomplete, so the invalid label and the date validation
    // error should be visible and the save button should be disabled. The
    // regular validation error should not be visible.
    assertFalse(isVisible(dateSelectLabel));
    assertTrue(isVisible(invalidDateSelectLabel));
    assertTrue(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertTrue(saveButton.disabled);

    await simulateDateChange(
        monthSelect, daySelect, yearSelect,
        {month: '2', day: '', year: '2020'});

    // The date is incomplete, so the invalid label and the date validation
    // error should be visible and the save button should be disabled. The
    // regular validation error should not be visible.
    assertFalse(isVisible(dateSelectLabel));
    assertTrue(isVisible(invalidDateSelectLabel));
    assertTrue(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertTrue(saveButton.disabled);

    await simulateDateChange(
        monthSelect, daySelect, yearSelect,
        {month: '9', day: '5', year: '2022'});

    // The date is now valid, so the invalid label and the date validation error
    // should not be visible and the save button should be enabled. The regular
    // validation error should not be visible.
    assertTrue(isVisible(dateSelectLabel));
    assertFalse(isVisible(invalidDateSelectLabel));
    assertFalse(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertFalse(saveButton.disabled);

    await simulateDateChange(monthSelect, daySelect, yearSelect, invalidDate);

    // The date is now invalid, so the invalid label and the date validation
    // error should be visible and the save button should be disabled. The
    // regular validation error should not be visible.
    assertFalse(isVisible(dateSelectLabel));
    assertTrue(isVisible(invalidDateSelectLabel));
    assertTrue(isVisible(dateValidationError));
    assertFalse(isVisible(regularValidationError));
    assertTrue(saveButton.disabled);
  });

  interface MonthPickerHasCorrectMonthsParamsInterface {
    // The locale for which the test should take place.
    locale: string;
    // The months abbreviation in the specified locale.
    monthsAbbreviations: string[];
    // The title of the test.
    title: string;
  }

  // The months abbreviations are formatted so that they match the way they are
  // found inside the `textContent` of <option> elements. This way, "led" will
  // not match "New Caledonia" from the country picker.
  const monthPickerHasCorrectMonthsParams:
      MonthPickerHasCorrectMonthsParamsInterface[] = [
        {
          locale: 'en',
          monthsAbbreviations: [
            ' Jan\n',
            ' Feb\n',
            ' Mar\n',
            ' Apr\n',
            ' May\n',
            ' Jun\n',
            ' Jul\n',
            ' Aug\n',
            ' Sep\n',
            ' Oct\n',
            ' Nov\n',
            ' Dec\n',
          ],
          title: 'MonthPickerHasCorrectMonthsEnglishLocale',
        },
        {
          locale: 'cs',
          monthsAbbreviations: [
            ' led\n',
            ' úno\n',
            ' bře\n',
            ' dub\n',
            ' kvě\n',
            ' čvn\n',
            ' čvc\n',
            ' srp\n',
            ' zář\n',
            ' říj\n',
            ' lis\n',
            ' pro\n',
          ],
          title: 'MonthPickerHasCorrectMonthsCzechLocale',
        },
      ];

  monthPickerHasCorrectMonthsParams.forEach((params) => {
    test(params.title, async function() {
      testEntityInstance.attributeInstances.push(testDateAttributeInstance);
      dialog.entityInstance = testEntityInstance;
      document.documentElement.lang = params.locale;
      document.body.appendChild(dialog);
      await Promise.all([
        entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled(
            'getRequiredAttributeTypesForEntityTypeName'),
        entityDataManager.whenCalled('getAccountInfo'),
      ]);
      await microtasksFinished();

      const allSelectorOptions =
          dialog.shadowRoot.querySelectorAll<HTMLElement>('option');
      const firstOptionInTheMonthSelectorIndex =
          Array.from(allSelectorOptions).findIndex(option => {
            return option.textContent.includes(params.monthsAbbreviations[0]!);
          });
      assertNotEquals(firstOptionInTheMonthSelectorIndex, -1);

      for (let i = 0, j = firstOptionInTheMonthSelectorIndex;
           i < params.monthsAbbreviations.length; i++, j++) {
        assertTrue(allSelectorOptions.item(j).textContent.includes(
            params.monthsAbbreviations[i]!));
      }
    });
  });
});

suite('AutofillAiAddOrEditDialogVehiclePublicPassTest', function() {
  let dialog: SettingsAutofillAiAddOrEditDialogElement;
  let entityDataManager: TestEntityDataManagerProxy;
  let metricsBrowserProxy: TestMetricsBrowserProxy;
  let vehicleEntity: chrome.autofillPrivate.EntityInstance;
  const mockUpsertPassDetails: chrome.autofillPrivate.UpsertPassDetails = {
    legalMessageLines: [
      {
        text: 'By saving this pass to Google Wallet, you agree to the Google ' +
            'Privacy Policy and Google Wallet Settings.',
        links: [
          {
            start: 55,
            end: 76,
            url: 'https://policies.google.com/privacy',
          },
          {
            start: 81,
            end: 103,
            url: 'https://wallet.google.com/settings',
          },
        ],
      },
    ],
    contextToken: 'signed-context-token-123',
  };

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    entityDataManager = new TestEntityDataManagerProxy();
    EntityDataManagerProxyImpl.setInstance(entityDataManager);
    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    vehicleEntity = {
      type: {
        typeName: 2,
        typeNameAsString: 'Vehicle',
        addEntityTypeString: 'Add vehicle',
        editEntityTypeString: 'Edit vehicle',
        deleteEntityTypeString: 'Delete vehicle',
        supportsWalletStorage: true,
        passType: chrome.autofillPrivate.EntityPassType.PUBLIC_PASS,
      },
      attributeInstances: [
        {
          type: {
            typeName: 10,
            typeNameAsString: 'Make',
            dataType: AttributeTypeDataType.STRING,
          },
          value: 'Toyota',
        },
      ],
      guid: '',
      nickname: 'My car',
    };

    entityDataManager.setGetAllAttributeTypesForEntityTypeNameResponse([
      {
        typeName: 10,
        typeNameAsString: 'Make',
        dataType: AttributeTypeDataType.STRING,
      },
    ]);

    entityDataManager.setGetAccountInfoResponse({
      email: 'test@example.com',
      isSyncEnabledForAutofillProfiles: true,
      isEligibleForAddressAccountStorage: true,
    });

    loadTimeData.overrideValues({
      autofillAiManageYourInfo: 'manage your info',
      enableAutofillAiWalletPrivatePasses: true,
      enableWalletDisclosureNoticePublicPass: true,
      googleWalletTitle: 'Google Wallet',
      managePublicPassesUrl: 'https://wallet.google.com',
      saveInfoToWalletSettingsAccountNotice:
          'Save your info in $1 and get things done faster, like filling ' +
          'forms across Google products. You can $2 in $3 for $4.',
    });

    dialog = document.createElement('settings-autofill-ai-add-or-edit-dialog');
  });

  test(
      'Vehicle_WithUpsertPassDetails_ShowsLegalFooterWithLinks',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = mockUpsertPassDetails;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
        assertTrue(!!footer);
        assertFalse(footer.hidden);
        assertTrue(footer.innerText.includes('test@example.com'));
        assertTrue(footer.innerText.includes(
            'By saving this pass to Google Wallet, you agree to the Google ' +
            'Privacy Policy and Google Wallet Settings.'));

        const links = footer.querySelectorAll<HTMLAnchorElement>('a');
        assertEquals(3, links.length);
        assertEquals('https://wallet.google.com/', links[0]!.href);
        assertEquals('_blank', links[0]!.target);
        assertEquals('manage your info', links[0]!.textContent);
        assertEquals('https://policies.google.com/privacy', links[1]!.href);
        assertEquals('_blank', links[1]!.target);
        assertEquals('Google Privacy Policy', links[1]!.textContent);
        assertEquals('https://wallet.google.com/settings', links[2]!.href);
        assertEquals('_blank', links[2]!.target);
        assertEquals('Google Wallet Settings', links[2]!.textContent);
      });

  test(
      'Vehicle_WithoutUpsertPassDetails_ShowsLocalSaveFooter',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = null;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
        assertTrue(!!footer);
        assertFalse(footer.hidden);
        assertTrue(
            footer.innerText.includes('Your info is saved to your device'));
        assertEquals(0, footer.querySelectorAll('a').length);
      });

  test('Vehicle_ExistingEntity_ShowsLocalSaveFooter', async function() {
    const existingVehicle = structuredClone(vehicleEntity);
    existingVehicle.guid = 'existing-guid-123';
    dialog.entityInstance = existingVehicle;
    dialog.upsertPassDetails = mockUpsertPassDetails;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertFalse(footer.hidden);
    assertTrue(footer.innerText.includes('Your info is saved to your device'));
    assertEquals(0, footer.querySelectorAll('a').length);
  });

  test(
      'Vehicle_SaveWithUpsertPassDetails_SavesToWalletAndPassesToken',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = mockUpsertPassDetails;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const saveButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
        assertTrue(!!saveButton);

        const dialogConfirmedPromise =
            eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
                'autofill-ai-add-or-edit-done', dialog);
        saveButton.click();

        const dialogConfirmedEvent = await dialogConfirmedPromise;
        assertTrue(dialogConfirmedEvent.detail.storedInWallet!);
        assertEquals(
            'signed-context-token-123',
            dialogConfirmedEvent.detail.contextToken);
      });

  test('Vehicle_SaveWithoutUpsertPassDetails_SavesLocally', async function() {
    dialog.entityInstance = structuredClone(vehicleEntity);
    dialog.upsertPassDetails = null;
    document.body.appendChild(dialog);
    await Promise.all([
      entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled(
          'getRequiredAttributeTypesForEntityTypeName'),
      entityDataManager.whenCalled('getAccountInfo'),
    ]);
    await microtasksFinished();

    const saveButton =
        dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
    assertTrue(!!saveButton);

    const dialogConfirmedPromise =
        eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
            'autofill-ai-add-or-edit-done', dialog);
    saveButton.click();

    const dialogConfirmedEvent = await dialogConfirmedPromise;
    assertFalse(dialogConfirmedEvent.detail.storedInWallet!);
    assertEquals(undefined, dialogConfirmedEvent.detail.contextToken);
  });

  test(
      'PublicPass_WithoutWalletStorageSupport_ShowsLocalSaveFooter',
      async function() {
        const localPublicPass = structuredClone(vehicleEntity);
        localPublicPass.type.supportsWalletStorage = false;
        dialog.entityInstance = localPublicPass;
        dialog.upsertPassDetails = mockUpsertPassDetails;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
        assertTrue(!!footer);
        assertFalse(footer.hidden);
        assertTrue(
            footer.innerText.includes('Your info is saved to your device'));
        assertEquals(0, footer.querySelectorAll('a').length);

        const saveButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
        assertTrue(!!saveButton);

        const dialogConfirmedPromise =
            eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
                'autofill-ai-add-or-edit-done', dialog);
        saveButton.click();

        const dialogConfirmedEvent = await dialogConfirmedPromise;
        assertFalse(dialogConfirmedEvent.detail.storedInWallet!);
        assertEquals(undefined, dialogConfirmedEvent.detail.contextToken);
      });

  test(
      'Vehicle_FetchesUpsertPassDetailsOnConnectIfNotProvided',
      async function() {
        entityDataManager.setGetDetailsForUpsertPassResponse(
            mockUpsertPassDetails);
        dialog.entityInstance = structuredClone(vehicleEntity);
        document.body.appendChild(dialog);
        const entityTypeName =
            await entityDataManager.whenCalled('getDetailsForUpsertPass');
        assertEquals(EntityTypeName.kVehicle, entityTypeName);
        await microtasksFinished();

        assertEquals(mockUpsertPassDetails, dialog.upsertPassDetails);
        const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
        assertTrue(!!footer);
        assertFalse(footer.hidden);
        const links = footer.querySelectorAll<HTMLAnchorElement>('a');
        assertEquals(3, links.length);
      });

  test('Vehicle_EndToEndFlow_FetchRenderAndSave', async function() {
    entityDataManager.setGetDetailsForUpsertPassResponse(mockUpsertPassDetails);
    dialog.entityInstance = structuredClone(vehicleEntity);
    document.body.appendChild(dialog);
    const entityTypeName =
        await entityDataManager.whenCalled('getDetailsForUpsertPass');
    assertEquals(EntityTypeName.kVehicle, entityTypeName);
    await microtasksFinished();

    // 1. Details are fetched and assigned.
    assertEquals(mockUpsertPassDetails, dialog.upsertPassDetails);

    // 2. Static Wallet notice and legal message lines/links are rendered in
    // the footer.
    const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    assertFalse(footer.hidden);
    const links = footer.querySelectorAll<HTMLAnchorElement>('a');
    assertEquals(3, links.length);
    assertEquals('https://wallet.google.com/', links[0]!.href);
    assertEquals('https://policies.google.com/privacy', links[1]!.href);
    assertEquals('https://wallet.google.com/settings', links[2]!.href);

    // 3. Save button is clicked and entity is saved to Wallet with token.
    const saveButton =
        dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
    assertTrue(!!saveButton);

    const dialogConfirmedPromise =
        eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
            'autofill-ai-add-or-edit-done', dialog);
    saveButton.click();

    const dialogConfirmedEvent = await dialogConfirmedPromise;
    assertTrue(dialogConfirmedEvent.detail.storedInWallet!);
    assertEquals(
        'signed-context-token-123', dialogConfirmedEvent.detail.contextToken);
  });

  test(
      'Vehicle_WhenFeatureDisabled_SavesToWalletWithoutLegalNotice',
      async function() {
        loadTimeData.overrideValues({
          enableWalletDisclosureNoticePublicPass: false,
        });
        dialog =
            document.createElement('settings-autofill-ai-add-or-edit-dialog');
        dialog.entityInstance = structuredClone(vehicleEntity);
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        // getDetailsForUpsertPass should not be called when feature is
        // disabled.
        assertEquals(
            0, entityDataManager.getCallCount('getDetailsForUpsertPass'));

        // Save button is clicked and entity is saved to Wallet as before.
        const saveButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
        assertTrue(!!saveButton);

        const dialogConfirmedPromise =
            eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
                'autofill-ai-add-or-edit-done', dialog);
        saveButton.click();

        const dialogConfirmedEvent = await dialogConfirmedPromise;
        assertTrue(dialogConfirmedEvent.detail.storedInWallet!);
        assertEquals(undefined, dialogConfirmedEvent.detail.contextToken);
      });

  test(
      'Vehicle_WithUpsertPassDetails_RecordsFunnelMetricsOnShowLinkClickAndSave',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = mockUpsertPassDetails;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        assertEquals(
            AutofillAiWalletNoticeFunnelEvents.LEGAL_MESSAGE_SHOWN,
            await metricsBrowserProxy.whenCalled(
                'recordWalletNoticeSettingsFunnelEvent'));
        metricsBrowserProxy.resetResolver(
            'recordWalletNoticeSettingsFunnelEvent');

        const footer = dialog.shadowRoot.querySelector<HTMLElement>('#footer');
        assertTrue(!!footer);
        const links = footer.querySelectorAll<HTMLAnchorElement>('a');
        assertEquals(3, links.length);

        // Clicking the static "manage your info" link should not record
        // LINK_CLICKED.
        links[0]!.addEventListener('click', e => e.preventDefault());
        links[0]!.click();
        assertEquals(
            0,
            metricsBrowserProxy.getCallCount(
                'recordWalletNoticeSettingsFunnelEvent'));

        // Clicking a legal message link should record LINK_CLICKED.
        links[1]!.addEventListener('click', e => e.preventDefault());
        links[1]!.click();
        assertEquals(
            AutofillAiWalletNoticeFunnelEvents.LINK_CLICKED,
            await metricsBrowserProxy.whenCalled(
                'recordWalletNoticeSettingsFunnelEvent'));
        metricsBrowserProxy.resetResolver(
            'recordWalletNoticeSettingsFunnelEvent');

        // Saving the entity should record ENTITY_SAVED.
        const saveButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.action-button');
        assertTrue(!!saveButton);
        const dialogConfirmedPromise =
            eventToPromise<CustomEvent<chrome.autofillPrivate.EntityInstance>>(
                'autofill-ai-add-or-edit-done', dialog);
        saveButton.click();
        await dialogConfirmedPromise;

        assertEquals(
            AutofillAiWalletNoticeFunnelEvents.ENTITY_SAVED,
            await metricsBrowserProxy.whenCalled(
                'recordWalletNoticeSettingsFunnelEvent'));
      });

  test(
      'Vehicle_WithUpsertPassDetails_RecordsEntityNotSavedOnCancel',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = mockUpsertPassDetails;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        assertEquals(
            AutofillAiWalletNoticeFunnelEvents.LEGAL_MESSAGE_SHOWN,
            await metricsBrowserProxy.whenCalled(
                'recordWalletNoticeSettingsFunnelEvent'));
        metricsBrowserProxy.resetResolver(
            'recordWalletNoticeSettingsFunnelEvent');

        const cancelButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.cancel-button');
        assertTrue(!!cancelButton);
        const dialogCancelledPromise =
            eventToPromise('cancel', dialog.$.dialog);
        cancelButton.click();
        await dialogCancelledPromise;

        assertEquals(
            AutofillAiWalletNoticeFunnelEvents.ENTITY_NOT_SAVED,
            await metricsBrowserProxy.whenCalled(
                'recordWalletNoticeSettingsFunnelEvent'));
      });

  test(
      'Vehicle_WithoutUpsertPassDetails_DoesNotRecordFunnelMetrics',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = null;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        assertEquals(
            0,
            metricsBrowserProxy.getCallCount(
                'recordWalletNoticeSettingsFunnelEvent'));

        const cancelButton =
            dialog.shadowRoot.querySelector<HTMLElement>('.cancel-button');
        assertTrue(!!cancelButton);
        const dialogCancelledPromise =
            eventToPromise('cancel', dialog.$.dialog);
        cancelButton.click();
        await dialogCancelledPromise;

        assertEquals(
            0,
            metricsBrowserProxy.getCallCount(
                'recordWalletNoticeSettingsFunnelEvent'));
      });

  test(
      'Vehicle_WithEmptyLegalMessageText_DoesNotRecordFunnelMetrics',
      async function() {
        dialog.entityInstance = structuredClone(vehicleEntity);
        dialog.upsertPassDetails = {
          contextToken: 'token',
          legalMessageLines: [{text: '', links: []}],
        };
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        assertEquals(null, dialog.shadowRoot.querySelector('#legal-message'));
        assertEquals(
            0,
            metricsBrowserProxy.getCallCount(
                'recordWalletNoticeSettingsFunnelEvent'));
      });

  test(
      'Vehicle_ExistingEntityWithUpsertPassDetails_DoesNotRecordFunnelMetrics',
      async function() {
        entityDataManager.setGetDetailsForUpsertPassResponse(
            mockUpsertPassDetails);
        const existingVehicle = structuredClone(vehicleEntity);
        existingVehicle.guid = 'existing-guid-123';
        dialog.entityInstance = existingVehicle;
        document.body.appendChild(dialog);
        await Promise.all([
          entityDataManager.whenCalled('getAllAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled(
              'getRequiredAttributeTypesForEntityTypeName'),
          entityDataManager.whenCalled('getAccountInfo'),
        ]);
        await microtasksFinished();

        assertEquals(null, dialog.shadowRoot.querySelector('#legal-message'));
        assertEquals(
            0,
            metricsBrowserProxy.getCallCount(
                'recordWalletNoticeSettingsFunnelEvent'));
      });
});
