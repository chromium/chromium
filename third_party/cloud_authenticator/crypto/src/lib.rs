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

//! The `crypto` crate abstracts over various crypto implementations.
//!
//! The ring implementation is the default and is used in production. The
//! BoringSSL implementation avoids needing to build ring in Chromium when
//! the enclave code is used with unit tests.

#![no_std]
#![allow(clippy::result_unit_err)]

extern crate alloc;
extern crate cbor;

use alloc::vec::Vec;
use cbor::cbor;

pub const NONCE_LEN: usize = 12;
pub const SHA1_OUTPUT_LEN: usize = 20;
pub const SHA256_OUTPUT_LEN: usize = 32;

/// The length of a P-256 coordinate (field element) in bytes.
const P256_COORD_LENGTH: usize = 32;

/// The length of an uncompressed, X9.62 encoding of a P-256 point.
pub const P256_X962_LENGTH: usize = 1 + 2 * P256_COORD_LENGTH;

/// The length of a P-256 scalar value.
pub const P256_SCALAR_LENGTH: usize = 32;

/// The length of a P-384 coordinate (field element) in bytes.
const P384_COORD_LENGTH: usize = 48;

/// The length of an uncompressed, X9.62 encoding of a P-384 point.
pub const P384_X962_LENGTH: usize = 1 + 2 * P384_COORD_LENGTH;

/// Supported ECDSA curves.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EcdsaCurve {
    P256,
    P384,
}

// COSE Key Common Parameters (RFC 8152).
const COSE_KEY_PARAMETER_KTY: i64 = 1;
const COSE_KEY_PARAMETER_ALG: i64 = 3;

// COSE Key Type Values.
const COSE_KEY_TYPE_EC2: i64 = 2;

// COSE Algorithm Values.
const COSE_ALGORITHM_ES256: i64 = -7;
const COSE_ALGORITHM_ES384: i64 = -35;

// COSE Elliptic Curve Parameters (RFC 8152).
const COSE_EC_PARAMETER_CRV: i64 = -1;
const COSE_EC_PARAMETER_X: i64 = -2;
const COSE_EC_PARAMETER_Y: i64 = -3;

// COSE Elliptic Curve Values.
const COSE_ELLIPTIC_CURVE_P256: i64 = 1;
const COSE_ELLIPTIC_CURVE_P384: i64 = 2;

// X9.62 Uncompressed Point Format Prefix.
const X962_UNCOMPRESSED_PREFIX: u8 = 0x04;

#[cfg(feature = "ring")]
pub use crate::ringimpl::{
    aes_128_gcm_open_in_place, aes_128_gcm_seal_in_place, aes_256_gcm_open_in_place,
    aes_256_gcm_seal_in_place, ecdsa_verify, hkdf_sha256, hmac_sha256, p256_scalar_mult,
    rand_bytes, rsa_verify, sha1_two_part, sha256, sha256_two_part, EcdsaKeyPair, P256Scalar,
    RsaKeyPair,
};

#[cfg(feature = "bssl")]
pub use crate::bsslimpl::{
    aes_128_gcm_open_in_place, aes_128_gcm_seal_in_place, aes_256_gcm_open_in_place,
    aes_256_gcm_seal_in_place, ecdsa_verify, hkdf_sha256, hmac_sha256, p256_scalar_mult,
    rand_bytes, rsa_verify, sha1_two_part, sha256, sha256_two_part, EcdsaKeyPair, P256Scalar,
    RsaKeyPair,
};

