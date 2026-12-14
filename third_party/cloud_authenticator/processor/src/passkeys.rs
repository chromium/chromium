// Copyright 2024 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Passkey-related functionality in the enclave.

extern crate bytes;
extern crate chromesync;
extern crate crypto;
extern crate prost;

use super::{
    debug, get_secret_from_request, open_aes_256_gcm, AuthLevel, Authentication, DirtyFlag,
    ExternalContext, OneTimeUV, PINState, ParsedState, Reauth, RequestError, SourceOfSecret,
    COUNTER_ID_KEY, KEY_PURPOSE_SECURITY_DOMAIN_SECRET, PUB_KEY, VAULT_HANDLE_WITHOUT_TYPE_KEY,
    WRAPPED_PIN_DATA_KEY, WRAPPED_SECRET_KEY,
};
use crate::pin::VaultCohortDetails;
use crate::{pin, MetricsUpdate, CERT_XML_SERIAL_NUMBER_KEY, COHORT_PUBLIC_KEY_KEY};
use alloc::collections::BTreeMap;
use alloc::string::String;
use alloc::vec;
use alloc::vec::Vec;
use base64::Engine;
use cbor::{MapKey, MapKeyRef, MapLookupKey, Value};
use chromesync::pb::webauthn_credential_specifics::EncryptedData;
use chromesync::pb::WebauthnCredentialSpecifics;
use core::ops::Deref;
use crypto::{EcdsaCurve, EcdsaKeyPair};
use prost::Message;

map_keys! {
    AUTHENTICATOR_DATA, AUTHENTICATOR_DATA_KEY = "authenticator_data",
    CLAIMED_PIN, CLAIMED_PIN_KEY = "claimed_pin",
    CLIENT_DATA_JSON, CLIENT_DATA_JSON_KEY = "client_data_json",
    CLIENT_DATA_JSON_HASH, CLIENT_DATA_JSON_HASH_KEY = "client_data_json_hash",
    CMTG_DEVICE_KEY, CMTG_DEVICE_KEY_KEY = "cmtg_device_key",
    CMTG_DEVICE_KEYS, CMTG_DEVICE_KEYS_KEY = "cmtg_device_keys",
    CMTG_KEY, CMTG_KEY_KEY = "cmtgKey",
    CMTG_KEYS, CMTG_KEYS_KEY = "cmtgKeys",
    COSE_ALGORITHM, COSE_ALGORITHM_KEY = "alg",
    CREDENTIAL_ID, CREDENTIAL_ID_KEY = "credential_id",
    ENCRYPTED, ENCRYPTED_KEY = "encrypted",
    EVAL, EVAL_KEY = "eval",
    EVAL_BY_CREDENTIAL, EVAL_BY_CREDENTIAL_KEY = "evalByCredential",
    EXTENSIONS, EXTENSIONS_KEY = "extensions",
    FIRST, FIRST_KEY = "first",
    ID, ID_KEY = "id",
    LARGE_BLOB, LARGE_BLOB_KEY = "largeBlob",
    LARGE_BLOB_READ, LARGE_BLOB_READ_KEY = "read",
    LARGE_BLOB_WRITE, LARGE_BLOB_WRITE_KEY = "write",
    LARGE_BLOB_DATA, LARGE_BLOB_DATA_KEY = "largeBlobData",
    LARGE_BLOB_SIZE,   LARGE_BLOB_SIZE_KEY   = "largeBlobSize",
    LARGE_BLOB_SUPPORTED, LARGE_BLOB_SUPPORTED_KEY = "largeBlobSupported",
    LARGE_BLOB_WRITTEN, LARGE_BLOB_WRITTEN_KEY   = "largeBlobWritten",
    PIN_CLAIM_KEY, PIN_CLAIM_KEY_KEY = "pin_claim_key",
    PIN_HASH, PIN_HASH_KEY = "pin_hash",
    PRF, PRF_KEY = "prf",
    PROTOBUF, PROTOBUF_KEY = "protobuf",
    PUB_KEY_CRED_PARAMS, PUB_KEY_CRED_PARAMS_KEY = "pubKeyCredParams",
    RP, RP_KEY = "rp",
    RP_ID, RP_ID_KEY = "rpId",
    SECOND, SECOND_KEY = "second",
    SIGNATURE, SIGNATURE_KEY = "signature",
    SUPPORTED_ALGORITHMS, SUPPORTED_ALGORITHMS_KEY = "supported_algorithms",
    USER_PRESENT, USER_PRESENT_KEY = "up",
    VERSION, VERSION_KEY = "version",
    WEBAUTHN_REQUEST, WEBAUTHN_REQUEST_KEY = "request",
}

// The encrypted part of a WebauthnCredentialSpecifics sync entity is encrypted
// with AES-GCM and can come in two forms. These are the AAD inputs to AES-GCM
// that ensure domain separation.
const PRIVATE_KEY_FIELD_AAD: &[u8] = b"";
const ENCRYPTED_FIELD_AAD: &[u8] = b"WebauthnCredentialSpecifics.Encrypted";
pub(crate) const PIN_CLAIM_AAD: &[u8] = b"PIN claim";

// These constants are CTAP flags.
// See https://w3c.github.io/webauthn/#authdata-flags
const FLAG_USER_PRESENT: u8 = 1 << 0;
const FLAG_USER_VERIFIED: u8 = 1 << 2;
const FLAG_BACKUP_ELIGIBLE: u8 = 1 << 3;
const FLAG_BACKED_UP: u8 = 1 << 4;
const FLAG_ATTESTED_CREDENTIAL_DATA_PRESENT: u8 = 1 << 6;
const FLAG_EXTENSION_DATA_INCLUDED: u8 = 1 << 7;

const GPM_AAGUID: [u8; 16] = [
    0xea, 0x9b, 0x8d, 0x66, 0x4d, 0x01, 0x1d, 0x21, 0x3c, 0xe4, 0xb6, 0xb4, 0x8c, 0xb5, 0x75, 0xd4,
];

// The signed authenticator data contains a four-byte signature counter. This
// is the special zero value that indicates that a counter is not supported.
// See https://w3c.github.io/webauthn/#authdata-signcount
const ZERO_SIGNATURE_COUNTER: &[u8; 4] = &[0u8; 4];

// https://www.w3.org/TR/webauthn-2/#sctn-alg-identifier
const COSE_ALGORITHM_ECDSA_P256_SHA256: i64 = -7;
const COSE_ALGORITHM_ECDSA_P384_SHA384: i64 = -35;

// The number of incorrect PIN attempts before further PIN attempts will be
// denied.
const MAX_PIN_ATTEMPTS: i64 = 5;

// CMTG key AAD input.
const CMTG_KEY_AAD: &[u8] = b"WEBAUTHN_GPM_CMTG_KEY_V1";

// A request to add a CMTG key to a passkey over `MAX_CMTG_KEYS` will result in
// the assertion being returned, but no new CMTG key being added.
const MAX_CMTG_KEYS: usize = 100;

fn key(k: &str) -> MapKey {
    MapKey::String(String::from(k))
}

/// Returns a passkey assertion.
/// This function can take either a `client_data_json` or a
/// `client_data_json_hash`. If both are passed, `client_data_json_hash` is
/// ignored. Callers should prefer passing `client_data_json_hash`.
///
/// If a client passes `client_data_json`, the enclave will return it as part of
/// the assertion response. Otherwise, clients are expected to fill it in.
pub(crate) fn do_assert(
    ext_ctx: &ExternalContext,
    metrics: &mut MetricsUpdate,
    auth: &Authentication,
    state: &mut DirtyFlag<ParsedState>,
    request: BTreeMap<MapKey, Value>,
) -> Result<cbor::Value, RequestError> {
    let Authentication::Device(device_id, auth_level, one_time_uv, _) = auth else {
        return debug("device identity required");
    };
    let Some(Value::Bytestring(proto_bytes)) = request.get(PROTOBUF_KEY) else {
        return debug("protobuf required");
    };
    let client_data_json = match request.get(CLIENT_DATA_JSON_KEY) {
        Some(Value::String(client_data_json)) => Some(client_data_json),
        Some(_) => return debug("clientDataJson is not a string"),
        None => None,
    };
    let client_data_json_hash = if let Some(client_data_json) = client_data_json {
        crypto::sha256(client_data_json.as_bytes())
    } else {
        match request.get(CLIENT_DATA_JSON_HASH_KEY) {
            Some(Value::Bytestring(client_data_json_hash)) => {
                client_data_json_hash.to_vec().try_into().map_err(|_| {
                    RequestError::Debug("clientDataJsonHash does not match expected length")
                })?
            }
            Some(_) => return debug("clientDataJsonHash is not a bytestring"),
            None => return debug("either clientDataJson or clientDataJsonHash are required"),
        }
    };
    let Some(Value::Map(webauthn_request)) = request.get(WEBAUTHN_REQUEST_KEY) else {
        return debug("WebAuthn request required");
    };
    let Some(Value::String(rp_id)) = webauthn_request.get(RP_ID_KEY) else {
        return debug("rpId required");
    };
    let rp_id_hash = crypto::sha256(rp_id.as_bytes());
    let (security_domain_secret, secret_source) =
        get_secret_from_request(state, &request, device_id)?;
    let proto = WebauthnCredentialSpecifics::decode(proto_bytes.deref())
        .map_err(|_| RequestError::Debug("failed to decode protobuf"))?;
    let Some(ref credential_id) = proto.credential_id else {
        return debug("protobuf is missing credential ID");
    };
    let Some(ref user_id) = proto.user_id else {
        return debug("protobuf is missing user ID");
    };

    let mut entity_secrets = entity_secrets_from_proto(&security_domain_secret, &proto)?;

    let pin_verified =
        maybe_validate_pin_from_request(&request, state, device_id, &security_domain_secret)?;
    let user_verification =
        is_user_verified(*auth_level, pin_verified, secret_source, *one_time_uv);

    // CMTG is only supported for P-256 passkeys that use the `Encrypted`
    // protobuf. Resolve the key before building the authenticator data, since
    // its public key is included in the extensions.
    let cmtg = match entity_secrets.encrypted {
        Some(ref mut enc) if entity_secrets.primary_key.curve() == EcdsaCurve::P256 => {
            resolve_cmtg_key(metrics, &request, ext_ctx, enc)?
        }
        _ => None,
    };
    let extensions = cmtg.as_ref().map(build_cmtg_extensions);

    let mut flags = FLAG_BACKUP_ELIGIBLE | FLAG_BACKED_UP | FLAG_USER_PRESENT;
    if user_verification {
        flags |= FLAG_USER_VERIFIED;
    }
    if extensions.is_some() {
        flags |= FLAG_EXTENSION_DATA_INCLUDED;
    }
    let authenticator_data = [
        rp_id_hash.as_slice(),
        &[flags],
        ZERO_SIGNATURE_COUNTER,
        extensions.as_deref().unwrap_or_default(),
    ]
    .concat();
    let signed_data = [&authenticator_data, client_data_json_hash.as_slice()].concat();
    let signature = entity_secrets
        .primary_key
        .sign(&signed_data)
        .map_err(|_| RequestError::Debug("signing failed"))?;

    // https://w3c.github.io/webauthn/#dictdef-authenticatorassertionresponsejson
    let mut assertion_response_json = BTreeMap::<MapKey, Value>::from([
        (
            key("authenticatorData"),
            Value::from(authenticator_data.clone()),
        ),
        (key("signature"), Value::from(signature.as_ref())),
        (key("userHandle"), Value::from(user_id.to_vec())),
    ]);
    if let Some(client_data_json) = client_data_json {
        assertion_response_json.insert(
            key("clientDataJSON"),
            Value::String(client_data_json.clone()),
        );
    }
    let mut response = BTreeMap::from([(key("response"), Value::Map(assertion_response_json))]);

    if let Some(prf_result) = handle_prf(
        webauthn_request,
        &entity_secrets.hmac_secret,
        Some(credential_id.as_ref()),
    )? {
        response.insert(key(PRF), prf_result);
    }
    let mut entity_encrypted_updated = false;

    if let Some(ref cmtg) = cmtg {
        response.insert(
            key(CMTG_KEY),
            sign_cmtg(cmtg, &authenticator_data, &client_data_json_hash)?,
        );
        entity_encrypted_updated |= cmtg.created;
    }

    // handle_large_blob must be called after other extensions (like
    // `resolve_cmtg_key`) that mutate the `entity_secrets.encrypted` structure,
    // since handle_large_blob includes the `encrypted` structure within the
    // `largeBlob` object for backwards compatibility.
    if let Some(large_blob_out) = handle_large_blob(
        webauthn_request,
        &mut entity_secrets,
        &security_domain_secret,
    )? {
        if let Value::Map(ref map) = large_blob_out {
            entity_encrypted_updated |= matches!(
                map.get(&key(LARGE_BLOB_WRITTEN)),
                Some(Value::Boolean(true))
            );
        }
        response.insert(key(LARGE_BLOB), large_blob_out);
    }

    // If the `encrypted` field was updated, include it in the response.
    if entity_encrypted_updated {
        let enc = entity_secrets
            .encrypted
            .as_ref()
            .ok_or_else(|| RequestError::Debug("attempted to update missing encrypted field"))?;
        let ciphertext = encrypt(
            &security_domain_secret,
            enc.encode_to_vec(),
            ENCRYPTED_FIELD_AAD,
        )?;
        response.insert(key(ENCRYPTED), Value::from(ciphertext));
    }

    if cmtg.as_ref().is_some_and(|cmtg| cmtg.created) {
        metrics.cmtg_key_created += 1;
    }
    metrics.passkeys_assert += 1;
    Ok(Value::Map(response))
}

