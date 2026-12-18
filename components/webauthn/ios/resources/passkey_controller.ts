// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Enables passkey-related interactions between the browser and
 * the renderer by shimming the `navigator.credentials` API.
 */

import {getOrCreateRemoteFrameToken} from '//components/autofill/ios/form_util/resources/fill_util.js';
import {CrWebApi, gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';
import {generateRandomId, sendWebKitMessage} from '//ios/web/public/js_messaging/resources/utils.js';

// Must be kept in sync with passkey_java_script_feature.mm.
const HANDLER_NAME = 'PasskeyInteractionHandler';

// AAGUID value of Google Password Manager.
const GPM_AAGUID = new Uint8Array([
  // clang-format off
  0xea, 0x9b, 0x8d, 0x66, 0x4d, 0x01, 0x1d, 0x21,
  0x3c, 0xe4, 0xb6, 0xb4, 0x8c, 0xb5, 0x75, 0xd4,
  // clang-format on
]);

// LINT.IfChange(IsSupportedAlgorithm)
// The COSE algorithm identifiers supported for passkey registration.
const ES256: COSEAlgorithmIdentifier = -7;
const ES384: COSEAlgorithmIdentifier = -35;

// Returns whether `algorithm` is supported for passkey registration.
function isSupportedAlgorithm(algorithm: COSEAlgorithmIdentifier): boolean {
  return algorithm === ES256 ||
      (algorithm === ES384 && shouldSupportP384PasskeyCreation());
}
// LINT.ThenChange(//components/webauthn/core/browser/passkey_model_utils.cc:IsSupportedAlgorithm)

// The supported AuthenticatorAttachment is 'platform'.
const PLATFORM: AuthenticatorAttachment = 'platform';

// The cross-platform AuthenticatorAttachment value, which excludes platform
// authenticators such as GPM.
const CROSS_PLATFORM: AuthenticatorAttachment = 'cross-platform';

// The supported PublicKeyCredentialType is 'public-key'.
const PUBLIC_KEY: PublicKeyCredentialType = 'public-key';

// Selects the first algorithm from `pubKeyCredParams` (in relying-party
// preference order) that is supported by the browser passkey provider, or
// returns null if none are supported.
function selectSupportedAlgorithm(
    pubKeyCredParams?: PublicKeyCredentialParameters[]):
    COSEAlgorithmIdentifier|null {
  // If pubKeyCredParams is not present or empty, the default is ES256 (-7)
  // and RS256 (-257) (https://w3c.github.io/webauthn/#sctn-createCredential).
  // Since ES256 is supported by the browser, return ES256.
  if (pubKeyCredParams === undefined ||
      (Array.isArray(pubKeyCredParams) && pubKeyCredParams.length === 0)) {
    return ES256;
  }

  // If pubKeyCredParams is not an Array (e.g. a non-array iterable like a Set,
  // or malformed data), defer to WebKit to handle WebIDL sequence conversion.
  if (!Array.isArray(pubKeyCredParams)) {
    return null;
  }

  for (const param of pubKeyCredParams) {
    if (!param || param.type !== PUBLIC_KEY) {
      continue;
    }
    const alg = param.alg;
    if (isSupportedAlgorithm(alg)) {
      return alg;
    }
  }
  return null;
}

// Checks whether provided aaguid is equal to Google Password Manager's aaguid.
function isGpmAaguid(aaguid: Uint8Array): boolean {
  if (aaguid.byteLength !== GPM_AAGUID.byteLength) {
    return false;
  }
  for (let i = 0; i < aaguid.byteLength; i++) {
    if (aaguid[i] !== GPM_AAGUID[i]) {
      return false;
    }
  }
  return true;
}

/**
 * Caches the existing value of WebKit's navigator.credentials, so that the
 * calls can be forwarded to it, if needed.
 */
const cachedNavigatorCredentials: CredentialsContainer = navigator.credentials;

// Tracks whether a WebAuthn request is currently pending.
let hasPendingRequest = false;

// A function will be defined here by the placeholder replacement.
// It will be called to determine whether to attempt to handle modal
// passkeys requests directly in the browser.
declare const shouldHandleModalPasskeyRequests: () => boolean;

// A function will be defined here by the placeholder replacement.
// It will be called to determine whether to attempt to handle conditional
// passkeys requests directly in the browser.
declare const shouldHandleConditionalPasskeyRequests: () => boolean;

// A function will be defined here by the placeholder replacement.
// It will be called to determine whether to shim
// PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable.
declare const shouldShimIsUVPAA: () => boolean;

// A function will be defined here by the placeholder replacement.
// It will be called to determine whether ECDSA P-384 (ES384) passkey creation
// is supported.
declare const shouldSupportP384PasskeyCreation: () => boolean;

/*! {{PLACEHOLDER_HANDLE_PASSKEY_REQUESTS}} */

// Returns whether a passkey request uses conditional mediation.
function isConditionalMediation(
    options: CredentialRequestOptions|CredentialCreationOptions): boolean {
  return ('mediation' in options && options.mediation === 'conditional');
}

// Returns whether passkey requests should be handled directly in the browser.
function shouldHandlePasskeyRequests(isConditional: boolean): boolean {
  return isConditional ? shouldHandleConditionalPasskeyRequests() :
                         shouldHandleModalPasskeyRequests();
}

// Returns whether the PublicKeyCredential interface is defined.
function isPublicKeyCredentialDefined(): boolean {
  return typeof PublicKeyCredential !== 'undefined';
}

// Helper to generate the standard abort error.
function getAbortError(): DOMException {
  return new DOMException('The request has been aborted.', 'AbortError');
}

// Cancels a pending passkey request if it is still ongoing. When
// `isAbortSignal` is true, sends a 'cancelRequest' event (logged as a
// cancellation metric); otherwise sends a 'cleanupRequest' event for internal
// state cleanup (e.g., when a concurrent WebKit passthrough request wins).
function cancelPasskeyRequest(
    requestId: string, isAbortSignal: boolean, isConditional: boolean): void {
  if (DeferredPublicKeyCredentialPromise.has(requestId)) {
    DeferredPublicKeyCredentialPromise.reject(requestId, getAbortError());
    sendWebKitMessage(HANDLER_NAME, {
      'event': isAbortSignal ? 'cancelRequest' : 'cleanupRequest',
      'frameId': gCrWeb.getFrameId(),
      'requestId': requestId,
      'isConditional': isConditional,
    });
  }
}

// Helper to handle the AbortSignal event listener.
function setupAbortSignalHandler(
    signal: AbortSignal, promiseId: string, isConditional: boolean): void {
  signal.addEventListener('abort', () => {
    cancelPasskeyRequest(promiseId, /*isAbortSignal=*/ true, isConditional);
  }, {once: true});
}

// Partial interface for overriding getClientCapabilities properties.
interface PublicKeyCredentialClientCapabilities {
  // Whether conditional passkey requests are supported.
  conditionalGet?: boolean;
  conditionalCreate?: boolean;

  // Whether the platform supports user-verifying platform authenticators.
  userVerifyingPlatformAuthenticator?: boolean;
}

// Options passed to PublicKeyCredential.signalUnknownCredential.
interface UnknownCredentialOptions {
  rpId: string;
  credentialId: string;
}

// Options passed to PublicKeyCredential.signalCurrentUserDetails.
interface CurrentUserDetailsOptions {
  rpId: string;
  userId: string;
  name: string;
  displayName: string;
}

// Options passed to PublicKeyCredential.signalAllAcceptedCredentials.
interface AllAcceptedCredentialsOptions {
  rpId: string;
  userId: string;
  allAcceptedCredentialIds: string[];
}

// Class to backup and override PublicKeyCredential methods.
class PublicKeyCredentialOverrider {
  private static readonly IS_UVPAA =
      'isUserVerifyingPlatformAuthenticatorAvailable';

  // PublicKeyCredential.isConditionalMediationAvailable.
  private originalIsConditionalMediationAvailable:
      (() => Promise<boolean>)|undefined;

  // PublicKeyCredential.getClientCapabilities.
  private originalGetClientCapabilities:
      (() => Promise<PublicKeyCredentialClientCapabilities>)|undefined;

  // PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable.
  private originalIsUVPAA: (() => Promise<boolean>)|undefined;

  // PublicKeyCredential.signalUnknownCredential.
  private originalSignalUnknownCredential:
      ((options: UnknownCredentialOptions) => Promise<void>)|undefined;

  // PublicKeyCredential.signalCurrentUserDetails.
  private originalSignalCurrentUserDetails:
      ((options: CurrentUserDetailsOptions) => Promise<void>)|undefined;

  // PublicKeyCredential.signalAllAcceptedCredentials.
  private originalSignalAllAcceptedCredentials:
      ((options: AllAcceptedCredentialsOptions) => Promise<void>)|undefined;

  constructor() {
    // PublicKeyCredential can be undefined.
    if (!isPublicKeyCredentialDefined()) {
      return;
    }

    // Backup methods which may get overridden.
    if (PublicKeyCredential.isConditionalMediationAvailable) {
      this.originalIsConditionalMediationAvailable =
          PublicKeyCredential.isConditionalMediationAvailable.bind(
              PublicKeyCredential);
    }

    if (PublicKeyCredential.getClientCapabilities) {
      this.originalGetClientCapabilities =
          PublicKeyCredential.getClientCapabilities.bind(PublicKeyCredential);
    }

    if (PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable) {
      this.originalIsUVPAA =
          PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable
              .bind(PublicKeyCredential);
    }

    if (PublicKeyCredential.signalUnknownCredential) {
      this.originalSignalUnknownCredential =
          PublicKeyCredential.signalUnknownCredential.bind(PublicKeyCredential);
    }

    if (PublicKeyCredential.signalCurrentUserDetails) {
      this.originalSignalCurrentUserDetails =
          PublicKeyCredential.signalCurrentUserDetails.bind(
              PublicKeyCredential);
    }

    if (PublicKeyCredential.signalAllAcceptedCredentials) {
      this.originalSignalAllAcceptedCredentials =
          PublicKeyCredential.signalAllAcceptedCredentials.bind(
              PublicKeyCredential);
    }
  }

  // Overrides PublicKeyCredential methods to expose the browser's capabilities.
  override(): void {
    // PublicKeyCredential can be undefined.
    if (!isPublicKeyCredentialDefined()) {
      return;
    }

    // Only override PublicKeyCredential's behaviour when the browser is
    // handling passkey requests.
    if (shouldHandleConditionalPasskeyRequests() ||
        shouldHandleModalPasskeyRequests()) {
      // While conditional passkey requests are handled by the browser, force
      // enable conditional mediation.
      if (shouldHandleConditionalPasskeyRequests()) {
        this.overrideToTrue('isConditionalMediationAvailable');
      }

      // While passkey requests are handled by the browser, a platform
      // authenticator is available.
      this.overrideToTrue(PublicKeyCredentialOverrider.IS_UVPAA);

      // Match the behaviour of getClientCapabilities to the overridden
      // functions above.
      Object.defineProperty(PublicKeyCredential, 'getClientCapabilities', {
        value: async () => {
          let capabilities: PublicKeyCredentialClientCapabilities = {};

          if (this.originalGetClientCapabilities) {
            capabilities = await this.originalGetClientCapabilities();
          }

          if (shouldHandleConditionalPasskeyRequests()) {
            capabilities.conditionalGet = true;
            capabilities.conditionalCreate = true;
          }
          capabilities.userVerifyingPlatformAuthenticator = true;
          return capabilities;
        },
      });

      Object.defineProperty(PublicKeyCredential, 'signalUnknownCredential', {
        value: (options: UnknownCredentialOptions) =>
            signalUnknownCredential(options),
        writable: true,
        configurable: true,
      });

      Object.defineProperty(PublicKeyCredential, 'signalCurrentUserDetails', {
        value: (options: CurrentUserDetailsOptions) =>
            signalCurrentUserDetails(options),
        writable: true,
        configurable: true,
      });

      Object.defineProperty(
          PublicKeyCredential, 'signalAllAcceptedCredentials', {
            value: (options: AllAcceptedCredentialsOptions) =>
                signalAllAcceptedCredentials(options),
            writable: true,
            configurable: true,
          });
    } else if (shouldShimIsUVPAA()) {
      Object.defineProperty(
          PublicKeyCredential, PublicKeyCredentialOverrider.IS_UVPAA, {
            value: () => this.isUvpaaShim(),
          });
    }
  }

  // Forces a PublicKeyCredential method to always return true.
  private overrideToTrue(methodName: string): void {
    Object.defineProperty(PublicKeyCredential, methodName, {
      value: () => Promise.resolve(true),
    });
  }

  // A replacement for
  // PublicKeyCredential.isUserVerifyingPlatformAuthenticatorAvailable. This
  // is a temporary workaround for the fact that certain WebKit versions
  // incorrectly always return false for this method.
  // See crbug.com/465915379.
  private async isUvpaaShim(): Promise<boolean> {
    if (this.originalIsUVPAA) {
      const value = await this.originalIsUVPAA();

      // Try the cached version first, and short-circuit if it returns true.
      // Our workaround is only targeting false negatives.
      if (value) {
        return true;
      }
    }

    // WebKit's `getClientCapabilities` is not affected by the same bug,
    // and the value returned for that object's
    // 'userVerifyingPlatformAuthenticator' property should always match
    // `isUserVerifyingPlatformAuthenticatorAvailable`. Get and return that
    // value instead.
    if (this.originalGetClientCapabilities) {
      return (await this.originalGetClientCapabilities())
                 ?.userVerifyingPlatformAuthenticator ??
          false;
    }

    return false;
  }

  // Checks whether the given capability key was originally reported as
  // supported by the renderer's `getClientCapabilities()`.
  private async checkOriginalCapability(
      key: 'conditionalGet'|'conditionalCreate'): Promise<boolean> {
    if (this.originalGetClientCapabilities) {
      const capabilities = await this.originalGetClientCapabilities();
      if (capabilities?.[key]) {
        return true;
      }
    }

    return false;
  }

  // Returns whether conditional get was originally supported.
  async checkOriginalConditionalGetCapability(): Promise<boolean> {
    if (this.originalIsConditionalMediationAvailable) {
      const isAvailable = await this.originalIsConditionalMediationAvailable();
      if (isAvailable) {
        return true;
      }
    }
    return this.checkOriginalCapability('conditionalGet');
  }

  // Returns whether conditional create was originally supported.
  async checkOriginalConditionalCreateCapability(): Promise<boolean> {
    return this.checkOriginalCapability('conditionalCreate');
  }

  // Invokes the original WebKit implementation of
  // PublicKeyCredential.signalUnknownCredential().
  passthroughSignalUnknownCredential(options: UnknownCredentialOptions):
      Promise<void> {
    if (this.originalSignalUnknownCredential) {
      return this.originalSignalUnknownCredential(options);
    }
    return Promise.resolve();
  }

  // Invokes the original WebKit implementation of
  // PublicKeyCredential.signalCurrentUserDetails().
  passthroughSignalCurrentUserDetails(options: CurrentUserDetailsOptions):
      Promise<void> {
    if (this.originalSignalCurrentUserDetails) {
      return this.originalSignalCurrentUserDetails(options);
    }
    return Promise.resolve();
  }

  // Invokes the original WebKit implementation of
  // PublicKeyCredential.signalAllAcceptedCredentials().
  passthroughSignalAllAcceptedCredentials(
      options: AllAcceptedCredentialsOptions): Promise<void> {
    if (this.originalSignalAllAcceptedCredentials) {
      return this.originalSignalAllAcceptedCredentials(options);
    }
    return Promise.resolve();
  }
}

const publicKeyCredentialOverrider = new PublicKeyCredentialOverrider();

// Returns whether a Credential is a PublicKeyCredential upon successful
// completion of navigator.credentials.create() or navigator.credentials.get().
function isPublicKeyCredential(credential: Credential):
    credential is PublicKeyCredential {
  // Verify that the Credential interface matches the webauthn spec as described
  // here: https://w3c.github.io/webappsec-credential-management/#credential
  if (credential.type !== PUBLIC_KEY || typeof credential.id !== 'string') {
    return false;
  }

  // Verify that the PublicKeyCredential interface matches the webauthn spec as
  // described here: https://w3c.github.io/webauthn/#iface-pkcredential
  // Note that, while `authenticatorAttachment` is nullable, it reports the
  // authenticator attachment modality in effect at the time the methods
  // successfully complete. Under some circumstances (e.g. authenticators or
  // WebKit returning null), it can be null.
  const publicKeyCredential: PublicKeyCredential =
      (credential as PublicKeyCredential);
  return publicKeyCredential.rawId instanceof ArrayBuffer &&
      (typeof publicKeyCredential.authenticatorAttachment === 'string' ||
       publicKeyCredential.authenticatorAttachment === null) &&
      publicKeyCredential.response.clientDataJSON instanceof ArrayBuffer &&
      typeof (publicKeyCredential.getClientExtensionResults) === 'function' &&
      typeof (publicKeyCredential.toJSON) === 'function';
}

// Converts an array buffer to a base 64 encoded (forgiving policy) string.
// base64 spec: https://datatracker.ietf.org/doc/html/rfc4648#autoid-9
function arrayBufferToBase64(buffer: ArrayBufferLike): string {
  // TODO(crbug.com/460485333): replace with binary.toBase64() on WebKit 18.2+.
  const binary = new Uint8Array(buffer);
  let base64 = '';
  binary.forEach((byte) => {
    base64 += String.fromCharCode(byte);
  });

  return btoa(base64);
}

// Converts an array buffer to a base 64 encoded (strict policy) string.
// base64url spec: https://datatracker.ietf.org/doc/html/rfc4648#autoid-10
function arrayBufferToBase64URL(buffer: ArrayBufferLike): string {
  // URL-Safe substitutions.
  let urlSafeBase64 = arrayBufferToBase64(buffer)
                          .replace(/\+/g, '-')   // Replace + with -
                          .replace(/\//g, '_');  // Replace / with _

  // Remove padding characters (=).
  urlSafeBase64 = urlSafeBase64.replace(/={1,2}$/, '');

  return urlSafeBase64;
}

// Converts a binary string (each code unit in 0..255) to an ArrayBuffer.
function binaryStringToArrayBuffer(str: string): ArrayBuffer {
  const len = str.length;
  const bytes = new Uint8Array(len);

  for (let i = 0; i < len; i++) {
    bytes[i] = str.charCodeAt(i);
  }

  return bytes.buffer;
}

// Encodes a string as UTF-8 into an ArrayBuffer.
function utf8StringToArrayBuffer(str: string): ArrayBuffer {
  return new TextEncoder().encode(str).buffer;
}

// Converts a base 64 encoded string (strict policy) to an array buffer.
// base64url spec: https://datatracker.ietf.org/doc/html/rfc4648#autoid-10
function decodeBase64URLToArrayBuffer(base64: string): ArrayBuffer {
  // Reverse URL-Safe substitutions.
  let standardBase64 = base64
                           .replace(/-/g, '+')   // Replace - with +
                           .replace(/_/g, '/');  // Replace _ with /

  // Re-add padding characters (=).
  const paddingLength = (4 - standardBase64.length % 4) % 4;
  standardBase64 += '==='.substring(0, paddingLength);

  return binaryStringToArrayBuffer(atob(standardBase64));
}

// Converts a buffer source to a base 64 URL encoded string.
function bufferSourceToBase64URL(buffer: BufferSource): string {
  return arrayBufferToBase64URL(
      buffer instanceof ArrayBuffer ? buffer : buffer.buffer);
}

// Options type containing both types of public key credential options.
type Options =
    PublicKeyCredentialCreationOptions|PublicKeyCredentialRequestOptions;

// Interface containing the promise and the request ID of a passkey request.
interface PasskeyRequestResult {
  promise: Promise<Credential|null>;
  requestId: string;
}

// Checks if the object is a PublicKeyCredentialCreationOptions.
function isCreationOptions(options: Options):
    options is PublicKeyCredentialCreationOptions {
  // Creation options have the 'user' field, Request options do not.
  return (options as PublicKeyCredentialCreationOptions).user !== undefined;
}

// Interface containing all user related information.
interface UserEntity {
  id: string;
  name: string;
  displayName: string;
}

// Returns a dictionary of the user's entity.
function extractUserEntity(user: PublicKeyCredentialUserEntity): UserEntity {
  return {
    'id': bufferSourceToBase64URL(user.id),
    'name': user.name,
    'displayName': user.displayName,
  };
}

// Interface containing all relying party related information.
interface RelyingPartyEntity {
  id: string;
  name?: string;
}

// Returns a dictionary of the relying party's entity.
function extractRelyingPartyEntity(options: Options): RelyingPartyEntity {
  if (isCreationOptions(options)) {
    return {
      'id': options.rp.id ?? document.location.hostname,
      'name': options.rp.name,
    };
  } else {  // PublicKeyCredentialRequestOptions
    return {
      'id': options.rpId ?? document.location.hostname,
    };
  }
}

// Interface containing information about the request.
interface RequestInformation {
  challenge: string;
  userVerification: string;
  isConditional: boolean;
  extensions: AuthenticationExtensionsClientInputs|undefined;
}

// Returns a dictionary of this request's information.
function extractRequestInformation(
    options: Options, isConditional: boolean): RequestInformation {
  let uvRequirement: UserVerificationRequirement|undefined;
  if (isCreationOptions(options)) {
    uvRequirement = options.authenticatorSelection?.userVerification;
  } else {  // PublicKeyCredentialRequestOptions
    uvRequirement = options.userVerification;
  }

  return {
    'challenge': bufferSourceToBase64URL(options.challenge),
    'userVerification': uvRequirement ?? 'unknown',
    'isConditional': isConditional,
    'extensions': options.extensions,
  };
}

// Utility function to ensure transports are expressed as an array of strings.
function transportsAsStrings(transports?: AuthenticatorTransport[]): string[] {
  return (transports ?? []).map(transport => transport as string);
}

// Interface containing information about the credential descriptors.
interface SerializedDescriptor {
  type: string;
  id: string;
  transports: string[];
}

// Serializes a PublicKeyCredentialDescriptor array to a serialized descriptors
// array.
function publicKeyCredentialDescriptorAsSerializedDescriptors(
    descriptors?: PublicKeyCredentialDescriptor[]): SerializedDescriptor[] {
  if (!descriptors) {
    return [];
  }

  // Map the array and convert BufferSource to base64.
  return descriptors.map((desc) => {
    return {
      type: desc.type,
      id: bufferSourceToBase64URL(desc.id),
      transports: transportsAsStrings(desc.transports),
    };
  });
}

// Converts PRF values to strings (Base64URL).
function prfValuesToBase64URL(values: AuthenticationExtensionsPRFValues):
    AuthenticationExtensionsPRFValuesJSON {
  const result: AuthenticationExtensionsPRFValuesJSON = {
    first: bufferSourceToBase64URL(values.first),
  };
  if (values.second) {
    result.second = bufferSourceToBase64URL(values.second);
  }
  return result;
}

// Serializes all PRF-related data from the extensions dictionary.
function serializePRF(prf: AuthenticationExtensionsPRFInputs):
    AuthenticationExtensionsPRFInputsJSON {
  const result: AuthenticationExtensionsPRFInputsJSON = {};

  // Add main PRF values to result as Base64 strings if present.
  if (prf.eval) {
    result.eval = prfValuesToBase64URL(prf.eval);
  }

  // Get per credential PRF values as Base64 strings if present.
  const perCredentialPRFData:
      Map<string, AuthenticationExtensionsPRFValuesJSON> = new Map();
  for (const credentialId in prf.evalByCredential) {
    const credentialPRFData = prf.evalByCredential[credentialId];
    if (credentialPRFData) {
      // credentialId is base64url encoded, as specified by the webauthn spec
      // here: https://www.w3.org/TR/webauthn-3/#prf-extension
      perCredentialPRFData.set(
          credentialId, prfValuesToBase64URL(credentialPRFData));
    }
  }

  // Copy per credential PRF values as Base64 strings to result if present.
  if (prf.evalByCredential) {
    result.evalByCredential =
        Object.fromEntries(perCredentialPRFData.entries());
  }

  return result;
}

// Serialize all extension inputs.
function serializeExtensions(extensions?: AuthenticationExtensionsClientInputs):
    AuthenticationExtensionsClientInputsJSON {
  const result: AuthenticationExtensionsClientInputsJSON = {};

  if (!extensions) {
    return result;
  }

  if (extensions.prf) {
    result.prf = serializePRF(extensions.prf);
  }

  // TODO(crbug.com/460485679): Support extensions other than PRF.

  return result;
}

// Converts Base64URL strings to PRF values.
function prfBase64URLToValues(outputs: AuthenticationExtensionsPRFValuesJSON):
    AuthenticationExtensionsPRFValues {
  const result: AuthenticationExtensionsPRFValues = {
    first: decodeBase64URLToArrayBuffer(outputs.first),
  };
  if (outputs.second) {
    result.second = decodeBase64URLToArrayBuffer(outputs.second);
  }
  return result;
}

// Interface containing serialized PRF outputs.
// eslint-disable-next-line @typescript-eslint/naming-convention
interface AuthenticationExtensionsPRFOutputsJSON {
  enabled: boolean;
  results: AuthenticationExtensionsPRFValuesJSON;
}

// Interface containing serialized extension outputs.
// eslint-disable-next-line @typescript-eslint/naming-convention
interface AuthenticationExtensionsClientOutputsJSON {
  prf?: AuthenticationExtensionsPRFOutputsJSON;
}

// Deserializes all PRF-related data from the extensions dictionary.
function deserializePRF(prf: AuthenticationExtensionsPRFOutputsJSON):
    AuthenticationExtensionsPRFOutputs {
  return {enabled: prf.enabled, results: prfBase64URLToValues(prf.results)};
}

// Deserialize all extension outputs.
function deserializeExtensions(
    extensions?: AuthenticationExtensionsClientOutputsJSON):
    AuthenticationExtensionsClientOutputs {
  const result: AuthenticationExtensionsClientOutputs = {};

  if (!extensions) {
    return result;
  }

  if (extensions.prf) {
    result.prf = deserializePRF(extensions.prf);
  }

  // TODO(crbug.com/460485679): Support extensions other than PRF.

  return result;
}

// Serialize all extension outputs.
function serializeExtensionOutputs(
    outputs: AuthenticationExtensionsClientOutputs):
    AuthenticationExtensionsClientOutputsJSON {
  const result: AuthenticationExtensionsClientOutputsJSON = {};
  if (outputs.prf?.results) {
    result.prf = {
      enabled: outputs.prf.enabled ?? false,
      results: prfValuesToBase64URL(outputs.prf.results),
    };
  }
  return result;
}

// JSON formatted authenticator response for passkey assertions.
// eslint-disable-next-line @typescript-eslint/naming-convention
interface AuthenticationResponseJSON {
  clientDataJSON: string;
  authenticatorData: string;
  signature: string;
  userHandle?: string;
}

// JSON formatted authenticator response for passkey attestations.
// eslint-disable-next-line @typescript-eslint/naming-convention
interface RegistrationResponseJSON {
  attestationObject: string;
  authenticatorData: string;
  clientDataJSON: string;
  transports: AuthenticatorTransport[];
  publicKey: string;
  publicKeyAlgorithm: COSEAlgorithmIdentifier;
}

// Helper function to convert a list of string transports to
// AuthenticatorTransport types.
function toAuthenticatorTransports(transports: string[]):
    AuthenticatorTransport[] {
  return transports.map(transport => transport as AuthenticatorTransport);
}

// Helper function to serialize an AuthenticatorAttestationResponse.
function toRegistrationResponseJSON(response: AuthenticatorAttestationResponse):
    RegistrationResponseJSON {
  const publicKey = response.getPublicKey();
  return {
    clientDataJSON: bufferSourceToBase64URL(response.clientDataJSON),
    authenticatorData: bufferSourceToBase64URL(response.getAuthenticatorData()),
    attestationObject: bufferSourceToBase64URL(response.attestationObject),
    transports: toAuthenticatorTransports(response.getTransports()),
    publicKeyAlgorithm: response.getPublicKeyAlgorithm(),
    publicKey: publicKey ? bufferSourceToBase64URL(publicKey) : '',
  };
}

// Helper function to serialize an AuthenticatorAssertionResponse.
function toAuthenticationResponseJSON(response: AuthenticatorAssertionResponse):
    AuthenticationResponseJSON {
  const responseJson: AuthenticationResponseJSON = {
    clientDataJSON: bufferSourceToBase64URL(response.clientDataJSON),
    authenticatorData: bufferSourceToBase64URL(response.authenticatorData),
    signature: bufferSourceToBase64URL(response.signature),
  };
  if (response.userHandle) {
    responseJson.userHandle = bufferSourceToBase64URL(response.userHandle);
  }
  return responseJson;
}

// Creates a PublicKeyCredential from the provided list of arguments.
function createPublicKeyCredential(
    authenticatorAttachment: AuthenticatorAttachment, rawId: ArrayBuffer,
    response: AuthenticatorResponse,
    extensionOutputs: AuthenticationExtensionsClientOutputs):
    PublicKeyCredential {
  const credential = {
    id: arrayBufferToBase64URL(rawId),
    type: PUBLIC_KEY,
    authenticatorAttachment: authenticatorAttachment,
    rawId: rawId,
    response: response,
    getClientExtensionResults(): AuthenticationExtensionsClientOutputs {
      return extensionOutputs;
    },
    toJSON() {
      const base = {
        id: this.id,
        rawId: this.id,
        authenticatorAttachment: authenticatorAttachment,
        clientExtensionResults: serializeExtensionOutputs(extensionOutputs),
        type: PUBLIC_KEY,
      };
      if ('attestationObject' in response) {
        const registrationResponseJson = toRegistrationResponseJSON(
            this.response as AuthenticatorAttestationResponse);
        return {...base, response: registrationResponseJson};
      } else {
        const authenticationResponseJson = toAuthenticationResponseJSON(
            this.response as AuthenticatorAssertionResponse);
        return {...base, response: authenticationResponseJson};
      }
    },
  };

  Object.setPrototypeOf(credential, PublicKeyCredential.prototype);
  return credential as PublicKeyCredential;
}

// Creates an empty credential, which will be used to resolve a Credential
// promise so that the promise resolution is deferred to the renderer.
function createEmptyCredential(): PublicKeyCredential {
  const emptyArray = new ArrayBuffer(0);
  const emptyResponse: AuthenticatorResponse = {clientDataJSON: emptyArray};
  return createPublicKeyCredential(PLATFORM, emptyArray, emptyResponse, {});
}

// Returns whether a credential is non empty.
function isValidCredential(credential: Credential|null): boolean {
  return !!credential && isPublicKeyCredential(credential) &&
      credential.id !== '';
}

// Creates a valid AuthenticatorAttestationResponse from the provided list of
// arguments, as specified by the webauthn spec here:
// https://www.w3.org/TR/webauthn-2/#authenticatorattestationresponse
function createAuthenticatorAttestationResponse(
    attestationObj: ArrayBuffer, authenticatorData: ArrayBuffer,
    publicKeySpkiDer: ArrayBuffer|null,
    publicKeyAlgorithm: COSEAlgorithmIdentifier,
    clientDataJson: string): AuthenticatorAttestationResponse {
  const response = {
    attestationObject: attestationObj,
    clientDataJSON: utf8StringToArrayBuffer(clientDataJson),
    getAuthenticatorData(): ArrayBuffer {
      return authenticatorData;
    },
    getPublicKey(): ArrayBuffer |
        null {
          return publicKeySpkiDer;
        },
    getPublicKeyAlgorithm(): COSEAlgorithmIdentifier {
      return publicKeyAlgorithm;
    },
    getTransports(): AuthenticatorTransport[] {
      // Passkeys created by GPM have the 'hybrid' and 'internal' transports.
      return ['hybrid', 'internal'];
    },
  };

  Object.setPrototypeOf(response, AuthenticatorAttestationResponse.prototype);
  return response as AuthenticatorAttestationResponse;
}

// Resolve and reject functions types used by the deferred promise.
type ResolveFunction<T> = (value: T|PromiseLike<T>) => void;
type RejectFunction = (reason?: any) => void;

// Timeouts for deferred public key credential promises.
const DEFAULT_TIMEOUT_MS = 300000;  // 5 mins
const MIN_TIMEOUT_MS = 180000;      // 3 mins
const MAX_TIMEOUT_MS = 72000000;    // 20 hours

// Class containing a promise and access to its resolve and reject method for
// later use.
class DeferredPublicKeyCredentialPromise {
  // eslint-disable-next-line @typescript-eslint/explicit-member-accessibility
  public promise: Promise<PublicKeyCredential|null>;
  // Resolve function of the deferred promise.
  private resolve: ResolveFunction<PublicKeyCredential|null> = () => {};
  // Reject function of the deferred promise.
  private reject: RejectFunction = () => {};
  // Unique ID for this deferred promise.
  // eslint-disable-next-line @typescript-eslint/explicit-member-accessibility
  public readonly id: string;
  // Map of deferred promises with unique IDs.
  private static ongoingPromises:
      Map<string, DeferredPublicKeyCredentialPromise> = new Map();

  constructor(timeoutMs: number = DEFAULT_TIMEOUT_MS) {
    // Assign a unique ID for this object.
    this.id = generateRandomId();

    // Adjust the timeout, so that it is within [MIN_TIMEOUT_MS, MAX_TIMEOUT_MS].
    const adjustedTimeoutMs =
        Math.max(MIN_TIMEOUT_MS, Math.min(timeoutMs, MAX_TIMEOUT_MS));

    let timerId: ReturnType<typeof setTimeout>;
    this.promise =
        Promise
            .race([
              new Promise<PublicKeyCredential|null>((resolve, reject) => {
                this.resolve = resolve;
                this.reject = reject;
              }),
              new Promise<PublicKeyCredential|null>((_, reject) => {
                timerId = setTimeout(() => {
                  reject(new DOMException(
                      `Promise timed out after ${adjustedTimeoutMs}ms`,
                      'NotAllowedError'));
                }, adjustedTimeoutMs);
              }),
            ])
            .finally(() => {
              clearTimeout(timerId);
              DeferredPublicKeyCredentialPromise.ongoingPromises.delete(
                  this.id);
            });

    DeferredPublicKeyCredentialPromise.ongoingPromises.set(this.id, this);
  }

  // Resolves a deferred promise using the provided credential.
  static resolve(id: string, cred: PublicKeyCredential|null): void {
    DeferredPublicKeyCredentialPromise.ongoingPromises.get(id)?.resolve(cred);
  }

  // Rejects a deferred promise.
  static reject(id: string, reason?: DOMException|string): void {
    DeferredPublicKeyCredentialPromise.ongoingPromises.get(id)?.reject(reason);
  }

  // Checks if a deferred promise is still ongoing.
  static has(id: string): boolean {
    return DeferredPublicKeyCredentialPromise.ongoingPromises.has(id);
  }
}

// Handles PublicKeyCredential.signalUnknownCredential calls from the webpage
// by invoking WebKit's native implementation first, and notifying the browser
// C++ layer only upon successful resolution.
function signalUnknownCredential(options: UnknownCredentialOptions):
    Promise<void> {
  return publicKeyCredentialOverrider
      .passthroughSignalUnknownCredential(options)
      .then(() => {
        if (options && typeof options.rpId === 'string' &&
            typeof options.credentialId === 'string') {
          sendWebKitMessage(HANDLER_NAME, {
            'event': 'signalUnknownCredential',
            'rpId': options.rpId,
            'credentialId': options.credentialId,
          });
        }
      });
}

// Handles PublicKeyCredential.signalCurrentUserDetails calls from the webpage
// by invoking WebKit's native implementation first, and notifying the browser
// C++ layer only upon successful resolution.
function signalCurrentUserDetails(options: CurrentUserDetailsOptions):
    Promise<void> {
  return publicKeyCredentialOverrider
      .passthroughSignalCurrentUserDetails(options)
      .then(() => {
        if (options && typeof options.rpId === 'string' &&
            typeof options.userId === 'string' &&
            typeof options.name === 'string' &&
            typeof options.displayName === 'string') {
          sendWebKitMessage(HANDLER_NAME, {
            'event': 'signalCurrentUserDetails',
            'rpId': options.rpId,
            'userId': options.userId,
            'name': options.name,
            'displayName': options.displayName,
          });
        }
      });
}

// Handles PublicKeyCredential.signalAllAcceptedCredentials calls from the
// webpage by invoking WebKit's native implementation first, and notifying the
// browser C++ layer only upon successful resolution.
function signalAllAcceptedCredentials(options: AllAcceptedCredentialsOptions):
    Promise<void> {
  return publicKeyCredentialOverrider
      .passthroughSignalAllAcceptedCredentials(options)
      .then(() => {
        if (options && typeof options.rpId === 'string' &&
            typeof options.userId === 'string' &&
            Array.isArray(options.allAcceptedCredentialIds)) {
          sendWebKitMessage(HANDLER_NAME, {
            'event': 'signalAllAcceptedCredentials',
            'rpId': options.rpId,
            'userId': options.userId,
            'allAcceptedCredentialIds': options.allAcceptedCredentialIds,
          });
        }
      });
}

// Creates a passthrough registration request from the provided parameters.
// The passthrough request invokes the WebKit implementation of
// `navigator.credentials.create()` and, upon completion, informs the browser
// for metrics purposes.
function createPassthroughRegistrationRequest(
    options?: CredentialCreationOptions|undefined): Promise<Credential|null> {
  const isConditional = options ? isConditionalMediation(options) : false;

  return cachedNavigatorCredentials.create(options).then((credential) => {
    if (credential && isPublicKeyCredential(credential)) {
      const response: AuthenticatorAttestationResponse =
          credential.response as AuthenticatorAttestationResponse;
      // Parse the aaguid from authenticator data according to
      // https://w3c.github.io/webauthn/#sctn-authenticator-data.
      const aaguid = new Uint8Array(
          response.getAuthenticatorData().slice(37).slice(0, 16));
      const rpId = options!.publicKey!.rp.id ?? document.location.hostname;
      sendWebKitMessage(HANDLER_NAME, {
        'event': 'logCreateResolved',
        'isGpm': isGpmAaguid(aaguid),
        'rpId': rpId,
        'isConditional': isConditional,
      });
    }
    return credential;
  });
}

// Creates a passthrough assertion request from the provided parameters.
// The passthrough request invokes the WebKit implementation of
// `navigator.credentials.get()` and, upon completion, informs the browser for
// metrics purposes.
function createPassthroughAssertionRequest(
    options?: CredentialRequestOptions|undefined): Promise<Credential|null> {
  const isConditional = options ? isConditionalMediation(options) : false;

  return cachedNavigatorCredentials.get(options).then((credential) => {
    if (credential && isPublicKeyCredential(credential)) {
      // rpId is an optional member of publicKey. Default value (caller's
      // origin domain) should be used if it is not specified
      // (https://w3c.github.io/webauthn/#dom-publickeycredentialrequestoptions-rpid).
      const rpId = options!.publicKey!.rpId ?? document.location.hostname;
      sendWebKitMessage(HANDLER_NAME, {
        'event': 'logGetResolved',
        'credentialId': credential.id,
        'rpId': rpId,
        'isConditional': isConditional,
      });
    }
    return credential;
  });
}

// Creates a registration request from the provided parameters.
function createRegistrationRequest(
    publicKeyOptions: PublicKeyCredentialCreationOptions,
    algorithm: COSEAlgorithmIdentifier, isConditional: boolean,
    signal?: AbortSignal): PasskeyRequestResult {
  if (signal?.aborted) {
    return {
      promise: Promise.reject(getAbortError()),
      requestId: '',
    };
  }

  const deferredPromise =
      new DeferredPublicKeyCredentialPromise(publicKeyOptions.timeout);

  if (signal) {
    setupAbortSignalHandler(signal, deferredPromise.id, isConditional);
  }

  sendWebKitMessage(HANDLER_NAME, {
    'event': 'handleCreateRequest',
    'frameId': gCrWeb.getFrameId(),
    'requestId': deferredPromise.id,
    'request': extractRequestInformation(publicKeyOptions, isConditional),
    'rpEntity': extractRelyingPartyEntity(publicKeyOptions),
    'userEntity': extractUserEntity(publicKeyOptions.user),
    'algorithm': algorithm,
    'excludeCredentials': publicKeyCredentialDescriptorAsSerializedDescriptors(
        publicKeyOptions.excludeCredentials),
    'extensions': serializeExtensions(publicKeyOptions.extensions),
  });  // Attestation request

  return {
    promise: deferredPromise.promise,
    requestId: deferredPromise.id,
  };
}

// Creates an assertion request from the provided parameters.
function createAssertionRequest(
    publicKeyOptions: PublicKeyCredentialRequestOptions, isConditional: boolean,
    signal?: AbortSignal): PasskeyRequestResult {
  if (signal?.aborted) {
    return {
      promise: Promise.reject(getAbortError()),
      requestId: '',
    };
  }

  const deferredPromise =
      new DeferredPublicKeyCredentialPromise(publicKeyOptions.timeout);

  if (signal) {
    setupAbortSignalHandler(signal, deferredPromise.id, isConditional);
  }

  sendWebKitMessage(HANDLER_NAME, {
    'event': 'handleGetRequest',
    'frameId': gCrWeb.getFrameId(),
    'remoteFrameId': getOrCreateRemoteFrameToken(),
    'requestId': deferredPromise.id,
    'request': extractRequestInformation(publicKeyOptions, isConditional),
    'rpEntity': extractRelyingPartyEntity(publicKeyOptions),
    'allowCredentials': publicKeyCredentialDescriptorAsSerializedDescriptors(
        publicKeyOptions.allowCredentials),
    'extensions': serializeExtensions(publicKeyOptions.extensions),
  });  // Assertion request

  return {
    promise: deferredPromise.promise,
    requestId: deferredPromise.id,
  };
}

// Interface tracking the status of concurrent conditional passkey requests.
interface ConditionalPromiseStatus {
  // Whether the request was deferred to the renderer / WebKit passthrough.
  deferredToRenderer: boolean;
  // Whether WebKit's passthrough request has settled (resolved or rejected).
  passthroughSettled: boolean;
  // The error from WebKit's passthrough request, if it rejected.
  passthroughError: any;
  // The result credential from WebKit's passthrough request, if it resolved.
  passthroughResult: Credential|null;
}

// Handles a conditional get passkey request by running the browser-layer and
// the WebKit requests concurrently.
function handleConditionalGetRequest(options: CredentialRequestOptions):
    Promise<Credential|null> {
  const browserAssertionRequest =
      createAssertionRequest(options.publicKey!, true, options.signal);

  const status: ConditionalPromiseStatus = {
    deferredToRenderer: false,
    passthroughSettled: false,
    passthroughError: null,
    passthroughResult: null,
  };

  const passthroughController = new AbortController();
  const signal = options.signal;
  if (signal) {
    if (signal.aborted) {
      passthroughController.abort(signal.reason);
    } else {
      signal.addEventListener('abort', () => {
        passthroughController.abort(signal.reason);
      }, {once: true});
    }
  }
  const passthroughOptions: CredentialRequestOptions = {
    ...options,
    signal: passthroughController.signal,
  };

  // Manually controlled promise representing the WebKit passthrough request.
  // This allows coordinating its resolution/rejection with the browser request:
  // - Resolves as soon as WebKit produces a valid credential.
  // - Rejects ONLY if WebKit fails AND the browser request has deferred to the
  //   renderer, preventing WebKit errors from prematurely failing the flow
  //   while the browser UI is still active.
  let resolvePassthrough: (value: Credential|null) => void = () => {};
  let rejectPassthrough: (reason: any) => void = () => {};
  const coordinatedPassthrough =
      new Promise<Credential|null>((resolve, reject) => {
        resolvePassthrough = resolve;
        rejectPassthrough = reject;
      });

  createPassthroughAssertionRequest(passthroughOptions)
      .then(
          result => {
            status.passthroughSettled = true;
            status.passthroughResult = result;
            resolvePassthrough(result);
            if (isValidCredential(result)) {
              cancelPasskeyRequest(
                  browserAssertionRequest.requestId, /*isAbortSignal=*/ false,
                  /*isConditional=*/ true);
            }
          },
          err => {
            status.passthroughSettled = true;
            status.passthroughError = err;
            if (status.deferredToRenderer) {
              rejectPassthrough(err);
            }
          });

  const browserAssertionPromise =
      browserAssertionRequest.promise.then(result => {
        if (result === null) {
          return null;
        }

        if (isValidCredential(result)) {
          passthroughController.abort();
          return result;
        }

        status.deferredToRenderer = true;
        if (status.passthroughSettled) {
          if (status.passthroughError) {
            throw status.passthroughError;
          }
          return status.passthroughResult;
        }
        return coordinatedPassthrough;
      });

  return Promise.race([
    browserAssertionPromise,
    coordinatedPassthrough,
  ]);
}

/**
 * Chromium-specific implementation of CredentialsContainer.
 */
const credentialsContainer: CredentialsContainer = {
  get: function(options?: CredentialRequestOptions): Promise<Credential|null> {
    // Only process WebAuthn requests.
    if (!options?.publicKey) {
      return cachedNavigatorCredentials.get(options);
    }

    const isConditional: boolean = isConditionalMediation(options);
    hasPendingRequest = true;

    let promise: Promise<Credential|null>;
    if (shouldHandlePasskeyRequests(isConditional) &&
        options.publicKey.challenge) {
      if (isConditional) {
        promise = handleConditionalGetRequest(options);
      } else {
        const browserAssertionRequest = createAssertionRequest(
            options.publicKey, isConditional, options.signal);
        promise = browserAssertionRequest.promise.then(result => {
          if (result === null) {
            return null;
          }

          if (isValidCredential(result)) {
            return result;
          }

          return createPassthroughAssertionRequest(options);
        });
      }
    } else {
      sendWebKitMessage(HANDLER_NAME, {
        'event': 'logGetRequest',
        'isConditional': isConditional,
      });
      promise = createPassthroughAssertionRequest(options);
    }

    return promise.finally(() => {
      hasPendingRequest = false;
    });
  },
  create: function(
      options?: CredentialCreationOptions|undefined): Promise<Credential|null> {
    // Only process WebAuthn requests.
    if (!options?.publicKey) {
      return cachedNavigatorCredentials.create(options);
    }

    const isConditional: boolean = isConditionalMediation(options);
    hasPendingRequest = true;

    let promise: Promise<Credential|null>;
    const canHandleRequest = shouldHandlePasskeyRequests(isConditional) &&
        options.publicKey.challenge && options.publicKey.user &&
        options.publicKey.user.id &&
        options.publicKey.authenticatorSelection?.authenticatorAttachment !==
            CROSS_PLATFORM;
    const selectedAlgorithm = canHandleRequest ?
        selectSupportedAlgorithm(options.publicKey.pubKeyCredParams) :
        null;
    if (selectedAlgorithm !== null) {
      const browserRegistrationRequest = createRegistrationRequest(
          options.publicKey, selectedAlgorithm, isConditional, options.signal);
      promise = browserRegistrationRequest.promise.then(result => {
        if (result === null) {
          return null;
        }

        if (isValidCredential(result)) {
          return result;
        }

        return createPassthroughRegistrationRequest(options);
      });
    } else {
      sendWebKitMessage(HANDLER_NAME, {
        'event': 'logCreateRequest',
        'isConditional': isConditional,
      });
      promise = createPassthroughRegistrationRequest(options);
    }

    return promise.finally(() => {
      hasPendingRequest = false;
    });
  },
  preventSilentAccess: function(): Promise<any> {
    return cachedNavigatorCredentials.preventSilentAccess();
  },
  store: function(credentials?: any): Promise<any> {
    return cachedNavigatorCredentials.store(credentials);
  },
};

// Override the existing value of `navigator.credentials` with our own. The use
// of Object.defineProperty (versus just doing `navigator.credentials = ...`) is
// a workaround for the fact that `navigator.credentials` is readonly.
if (window.isSecureContext) {
  Object.defineProperty(
      navigator, 'credentials', {value: credentialsContainer});
}

// Function called from C++ to yield the passkey request back to the OS.
function deferToRenderer(requestId: string, requestType: number): void {
  // LINT.IfChange
  // Whether the request in modal, conditional get or conditional create.
  enum RequestType {
    // Unknown (due to bad request).
    UNKNOWN,
    // Modal (non conditional) request.
    MODAL,
    // Conditional assertion request.
    CONDITIONAL_GET,
    // Conditional registration request.
    CONDITIONAL_CREATE,
  }
  // LINT.ThenChange(//components/webauthn/ios/passkey_request_params.h)

  const emptyCredential: PublicKeyCredential = createEmptyCredential();

  if (requestType === RequestType.CONDITIONAL_GET) {
    publicKeyCredentialOverrider.checkOriginalConditionalGetCapability().then(
        (isAvailable) => {
          if (isAvailable) {
            DeferredPublicKeyCredentialPromise.resolve(
                requestId, emptyCredential);
          } else {
            DeferredPublicKeyCredentialPromise.resolve(requestId, null);
          }
        });
  } else if (requestType === RequestType.CONDITIONAL_CREATE) {
    publicKeyCredentialOverrider.checkOriginalConditionalCreateCapability()
        .then((isAvailable) => {
          if (isAvailable) {
            DeferredPublicKeyCredentialPromise.resolve(
                requestId, emptyCredential);
          } else {
            DeferredPublicKeyCredentialPromise.resolve(requestId, null);
          }
        });
  } else {  // MODAL or UNKNOWN
    DeferredPublicKeyCredentialPromise.resolve(requestId, emptyCredential);
  }
}

// Function called from C++ to reject a passkey request.
function rejectPasskeyRequest(
    requestId: string, errorName: string, errorMessage: string): void {
  const reason = new DOMException(errorMessage, errorName);
  DeferredPublicKeyCredentialPromise.reject(requestId, reason);
}

// Resolves the credential promise with the provided response.
function resolveCredentialPromise(
    requestId: string, id64: string, response: AuthenticatorResponse,
    extensions: AuthenticationExtensionsClientOutputsJSON): void {
  const id = decodeBase64URLToArrayBuffer(id64);
  const credential: PublicKeyCredential = createPublicKeyCredential(
      PLATFORM, id, response, deserializeExtensions(extensions));

  DeferredPublicKeyCredentialPromise.resolve(requestId, credential);
}

// Function called from C++ to resolve the deferred promise with a valid
// assertion credential.
function resolveAssertionRequest(
    requestId: string, id64: string, signature64: string,
    authenticatorData64: string, userHandle64: string, clientDataJson: string,
    extensions: AuthenticationExtensionsClientOutputsJSON): void {
  const response: AuthenticatorAssertionResponse = {
    authenticatorData: decodeBase64URLToArrayBuffer(authenticatorData64),
    clientDataJSON: utf8StringToArrayBuffer(clientDataJson),
    signature: decodeBase64URLToArrayBuffer(signature64),
    userHandle: userHandle64 ? decodeBase64URLToArrayBuffer(userHandle64) :
                               null,
  };

  Object.setPrototypeOf(response, AuthenticatorAssertionResponse.prototype);
  resolveCredentialPromise(requestId, id64, response, extensions);
}

// Function called from C++ to resolve the deferred promise with a valid
// attestation credential.
function resolveAttestationRequest(
    requestId: string, id64: string, attestationObject64: string,
    authenticatorData64: string, publicKeySpkiDer64: string,
    publicKeyAlgorithm: COSEAlgorithmIdentifier, clientDataJson: string,
    extensions: AuthenticationExtensionsClientOutputsJSON): void {
  const response: AuthenticatorAttestationResponse =
      createAuthenticatorAttestationResponse(
          decodeBase64URLToArrayBuffer(attestationObject64),
          decodeBase64URLToArrayBuffer(authenticatorData64),
          publicKeySpkiDer64 ?
              decodeBase64URLToArrayBuffer(publicKeySpkiDer64) :
              null,
          publicKeyAlgorithm, clientDataJson);

  resolveCredentialPromise(requestId, id64, response, extensions);
}

if (window.isSecureContext) {
  const passkey = new CrWebApi('passkey');

  passkey.addFunction('deferToRenderer', deferToRenderer);
  passkey.addFunction('rejectPasskeyRequest', rejectPasskeyRequest);
  passkey.addFunction('resolveAssertionRequest', resolveAssertionRequest);
  passkey.addFunction('resolveAttestationRequest', resolveAttestationRequest);

  gCrWeb.registerApi(passkey);

  // Override PublicKeyCredential's behaviour to expose browser capabilities.
  publicKeyCredentialOverrider.override();

  if (shouldHandleConditionalPasskeyRequests() ||
      shouldHandleModalPasskeyRequests()) {
    // When navigating back to a page where a WebAuthn request has been made,
    // the page must be reloaded so that the WebAuthn request happens again,
    // otherwise the user won't be able to perform the assertion or registration
    // again.
    window.addEventListener('pageshow', (event) => {
      // event.persisted is true if the page was restored from the bfcache.
      if (event.persisted && hasPendingRequest) {
        // Force a full page reload to clear stale WebAuthn state.
        window.location.reload();
      }
    });
  }
}