/// Encode an X9.62 uncompressed ECDSA public key as a COSE public key.
pub fn cose_encode_ecdsa_public_key(
    curve: EcdsaCurve,
    public_key_bytes: &[u8],
) -> Result<Vec<u8>, ()> {
    let (expected_len, alg, crv, coord_len) = match curve {
        EcdsaCurve::P256 => (
            P256_X962_LENGTH,
            COSE_ALGORITHM_ES256,
            COSE_ELLIPTIC_CURVE_P256,
            P256_COORD_LENGTH,
        ),
        EcdsaCurve::P384 => (
            P384_X962_LENGTH,
            COSE_ALGORITHM_ES384,
            COSE_ELLIPTIC_CURVE_P384,
            P384_COORD_LENGTH,
        ),
    };
    if public_key_bytes.len() != expected_len || public_key_bytes[0] != X962_UNCOMPRESSED_PREFIX {
        return Err(());
    }
    Ok(cbor!({
        COSE_KEY_PARAMETER_KTY: COSE_KEY_TYPE_EC2,
        COSE_KEY_PARAMETER_ALG: alg,
        COSE_EC_PARAMETER_CRV: crv,
        COSE_EC_PARAMETER_X: (&public_key_bytes[1..coord_len + 1]),
        COSE_EC_PARAMETER_Y: (&public_key_bytes[coord_len + 1..expected_len]),
    })
    .to_bytes())
}

#[cfg(feature = "ring")]
mod ringimpl {
    use crate::ringimpl::ring::signature::KeyPair;
    extern crate prng;
    extern crate ring;
    extern crate untrusted;

    use crate::{
        EcdsaCurve, NONCE_LEN, P256_SCALAR_LENGTH, P256_X962_LENGTH, SHA1_OUTPUT_LEN,
        SHA256_OUTPUT_LEN,
    };
    use alloc::vec;
    use alloc::vec::Vec;
    use ring::rand::SecureRandom;
    use ring::signature::VerificationAlgorithm;

    const PRNG: prng::Generator = prng::Generator(());

    pub fn rand_bytes(output: &mut [u8]) {
        // unwrap: the PRNG had better not fail otherwise we can't do much.
        PRNG.fill(output).unwrap();
    }

    pub fn hkdf_sha256(ikm: &[u8], salt: &[u8], info: &[u8], output: &mut [u8]) -> Result<(), ()> {
        ring::hkdf::hkdf(ring::hkdf::HKDF_SHA256, ikm, salt, info, output).map_err(|_| ())
    }

    pub fn aes_128_gcm_seal_in_place(
        key: &[u8; 16],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        plaintext: &mut Vec<u8>,
    ) {
        let key = ring::aead::UnboundKey::new(&ring::aead::AES_128_GCM, key).unwrap();
        let key = ring::aead::LessSafeKey::new(key);
        key.seal_in_place_append_tag(
            ring::aead::Nonce::assume_unique_for_key(*nonce),
            ring::aead::Aad::from(aad),
            plaintext,
        )
        .unwrap();
    }

    pub fn aes_128_gcm_open_in_place(
        key: &[u8; 16],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        mut ciphertext: Vec<u8>,
    ) -> Result<Vec<u8>, ()> {
        let key = ring::aead::UnboundKey::new(&ring::aead::AES_128_GCM, key).unwrap();
        let key = ring::aead::LessSafeKey::new(key);
        let plaintext_len = key
            .open_in_place(
                ring::aead::Nonce::assume_unique_for_key(*nonce),
                ring::aead::Aad::from(aad),
                &mut ciphertext,
            )
            .map_err(|_| ())?
            .len();
        ciphertext.resize(plaintext_len, 0u8);
        Ok(ciphertext)
    }

    pub fn aes_256_gcm_seal_in_place(
        key: &[u8; 32],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        plaintext: &mut Vec<u8>,
    ) {
        let key = ring::aead::UnboundKey::new(&ring::aead::AES_256_GCM, key).unwrap();
        let key = ring::aead::LessSafeKey::new(key);
        key.seal_in_place_append_tag(
            ring::aead::Nonce::assume_unique_for_key(*nonce),
            ring::aead::Aad::from(aad),
            plaintext,
        )
        .unwrap();
    }

    pub fn aes_256_gcm_open_in_place(
        key: &[u8; 32],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        mut ciphertext: Vec<u8>,
    ) -> Result<Vec<u8>, ()> {
        let key = ring::aead::UnboundKey::new(&ring::aead::AES_256_GCM, key).unwrap();
        let key = ring::aead::LessSafeKey::new(key);
        let plaintext_len = key
            .open_in_place(
                ring::aead::Nonce::assume_unique_for_key(*nonce),
                ring::aead::Aad::from(aad),
                &mut ciphertext,
            )
            .map_err(|_| ())?
            .len();
        ciphertext.resize(plaintext_len, 0u8);
        Ok(ciphertext)
    }