/// Return a passkey creation response.
///
/// If the request contains an RP ID (inside the `"rp"` map) and user presence
/// flag (`"up"`), construct the `authenticatorData` (containing the
/// `attestedCredentialData`) and return it in the response map under
/// `AUTHENTICATOR_DATA_KEY`. Clients must extract the credential ID from the
/// attested credential data to fill `WebauthnCredentialSpecifics.credential_id`.
///
/// Clients may also pass a top-level `"supported_algorithms"` array of COSE
/// algorithm identifiers. When omitted, only ES256 (-7) is enabled for legacy
/// clients. Non-ES256 algorithms (such as ES384, -35) also require `"rp"` and
/// `"up"` so that the enclave builds `authenticatorData`.
///
/// Otherwise, fall back to the legacy behavior where the client builds
/// `authenticatorData` for an ES256 passkey.
pub(crate) fn do_create(
    ext_ctx: &ExternalContext,
    metrics: &mut MetricsUpdate,
    auth: &Authentication,
    state: &mut DirtyFlag<ParsedState>,
    request: BTreeMap<MapKey, Value>,
) -> Result<cbor::Value, RequestError> {
    let Authentication::Device(device_id, auth_level, one_time_uv, _) = auth else {
        return debug("device identity required");
    };
    let (security_domain_secret, secret_source) =
        get_secret_from_request(state, &request, device_id)?;
    let Some(Value::Map(webauthn_request)) = request.get(WEBAUTHN_REQUEST_KEY) else {
        return debug("WebAuthn request required");
    };
    let Some(Value::Array(pub_key_cred_params)) = webauthn_request.get(PUB_KEY_CRED_PARAMS_KEY)
    else {
        return debug("missing pubKeyCredParams array");
    };
    let cose_algorithms: Vec<i64> = pub_key_cred_params
        .iter()
        .map(|cred_param| match cred_param {
            Value::Map(i) => {
                let Some(Value::Int(alg)) = i.get(COSE_ALGORITHM_KEY) else {
                    return debug("missing algorithm");
                };
                Ok(*alg)
            }
            _ => debug("invalid algorithm type"),
        })
        .collect::<Result<Vec<_>, _>>()?;

    // Default to ES256-only when legacy clients omit `supported_algorithms`.
    let client_supported_algorithms: Vec<i64> = match request.get(SUPPORTED_ALGORITHMS_KEY) {
        Some(Value::Array(arr)) => arr
            .iter()
            .map(|alg| match alg {
                Value::Int(alg) => Ok(*alg),
                _ => debug("invalid supported_algorithms element"),
            })
            .collect::<Result<Vec<_>, _>>()?,
        Some(_) => return debug("supported_algorithms must be an array"),
        None => vec![COSE_ALGORITHM_ECDSA_P256_SHA256],
    };

    // `rp_id` and `user_present` are optional for legacy ES256 clients, but
    // required to generate `authenticator_data` (and thus required for any
    // non-ES256 algorithm).
    let rp_id = webauthn_request
        .get(RP_KEY)
        .and_then(|rp| match rp {
            Value::Map(m) => m.get(ID_KEY),
            _ => None,
        })
        .and_then(|id| match id {
            Value::String(s) => Some(s.as_str()),
            _ => None,
        });
    let user_present = request.get(USER_PRESENT_KEY).and_then(|up| match up {
        Value::Boolean(up) => Some(up),
        _ => None,
    });
    let can_build_authenticator_data = rp_id.is_some() && user_present.is_some();

    let Some(selected_curve) = cose_algorithms.iter().find_map(|alg| {
        if !client_supported_algorithms.contains(alg) {
            return None;
        }
        match *alg {
            COSE_ALGORITHM_ECDSA_P256_SHA256 => Some(EcdsaCurve::P256),
            COSE_ALGORITHM_ECDSA_P384_SHA384 if can_build_authenticator_data => {
                Some(EcdsaCurve::P384)
            }
            _ => None,
        }
    }) else {
        return Err(RequestError::NoSupportedAlgorithm);
    };
    // Validate the PIN if provided in the request. The result is used to set
    // the User Verification (UV) flag in the returned `authenticatorData`.
    // An incorrect PIN will cause the request to fail so the client is informed.
    let pin_verified =
        maybe_validate_pin_from_request(&request, state, device_id, &security_domain_secret)?;

    let pkcs8 = EcdsaKeyPair::generate_pkcs8(selected_curve);
    let key = EcdsaKeyPair::from_pkcs8(pkcs8.as_ref())
        .map_err(|_| RequestError::Debug("failed to parse private key"))?;
    let pub_key = key.public_key();

    let mut hmac_secret = [0u8; 32];
    crypto::rand_bytes(&mut hmac_secret);

    let mut pb = chromesync::pb::webauthn_credential_specifics::Encrypted {
        private_key: Some(pkcs8.as_ref().to_vec()),
        hmac_secret: Some(hmac_secret.to_vec()),
        ..Default::default()
    };

    let client_data_json_hash: Option<[u8; 32]> = match request.get(CLIENT_DATA_JSON_HASH_KEY) {
        Some(Value::Bytestring(bs)) => Some(
            bs.deref()
                .try_into()
                .map_err(|_| RequestError::Debug("client_data_json_hash must be 32 bytes"))?,
        ),
        Some(_) => return debug("clientDataJsonHash is not a bytestring"),
        None => None,
    };
    let mut authenticator_data = None;
    let mut cmtg_output = None;
    let mut cmtg_key_created = false;
    if let (Some(rp_id), Some(user_present)) = (rp_id, user_present) {
        // Generate the authenticator data if the client has passed the required inputs.
        let mut credential_id = [0u8; 16];
        crypto::rand_bytes(&mut credential_id);
        let cose_pub_key = crypto::cose_encode_ecdsa_public_key(selected_curve, pub_key.as_ref());
        let attested_cred_data = build_attested_credential_data(
            &credential_id,
            &cose_pub_key.expect("Unexpected public key format"),
        );

        // Resolve the CMTG key before building the authenticator data, since
        // its public key is included in the extensions. Skip CMTG for non-P-256
        // passkeys for now.
        let cmtg = if selected_curve == EcdsaCurve::P256 {
            resolve_cmtg_key(metrics, &request, ext_ctx, &mut pb)?
        } else {
            None
        };
        let extensions = cmtg.as_ref().map(build_cmtg_extensions);

        let user_verification =
            is_user_verified(*auth_level, pin_verified, secret_source, *one_time_uv);
        let mut flags =
            FLAG_BACKUP_ELIGIBLE | FLAG_BACKED_UP | FLAG_ATTESTED_CREDENTIAL_DATA_PRESENT;
        if *user_present {
            flags |= FLAG_USER_PRESENT;
        }
        if user_verification {
            flags |= FLAG_USER_VERIFIED;
        }
        if extensions.is_some() {
            flags |= FLAG_EXTENSION_DATA_INCLUDED;
        }

        let auth_data =
            build_registration_auth_data(rp_id, flags, &attested_cred_data, extensions.as_deref());
        if let Some(cmtg) = cmtg {
            // Client data JSON hash is mandatory for CMTG keys.
            let hash = client_data_json_hash.as_ref().ok_or(RequestError::Debug(
                "client_data_json_hash required for CMTG keys",
            ))?;
            cmtg_output = Some(sign_cmtg(&cmtg, &auth_data, hash)?);
            cmtg_key_created = cmtg.created;
        }
        authenticator_data = Some(auth_data);
    }

    let ciphertext = encrypt(
        &security_domain_secret,
        pb.encode_to_vec(),
        ENCRYPTED_FIELD_AAD,
    )?;

    let mut result = BTreeMap::from([
        (
            MapKey::String(String::from(ENCRYPTED)),
            Value::from(ciphertext),
        ),
        (
            MapKey::String(String::from(PUB_KEY)),
            Value::from(pub_key.as_ref().to_vec()),
        ),
    ]);
    if let Some(output_map) = cmtg_output {
        result.insert(MapKey::String(String::from(CMTG_KEY)), output_map);
    }
    if let Some(auth_data) = authenticator_data {
        result.insert(
            MapKey::String(String::from(AUTHENTICATOR_DATA)),
            Value::from(auth_data),
        );
    }
    if let Some(prf_result) = handle_prf(webauthn_request, &hmac_secret, None)? {
        result.insert(MapKey::String(String::from(PRF)), prf_result);
    }
    result.insert(
        MapKey::String(String::from(LARGE_BLOB_SUPPORTED)),
        Value::Boolean(true),
    );
    if cmtg_key_created {
        metrics.cmtg_key_created += 1;
    }
    metrics.passkeys_create += 1;
    Ok(Value::Map(result))
}

/// Attempt to verify a claimed PIN from `request`. Returns true if the PIN
/// verified correctly, false if there was no PIN claim, and an error if
/// the PIN claim was invalid for any reason.
fn maybe_validate_pin_from_request(
    request: &BTreeMap<MapKey, Value>,
    state: &mut DirtyFlag<'_, ParsedState>,
    device_id: &[u8],
    security_domain_secret: &[u8; 32],
) -> Result<bool, RequestError> {
    if let Some(Value::Bytestring(wrapped_pin_data)) = request.get(WRAPPED_PIN_DATA_KEY) {
        let Some(Value::Bytestring(claimed_pin)) = request.get(CLAIMED_PIN_KEY) else {
            return debug("claimed PIN required");
        };
        validate_pin(
            state,
            device_id,
            security_domain_secret.as_ref(),
            claimed_pin,
            wrapped_pin_data,
        )?;
        Ok(true)
    } else {
        Ok(false)
    }
}

/// Returns `true` if the user is considered to have performed user verification.
fn is_user_verified(
    auth_level: AuthLevel,
    pin_verified: bool,
    secret_source: SourceOfSecret,
    one_time_uv: OneTimeUV,
) -> bool {
    matches!(auth_level, AuthLevel::UserVerification)
        || matches!(auth_level, AuthLevel::SoftwareUserVerification)
        || pin_verified
        // If the client provided the security domain secret itself, then it could have
        // done the signing itself too. Thus this is sufficient to claim UV.
        || matches!(secret_source, SourceOfSecret::Direct)
        // A client can also nominate to get one free UV when registering their
        // UV key, which is also sufficient for an assertion.
        || matches!(one_time_uv, OneTimeUV::Consumed)
}

/// Contains the secrets from a specific passkey Sync entity.
struct EntitySecrets {
    primary_key: EcdsaKeyPair,
    hmac_secret: [u8; 32],
    // The encrypted part of the WebauthnCredentialSpecifics protobuf.
    // This is needed to update large blob and CMTG keys.
    encrypted: Option<chromesync::pb::webauthn_credential_specifics::Encrypted>,
    // This field is not yet implemented but is contained in the protobuf
    // definition.
    // cred_blob: Option<Vec<u8>>,
}

