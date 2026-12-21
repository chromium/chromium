// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_SSL_SSL_PLATFORM_KEY_ANDROID_H_
#define NET_SSL_SSL_PLATFORM_KEY_ANDROID_H_

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "net/base/net_export.h"
#include "net/private_key_jni_headers/PrivateKey_shared_jni.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "third_party/jni_zero/jni_zero.h"

namespace net {

class SSLPrivateKey;
class X509Certificate;

// Returns a new SSLPrivateKey for `cert` which uses `key` for signing
// operations or nullptr on error. `key` must be a java.security.PrivateKey
// object.
NET_EXPORT scoped_refptr<SSLPrivateKey> WrapJavaPrivateKey(
    const X509Certificate* cert,
    jni_zero::JavaRef<JPrivateKey> key);

// Returns a new SSLPrivateKey for `pubkey` which uses `key` for signing
// operations or nullptr on error. `key` must be a java.security.PrivateKey
// object.
NET_EXPORT scoped_refptr<SSLPrivateKey> WrapJavaPrivateKey(
    bssl::UniquePtr<EVP_PKEY> pubkey,
    jni_zero::JavaRef<JPrivateKey> key);

// Converts `algorithms` to a list of strings containing Java key types,
// suitable for use with android.security.KeyChain.choosePrivateKeyAlias.
NET_EXPORT std::vector<std::string> SignatureAlgorithmsToJavaKeyTypes(
    base::span<const uint16_t> algorithms);

}  // namespace net

#endif  // NET_SSL_SSL_PLATFORM_KEY_ANDROID_H_