    /// Compute the SHA-1 hash of the concatenation of two inputs.
    pub fn sha1_two_part(input1: &[u8], input2: &[u8]) -> [u8; SHA1_OUTPUT_LEN] {
        let mut ctx = ring::digest::Context::new(&ring::digest::SHA1_FOR_LEGACY_USE_ONLY);
        ctx.update(input1);
        ctx.update(input2);
        ctx.finish().as_ref().try_into().unwrap()
    }

    pub fn sha256(input: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        let mut ctx = ring::digest::Context::new(&ring::digest::SHA256);
        ctx.update(input);
        ctx.finish().as_ref().try_into().unwrap()
    }

    pub fn sha256_two_part(input1: &[u8], input2: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        let mut ctx = ring::digest::Context::new(&ring::digest::SHA256);
        ctx.update(input1);
        ctx.update(input2);
        ctx.finish().as_ref().try_into().unwrap()
    }

    pub fn hmac_sha256(key: &[u8], msg: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        let key = ring::hmac::Key::new(ring::hmac::HMAC_SHA256, key);
        // unwrap: HMAC-SHA256 has to produce output of the correct length.
        ring::hmac::sign(&key, msg).as_ref().try_into().unwrap()
    }

    pub struct P256Scalar {
        v: ring::agreement::EphemeralPrivateKey,
    }

    impl P256Scalar {
        pub fn generate() -> P256Scalar {
            P256Scalar {
                v: ring::agreement::EphemeralPrivateKey::generate(
                    &ring::agreement::ECDH_P256,
                    &PRNG,
                )
                .unwrap(),
            }
        }

        pub fn compute_public_key(&self) -> [u8; P256_X962_LENGTH] {
            // unwrap: only returns an error if the input length is incorrect, but it isn't.
            self.v
                .compute_public_key()
                .unwrap()
                .as_ref()
                .try_into()
                .unwrap()
        }

        pub fn bytes(&self) -> [u8; P256_SCALAR_LENGTH] {
            self.v.bytes().as_ref().try_into().unwrap()
        }

        /// This exists only because ring insists on consuming the private key
        /// during DH operations.
        fn clone_scalar(&self) -> ring::agreement::EphemeralPrivateKey {
            ring::agreement::EphemeralPrivateKey::from_bytes(
                &ring::agreement::ECDH_P256,
                &self.bytes(),
            )
            .unwrap()
        }
    }

    impl TryFrom<&[u8]> for P256Scalar {
        type Error = ();

        fn try_from(bytes: &[u8]) -> Result<Self, ()> {
            let array: [u8; P256_SCALAR_LENGTH] = bytes.try_into().map_err(|_| ())?;
            (&array).try_into()
        }
    }

    impl TryFrom<&[u8; P256_SCALAR_LENGTH]> for P256Scalar {
        type Error = ();

        fn try_from(bytes: &[u8; P256_SCALAR_LENGTH]) -> Result<Self, ()> {
            let scalar = ring::agreement::EphemeralPrivateKey::from_bytes(
                &ring::agreement::ECDH_P256,
                bytes,
            )
            .map_err(|_| ())?;
            Ok(P256Scalar { v: scalar })
        }
    }

    pub fn p256_scalar_mult(
        scalar: &P256Scalar,
        point: &[u8; P256_X962_LENGTH],
    ) -> Result<[u8; 32], ()> {
        // unwrap: only returns an error if the input length is incorrect, but it isn't.
        ring::agreement::agree_ephemeral(
            scalar.clone_scalar(),
            &ring::agreement::UnparsedPublicKey::new(&ring::agreement::ECDH_P256, point),
            (),
            |key| Ok(key.try_into().unwrap()),
        )
        .map_err(|_| ())
    }

    pub struct EcdsaKeyPair {
        curve: EcdsaCurve,
        key_pair: ring::signature::EcdsaKeyPair,
    }