/// Given a list of wrapped secrets and the wrapping key for this device,
/// returns the entity secrets from a protobuf and the security domain secret
/// used.
fn entity_secrets_from_proto(
    security_domain_secret: &[u8; 32],
    proto: &WebauthnCredentialSpecifics,
) -> Result<EntitySecrets, RequestError> {
    let Some(encrypted_data) = &proto.encrypted_data else {
        return debug("sync entity missing encrypted data");
    };
    match encrypted_data {
        EncryptedData::PrivateKey(ciphertext) => {
            let plaintext = decrypt(ciphertext, security_domain_secret, PRIVATE_KEY_FIELD_AAD)?;
            let primary_key = EcdsaKeyPair::from_pkcs8(&plaintext)
                .map_err(|_| RequestError::Debug("PKCS#8 parse failed"))?;
            let hmac_secret = derive_hmac_secret_from_private_key(&plaintext);
            Ok(EntitySecrets {
                primary_key,
                hmac_secret,
                encrypted: None,
            })
        }
        EncryptedData::Encrypted(ciphertext) => {
            let plaintext = decrypt(ciphertext, security_domain_secret, ENCRYPTED_FIELD_AAD)?;
            let encrypted = chromesync::pb::webauthn_credential_specifics::Encrypted::decode(
                plaintext.as_slice(),
            )
            .map_err(|_| RequestError::Debug("failed to decode encrypted data"))?;
            let Some(ref private_key_bytes) = encrypted.private_key else {
                return debug("missing private key");
            };
            let primary_key = EcdsaKeyPair::from_pkcs8(private_key_bytes.as_slice())
                .map_err(|_| RequestError::Debug("PKCS#8 parse failed"))?;
            let hmac_secret = encrypted
                .hmac_secret
                .as_ref()
                .and_then(|vec| <[u8; 32]>::try_from(vec.as_slice()).ok())
                .unwrap_or_else(|| {
                    derive_hmac_secret_from_private_key(private_key_bytes.as_slice())
                });
            Ok(EntitySecrets {
                primary_key,
                hmac_secret,
                encrypted: Some(encrypted),
            })
        }
        EncryptedData::SecurityDomainEncrypted(_) => {
            return debug("security domain encryption is not yet supported");
        }
    }
}

/// Calculate an HMAC secret from a private key.
///
/// We want to support the PRF extension for credentials that were generated
/// without PRF support being requested at creation time. To do so we derive an
/// HMAC secret from the encoded private key.
fn derive_hmac_secret_from_private_key(pkcs8_bytes: &[u8]) -> [u8; 32] {
    let mut ret = [0u8; 32];
    // unwrap: only fails if the output length is too long, but we know that
    // `ret` is 32 bytes.
    crypto::hkdf_sha256(pkcs8_bytes, &[], b"derived PRF HMAC secret", &mut ret).unwrap();
    ret
}

/// Encrypt an entity secret using a security domain secret.
fn encrypt(
    security_domain_secret: &[u8; 32],
    mut plaintext: Vec<u8>,
    aad: &[u8],
) -> Result<Vec<u8>, RequestError> {
    let mut encryption_key = [0u8; 32];
    security_domain_secret_to_encryption_key(security_domain_secret, &mut encryption_key);

    let mut nonce_bytes = [0u8; 12];
    crypto::rand_bytes(&mut nonce_bytes);
    crypto::aes_256_gcm_seal_in_place(&encryption_key, &nonce_bytes, aad, &mut plaintext);

    Ok([nonce_bytes.as_slice(), &plaintext].concat())
}

/// Decrypt an entity secret using a security domain secret.
///
/// Different entity secrets will have different "additional authenticated
/// data" values to ensure that ciphertexts are interpreted in their correct
/// context.
fn decrypt(
    ciphertext: &[u8],
    security_domain_secret: &[u8; 32],
    aad: &[u8],
) -> Result<Vec<u8>, RequestError> {
    let mut encryption_key = [0u8; 32];
    security_domain_secret_to_encryption_key(security_domain_secret, &mut encryption_key);
    open_aes_256_gcm(&encryption_key, ciphertext, aad)
        .ok_or(RequestError::Debug("decryption failed"))
}

/// Derive the key used for encrypting entity secrets from the security domain
/// secret.
fn security_domain_secret_to_encryption_key(
    security_domain_secret: &[u8; 32],
    out_passkey_key: &mut [u8; 32],
) {
    // unwrap: only fails if the output length is too long, but we know that
    // `out_passkey_key` is 32 bytes.
    crypto::hkdf_sha256(
        security_domain_secret,
        &[],
        b"KeychainApplicationKey:gmscore_module:com.google.android.gms.fido",
        out_passkey_key,
    )
    .unwrap();
}

/// Compares two secrets for equality.
fn constant_time_compare(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }

    // There is a crate called `constant_time_eq` that uses lots of magic to
    // try and stop Rust from optimising away the constant-time compare. I
    // can't judge whether that magic is sufficient nor, if it is today,
    // whether it'll continue to be in the future. Since this operation isn't
    // performance-sensitive in the context that it's used here, this code
    // does a randomised hash of the secret values and compares the digests.
    // That's very slow, but it's safe.
    let mut rand_bytes = [0; 32];
    crypto::rand_bytes(&mut rand_bytes);

    crypto::sha256_two_part(&rand_bytes, a) == crypto::sha256_two_part(&rand_bytes, b)
}

/// Validate a claimed PIN, returning an error if it's incorrect.
fn validate_pin(
    state: &mut DirtyFlag<ParsedState>,
    device_id: &[u8],
    security_domain_secret: &[u8],
    claim: &[u8],
    wrapped_pin_data: &[u8],
) -> Result<(), RequestError> {
    let PINState { attempts } = state.get_pin_state(device_id)?;
    if attempts >= MAX_PIN_ATTEMPTS {
        return Err(RequestError::PINLocked);
    }

    let pin_data = pin::Data::from_wrapped(wrapped_pin_data, security_domain_secret)?;
    let claimed_pin_hash = open_aes_256_gcm(&pin_data.claim_key, claim, PIN_CLAIM_AAD)
        .ok_or(RequestError::Debug("failed to decrypt PIN claim"))?;
    if !constant_time_compare(&claimed_pin_hash, &pin_data.pin_hash) {
        state.get_mut().set_pin_state(
            device_id,
            PINState {
                attempts: attempts + 1,
            },
        )?;
        return Err(RequestError::IncorrectPIN);
    }

    // These is an availability / security tradeoff here. In the case of a correct
    // PIN guess, we don't serialise the updated state. Thus, if a user's machine
    // has malware that can grab the needed secrets it can try to rush more than
    // `MAX_PIN_ATTEMPTS` guesses at the enclave service. If the storage system is
    // having trouble it's possible that more than `MAX_PIN_ATTEMPTS` will be
    // considered. However, if we serialize these state updates then every time the
    // storage system has a glitch, nobody will be able to validate assertions with
    // a PIN. Since the attack requires malware on the client machine, where the
    // user could probably be phished for their PIN much more effectively than
    // trying to exploit a concurrency issue, we err on the side of availability.
    if attempts > 0 {
        state
            .get_mut_for_minor_change()
            .set_pin_state(device_id, PINState { attempts: 0 })?;
    }

    Ok(())
}

/// This is intended to be removed in favour of recovery_key_store.rs'
/// do_wrap_pin_and_secret.
pub(crate) fn do_wrap_pin(
    metrics: &mut MetricsUpdate,
    auth: &Authentication,
    state: &mut DirtyFlag<ParsedState>,
    request: BTreeMap<MapKey, Value>,
) -> Result<cbor::Value, RequestError> {
    // Reauth is required to perform this command.
    let device_id = match auth {
        Authentication::Device(device_id, _, _, Reauth::Done) => device_id,
        _ => return debug("PIN change needs reauth via RAPT token"),
    };
    let Some(Value::Bytestring(pin_hash)) = request.get(PIN_HASH_KEY) else {
        return debug("pin_hash required");
    };
    let Some(Value::Bytestring(claim_key)) = request.get(PIN_CLAIM_KEY_KEY) else {
        return debug("pin_claim_key required");
    };
    let Some(Value::Bytestring(wrapped_secret)) = request.get(WRAPPED_SECRET_KEY) else {
        return debug("wrapped secret required");
    };
    let Some(Value::Bytestring(counter_id)) = request.get(COUNTER_ID_KEY) else {
        return debug("counter ID required");
    };
    let Some(Value::Bytestring(vault_handle_without_type)) =
        request.get(VAULT_HANDLE_WITHOUT_TYPE_KEY)
    else {
        return debug("vault handle required");
    };
    let cert_xml_serial_number = request.get(CERT_XML_SERIAL_NUMBER_KEY);
    let cohort_public_key = request.get(COHORT_PUBLIC_KEY_KEY);
    // If either the serial number or the cohort public is present, the other is
    // required.
    if cert_xml_serial_number.is_none() && cohort_public_key.is_some() {
        return debug("cert xml serial number required");
    }
    if cert_xml_serial_number.is_some() && cohort_public_key.is_none() {
        return debug("cohort public key required");
    }
    let cert_xml_serial_number = match cert_xml_serial_number {
        None => None,
        Some(Value::Int(cert_xml_serial_number)) => Some(cert_xml_serial_number),
        _ => return debug("cert xml serial number has wrong format"),
    };
    let cohort_public_key = match cohort_public_key {
        None => None,
        Some(Value::Bytestring(cohort_public_key)) => Some(cohort_public_key),
        _ => return debug("cohort public key has wrong format"),
    };
    let vault_cohort_details = match (cert_xml_serial_number, cohort_public_key) {
        (Some(cert_xml_serial_number), Some(cohort_public_key)) => Some(VaultCohortDetails {
            cert_xml_serial_number: *cert_xml_serial_number,
            cohort_public_key: cohort_public_key.to_vec(),
        }),
        _ => None,
    };
    let security_domain_secret = state.unwrap(
        device_id,
        wrapped_secret,
        KEY_PURPOSE_SECURITY_DOMAIN_SECRET,
    )?;

    let pin_data = pin::Data {
        pin_hash: pin_hash
            .as_ref()
            .try_into()
            .map_err(|_| RequestError::Debug("incorrect length PIN hash"))?,
        claim_key: claim_key
            .as_ref()
            .try_into()
            .map_err(|_| RequestError::Debug("incorrect length claim key"))?,
        counter_id: counter_id
            .as_ref()
            .try_into()
            .map_err(|_| RequestError::Debug("incorrect length counter id"))?,
        vault_handle_without_type: vault_handle_without_type
            .as_ref()
            .try_into()
            .map_err(|_| RequestError::Debug("incorrect length vault handle"))?,
        vault_cohort_details,
    };
    metrics.passkeys_wrap_pin += 1;
    Ok(Value::from(pin_data.encrypt(&security_domain_secret)))
}

/// PRFValues mirrors `AuthenticationExtensionsPRFValues` from the WebAuthn
/// spec, although it contains either post-hashed values or HMAC outputs.
struct PRFValues {
    first: [u8; 32],
    second: Option<[u8; 32]>,
}

impl PRFValues {
    /// Treat a `PRFValues` as evaluation points and evaluate them for a given
    /// HMAC key.
    fn hmac(self, hmac_key: &[u8; 32]) -> Self {
        PRFValues {
            first: crypto::hmac_sha256(hmac_key, &self.first),
            second: self
                .second
                .map(|second| crypto::hmac_sha256(hmac_key, &second)),
        }
    }

    /// Convert to a CBOR structure.
    fn into_cbor(self) -> Value {
        let mut ret = BTreeMap::from([(key(FIRST), Value::from(&self.first))]);
        if let Some(second) = self.second {
            ret.insert(key(SECOND), Value::from(&second));
        }
        Value::Map(ret)
    }
}

impl TryFrom<&Value> for PRFValues {
    type Error = RequestError;

    /// Attempt to parse a PRFValues from a CBOR input that reflects a
    /// `AuthenticationExtensionsPRFValues` WebAuthn structure.
    fn try_from(v: &Value) -> Result<Self, Self::Error> {
        let Value::Map(prf) = v else {
            return debug("PRF value is not a map");
        };
        fn get_value(value: &Value) -> Result<[u8; 32], RequestError> {
            let Value::String(value) = value else {
                return debug("invalid PRF value");
            };
            let value = base64::engine::general_purpose::URL_SAFE_NO_PAD
                .decode(value)
                .map_err(|_| RequestError::Debug("invalid PRF base64url"))?;
            Ok(hash_prf_value(&value))
        }

        let first = get_value(
            prf.get(FIRST_KEY)
                .ok_or(RequestError::Debug("missing PRF first value"))?,
        )?;
        let second = prf.get(SECOND_KEY).map(get_value).transpose()?;

        Ok(PRFValues { first, second })
    }
}

/// Map WebAuthn-scoped PRF inputs to raw values.
///
/// The PRF inputs that a website is allowed to evaluate are limited to the
/// images of a hash function so that different parties can be given different
/// evaluation powers. See https://w3c.github.io/webauthn/#prf-extension
fn hash_prf_value(input: &[u8]) -> [u8; 32] {
    const PREFIX: &[u8] = b"WebAuthn PRF\x00";
    crypto::sha256_two_part(PREFIX, input)
}

/// Optionally handle the PRF extension from a request given an HMAC key. If the
/// request is an assertion then `credential_id` specifies the credential being
/// evaluated.
fn handle_prf(
    webauthn_request: &BTreeMap<MapKey, Value>,
    hmac_secret: &[u8; 32],
    credential_id: Option<&[u8]>,
) -> Result<Option<Value>, RequestError> {
    let Some(Value::Map(extensions)) = webauthn_request.get(EXTENSIONS_KEY) else {
        return Ok(None);
    };
    let Some(Value::Map(prf)) = extensions.get(PRF_KEY) else {
        return Ok(None);
    };
    if credential_id.is_none() && prf.is_empty() {
        return Ok(Some(Value::Boolean(true)));
    }
    Ok(prf_values_by_id(prf, credential_id)?
        .or(prf_default_values(prf)?)
        .map(|values| values.hmac(hmac_secret))
        .map(PRFValues::into_cbor))
}

