// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import CryptoKit
import Foundation

// An ephemeral Secure Enclave ML-DSA private key for Objective-C++ callers.
// CryptoKit is the only public API for these keys and has no C or Objective-C
// interface. The key lives only as long as this object: its
// `dataRepresentation` is never read and nothing is written to the keychain.
@available(macOS 26.0, *)
@objc(CRSecureEnclaveMLDSAKey)
public final class SecureEnclaveMLDSAKey: NSObject {
  private enum PrivateKey {
    case mldsa65(SecureEnclave.MLDSA65.PrivateKey)
    case mldsa87(SecureEnclave.MLDSA87.PrivateKey)
  }

  private let privateKey: PrivateKey

  private init(privateKey: PrivateKey) {
    self.privateKey = privateKey
    super.init()
  }

  // Whether this Mac has a Secure Enclave.
  @objc public static var isSecureEnclaveAvailable: Bool {
    return SecureEnclave.isAvailable
  }

  @objc public static func generateMLDSA65() throws -> SecureEnclaveMLDSAKey {
    return SecureEnclaveMLDSAKey(
      privateKey: .mldsa65(try SecureEnclave.MLDSA65.PrivateKey()))
  }

  @objc public static func generateMLDSA87() throws -> SecureEnclaveMLDSAKey {
    return SecureEnclaveMLDSAKey(
      privateKey: .mldsa87(try SecureEnclave.MLDSA87.PrivateKey()))
  }

  // The raw FIPS 204 public key.
  @objc public var publicKeyRawRepresentation: Data {
    switch privateKey {
    case .mldsa65(let key):
      return key.publicKey.rawRepresentation
    case .mldsa87(let key):
      return key.publicKey.rawRepresentation
    }
  }

  // Signs `data` with pure ML-DSA and an empty context.
  @objc(signData:error:)
  public func sign(_ data: Data) throws -> Data {
    switch privateKey {
    case .mldsa65(let key):
      return try key.signature(for: data)
    case .mldsa87(let key):
      return try key.signature(for: data)
    }
  }
}