    impl EcdsaKeyPair {
        pub fn from_pkcs8(pkcs8: &[u8]) -> Result<EcdsaKeyPair, ()> {
            [
                (
                    EcdsaCurve::P256,
                    &ring::signature::ECDSA_P256_SHA256_ASN1_SIGNING,
                ),
                (
                    EcdsaCurve::P384,
                    &ring::signature::ECDSA_P384_SHA384_ASN1_SIGNING,
                ),
            ]
            .into_iter()
            .find_map(|(curve, alg)| {
                ring::signature::EcdsaKeyPair::from_pkcs8(alg, pkcs8, &PRNG)
                    .ok()
                    .map(|key_pair| EcdsaKeyPair { curve, key_pair })
            })
            .ok_or(())
        }

        pub fn generate_pkcs8(curve: EcdsaCurve) -> impl AsRef<[u8]> {
            let alg = match curve {
                EcdsaCurve::P256 => &ring::signature::ECDSA_P256_SHA256_ASN1_SIGNING,
                EcdsaCurve::P384 => &ring::signature::ECDSA_P384_SHA384_ASN1_SIGNING,
            };
            ring::signature::EcdsaKeyPair::generate_pkcs8(alg, &PRNG).unwrap()
        }

        pub fn curve(&self) -> EcdsaCurve {
            self.curve
        }

        pub fn public_key(&self) -> impl AsRef<[u8]> + '_ {
            self.key_pair.public_key()
        }

        pub fn sign(&self, signed_data: &[u8]) -> Result<impl AsRef<[u8]>, ()> {
            self.key_pair.sign(&PRNG, signed_data).map_err(|_| ())
        }
    }

    pub fn ecdsa_verify(
        curve: EcdsaCurve,
        pub_key: &[u8],
        signed_data: &[u8],
        signature: &[u8],
    ) -> bool {
        let alg = match curve {
            EcdsaCurve::P256 => &ring::signature::ECDSA_P256_SHA256_ASN1,
            EcdsaCurve::P384 => &ring::signature::ECDSA_P384_SHA384_ASN1,
        };
        alg.verify(
            untrusted::Input::from(pub_key),
            untrusted::Input::from(signed_data),
            untrusted::Input::from(signature),
        )
        .is_ok()
    }

    pub struct RsaKeyPair {
        key_pair: ring::signature::RsaKeyPair,
    }

    impl RsaKeyPair {
        pub fn from_pkcs8(pkcs8: &[u8]) -> Result<RsaKeyPair, ()> {
            let key_pair = ring::signature::RsaKeyPair::from_pkcs8(pkcs8).map_err(|_| ())?;
            Ok(RsaKeyPair { key_pair })
        }

        pub fn sign(&self, to_be_signed: &[u8]) -> Result<impl AsRef<[u8]>, ()> {
            let mut signature = vec![0; self.key_pair.public_modulus_len()];
            self.key_pair
                .sign(
                    &ring::signature::RSA_PKCS1_SHA256,
                    &PRNG,
                    to_be_signed,
                    &mut signature,
                )
                .unwrap();
            Ok(signature)
        }
    }

    pub fn rsa_verify(pub_key: &[u8], signed_data: &[u8], signature: &[u8]) -> bool {
        ring::signature::RSA_PKCS1_2048_8192_SHA256
            .verify(
                untrusted::Input::from(pub_key),
                untrusted::Input::from(signed_data),
                untrusted::Input::from(signature),
            )
            .is_ok()
    }
}

// This implementation uses the bssl-crypto crate from the BoringSSL
// distribution. This is used for testing within Chromium.
#[cfg(feature = "bssl")]
mod bsslimpl {
    #![allow(clippy::upper_case_acronyms)]

    use crate::{
        EcdsaCurve, NONCE_LEN, P256_SCALAR_LENGTH, P256_X962_LENGTH, SHA1_OUTPUT_LEN,
        SHA256_OUTPUT_LEN,
    };
    use alloc::vec::Vec;
    use bssl_crypto::aead::{Aead, Aes128Gcm, Aes256Gcm};
    use bssl_crypto::ec::{P256, P384};
    use bssl_crypto::hkdf::HkdfSha256;
    use bssl_crypto::hmac::HmacSha256;
    use bssl_crypto::{digest, ecdh, ecdsa, hkdf, pkcs8, rsa};