/// Get the PRF values for a given credential ID, if any.
fn prf_values_by_id(
    prf: &BTreeMap<MapKey, Value>,
    credential_id: Option<&[u8]>,
) -> Result<Option<PRFValues>, RequestError> {
    let Some(credential_id) = credential_id else {
        return Ok(None);
    };
    let Some(Value::Map(by_credential)) = prf.get(EVAL_BY_CREDENTIAL_KEY) else {
        return Ok(None);
    };
    let base64url_credential_id =
        base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(credential_id);
    let Some(values) = by_credential.get(&MapKey::String(base64url_credential_id)) else {
        return Ok(None);
    };
    Ok(Some(values.try_into()?))
}

/// Get the default PRF values from the extension, if any.
fn prf_default_values(prf: &BTreeMap<MapKey, Value>) -> Result<Option<PRFValues>, RequestError> {
    let Some(eval) = prf.get(EVAL_KEY) else {
        return Ok(None);
    };
    Ok(Some(eval.try_into()?))
}

/// Handle the large blob extension request.
/// The large blob extension allows a Relying Party to associate opaque binary data
/// with a credential. See https://w3c.github.io/webauthn/#sctn-large-blob-extension
///
/// Returns:
/// - `Ok(None)` if the request doesn't contain a large blob extension.
/// - `Ok(Some(Value))` if the request contains a large blob extension.
///   - The returned `Value` is a map containing the large blob response fields.
/// - `Err(RequestError)` if the request is invalid.
fn handle_large_blob(
    webauthn_req: &BTreeMap<MapKey, Value>,
    entity_secrets: &mut EntitySecrets,
    security_domain_secret: &[u8; 32],
) -> Result<Option<Value>, RequestError> {
    let Some(Value::Map(exts)) = webauthn_req.get(EXTENSIONS_KEY) else {
        return Ok(None);
    };
    let Some(Value::Map(large_blob_req)) = exts.get(LARGE_BLOB_KEY) else {
        return Ok(None);
    };

    // Both read and write is disallowed.
    if large_blob_req.contains_key(LARGE_BLOB_READ_KEY)
        && large_blob_req.contains_key(LARGE_BLOB_WRITE_KEY)
    {
        return debug("invalid largeBlob request: read + write");
    }

    // Read path.
    if let Some(read_resp) = handle_read_large_blob(large_blob_req, entity_secrets) {
        return Ok(Some(read_resp));
    }

    // Write path.
    if let Some(write_resp) =
        handle_write_large_blob(large_blob_req, entity_secrets, security_domain_secret)?
    {
        return Ok(Some(write_resp));
    }

    // Any other shape is invalid.
    debug("invalid large blob request")
}

/// Helper function that handles large blob read.
/// It returns a `Value` containing the large blob data and its size if a read
/// was requested. Otherwise, it returns `None`.
fn handle_read_large_blob(
    large_blob_req: &BTreeMap<MapKey, Value>,
    entity_secrets: &EntitySecrets,
) -> Option<Value> {
    if !matches!(
        large_blob_req.get(LARGE_BLOB_READ_KEY),
        Some(Value::Boolean(true))
    ) {
        return None;
    }

    let (data, size_val) = match entity_secrets.encrypted.as_ref() {
        Some(enc) if enc.large_blob.is_some() && enc.large_blob_uncompressed_size.is_some() => {
            let blob = enc.large_blob.as_ref().unwrap();
            let size = enc.large_blob_uncompressed_size.unwrap();
            (Value::from(blob.as_slice()), Value::Int(size as i64))
        }
        _ => (Value::from(&[] as &[u8]), Value::Int(0_i64)),
    };

    Some(Value::Map(BTreeMap::from([
        (key(LARGE_BLOB_DATA), data),
        (key(LARGE_BLOB_SIZE), size_val),
    ])))
}

/// Helper function to write large blob data.
///
/// This function takes a large blob request, the entity secrets, and the
/// security domain secret. It updates the `entity_secrets` with the new
/// large blob data and returns a tuple containing:
/// - A `Value` representing the response to the large blob write request.
///
/// It returns `None` if the request does not contain a large blob write.
/// It returns an error if the new blob is larger than 8KiB.
fn handle_write_large_blob(
    large_blob_req: &BTreeMap<MapKey, Value>,
    entity_secrets: &mut EntitySecrets,
    security_domain_secret: &[u8; 32],
) -> Result<Option<Value>, RequestError> {
    let new_blob: Vec<u8> = match large_blob_req.get(LARGE_BLOB_WRITE_KEY) {
        Some(Value::String(s)) => base64::engine::general_purpose::URL_SAFE_NO_PAD
            .decode(s)
            .map_err(|_| RequestError::Debug("invalid base64 in largeBlob.write"))?,
        _ => return Ok(None),
    };

    const MAX_LARGE_BLOB_LEN: usize = 8 * 1024;
    if new_blob.len() > MAX_LARGE_BLOB_LEN {
        return Err(RequestError::Debug("large blob write > 8KiB"));
    }

    // The caller must tell what the uncompressed length of its data is.
    let Some(Value::Int(uncompressed_len)) = large_blob_req.get(LARGE_BLOB_SIZE_KEY) else {
        return debug("largeBlobSize required");
    };
    if *uncompressed_len < 0 {
        return debug("largeBlobSize must be non-negative");
    }

    let Some(enc) = entity_secrets.encrypted.as_mut() else {
        // Old style passkeys without an `encrypted` field do not support large
        // blobs.
        return Ok(Some(Value::Map(BTreeMap::from([(
            key(LARGE_BLOB_WRITTEN),
            Value::Boolean(false),
        )]))));
    };
    enc.large_blob = Some(new_blob.to_vec());
    enc.large_blob_uncompressed_size = Some(*uncompressed_len as u64);

    let ciphertext = encrypt(
        security_domain_secret,
        enc.encode_to_vec(),
        ENCRYPTED_FIELD_AAD,
    )?;

    let resp = Value::Map(BTreeMap::from([
        (key(LARGE_BLOB_WRITTEN), Value::Boolean(true)),
        (key(ENCRYPTED), Value::from(ciphertext)),
    ]));

    Ok(Some(resp))
}

/// Constructs the serialized attestedCredentialData byte array.
fn build_attested_credential_data(credential_id: &[u8; 16], cose_public_key: &[u8]) -> Vec<u8> {
    let mut ret = Vec::new();
    ret.extend_from_slice(&GPM_AAGUID);
    let len = credential_id.len() as u16;
    ret.extend_from_slice(&len.to_be_bytes());
    ret.extend_from_slice(credential_id);
    ret.extend_from_slice(cose_public_key);
    ret
}

/// Constructs the authenticatorData byte array for registration.
/// `extensions`, if present, must be a CBOR-encoded extensions map and the
/// caller must set `FLAG_EXTENSION_DATA_INCLUDED` in `flags`.
fn build_registration_auth_data(
    rp_id: &str,
    flags: u8,
    attested_cred_data: &[u8],
    extensions: Option<&[u8]>,
) -> Vec<u8> {
    let rp_id_hash = crypto::sha256(rp_id.as_bytes());
    let mut ret = Vec::new();
    ret.extend_from_slice(&rp_id_hash);
    ret.push(flags);
    ret.extend_from_slice(ZERO_SIGNATURE_COUNTER);
    ret.extend_from_slice(attested_cred_data);
    if let Some(extensions) = extensions {
        ret.extend_from_slice(extensions);
    }
    ret
}

/// A CMTG key resolved for a request.
struct ResolvedCmtgKey {
    key_pair: EcdsaKeyPair,
    cose_public_key: Vec<u8>,
    /// Whether a new key was added to the `Encrypted` model.
    created: bool,
}

/// Resolves the CMTG key for do_create and do_assert, creating a new one and
/// adding it to `encrypted_data` if no existing key can be decrypted.
///
/// Returns None if CMTG keys were not requested, or if the limit of keys was
/// reached.
/// Returns a RequestError if an unexpected error occurs.
fn resolve_cmtg_key(
    metrics: &mut MetricsUpdate,
    request: &BTreeMap<MapKey, Value>,
    ext_ctx: &ExternalContext,
    encrypted_data: &mut chromesync::pb::webauthn_credential_specifics::Encrypted,
) -> Result<Option<ResolvedCmtgKey>, RequestError> {
    // Parse device keys.
    let cmtg_device_key = match request.get(CMTG_DEVICE_KEY_KEY) {
        Some(Value::Bytestring(bs)) => Some(bs.deref()),
        _ => None,
    };
    let cmtg_device_keys = match request.get(CMTG_DEVICE_KEYS_KEY) {
        Some(Value::Array(arr)) => {
            let mut keys = Vec::new();
            for val in arr {
                if let Value::Bytestring(bs) = val {
                    keys.push(bs.deref());
                } else {
                    return Err(RequestError::Debug(
                        "invalid cmtg_device_keys array element",
                    ));
                }
            }
            Some(keys)
        }
        _ => None,
    };
    let mut device_keys = Vec::new();
    if let Some(key) = cmtg_device_key {
        device_keys.push(key);
    }
    if let Some(keys) = cmtg_device_keys {
        device_keys.extend(keys);
    }
    let device_keys: Vec<[u8; 32]> = device_keys
        .into_iter()
        .map(|key| {
            <[u8; 32]>::try_from(key).map_err(|_| {
                RequestError::Debug("invalid cmtg device key length, expected 32 bytes")
            })
        })
        .collect::<Result<Vec<_>, _>>()?;

    // If not device keys were passed, that means CMTG was not requested.
    if device_keys.is_empty() {
        return Ok(None);
    }

    // Find the first CMTG key that matches.
    let mut resolved_cmtg_key: Option<Vec<u8>> = None;
    'outer: for stored_key in &encrypted_data.cmtg_keys {
        if let Some(ref encrypted_pk) = stored_key.private_key {
            for device_key in &device_keys {
                if let Some(plaintext) = open_aes_256_gcm(device_key, encrypted_pk, CMTG_KEY_AAD) {
                    resolved_cmtg_key = Some(plaintext);
                    break 'outer;
                }
            }
        }
    }

    let mut created = false;
    if resolved_cmtg_key.is_none() {
        if encrypted_data.cmtg_keys.len() >= MAX_CMTG_KEYS {
            metrics.cmtg_limit_reached += 1;
            return Ok(None);
        }

        // If we couldn't find a CMTG key, create one instead.
        let pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P256);
        let pkcs8_vec = pkcs8.as_ref().to_vec();
        let ciphertext =
            encrypt_aes_256_gcm(device_keys.first().unwrap(), &pkcs8_vec, CMTG_KEY_AAD)?;
        let new_cmtg_key_proto =
            chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey {
                private_key: Some(ciphertext),
                creation_time_unix_epoch_millis: Some(ext_ctx.current_time_epoch_millis),
            };
        encrypted_data.cmtg_keys.push(new_cmtg_key_proto);
        created = true;
        resolved_cmtg_key = Some(pkcs8_vec);
    }

    let key_pair = EcdsaKeyPair::from_pkcs8(&resolved_cmtg_key.unwrap())
        .map_err(|_| RequestError::Debug("failed to load resolved CMTG key"))?;
    let cose_public_key =
        crypto::cose_encode_ecdsa_public_key(key_pair.curve(), key_pair.public_key().as_ref())
            .map_err(|_| RequestError::Debug("failed to COSE encode CMTG public key"))?;

    Ok(Some(ResolvedCmtgKey {
        key_pair,
        cose_public_key,
        created,
    }))
}

/// Returns the CBOR-encoded authenticator extensions map containing the CMTG
/// public key, i.e. `{"cmtgKeys": [bstr .cbor COSE_Key]}`.
fn build_cmtg_extensions(cmtg: &ResolvedCmtgKey) -> Vec<u8> {
    Value::Map(BTreeMap::from([(
        key(CMTG_KEYS),
        Value::Array(Vec::from([Value::from(cmtg.cose_public_key.clone())])),
    )]))
    .to_bytes()
}

/// Signs `auth_data` and `client_data_json_hash` with the CMTG key. Returns a
/// CBOR map with the CMTG public key and the signature.
fn sign_cmtg(
    cmtg: &ResolvedCmtgKey,
    auth_data: &[u8],
    client_data_json_hash: &[u8; 32],
) -> Result<Value, RequestError> {
    let signed_data = [auth_data, client_data_json_hash.as_slice()].concat();
    let signature = cmtg
        .key_pair
        .sign(&signed_data)
        .map_err(|_| RequestError::Debug("failed to sign with CMTG key"))?;
    Ok(Value::Map(BTreeMap::from([
        (key(CMTG_KEY), Value::from(cmtg.cose_public_key.clone())),
        (key(SIGNATURE), Value::from(signature.as_ref())),
    ])))
}

fn encrypt_aes_256_gcm(
    key: &[u8; 32],
    plaintext: &[u8],
    aad: &[u8],
) -> Result<Vec<u8>, RequestError> {
    let mut nonce_bytes = [0u8; 12];
    crypto::rand_bytes(&mut nonce_bytes);
    let mut buffer = plaintext.to_vec();
    crypto::aes_256_gcm_seal_in_place(key, &nonce_bytes, aad, &mut buffer);
    Ok([nonce_bytes.as_slice(), &buffer].concat())
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use crate::recovery_key_store;
    use crate::tests::{
        PROTOBUF2_BYTES, PROTOBUF_BYTES, SAMPLE_SECURITY_DOMAIN_SECRET,
        WEBAUTHN_SECRETS_ENCRYPTION_KEY,
    };
    use cbor::cbor;

    lazy_static! {
        static ref PROTOBUF: WebauthnCredentialSpecifics =
            WebauthnCredentialSpecifics::decode(PROTOBUF_BYTES).unwrap();
        static ref PROTOBUF2: WebauthnCredentialSpecifics =
            WebauthnCredentialSpecifics::decode(PROTOBUF2_BYTES).unwrap();
    }

    #[test]
    fn test_decrypt() {
        let Some(EncryptedData::PrivateKey(ciphertext)) = &PROTOBUF.encrypted_data else {
            panic!("bad protobuf");
        };
        let pkcs8 = decrypt(
            &ciphertext,
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &[],
        )
        .unwrap();

        assert!(EcdsaKeyPair::from_pkcs8(&pkcs8).is_ok());

        assert!(decrypt(
            &[0u8; 8],
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &[]
        )
        .is_err());
    }

    #[test]
    fn test_entity_secrets_from_proto() {
        let protobuf1: &WebauthnCredentialSpecifics = &PROTOBUF;
        let protobuf2: &WebauthnCredentialSpecifics = &PROTOBUF2;

        for proto in [protobuf1, protobuf2] {
            let result =
                entity_secrets_from_proto(SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(), proto);
            assert!(result.is_ok(), "{:?}", proto);
        }
    }

    #[test]
    fn test_derived_hmac_secret() {
        // This HMAC secret is derived.
        let secrets =
            entity_secrets_from_proto(SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(), &PROTOBUF)
                .unwrap();
        assert_eq!(&secrets.hmac_secret, b"\x78\xbd\x3f\x1a\xbb\x66\x52\xe3\x2d\xc1\x50\x7d\x75\x83\x73\xdc\xeb\xa5\x8a\x17\x02\x9c\xe5\x12\x73\xee\x3f\x85\xd6\xc9\x2e\x21");

        // This protobuf has an explicit HMAC secret and so one must not be derived from
        // the private key.
        let secrets = entity_secrets_from_proto(
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &PROTOBUF2,
        )
        .unwrap();
        assert_eq!(&secrets.hmac_secret, b"\x08\xa2\xe8\x8e\xd3\x78\xbf\xcd\x82\x5f\x0b\x06\xde\xd5\x6d\x2d\x03\xa2\x47\xff\x34\xd0\x81\x40\x52\xec\x6d\xe5\x1a\x98\x22\x91");
    }

    #[test]
    fn test_encrypt() {
        let plaintext = b"hello";
        let ciphertext = encrypt(
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            plaintext.to_vec(),
            &[],
        )
        .unwrap();

        let plaintext2 = decrypt(
            &ciphertext,
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &[],
        )
        .unwrap();
        assert_eq!(plaintext, plaintext2.as_slice());
    }

    #[test]
    fn test_security_domain_secret_to_encryption_key() {
        let mut calculated = [0u8; 32];
        security_domain_secret_to_encryption_key(
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &mut calculated,
        );
        assert_eq!(WEBAUTHN_SECRETS_ENCRYPTION_KEY, &calculated);
    }

    #[test]
    fn test_constant_time_compare() {
        struct Test {
            a: &'static [u8],
            b: &'static [u8],
            expected: bool,
        }
        let tests: &[Test] = &[
            Test {
                a: b"",
                b: b"",
                expected: true,
            },
            Test {
                a: b"a",
                b: b"",
                expected: false,
            },
            Test {
                a: b"",
                b: b"b",
                expected: false,
            },
            Test {
                a: b"a",
                b: b"b",
                expected: false,
            },
            Test {
                a: b"a",
                b: b"a",
                expected: true,
            },
            Test {
                a: b"abcde",
                b: b"abcde",
                expected: true,
            },
            Test {
                a: b"abcdf",
                b: b"abcde",
                expected: false,
            },
        ];

        for (i, test) in tests.iter().enumerate() {
            if constant_time_compare(test.a, test.b) != test.expected {
                panic!("failed at #{}", i)
            }
        }
    }

    #[test]
    fn test_pin_data() {
        let pin_data = pin::Data {
            pin_hash: [1u8; 32],
            claim_key: [2u8; 32],
            counter_id: [3u8; recovery_key_store::COUNTER_ID_LEN],
            vault_handle_without_type: [4u8; recovery_key_store::VAULT_HANDLE_LEN - 1],
            vault_cohort_details: None,
        };
        let pin_data2: pin::Data = pin_data.to_bytes().try_into().unwrap();
        assert_eq!(pin_data, pin_data2);

        let security_domain_secret = [3u8; 32];
        let encrypted = pin_data.encrypt(&security_domain_secret);
        let decrypted = pin::Data::from_wrapped(&encrypted, &security_domain_secret).unwrap();
        assert_eq!(pin_data, decrypted);
    }

    #[test]
    fn test_pin_data_with_cohort_details() {
        let pin_data = pin::Data {
            pin_hash: [1u8; 32],
            claim_key: [2u8; 32],
            counter_id: [3u8; recovery_key_store::COUNTER_ID_LEN],
            vault_handle_without_type: [4u8; recovery_key_store::VAULT_HANDLE_LEN - 1],
            vault_cohort_details: Some(VaultCohortDetails {
                cert_xml_serial_number: 42,
                cohort_public_key: vec![1, 2, 3, 4],
            }),
        };
        let pin_data2: pin::Data = pin_data.to_bytes().try_into().unwrap();
        assert_eq!(pin_data, pin_data2);

        let security_domain_secret = [3u8; 32];
        let encrypted = pin_data.encrypt(&security_domain_secret);
        let decrypted = pin::Data::from_wrapped(&encrypted, &security_domain_secret).unwrap();
        assert_eq!(pin_data, decrypted);
    }

    // Helper to generate large blob requests for testing.
    fn make_req(large_blob_val: Value) -> BTreeMap<MapKey, Value> {
        let Value::Map(map) = cbor!({
            "extensions": {
            "largeBlob": large_blob_val
        }}) else {
            panic!("expected map");
        };
        map
    }

    // Helper to return a fresh EntitySecrets with empty large blob fields.
    // Used to test large blob handling without pre-existing blob data.
    fn empty_secrets() -> EntitySecrets {
        entity_secrets_from_proto(
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &PROTOBUF2,
        )
        .unwrap()
    }

    // Test writing a new large blob, decrypting and reading it back.
    #[test]
    fn test_large_blob_write_then_read() {
        let new_blob_content = b"new blob data".to_vec();
        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(&new_blob_content);
        let uncompressed_size = new_blob_content.len() + 10;
        let webauthn_req_write = make_req(cbor!({
           "write": (b64_blob.as_str()),
           "largeBlobSize": (uncompressed_size as i64),
        }));

        let mut secrets_for_write = entity_secrets_from_proto(
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &PROTOBUF2,
        )
        .unwrap();

        let enc = secrets_for_write
            .encrypted
            .as_mut()
            .expect("encrypted should be present");
        enc.large_blob = None;
        enc.large_blob_uncompressed_size = None;

        let result = handle_large_blob(
            &webauthn_req_write,
            &mut secrets_for_write,
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
        )
        .unwrap();

        let response_val = result.expect("expected a response");
        let Value::Map(response_map) = response_val else {
            panic!("expected a map response");
        };
        assert_eq!(
            response_map.get(LARGE_BLOB_WRITTEN_KEY),
            Some(&Value::Boolean(true))
        );

        let Value::Bytestring(new_ciphertext_bs) =
            response_map.get(ENCRYPTED_KEY).expect("ciphertext present")
        else {
            panic!("encrypted not bytestring");
        };

        let plaintext = decrypt(
            &new_ciphertext_bs,
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            ENCRYPTED_FIELD_AAD,
        )
        .unwrap();
        let encrypted_proto =
            chromesync::pb::webauthn_credential_specifics::Encrypted::decode(plaintext.as_slice())
                .unwrap();
        assert_eq!(encrypted_proto.large_blob.unwrap(), new_blob_content);
        assert_eq!(
            secrets_for_write
                .encrypted
                .as_ref()
                .and_then(|e| e.large_blob.as_ref()),
            Some(&new_blob_content)
        );
        assert_eq!(
            encrypted_proto.large_blob_uncompressed_size,
            Some(uncompressed_size as u64)
        );

        use chromesync::pb::webauthn_credential_specifics::EncryptedData;

        // Re-create a protobuf whose encrypted_data field is the new ciphertext.
        let mut proto_after_write = (*PROTOBUF2).clone();
        proto_after_write.encrypted_data =
            Some(EncryptedData::Encrypted(new_ciphertext_bs.to_vec().into()));

        let mut secrets_for_read = entity_secrets_from_proto(
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &proto_after_write,
        )
        .unwrap();

        let webauthn_req_read = make_req(cbor!({
            "read": true
        }));

        let read_resp = handle_large_blob(
            &webauthn_req_read,
            &mut secrets_for_read,
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
        )
        .unwrap()
        .expect("read response");

        let Value::Map(ref _read_map) = read_resp else {
            panic!("map");
        };
        assert_eq!(
            read_resp,
            cbor!({
                "largeBlobData": (new_blob_content.clone()),
                "largeBlobSize": (uncompressed_size as i64)
            })
        );
    }

    // Test write > 8 KiB.
    #[test]
    fn test_large_blob_write_too_large() {
        let huge_blob = vec![0u8; 8 * 1024 + 1];
        let huge_blob_b64 = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(&huge_blob);
        let req = make_req(cbor!({
            "write": (huge_blob_b64.as_str()),
            "largeBlobSize":  (huge_blob.len() as i64)
        }));
        assert!(matches!(
            handle_large_blob(&req,
                              &mut empty_secrets(),
                              &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap()),
            Err(RequestError::Debug(m)) if m.contains("8KiB")
        ));
    }

    // Test simultaneous read + write.
    #[test]
    fn test_large_blob_read_and_write() {
        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(b"abc");
        let req = make_req(cbor!({
            "read":  (true),
            "write": (b64_blob.as_str()),
            "largeBlobSize":  (3)
        }));
        assert!(matches!(
            handle_large_blob(&req,
                              &mut empty_secrets(),
                              &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap()),
            Err(RequestError::Debug(m)) if m.contains("read + write")
        ));
    }

    // Test missing `largeBlobSize` on write.
    #[test]
    fn test_large_blob_write_missing_size() {
        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(b"abc");
        let req = make_req(cbor!({
            "write": (b64_blob.as_str()),
        }));
        assert!(matches!(
            handle_large_blob(&req,
                              &mut empty_secrets(),
                              &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap()),
            Err(RequestError::Debug(m)) if m.contains("largeBlobSize required")
        ));
    }

    // Test negative `largeBlobSize`.
    #[test]
    fn test_large_blob_negative_size() {
        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(b"abc");
        let req = make_req(cbor!({
            "write": (b64_blob.as_str()),
            "largeBlobSize":  (-1),
        }));
        assert!(matches!(
            handle_large_blob(&req,
                              &mut empty_secrets(),
                              &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap()),
            Err(RequestError::Debug(m)) if m.contains("non-negative")
        ));
    }

    // Test missing `largeBlob` field entirely.
    #[test]
    fn test_large_blob_extension_absent() {
        let req_no_large_blob: BTreeMap<MapKey, Value> = {
            let Value::Map(map) = cbor!({
                "extensions": {
                    // no 'largeBlob' field.
                }
            }) else {
                unreachable!();
            };
            map
        };

        let no_blob_result = handle_large_blob(
            &req_no_large_blob,
            &mut empty_secrets(),
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
        )
        .unwrap();

        assert!(
            no_blob_result.is_none(),
            "unexpected large blob handling when field is absent"
        );
    }

    // Test invalid base64 string.
    #[test]
    fn test_large_blob_invalid_base64() {
        let bad_b64 = "***not-b64***";
        let req = make_req(cbor!({
            "write": (bad_b64),
            "largeBlobSize": 0_i64
        }));

        assert!(matches!(
            handle_large_blob(
                &req,
                &mut empty_secrets(),
                &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap()
            ),
            Err(RequestError::Debug(m)) if m.contains("invalid base64 in largeBlob.write")
        ));
    }

    // Test attempting to write a large blob on an old style `private_key` proto
    // field.
    // Regression test for https://crbug.com/441240975.
    #[test]
    fn test_write_large_blob_on_old_credential_type() {
        let new_blob_content = b"new blob data".to_vec();
        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(&new_blob_content);
        let uncompressed_size = new_blob_content.len() + 10;
        let webauthn_req_write = make_req(cbor!({
           "write": (b64_blob.as_str()),
           "largeBlobSize": (uncompressed_size as i64),
        }));

        let mut secrets_for_write = entity_secrets_from_proto(
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &PROTOBUF,
        )
        .unwrap();
        assert!(secrets_for_write.encrypted.is_none());

        let result = handle_large_blob(
            &webauthn_req_write,
            &mut secrets_for_write,
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
        )
        .unwrap();
        let response_val = result.expect("expected a response");
        let Value::Map(response_map) = response_val else {
            panic!("expected a map response");
        };
        assert_eq!(
            response_map.get(LARGE_BLOB_WRITTEN_KEY),
            Some(&Value::Boolean(false))
        );
    }

    // Test attempting to read a large blob on an old style `private_key` proto
    // field.
    // Regression test for https://crbug.com/441240975.
    #[test]
    fn test_read_large_blob_on_old_credential_type() {
        let webauthn_req_read = make_req(cbor!({
           "read": true
        }));
        let mut secrets_for_read = entity_secrets_from_proto(
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            &PROTOBUF,
        )
        .unwrap();
        assert!(secrets_for_read.encrypted.is_none());

        let result = handle_large_blob(
            &webauthn_req_read,
            &mut secrets_for_read,
            &SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
        )
        .unwrap();

        let response_val = result.expect("expected a response");
        assert_eq!(
            response_val,
            cbor!({
                "largeBlobData": (&[] as &[u8]),
                "largeBlobSize": 0,
            })
        );
    }

    // Tests trying to write a large blob with an old style credential.
    #[test]
    fn test_do_assert_large_blob_write_old_style() {
        let mut metrics = MetricsUpdate::default();
        let auth = Authentication::Device(
            vec![0; 16],
            AuthLevel::Software,
            OneTimeUV::None,
            Reauth::None,
        );
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let ext_ctx = ExternalContext {
            current_time_epoch_millis: 123456789,
            client_device_identifier: vec![],
            is_reauthenticated: false,
            device_auth_keys_ctx: crate::DeviceAuthorizationKeyContext::None,
        };

        let b64_blob = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(b"abc");
        let webauthn_request = cbor!({
            "rpId": "test.example",
            "extensions": {
                "largeBlob": {
                    "write": (b64_blob.as_str()),
                    "largeBlobSize": 3_i64
                }
            }
        });

        let mut request = BTreeMap::new();
        request.insert(
            key("protobuf"),
            Value::Bytestring(PROTOBUF_BYTES.to_vec().into()),
        );
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        request.insert(key("request"), webauthn_request);
        request.insert(
            key("client_data_json"),
            Value::String(String::from("client_data_json_placeholder")),
        );

        let result = do_assert(&ext_ctx, &mut metrics, &auth, &mut state, request).unwrap();
        let Value::Map(result_map) = result else {
            panic!("expected map");
        };
        let Some(Value::Map(large_blob_map)) = result_map.get(&key(LARGE_BLOB)) else {
            panic!("expected map for largeBlob");
        };
        assert_eq!(
            large_blob_map.get(&key(LARGE_BLOB_WRITTEN)),
            Some(&Value::Boolean(false))
        );
        assert!(!result_map.contains_key(&key(ENCRYPTED)));
    }

    #[test]
    fn test_do_create_success() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let mut cred_param = BTreeMap::new();
        cred_param.insert(MapKey::String(String::from("alg")), Value::Int(-7));
        let webauthn_request = cbor!({
            "rp": {
                "id": "test.example"
            },
            "pubKeyCredParams": [
                (Value::Map(cred_param))
            ]
        });

        let mut request = BTreeMap::new();
        request.insert(
            MapKey::String(String::from(WEBAUTHN_REQUEST)),
            webauthn_request,
        );
        request.insert(
            MapKey::String(String::from("secret")),
            Value::from(SAMPLE_SECURITY_DOMAIN_SECRET),
        );
        request.insert(
            MapKey::String(String::from(USER_PRESENT)),
            Value::from(true),
        );

        let ext_ctx = ExternalContext {
            current_time_epoch_millis: 123456789,
            client_device_identifier: vec![],
            is_reauthenticated: false,
            device_auth_keys_ctx: crate::DeviceAuthorizationKeyContext::None,
        };
        let result = do_create(&ext_ctx, &mut metrics, &auth, &mut state, request).unwrap();
        let Value::Map(map) = result else {
            panic!("expected map");
        };

        assert!(map.contains_key(&MapKey::String(String::from(ENCRYPTED))));
        assert!(map.contains_key(&MapKey::String(String::from(PUB_KEY))));
        assert!(map.contains_key(&MapKey::String(String::from(AUTHENTICATOR_DATA))));
    }

    #[test]
    fn test_do_create_fallback_without_rp_id() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let mut cred_param = BTreeMap::new();
        cred_param.insert(MapKey::String(String::from("alg")), Value::Int(-7));
        let webauthn_request = cbor!({
            "pubKeyCredParams": [
                (Value::Map(cred_param))
            ]
        });

        let mut request = BTreeMap::new();
        request.insert(
            MapKey::String(String::from(WEBAUTHN_REQUEST)),
            webauthn_request,
        );
        request.insert(
            MapKey::String(String::from("secret")),
            Value::from(SAMPLE_SECURITY_DOMAIN_SECRET),
        );

        let ext_ctx = ExternalContext {
            current_time_epoch_millis: 123456789,
            client_device_identifier: vec![],
            is_reauthenticated: false,
            device_auth_keys_ctx: crate::DeviceAuthorizationKeyContext::None,
        };
        let result = do_create(&ext_ctx, &mut metrics, &auth, &mut state, request).unwrap();
        let Value::Map(map) = result else {
            panic!("expected map");
        };

        assert!(map.contains_key(&MapKey::String(String::from(ENCRYPTED))));
        assert!(map.contains_key(&MapKey::String(String::from(PUB_KEY))));
        assert!(!map.contains_key(&MapKey::String(String::from(AUTHENTICATOR_DATA))));
    }

    #[test]
    fn test_do_create_cmtg_missing_hash() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let cred_param = cbor!({ "alg": (-7) });
        let mut request = BTreeMap::new();
        request.insert(
            key(WEBAUTHN_REQUEST),
            cbor!({
                "rp": { "id": "test.example" },
                "pubKeyCredParams": [ (cred_param) ]
            }),
        );
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        request.insert(key(USER_PRESENT), Value::from(true));
        request.insert(key(CMTG_DEVICE_KEY), Value::from(&[1u8; 32]));
        // Do NOT insert client_data_json_hash.

        let result = do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, request);
        assert!(matches!(
            result,
            Err(RequestError::Debug(msg)) if msg.contains("client_data_json_hash required for CMTG keys")
        ));
        assert_eq!(metrics.cmtg_key_created, 0);
    }

    #[test]
    fn test_do_create_client_data_json_hash_not_bytestring() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let cred_param = cbor!({ "alg": (-7) });
        let mut request = BTreeMap::new();
        request.insert(
            key(WEBAUTHN_REQUEST),
            cbor!({
                "rp": { "id": "test.example" },
                "pubKeyCredParams": [ (cred_param) ]
            }),
        );
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        request.insert(key(USER_PRESENT), Value::from(true));
        request.insert(key(CLIENT_DATA_JSON_HASH), Value::from("not a bytestring"));

        let result = do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, request);
        assert!(matches!(
            result,
            Err(RequestError::Debug(msg)) if msg.contains("clientDataJsonHash is not a bytestring")
        ));
    }

    fn test_ext_ctx() -> ExternalContext {
        ExternalContext {
            current_time_epoch_millis: 123456789,
            client_device_identifier: vec![],
            is_reauthenticated: false,
            device_auth_keys_ctx: crate::DeviceAuthorizationKeyContext::None,
        }
    }

    const TEST_CLIENT_DATA_JSON_HASH: [u8; 32] = [5u8; 32];

    // Runs do_create on test.example, requesting a CMTG key for
    // `cmtg_device_key` if present.
    fn create_with_cmtg(
        metrics: &mut MetricsUpdate,
        cmtg_device_key: Option<[u8; 32]>,
    ) -> BTreeMap<MapKey, Value> {
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let cred_param = cbor!({ "alg": (-7) });
        let mut request = BTreeMap::new();
        request.insert(
            key(WEBAUTHN_REQUEST),
            cbor!({
                "rp": { "id": "test.example" },
                "pubKeyCredParams": [ (cred_param) ]
            }),
        );
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        request.insert(key(USER_PRESENT), Value::from(true));
        request.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );
        if let Some(device_key) = cmtg_device_key {
            request.insert(key(CMTG_DEVICE_KEY), Value::from(&device_key));
        }

        let Value::Map(result) =
            do_create(&test_ext_ctx(), metrics, &auth, &mut state, request).unwrap()
        else {
            panic!("expected map");
        };
        result
    }

    // Runs do_assert on PROTOBUF2 with `stored_cmtg_keys` in its `Encrypted`
    // data, requesting a CMTG key for `cmtg_device_key`.
    fn assert_with_cmtg(
        metrics: &mut MetricsUpdate,
        stored_cmtg_keys: Vec<chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey>,
        cmtg_device_key: [u8; 32],
    ) -> BTreeMap<MapKey, Value> {
        let secret: &[u8; 32] = SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap();
        let mut encrypted = entity_secrets_from_proto(secret, &PROTOBUF2)
            .unwrap()
            .encrypted
            .unwrap();
        encrypted.cmtg_keys = stored_cmtg_keys;
        let mut proto = (*PROTOBUF2).clone();
        proto.encrypted_data = Some(EncryptedData::Encrypted(
            encrypt(secret, encrypted.encode_to_vec(), ENCRYPTED_FIELD_AAD)
                .unwrap()
                .into(),
        ));

        let auth = Authentication::Device(
            vec![0; 16],
            AuthLevel::Software,
            OneTimeUV::None,
            Reauth::None,
        );
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let mut request = BTreeMap::new();
        request.insert(key("protobuf"), Value::from(proto.encode_to_vec()));
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        request.insert(key(WEBAUTHN_REQUEST), cbor!({"rpId": "test.example"}));
        request.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );
        request.insert(
            key(CMTG_DEVICE_KEYS),
            Value::Array(vec![Value::from(&cmtg_device_key)]),
        );

        let Value::Map(result) =
            do_assert(&test_ext_ctx(), metrics, &auth, &mut state, request).unwrap()
        else {
            panic!("expected map");
        };
        result
    }

    // Returns the authenticator data from a do_assert result, after checking
    // that the assertion signature is present.
    fn assertion_auth_data(result: &BTreeMap<MapKey, Value>) -> Vec<u8> {
        let Some(Value::Map(response)) = result.get(&key("response")) else {
            panic!("expected response map");
        };
        assert!(matches!(
            response.get(&key("signature")),
            Some(Value::Bytestring(_))
        ));
        let Some(Value::Bytestring(auth_data)) = response.get(&key("authenticatorData")) else {
            panic!("expected authenticatorData");
        };
        auth_data.to_vec()
    }

    // Checks that the ED flag is set in `auth_data`, that `extensions` is
    // `{"cmtgKeys": [key]}` where `key` is the CMTG key in `result`, and that
    // the CMTG signature in `result` verifies over
    // `auth_data || TEST_CLIENT_DATA_JSON_HASH`. Returns that key.
    fn assert_cmtg_extension(
        result: &BTreeMap<MapKey, Value>,
        auth_data: &[u8],
        extensions: &[u8],
    ) -> Vec<u8> {
        let Some(Value::Map(cmtg_output)) = result.get(&key(CMTG_KEY)) else {
            panic!("expected CMTG output");
        };
        let Some(Value::Bytestring(cmtg_key)) = cmtg_output.get(&key(CMTG_KEY)) else {
            panic!("expected CMTG key");
        };
        let Some(Value::Bytestring(cmtg_sig)) = cmtg_output.get(&key(SIGNATURE)) else {
            panic!("expected CMTG signature");
        };
        assert_ne!(auth_data[32] & FLAG_EXTENSION_DATA_INCLUDED, 0);
        assert_eq!(
            cbor::parse(extensions.to_vec()).unwrap(),
            Value::Map(BTreeMap::from([(
                key(CMTG_KEYS),
                Value::Array(vec![Value::from(cmtg_key.to_vec())]),
            )]))
        );
        let Value::Map(cose_map) = cbor::parse(cmtg_key.to_vec()).unwrap() else {
            panic!("expected COSE map");
        };
        let (Some(Value::Bytestring(x)), Some(Value::Bytestring(y))) = (
            cose_map.get(&MapKey::from(-2i64)),
            cose_map.get(&MapKey::from(-3i64)),
        ) else {
            panic!("expected EC2 x and y coordinates");
        };
        let x962_pub_key = [&[0x04u8][..], x, y].concat();
        let signed_data = [auth_data, &TEST_CLIENT_DATA_JSON_HASH].concat();
        assert!(crypto::ecdsa_verify(
            EcdsaCurve::P256,
            &x962_pub_key,
            &signed_data,
            cmtg_sig
        ));
        cmtg_key.to_vec()
    }

    // Returns the CMTG keys in the updated `Encrypted` data in `result`.
    fn returned_cmtg_keys(
        result: &BTreeMap<MapKey, Value>,
    ) -> Vec<chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey> {
        let Some(Value::Bytestring(ciphertext)) = result.get(&key(ENCRYPTED)) else {
            panic!("expected encrypted");
        };
        let plaintext = decrypt(
            ciphertext,
            SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap(),
            ENCRYPTED_FIELD_AAD,
        )
        .unwrap();
        chromesync::pb::webauthn_credential_specifics::Encrypted::decode(plaintext.as_slice())
            .unwrap()
            .cmtg_keys
    }

    #[test]
    fn test_do_create_without_cmtg_device_key() {
        let mut metrics = MetricsUpdate::default();
        let result = create_with_cmtg(&mut metrics, None);
        assert!(!result.contains_key(&key(CMTG_KEY)));

        let Some(Value::Bytestring(auth_data)) = result.get(&key(AUTHENTICATOR_DATA)) else {
            panic!("expected authenticator data");
        };
        let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
            panic!("expected public key");
        };
        // rpIdHash, flags, counter, AAGUID, credential ID length, credential ID
        // and the credential public key, with no extensions after them.
        let cred_cose_key =
            crypto::cose_encode_ecdsa_public_key(EcdsaCurve::P256, pub_key).unwrap();
        assert_eq!(auth_data.len(), 37 + 16 + 2 + 16 + cred_cose_key.len());
        assert_eq!(auth_data[32] & FLAG_EXTENSION_DATA_INCLUDED, 0);
    }

    #[test]
    fn test_do_create_cmtg() {
        let mut metrics = MetricsUpdate::default();
        let result = create_with_cmtg(&mut metrics, Some([1u8; 32]));
        assert_eq!(metrics.cmtg_key_created, 1);

        let Some(Value::Bytestring(auth_data)) = result.get(&key(AUTHENTICATOR_DATA)) else {
            panic!("expected authenticator data");
        };
        let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
            panic!("expected public key");
        };
        // rpIdHash, flags, counter, AAGUID, credential ID length, credential ID
        // and the credential public key precede the extensions.
        let cred_cose_key =
            crypto::cose_encode_ecdsa_public_key(EcdsaCurve::P256, pub_key).unwrap();
        let extensions_offset = 37 + 16 + 2 + 16 + cred_cose_key.len();
        assert_cmtg_extension(&result, auth_data, &auth_data[extensions_offset..]);

        let stored = returned_cmtg_keys(&result);
        assert_eq!(stored.len(), 1);
        assert!(stored[0].private_key.is_some());
        assert_eq!(stored[0].creation_time_unix_epoch_millis, Some(123456789));
    }

    #[test]
    fn test_do_assert_cmtg_existing_key() {
        let device_key = [1u8; 32];
        let pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P256);
        let stored_key = chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey {
            private_key: Some(
                encrypt_aes_256_gcm(&device_key, pkcs8.as_ref(), CMTG_KEY_AAD).unwrap(),
            ),
            creation_time_unix_epoch_millis: Some(1000),
        };

        let mut metrics = MetricsUpdate::default();
        let result = assert_with_cmtg(&mut metrics, vec![stored_key], device_key);
        assert_eq!(metrics.cmtg_key_created, 0);
        // The passkey was not modified, so it must not be returned.
        assert!(!result.contains_key(&key(ENCRYPTED)));

        // The returned key must be the stored one.
        let auth_data = assertion_auth_data(&result);
        let cmtg_key = assert_cmtg_extension(&result, &auth_data, &auth_data[37..]);
        let stored_pub_key = EcdsaKeyPair::from_pkcs8(pkcs8.as_ref()).unwrap();
        assert_eq!(
            cmtg_key,
            crypto::cose_encode_ecdsa_public_key(
                EcdsaCurve::P256,
                stored_pub_key.public_key().as_ref()
            )
            .unwrap()
        );
    }

    #[test]
    fn test_do_assert_cmtg_new_key() {
        let old_device_key = [1u8; 32];
        let new_device_key = [2u8; 32];
        let pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P256);
        let stored_key = chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey {
            private_key: Some(
                encrypt_aes_256_gcm(&old_device_key, pkcs8.as_ref(), CMTG_KEY_AAD).unwrap(),
            ),
            creation_time_unix_epoch_millis: Some(1000),
        };

        let mut metrics = MetricsUpdate::default();
        let result = assert_with_cmtg(&mut metrics, vec![stored_key], new_device_key);
        assert_eq!(metrics.cmtg_key_created, 1);

        let auth_data = assertion_auth_data(&result);
        assert_cmtg_extension(&result, &auth_data, &auth_data[37..]);

        let stored = returned_cmtg_keys(&result);
        assert_eq!(stored.len(), 2);
        assert_eq!(stored[1].creation_time_unix_epoch_millis, Some(123456789));
    }

    #[test]
    fn test_do_assert_cmtg_limit_reached() {
        // Fill with MAX_CMTG_KEYS dummy keys.
        let stored_keys = (0..MAX_CMTG_KEYS)
            .map(
                |i| chromesync::pb::webauthn_credential_specifics::encrypted::CmtgKey {
                    private_key: Some(vec![i as u8]), // Dummy data
                    creation_time_unix_epoch_millis: Some(1000),
                },
            )
            .collect();

        let mut metrics = MetricsUpdate::default();
        let result = assert_with_cmtg(&mut metrics, stored_keys, [1u8; 32]);
        assert!(!result.contains_key(&key(CMTG_KEY)));
        assert!(!result.contains_key(&key(ENCRYPTED)));
        assert_eq!(metrics.cmtg_limit_reached, 1);
        assert_eq!(metrics.cmtg_key_created, 0);

        let auth_data = assertion_auth_data(&result);
        assert_eq!(auth_data.len(), 37);
        assert_eq!(auth_data[32] & FLAG_EXTENSION_DATA_INCLUDED, 0);
    }

    // Build a passkeys/create request with the given RP algorithms, optional
    // client `supported_algorithms`, and optional `rp` + `up` fields.
    fn make_create_request(
        rp_algs: &[i64],
        supported_algs: Option<&[i64]>,
        include_rp: bool,
        include_up: bool,
    ) -> BTreeMap<MapKey, Value> {
        let cred_params: Vec<Value> = rp_algs.iter().map(|alg| cbor!({ "alg": (*alg) })).collect();
        let mut webauthn_req = BTreeMap::from([(key(PUB_KEY_CRED_PARAMS), Value::Array(cred_params))]);
        if include_rp {
            webauthn_req.insert(key(RP), cbor!({ "id": "test.example" }));
        }
        let mut request = BTreeMap::new();
        request.insert(key(WEBAUTHN_REQUEST), Value::Map(webauthn_req));
        request.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        if include_up {
            request.insert(key(USER_PRESENT), Value::Boolean(true));
        }
        if let Some(algs) = supported_algs {
            request.insert(
                key(SUPPORTED_ALGORITHMS),
                Value::Array(algs.iter().map(|alg| Value::Int(*alg)).collect()),
            );
        }
        request
    }

    // Creating a P-384 passkey with client opt-in and asserting with it should
    // produce a COSE ES384 public key and a verifiable ECDSA-SHA384 signature.
    #[test]
    fn test_do_create_and_assert_p384() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let create_req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P384_SHA384],
            Some(&[
                COSE_ALGORITHM_ECDSA_P256_SHA256,
                COSE_ALGORITHM_ECDSA_P384_SHA384,
            ]),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        let Value::Map(create_result) =
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, create_req).unwrap()
        else {
            panic!("expected map");
        };

        let Some(Value::Bytestring(pub_key)) = create_result.get(&key(PUB_KEY)) else {
            panic!("expected pub_key");
        };
        assert_eq!(pub_key.len(), crypto::P384_X962_LENGTH);

        let Some(Value::Bytestring(auth_data)) = create_result.get(&key(AUTHENTICATOR_DATA)) else {
            panic!("expected authenticator_data");
        };
        let expected_cose =
            crypto::cose_encode_ecdsa_public_key(EcdsaCurve::P384, pub_key).unwrap();
        let cred_id_offset = 37 + 16 + 2;
        let cred_id = &auth_data[cred_id_offset..cred_id_offset + 16];
        let cose_offset = cred_id_offset + 16;
        assert_eq!(&auth_data[cose_offset..], expected_cose.as_slice());

        let Some(Value::Bytestring(encrypted)) = create_result.get(&key(ENCRYPTED)) else {
            panic!("expected encrypted");
        };
        let proto = WebauthnCredentialSpecifics {
            credential_id: Some(cred_id.to_vec().into()),
            user_id: Some(vec![1, 2, 3, 4].into()),
            rp_id: Some(String::from("test.example")),
            encrypted_data: Some(EncryptedData::Encrypted(encrypted.to_vec().into())),
            ..Default::default()
        };

        let mut assert_req = BTreeMap::new();
        assert_req.insert(key("protobuf"), Value::from(proto.encode_to_vec()));
        assert_req.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        assert_req.insert(key(WEBAUTHN_REQUEST), cbor!({ "rpId": "test.example" }));
        assert_req.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );

        let Value::Map(assert_result) =
            do_assert(&test_ext_ctx(), &mut metrics, &auth, &mut state, assert_req).unwrap()
        else {
            panic!("expected map");
        };
        let Some(Value::Map(response)) = assert_result.get(&key("response")) else {
            panic!("expected response map");
        };
        let Some(Value::Bytestring(assert_auth_data)) = response.get(&key("authenticatorData"))
        else {
            panic!("expected authenticatorData");
        };
        let Some(Value::Bytestring(signature)) = response.get(&key("signature")) else {
            panic!("expected signature");
        };
        let signed_data = [assert_auth_data.as_ref(), &TEST_CLIENT_DATA_JSON_HASH].concat();
        assert!(crypto::ecdsa_verify(
            EcdsaCurve::P384,
            pub_key,
            &signed_data,
            signature,
        ));
    }

    // Choosing the algorithm during passkey creation should honor RP preference order.
    #[test]
    fn test_do_create_algorithm_preference_order() {
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let client_algs = [
            COSE_ALGORITHM_ECDSA_P256_SHA256,
            COSE_ALGORITHM_ECDSA_P384_SHA384,
        ];

        for (rp_algs, expected_curve, expected_len) in [
            (
                vec![
                    COSE_ALGORITHM_ECDSA_P384_SHA384,
                    COSE_ALGORITHM_ECDSA_P256_SHA256,
                ],
                EcdsaCurve::P384,
                crypto::P384_X962_LENGTH,
            ),
            (
                vec![
                    COSE_ALGORITHM_ECDSA_P256_SHA256,
                    COSE_ALGORITHM_ECDSA_P384_SHA384,
                ],
                EcdsaCurve::P256,
                crypto::P256_X962_LENGTH,
            ),
            (
                vec![-257, -8, COSE_ALGORITHM_ECDSA_P384_SHA384],
                EcdsaCurve::P384,
                crypto::P384_X962_LENGTH,
            ),
        ] {
            let mut metrics = MetricsUpdate::default();
            let mut parsed_state = ParsedState::default();
            let mut state = DirtyFlag::new(&mut parsed_state);
            let req = make_create_request(
                &rp_algs,
                Some(&client_algs),
                /*include_rp=*/ true,
                /*include_up=*/ true,
            );
            let Value::Map(result) =
                do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req).unwrap()
            else {
                panic!("expected map");
            };
            let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
                panic!("expected pub_key");
            };
            assert_eq!(pub_key.len(), expected_len);
            let Some(Value::Bytestring(auth_data)) = result.get(&key(AUTHENTICATOR_DATA)) else {
                panic!("expected authenticator_data");
            };
            let expected_cose =
                crypto::cose_encode_ecdsa_public_key(expected_curve, pub_key).unwrap();
            assert_eq!(&auth_data[37 + 16 + 2 + 16..], expected_cose.as_slice());
        }
    }

    // Omitting `supported_algorithms` or passing explicit client algorithm sets should restrict creation accordingly.
    #[test]
    fn test_do_create_p384_requires_client_opt_in() {
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);

        // Reject ES384-only when the client omits `supported_algorithms` or only lists ES256.
        for client_algs in [None, Some(&[COSE_ALGORITHM_ECDSA_P256_SHA256][..])] {
            let mut metrics = MetricsUpdate::default();
            let mut parsed_state = ParsedState::default();
            let mut state = DirtyFlag::new(&mut parsed_state);
            let req = make_create_request(
                &[COSE_ALGORITHM_ECDSA_P384_SHA384],
                client_algs,
                /*include_rp=*/ true,
                /*include_up=*/ true,
            );
            assert!(matches!(
                do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req),
                Err(RequestError::NoSupportedAlgorithm)
            ));

            // Select ES256 for [ES384, ES256] when client does not opt into ES384.
            let req = make_create_request(
                &[
                    COSE_ALGORITHM_ECDSA_P384_SHA384,
                    COSE_ALGORITHM_ECDSA_P256_SHA256,
                ],
                client_algs,
                /*include_rp=*/ true,
                /*include_up=*/ true,
            );
            let Value::Map(result) =
                do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req).unwrap()
            else {
                panic!("expected map");
            };
            let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
                panic!("expected pub_key");
            };
            assert_eq!(pub_key.len(), crypto::P256_X962_LENGTH);
            let Some(Value::Bytestring(auth_data)) = result.get(&key(AUTHENTICATOR_DATA)) else {
                panic!("expected authenticator_data");
            };
            let expected_cose =
                crypto::cose_encode_ecdsa_public_key(EcdsaCurve::P256, pub_key).unwrap();
            assert_eq!(&auth_data[37 + 16 + 2 + 16..], expected_cose.as_slice());
        }

        // Reject an empty `supported_algorithms` list even when the RP offers ES256.
        let mut metrics = MetricsUpdate::default();
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);
        let empty_req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P256_SHA256],
            Some(&[]),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        assert!(matches!(
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, empty_req),
            Err(RequestError::NoSupportedAlgorithm)
        ));

        // Reject ES256-only when client only advertises ES384, and select ES384 for [ES256, ES384].
        let es384_only_client = [COSE_ALGORITHM_ECDSA_P384_SHA384];
        let req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P256_SHA256],
            Some(&es384_only_client),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        assert!(matches!(
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req),
            Err(RequestError::NoSupportedAlgorithm)
        ));
        let req = make_create_request(
            &[
                COSE_ALGORITHM_ECDSA_P256_SHA256,
                COSE_ALGORITHM_ECDSA_P384_SHA384,
            ],
            Some(&es384_only_client),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        let Value::Map(result) =
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req).unwrap()
        else {
            panic!("expected map");
        };
        let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
            panic!("expected pub_key");
        };
        assert_eq!(pub_key.len(), crypto::P384_X962_LENGTH);

        // Reject unsupported algorithms even if present in both RP and client lists.
        let unsupported_req = make_create_request(
            &[-257],
            Some(&[-257]),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        assert!(matches!(
            do_create(
                &test_ext_ctx(),
                &mut metrics,
                &auth,
                &mut state,
                unsupported_req
            ),
            Err(RequestError::NoSupportedAlgorithm)
        ));
    }

    // Creating a P-384 passkey with `up: false` should succeed with the UP flag cleared.
    #[test]
    fn test_do_create_p384_with_up_false() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);
        let mut req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P384_SHA384],
            Some(&[
                COSE_ALGORITHM_ECDSA_P256_SHA256,
                COSE_ALGORITHM_ECDSA_P384_SHA384,
            ]),
            /*include_rp=*/ true,
            /*include_up=*/ false,
        );
        req.insert(key(USER_PRESENT), Value::Boolean(false));
        let Value::Map(result) =
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req).unwrap()
        else {
            panic!("expected map");
        };
        let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
            panic!("expected pub_key");
        };
        assert_eq!(pub_key.len(), crypto::P384_X962_LENGTH);
        let Some(Value::Bytestring(auth_data)) = result.get(&key(AUTHENTICATOR_DATA)) else {
            panic!("expected authenticator_data");
        };
        assert_eq!(auth_data[32] & FLAG_USER_PRESENT, 0);
    }

    // Creating a P-384 passkey without `rp` or `up` should not select ES384.
    #[test]
    fn test_do_create_p384_requires_rp_and_up() {
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let client_algs = [
            COSE_ALGORITHM_ECDSA_P256_SHA256,
            COSE_ALGORITHM_ECDSA_P384_SHA384,
        ];

        for (include_rp, include_up) in [(false, false), (true, false), (false, true)] {
            let mut metrics = MetricsUpdate::default();
            let mut parsed_state = ParsedState::default();
            let mut state = DirtyFlag::new(&mut parsed_state);

            let req = make_create_request(
                &[COSE_ALGORITHM_ECDSA_P384_SHA384],
                Some(&client_algs),
                include_rp,
                include_up,
            );
            assert!(matches!(
                do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req),
                Err(RequestError::NoSupportedAlgorithm)
            ));

            let fallback_req = make_create_request(
                &[
                    COSE_ALGORITHM_ECDSA_P384_SHA384,
                    COSE_ALGORITHM_ECDSA_P256_SHA256,
                ],
                Some(&client_algs),
                include_rp,
                include_up,
            );
            let Value::Map(result) =
                do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, fallback_req).unwrap()
            else {
                panic!("expected map");
            };
            let Some(Value::Bytestring(pub_key)) = result.get(&key(PUB_KEY)) else {
                panic!("expected pub_key");
            };
            assert_eq!(pub_key.len(), crypto::P256_X962_LENGTH);
            assert!(!result.contains_key(&key(AUTHENTICATOR_DATA)));
        }
    }

    // Passing a malformed `supported_algorithms` field should return a debug error.
    #[test]
    fn test_do_create_invalid_supported_algorithms() {
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut metrics = MetricsUpdate::default();
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let mut req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P256_SHA256],
            None,
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        req.insert(key(SUPPORTED_ALGORITHMS), Value::Int(-7));
        assert!(matches!(
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req),
            Err(RequestError::Debug(msg)) if msg.contains("supported_algorithms must be an array")
        ));

        let mut req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P256_SHA256],
            None,
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        req.insert(
            key(SUPPORTED_ALGORITHMS),
            Value::Array(vec![Value::String(String::from("ES384"))]),
        );
        assert!(matches!(
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, req),
            Err(RequestError::Debug(msg)) if msg.contains("invalid supported_algorithms element")
        ));
    }

    // Creating or asserting a P-384 passkey with CMTG device keys should skip CMTG key generation.
    #[test]
    fn test_do_create_and_assert_p384_skips_cmtg() {
        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);
        let device_key = [1u8; 32];

        let mut create_req = make_create_request(
            &[COSE_ALGORITHM_ECDSA_P384_SHA384],
            Some(&[
                COSE_ALGORITHM_ECDSA_P256_SHA256,
                COSE_ALGORITHM_ECDSA_P384_SHA384,
            ]),
            /*include_rp=*/ true,
            /*include_up=*/ true,
        );
        create_req.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );
        create_req.insert(key(CMTG_DEVICE_KEY), Value::from(&device_key));

        let Value::Map(create_result) =
            do_create(&test_ext_ctx(), &mut metrics, &auth, &mut state, create_req).unwrap()
        else {
            panic!("expected map");
        };
        assert_eq!(metrics.cmtg_key_created, 0);
        assert!(!create_result.contains_key(&key(CMTG_KEY)));
        assert!(returned_cmtg_keys(&create_result).is_empty());
        let Some(Value::Bytestring(create_auth_data)) = create_result.get(&key(AUTHENTICATOR_DATA))
        else {
            panic!("expected authenticator_data");
        };
        assert_eq!(create_auth_data[32] & FLAG_EXTENSION_DATA_INCLUDED, 0);

        let Some(Value::Bytestring(encrypted)) = create_result.get(&key(ENCRYPTED)) else {
            panic!("expected encrypted");
        };
        let proto = WebauthnCredentialSpecifics {
            credential_id: Some(vec![7u8; 16].into()),
            user_id: Some(vec![1, 2, 3, 4].into()),
            rp_id: Some(String::from("test.example")),
            encrypted_data: Some(EncryptedData::Encrypted(encrypted.to_vec().into())),
            ..Default::default()
        };

        let mut assert_req = BTreeMap::new();
        assert_req.insert(key("protobuf"), Value::from(proto.encode_to_vec()));
        assert_req.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        assert_req.insert(key(WEBAUTHN_REQUEST), cbor!({ "rpId": "test.example" }));
        assert_req.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );
        assert_req.insert(
            key(CMTG_DEVICE_KEYS),
            Value::Array(vec![Value::from(&device_key)]),
        );

        let Value::Map(assert_result) =
            do_assert(&test_ext_ctx(), &mut metrics, &auth, &mut state, assert_req).unwrap()
        else {
            panic!("expected map");
        };
        assert_eq!(metrics.cmtg_key_created, 0);
        assert!(!assert_result.contains_key(&key(CMTG_KEY)));
        assert!(!assert_result.contains_key(&key(ENCRYPTED)));
        let assert_auth_data = assertion_auth_data(&assert_result);
        assert_eq!(assert_auth_data.len(), 37);
        assert_eq!(assert_auth_data[32] & FLAG_EXTENSION_DATA_INCLUDED, 0);
    }

    // Asserting a P-384 passkey stored in the legacy `private_key` field should succeed.
    // Note: no client should write P-384 keys to `private_key` in practice; accept them
    // defensively so users are not locked out if one does.
    #[test]
    fn test_do_assert_p384_legacy_private_key() {
        let secret: &[u8; 32] = SAMPLE_SECURITY_DOMAIN_SECRET.try_into().unwrap();
        let pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P384);
        let key_pair = EcdsaKeyPair::from_pkcs8(pkcs8.as_ref()).unwrap();
        let pub_key = key_pair.public_key();
        let encrypted_private_key =
            encrypt(secret, pkcs8.as_ref().to_vec(), PRIVATE_KEY_FIELD_AAD).unwrap();
        let proto = WebauthnCredentialSpecifics {
            credential_id: Some(vec![8u8; 16].into()),
            user_id: Some(vec![1, 2, 3, 4].into()),
            rp_id: Some(String::from("test.example")),
            encrypted_data: Some(EncryptedData::PrivateKey(encrypted_private_key.into())),
            ..Default::default()
        };

        let mut metrics = MetricsUpdate::default();
        let auth =
            Authentication::Device(vec![], AuthLevel::Software, OneTimeUV::None, Reauth::None);
        let mut parsed_state = ParsedState::default();
        let mut state = DirtyFlag::new(&mut parsed_state);

        let mut assert_req = BTreeMap::new();
        assert_req.insert(key("protobuf"), Value::from(proto.encode_to_vec()));
        assert_req.insert(key("secret"), Value::from(SAMPLE_SECURITY_DOMAIN_SECRET));
        assert_req.insert(key(WEBAUTHN_REQUEST), cbor!({ "rpId": "test.example" }));
        assert_req.insert(
            key(CLIENT_DATA_JSON_HASH),
            Value::from(&TEST_CLIENT_DATA_JSON_HASH),
        );

        let Value::Map(assert_result) =
            do_assert(&test_ext_ctx(), &mut metrics, &auth, &mut state, assert_req).unwrap()
        else {
            panic!("expected map");
        };
        let Some(Value::Map(response)) = assert_result.get(&key("response")) else {
            panic!("expected response map");
        };
        let Some(Value::Bytestring(assert_auth_data)) = response.get(&key("authenticatorData"))
        else {
            panic!("expected authenticatorData");
        };
        let Some(Value::Bytestring(signature)) = response.get(&key("signature")) else {
            panic!("expected signature");
        };
        let signed_data = [assert_auth_data.as_ref(), &TEST_CLIENT_DATA_JSON_HASH].concat();
        assert!(crypto::ecdsa_verify(
            EcdsaCurve::P384,
            pub_key.as_ref(),
            &signed_data,
            signature,
        ));
    }

    // Integration tests of this code are done in Chromium, which builds this
    // code and runs it against the client code to ensure that, e.g.,
    // assertions work end-to-end.
}