    const GCM_TAG_LEN: usize = 16;

    pub fn rand_bytes(output: &mut [u8]) {
        bssl_crypto::rand_bytes(output)
    }

    pub fn aes_128_gcm_open_in_place(
        key: &[u8; 16],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        mut ciphertext: Vec<u8>,
    ) -> Result<Vec<u8>, ()> {
        if ciphertext.len() < GCM_TAG_LEN {
            return Err(());
        }
        let ciphertext_len = ciphertext.len() - GCM_TAG_LEN;
        let (ciphertext_slice, tag) = ciphertext.split_at_mut(ciphertext_len);

        let tag: &[u8; GCM_TAG_LEN] = &tag.try_into().unwrap();
        let aead = Aes128Gcm::new(key);
        aead.open_in_place(nonce, ciphertext_slice, tag, aad)
            .map_err(|_| ())?;
        ciphertext.resize(ciphertext_len, 0u8);
        Ok(ciphertext)
    }

    pub fn aes_128_gcm_seal_in_place(
        key: &[u8; 16],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        plaintext: &mut Vec<u8>,
    ) {
        let tag = Aes128Gcm::new(key).seal_in_place(nonce, plaintext, aad);
        plaintext.extend_from_slice(&tag);
    }

    pub fn aes_256_gcm_open_in_place(
        key: &[u8; 32],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        mut ciphertext: Vec<u8>,
    ) -> Result<Vec<u8>, ()> {
        if ciphertext.len() < GCM_TAG_LEN {
            return Err(());
        }
        let ciphertext_len = ciphertext.len() - GCM_TAG_LEN;
        let (ciphertext_slice, tag) = ciphertext.split_at_mut(ciphertext_len);

        let tag: &[u8; GCM_TAG_LEN] = &tag.try_into().unwrap();
        let aead = Aes256Gcm::new(key);
        aead.open_in_place(nonce, ciphertext_slice, tag, aad)
            .map_err(|_| ())?;
        ciphertext.resize(ciphertext_len, 0u8);
        Ok(ciphertext)
    }

    pub fn aes_256_gcm_seal_in_place(
        key: &[u8; 32],
        nonce: &[u8; NONCE_LEN],
        aad: &[u8],
        plaintext: &mut Vec<u8>,
    ) {
        let tag = Aes256Gcm::new(key).seal_in_place(nonce, plaintext, aad);
        plaintext.extend_from_slice(&tag);
    }

    pub fn hkdf_sha256(ikm: &[u8], salt: &[u8], info: &[u8], output: &mut [u8]) -> Result<(), ()> {
        HkdfSha256::derive_into(ikm, hkdf::Salt::NonEmpty(salt), info, output).map_err(|_| ())
    }

    pub fn hmac_sha256(key: &[u8], msg: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        HmacSha256::mac(key, msg)
    }

    pub fn sha1_two_part(input1: &[u8], input2: &[u8]) -> [u8; SHA1_OUTPUT_LEN] {
        let mut ctx = digest::InsecureSha1::new();
        ctx.update(input1);
        ctx.update(input2);
        ctx.digest()
    }

    pub fn sha256(input: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        digest::Sha256::hash(input)
    }

    pub fn sha256_two_part(input1: &[u8], input2: &[u8]) -> [u8; SHA256_OUTPUT_LEN] {
        let mut ctx = digest::Sha256::new();
        ctx.update(input1);
        ctx.update(input2);
        ctx.digest()
    }

    pub struct P256Scalar(ecdh::PrivateKey<P256>);

    impl P256Scalar {
        pub fn generate() -> Self {
            Self(ecdh::PrivateKey::generate())
        }

        pub fn compute_public_key(&self) -> [u8; P256_X962_LENGTH] {
            self.0.to_x962_uncompressed().as_ref().try_into().unwrap()
        }

        pub fn bytes(&self) -> [u8; P256_SCALAR_LENGTH] {
            self.0.to_big_endian().as_ref().try_into().unwrap()
        }
    }

    impl TryFrom<&[u8]> for P256Scalar {
        type Error = ();

        fn try_from(bytes: &[u8]) -> Result<Self, ()> {
            Ok(Self(ecdh::PrivateKey::from_big_endian(bytes).ok_or(())?))
        }
    }

    impl TryFrom<&[u8; P256_SCALAR_LENGTH]> for P256Scalar {
        type Error = ();

        fn try_from(bytes: &[u8; P256_SCALAR_LENGTH]) -> Result<Self, ()> {
            Ok(Self(ecdh::PrivateKey::from_big_endian(bytes).ok_or(())?))
        }
    }

    pub fn p256_scalar_mult(
        scalar: &P256Scalar,
        encoded_point: &[u8; P256_X962_LENGTH],
    ) -> Result<[u8; 32], ()> {
        let pub_key = ecdh::PublicKey::from_x962_uncompressed(encoded_point).ok_or(())?;
        Ok(scalar.0.compute_shared_key(&pub_key).try_into().unwrap())
    }

    enum EcdsaKeyPairInner {
        P256(ecdsa::PrivateKey<P256>),
        P384(ecdsa::PrivateKey<P384>),
    }

    pub struct EcdsaKeyPair(EcdsaKeyPairInner);

    impl EcdsaKeyPair {
        pub fn from_pkcs8(pkcs8: &[u8]) -> Result<EcdsaKeyPair, ()> {
            match pkcs8::SigningKey::from_der_private_key_info(pkcs8) {
                Some(pkcs8::SigningKey::EcP256(key)) => Ok(Self(EcdsaKeyPairInner::P256(key))),
                Some(pkcs8::SigningKey::EcP384(key)) => Ok(Self(EcdsaKeyPairInner::P384(key))),
                _ => Err(()),
            }
        }

        pub fn generate_pkcs8(curve: EcdsaCurve) -> impl AsRef<[u8]> {
            match curve {
                EcdsaCurve::P256 => ecdsa::PrivateKey::<P256>::generate().to_der_private_key_info(),
                EcdsaCurve::P384 => ecdsa::PrivateKey::<P384>::generate().to_der_private_key_info(),
            }
        }

        pub fn curve(&self) -> EcdsaCurve {
            match &self.0 {
                EcdsaKeyPairInner::P256(_) => EcdsaCurve::P256,
                EcdsaKeyPairInner::P384(_) => EcdsaCurve::P384,
            }
        }

        pub fn public_key(&self) -> impl AsRef<[u8]> + '_ {
            match &self.0 {
                EcdsaKeyPairInner::P256(key) => key.to_x962_uncompressed(),
                EcdsaKeyPairInner::P384(key) => key.to_x962_uncompressed(),
            }
        }

        pub fn sign(&self, signed_data: &[u8]) -> Result<impl AsRef<[u8]>, ()> {
            match &self.0 {
                EcdsaKeyPairInner::P256(key) => Ok(key.sign(signed_data)),
                EcdsaKeyPairInner::P384(key) => Ok(key.sign(signed_data)),
            }
        }
    }

    pub fn ecdsa_verify(
        curve: EcdsaCurve,
        pub_key: &[u8],
        signed_data: &[u8],
        signature: &[u8],
    ) -> bool {
        match curve {
            EcdsaCurve::P256 => {
                let Some(pub_key) = ecdsa::PublicKey::<P256>::from_x962_uncompressed(pub_key) else {
                    return false;
                };
                pub_key.verify(signed_data, signature).is_ok()
            }
            EcdsaCurve::P384 => {
                let Some(pub_key) = ecdsa::PublicKey::<P384>::from_x962_uncompressed(pub_key) else {
                    return false;
                };
                pub_key.verify(signed_data, signature).is_ok()
            }
        }
    }

    pub struct RsaKeyPair(rsa::PrivateKey);

    impl RsaKeyPair {
        pub fn from_pkcs8(pkcs8: &[u8]) -> Result<RsaKeyPair, ()> {
            Ok(Self(
                rsa::PrivateKey::from_der_private_key_info(pkcs8).ok_or(())?,
            ))
        }

        pub fn sign(&self, signed_data: &[u8]) -> Result<impl AsRef<[u8]>, ()> {
            Ok(self.0.sign_pkcs1::<digest::Sha256>(signed_data))
        }
    }

    pub fn rsa_verify(pub_key: &[u8], signed_data: &[u8], signature: &[u8]) -> bool {
        let Some(pub_key) = rsa::PublicKey::from_der_rsa_public_key(pub_key) else {
            return false;
        };
        pub_key
            .verify_pkcs1::<digest::Sha256>(signed_data, signature)
            .is_ok()
    }

    #[cfg(test)]
    mod test {
        use super::*;

        #[test]
        fn test_rand_bytes() {
            let mut buf = [0u8; 16];
            rand_bytes(&mut buf);
        }

        #[test]
        fn test_aes_256_gcm() {
            let key = [1u8; 32];
            let nonce = [2u8; 12];
            let aad = [3u8; 16];
            let mut plaintext = Vec::new();
            plaintext.resize(50, 4u8);
            let mut ciphertext = plaintext.clone();
            aes_256_gcm_seal_in_place(&key, &nonce, &aad, &mut ciphertext);
            let plaintext2 = aes_256_gcm_open_in_place(&key, &nonce, &aad, ciphertext).unwrap();
            assert_eq!(plaintext, plaintext2);
        }

        #[test]
        fn test_ecdh() {
            let priv1 = P256Scalar::generate();
            let pub1 = priv1.compute_public_key();
            let priv2 = P256Scalar::generate();
            let pub2 = priv2.compute_public_key();
            let shared1 = p256_scalar_mult(&priv1, &pub2).unwrap();
            let shared2 = p256_scalar_mult(&priv2, &pub1).unwrap();
            assert_eq!(shared1, shared2);

            let priv3: P256Scalar = (&priv1.bytes()).try_into().unwrap();
            let pub3 = priv3.compute_public_key();
            let shared3 = p256_scalar_mult(&priv2, &pub3).unwrap();
            assert_eq!(shared1, shared3);
        }

        #[test]
        fn test_ecdsa() {
            let pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P256);
            let priv_key = EcdsaKeyPair::from_pkcs8(pkcs8.as_ref()).unwrap();
            let pub_key = priv_key.public_key();
            let signed_message = [42u8; 20];
            let signature = priv_key.sign(&signed_message).unwrap();
            assert!(ecdsa_verify(
                EcdsaCurve::P256,
                pub_key.as_ref(),
                &signed_message,
                signature.as_ref()
            ));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use cbor::{MapKey, Value};

    // Generating, parsing, signing, and verifying an ECDSA key pair should work for both P-256 and P-384.
    #[test]
    fn test_ecdsa_p256_and_p384() {
        let signed_message = [42u8; 20];

        for (curve, other_curve, expected_pub_len) in [
            (EcdsaCurve::P256, EcdsaCurve::P384, P256_X962_LENGTH),
            (EcdsaCurve::P384, EcdsaCurve::P256, P384_X962_LENGTH),
        ] {
            let pkcs8 = EcdsaKeyPair::generate_pkcs8(curve);
            let priv_key = EcdsaKeyPair::from_pkcs8(pkcs8.as_ref()).unwrap();
            assert_eq!(priv_key.curve(), curve);
            let pub_key = priv_key.public_key();
            assert_eq!(pub_key.as_ref().len(), expected_pub_len);
            let signature = priv_key.sign(&signed_message).unwrap();
            assert!(ecdsa_verify(
                curve,
                pub_key.as_ref(),
                &signed_message,
                signature.as_ref()
            ));
            assert!(!ecdsa_verify(
                other_curve,
                pub_key.as_ref(),
                &signed_message,
                signature.as_ref()
            ));
            let mut tampered_message = signed_message;
            tampered_message[0] ^= 1;
            assert!(!ecdsa_verify(
                curve,
                pub_key.as_ref(),
                &tampered_message,
                signature.as_ref()
            ));
            let mut tampered_signature = signature.as_ref().to_vec();
            let last = tampered_signature.len() - 1;
            tampered_signature[last] ^= 1;
            assert!(!ecdsa_verify(
                curve,
                pub_key.as_ref(),
                &signed_message,
                &tampered_signature
            ));
        }
        assert!(EcdsaKeyPair::from_pkcs8(b"").is_err());
        assert!(EcdsaKeyPair::from_pkcs8(b"not valid pkcs8").is_err());
    }

    // Encoding P-256 and P-384 public keys as COSE should populate the expected EC2 fields and reject mismatched lengths.
    #[test]
    fn test_cose_encode_ecdsa_public_key() {
        let p256_pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P256);
        let p256_key = EcdsaKeyPair::from_pkcs8(p256_pkcs8.as_ref()).unwrap();
        let p256_pub = p256_key.public_key();
        let p256_cose = cose_encode_ecdsa_public_key(EcdsaCurve::P256, p256_pub.as_ref()).unwrap();
        let Value::Map(p256_map) = cbor::parse(p256_cose).unwrap() else {
            panic!("expected COSE map");
        };
        assert_eq!(
            p256_map.get(&MapKey::from(COSE_KEY_PARAMETER_KTY)),
            Some(&Value::Int(COSE_KEY_TYPE_EC2))
        );
        assert_eq!(
            p256_map.get(&MapKey::from(COSE_KEY_PARAMETER_ALG)),
            Some(&Value::Int(COSE_ALGORITHM_ES256))
        );
        assert_eq!(
            p256_map.get(&MapKey::from(COSE_EC_PARAMETER_CRV)),
            Some(&Value::Int(COSE_ELLIPTIC_CURVE_P256))
        );
        assert_eq!(
            p256_map.get(&MapKey::from(COSE_EC_PARAMETER_X)),
            Some(&Value::from(&p256_pub.as_ref()[1..33]))
        );
        assert_eq!(
            p256_map.get(&MapKey::from(COSE_EC_PARAMETER_Y)),
            Some(&Value::from(&p256_pub.as_ref()[33..65]))
        );
        assert!(cose_encode_ecdsa_public_key(EcdsaCurve::P384, p256_pub.as_ref()).is_err());

        let p384_pkcs8 = EcdsaKeyPair::generate_pkcs8(EcdsaCurve::P384);
        let p384_key = EcdsaKeyPair::from_pkcs8(p384_pkcs8.as_ref()).unwrap();
        let p384_pub = p384_key.public_key();
        let p384_cose = cose_encode_ecdsa_public_key(EcdsaCurve::P384, p384_pub.as_ref()).unwrap();
        let Value::Map(p384_map) = cbor::parse(p384_cose).unwrap() else {
            panic!("expected COSE map");
        };
        assert_eq!(
            p384_map.get(&MapKey::from(COSE_KEY_PARAMETER_KTY)),
            Some(&Value::Int(COSE_KEY_TYPE_EC2))
        );
        assert_eq!(
            p384_map.get(&MapKey::from(COSE_KEY_PARAMETER_ALG)),
            Some(&Value::Int(COSE_ALGORITHM_ES384))
        );
        assert_eq!(
            p384_map.get(&MapKey::from(COSE_EC_PARAMETER_CRV)),
            Some(&Value::Int(COSE_ELLIPTIC_CURVE_P384))
        );
        assert_eq!(
            p384_map.get(&MapKey::from(COSE_EC_PARAMETER_X)),
            Some(&Value::from(&p384_pub.as_ref()[1..49]))
        );
        assert_eq!(
            p384_map.get(&MapKey::from(COSE_EC_PARAMETER_Y)),
            Some(&Value::from(&p384_pub.as_ref()[49..97]))
        );
        assert!(cose_encode_ecdsa_public_key(EcdsaCurve::P256, p384_pub.as_ref()).is_err());

        let mut bad_prefix = p384_pub.as_ref().to_vec();
        bad_prefix[0] = 0x02;
        assert!(cose_encode_ecdsa_public_key(EcdsaCurve::P384, &bad_prefix).is_err());
        assert!(cose_encode_ecdsa_public_key(EcdsaCurve::P256, &[]).is_err());
        assert!(cose_encode_ecdsa_public_key(EcdsaCurve::P384, &[]).is_err());
    }
}
