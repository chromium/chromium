// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/logging/logging_settings.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "crypto/hash.h"
#include "crypto/openssl_util.h"
#include "net/cert/chrome_root_store_mtc_ca_certificate.h"
#include "net/cert/root_store_proto_full/signer_set.pb.h"
#include "third_party/boringssl/src/include/openssl/bio.h"
#include "third_party/boringssl/src/include/openssl/bytestring.h"
#include "third_party/boringssl/src/include/openssl/err.h"
#include "third_party/boringssl/src/include/openssl/pem.h"
#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/pki/input.h"
#include "third_party/boringssl/src/pki/parse_certificate.h"
#include "third_party/boringssl/src/pki/parse_values.h"
#include "third_party/boringssl/src/pki/signature_algorithm.h"
#include "third_party/protobuf/src/google/protobuf/text_format.h"

using chrome_root_store::SignerSet;

namespace {

// Returns a map from SHA-256 hash (bytes) to DER key, or
// `std::nullopt` if error.
std::optional<std::map<std::vector<uint8_t>, std::vector<uint8_t>>> DecodeKeys(
    std::string_view in) {
  bssl::UniquePtr<BIO> bio(BIO_new_mem_buf(in.data(), in.size()));
  if (!bio) {
    return std::nullopt;
  }
  std::map<std::vector<uint8_t>, std::vector<uint8_t>> keys;
  for (;;) {
    char* name;
    char* header;
    unsigned char* data;
    long len;
    if (!PEM_read_bio(bio.get(), &name, &header, &data, &len)) {
      uint32_t err = ERR_get_error();
      if (ERR_GET_LIB(err) == ERR_LIB_PEM &&
          ERR_GET_REASON(err) == PEM_R_NO_START_LINE) {
        // Found the last PEM block.
        break;
      }
      LOG(ERROR) << "Error reading PEM.";
      return std::nullopt;
    }
    bssl::UniquePtr<char> scoped_name(name);
    bssl::UniquePtr<char> scoped_header(header);
    bssl::UniquePtr<unsigned char> scoped_data(data);

    std::string_view name_view(name);
    if (name_view != "PUBLIC KEY") {
      LOG(ERROR) << "Found PEM block of type " << name
                 << " instead of PUBLIC KEY";
      return std::nullopt;
    }

    // SAFETY: This is code used at compile time to generate a .cc file that is
    // included, and is not used at runtime.
    // len is returned from PEM_read_bio and guaranteed to be the size of data.
    UNSAFE_BUFFERS(base::span<const uint8_t> key_span(
        data, base::checked_cast<size_t>(len)));
    auto sha256_array = crypto::hash::Sha256(key_span);
    std::vector<uint8_t> sha256 = base::ToVector(sha256_array);
    keys[sha256] = base::ToVector(key_span);
  }
  return std::move(keys);
}

std::optional<std::vector<uint8_t>> RelativeOidBytesFromText(
    std::string_view oid_text) {
  bssl::ScopedCBB cbb;
  if (!CBB_init(cbb.get(), 32) ||
      !CBB_add_asn1_relative_oid_from_text(cbb.get(), oid_text.data(),
                                           oid_text.size())) {
    return std::nullopt;
  }
  return base::ToVector(crypto::CbbAsSpan(cbb.get()));
}

struct MtcCaCert {
  std::vector<uint8_t> der;
  std::vector<uint8_t> key_hash;
  size_t spki_offset = 0;
  size_t spki_len = 0;
};

// Returns a map from CA ID (the DER encoding of the relative OID) to the MTC CA
// certificate (and the offset/length of its embedded SPKI) for each draft-07
// issuer in `signer_set`, so that Chrome can use the compiled-in certificate
// rather than building one at runtime. Returns `std::nullopt` on error.
std::optional<std::map<std::vector<uint8_t>, MtcCaCert>>
CreateMtcCaCertificates(
    const SignerSet& signer_set,
    const std::map<std::vector<uint8_t>, std::vector<uint8_t>>& keys) {
  std::map<std::vector<uint8_t>, MtcCaCert> certs;
  for (const auto& issuer : signer_set.issuers()) {
    if (issuer.spec_version() != chrome_root_store::SPEC_VERSION_DRAFT07) {
      continue;
    }
    std::optional<std::vector<uint8_t>> ca_id =
        RelativeOidBytesFromText(issuer.base_id());
    if (!ca_id) {
      LOG(ERROR) << "Invalid base_id: " << issuer.base_id();
      return std::nullopt;
    }
    std::optional<bssl::SignatureAlgorithm> signature_algorithm =
        net::SignerSignatureAlgorithmToBsslSignatureAlgorithm(
            issuer.signature_algorithm());
    if (!signature_algorithm) {
      LOG(ERROR) << "Unsupported signature algorithm for " << issuer.base_id();
      return std::nullopt;
    }
    std::vector<uint8_t> key_hash;
    if (!base::HexStringToBytes(issuer.key_sha256(), &key_hash)) {
      LOG(ERROR) << "Invalid key_sha256 for " << issuer.base_id();
      return std::nullopt;
    }
    auto key = keys.find(key_hash);
    if (key == keys.end()) {
      LOG(ERROR) << "Could not find key for " << issuer.base_id();
      return std::nullopt;
    }
    // This must produce the same certificate that TrustStoreChrome would build
    // at runtime, so that TrustStoreChrome can use the compiled-in certificate
    // instead. See chrome_root_store_mtc_ca_certificate.h.
    bssl::UniquePtr<CRYPTO_BUFFER> cert =
        net::EncodeChromeRootStoreMtcCaCertificate(
            *ca_id, *signature_algorithm, key->second, /*pool=*/nullptr);
    if (!cert) {
      LOG(ERROR) << "Could not create MTC CA certificate for "
                 << issuer.base_id();
      return std::nullopt;
    }
    base::span<const uint8_t> cert_span =
        crypto::CryptoBufferAsSpan(cert.get());
    bssl::der::Input tbs_tlv;
    bssl::der::Input sig_alg_tlv;
    bssl::der::BitString sig_value;
    bssl::ParsedTbsCertificate tbs;
    if (!bssl::ParseCertificate(bssl::der::Input(cert_span), &tbs_tlv,
                                &sig_alg_tlv, &sig_value,
                                /*out_errors=*/nullptr) ||
        !bssl::ParseTbsCertificate(tbs_tlv, /*options=*/{}, &tbs,
                                   /*errors=*/nullptr) ||
        tbs.spki_tlv != bssl::der::Input(key->second)) {
      LOG(ERROR) << "Could not locate SPKI in MTC CA certificate for "
                 << issuer.base_id();
      return std::nullopt;
    }
    MtcCaCert mtc_ca_cert;
    mtc_ca_cert.der = base::ToVector(cert_span);
    mtc_ca_cert.key_hash = std::move(key_hash);
    mtc_ca_cert.spki_offset =
        base::checked_cast<size_t>(tbs.spki_tlv.data() - cert_span.data());
    mtc_ca_cert.spki_len = tbs.spki_tlv.size();
    if (!certs.try_emplace(std::move(*ca_id), std::move(mtc_ca_cert)).second) {
      LOG(ERROR) << "Duplicate base_id: " << issuer.base_id();
      return std::nullopt;
    }
  }
  return std::move(certs);
}

void WriteByteArrayConstant(std::string_view name,
                            base::span<const uint8_t> data,
                            std::string* string_to_write) {
  base::StringAppendF(string_to_write, "constexpr uint8_t %s[] = {",
                      name.data());

  for (auto c : data) {
    base::StringAppendF(string_to_write, "0x%02xu,", c);
  }

  *string_to_write += "};\n";
}

bool WriteCppFile(
    const SignerSet& signer_set,
    const std::map<std::vector<uint8_t>, std::vector<uint8_t>>& keys,
    const std::map<std::vector<uint8_t>, MtcCaCert>& mtc_ca_certs,
    const base::FilePath& cpp_path) {
  std::vector<uint8_t> serialized(signer_set.ByteSizeLong());
  if (!signer_set.SerializeToArray(serialized.data(), serialized.size())) {
    LOG(ERROR) << "Error serializing SignerSet proto";
    return false;
  }

  std::string string_to_write =
      "// This file is auto-generated, DO NOT EDIT.\n\n";

  string_to_write += "constexpr int64_t kSignerSetCompiledTimestampSeconds = " +
                     base::NumberToString(signer_set.timestamp().seconds()) +
                     ";\n\n";

  WriteByteArrayConstant("kSignerSetProtoBytes", serialized, &string_to_write);
  string_to_write +=
      "\nconstexpr base::span<const uint8_t> kSignerSetProto = "
      "kSignerSetProtoBytes;\n\n";

  int index = 0;
  std::vector<std::string> ca_id_names;
  std::vector<std::string> cert_names;
  std::map<std::vector<uint8_t>, std::string> key_hash_to_cert_subspan;
  for (const auto& [ca_id, cert] : mtc_ca_certs) {
    std::string ca_id_name = base::StringPrintf("kMtcCaId_%d", index);
    std::string cert_name = base::StringPrintf("kMtcCaCert_%d", index);
    WriteByteArrayConstant(ca_id_name, ca_id, &string_to_write);
    WriteByteArrayConstant(cert_name, cert.der, &string_to_write);
    key_hash_to_cert_subspan.try_emplace(
        cert.key_hash,
        base::StringPrintf("base::span(%s).subspan<%zu, %zu>()",
                           cert_name.c_str(), cert.spki_offset, cert.spki_len));
    ca_id_names.push_back(std::move(ca_id_name));
    cert_names.push_back(std::move(cert_name));
    index++;
  }
  string_to_write += "\n";

  // Maps each compiled-in MTC CA's ID to its MTC CA certificate.
  string_to_write +=
      "constexpr auto kMtcCaCerts = base::MakeFixedFlatMap<base::span<const "
      "uint8_t>, base::span<const uint8_t>>({\n";
  for (size_t i = 0; i < mtc_ca_certs.size(); ++i) {
    string_to_write += "  {";
    string_to_write += ca_id_names[i];
    string_to_write += ", ";
    string_to_write += cert_names[i];
    string_to_write += "},\n";
  }
  string_to_write += "});\n\n";

  index = 0;
  std::vector<std::string> hash_names;
  std::vector<std::string> key_exprs;
  for (const auto& [hash, key] : keys) {
    std::string hash_name = base::StringPrintf("kHash_%d", index);
    WriteByteArrayConstant(hash_name, hash, &string_to_write);
    hash_names.push_back(std::move(hash_name));
    if (auto it = key_hash_to_cert_subspan.find(hash);
        it != key_hash_to_cert_subspan.end()) {
      // Reuse the SPKI bytes already compiled into the MTC CA certificate
      // rather than duplicating the key data.
      key_exprs.push_back(it->second);
    } else {
      // Keys that are not embedded in a compiled-in MTC CA certificate (such as
      // mirror keys) must still be emitted separately.
      std::string key_name = base::StringPrintf("kKey_%d", index);
      WriteByteArrayConstant(key_name, key, &string_to_write);
      key_exprs.push_back(std::move(key_name));
    }
    index++;
  }
  string_to_write += "\n";

  string_to_write +=
      "constexpr auto kSignerKeys = base::MakeFixedFlatMap<base::span<const "
      "uint8_t>, base::span<const uint8_t>>({\n";

  for (size_t i = 0; i < keys.size(); ++i) {
    string_to_write += "  {";
    string_to_write += hash_names[i];
    string_to_write += ", ";
    string_to_write += key_exprs[i];
    string_to_write += "},\n";
  }
  string_to_write += "});\n";

  if (!base::WriteFile(cpp_path, string_to_write)) {
    PLOG(ERROR) << "Error writing C++ include file";
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  base::AtExitManager at_exit_manager;
  base::CommandLine::Init(argc, argv);

  logging::LoggingSettings settings;
  settings.logging_dest =
      logging::LOG_TO_SYSTEM_DEBUG_LOG | logging::LOG_TO_STDERR;
  logging::InitLogging(settings);

  base::CommandLine& command_line = *base::CommandLine::ForCurrentProcess();
  base::FilePath signer_set_path =
      command_line.GetSwitchValuePath("signer-set");
  base::FilePath keys_path = command_line.GetSwitchValuePath("keys");
  base::FilePath cpp_path = command_line.GetSwitchValuePath("write-cpp");

  if (signer_set_path.empty() || keys_path.empty() || cpp_path.empty() ||
      command_line.HasSwitch("help")) {
    std::cerr << "Usage: signer_set_tool "
              << "--signer-set=TEXTPROTO_FILE "
              << "--keys=PEM_FILE "
              << "--write-cpp=CPP_FILE" << std::endl;
    return 1;
  }

  std::string signer_set_text;
  if (!base::ReadFileToString(base::MakeAbsoluteFilePath(signer_set_path),
                              &signer_set_text)) {
    LOG(ERROR) << "Could not read " << signer_set_path;
    return 1;
  }

  SignerSet signer_set;
  if (!google::protobuf::TextFormat::ParseFromString(signer_set_text,
                                                     &signer_set)) {
    LOG(ERROR) << "Could not parse " << signer_set_path;
    return 1;
  }

  std::string keys_data;
  if (!base::ReadFileToString(base::MakeAbsoluteFilePath(keys_path),
                              &keys_data)) {
    LOG(ERROR) << "Could not read " << keys_path;
    return 1;
  }

  auto keys_opt = DecodeKeys(keys_data);
  if (!keys_opt) {
    LOG(ERROR) << "Could not decode " << keys_path;
    return 1;
  }
  std::map<std::vector<uint8_t>, std::vector<uint8_t>> keys =
      std::move(*keys_opt);

  auto mtc_ca_certs = CreateMtcCaCertificates(signer_set, keys);
  if (!mtc_ca_certs) {
    LOG(ERROR) << "Could not create MTC CA certificates";
    return 1;
  }

  if (!WriteCppFile(signer_set, keys, *mtc_ca_certs, cpp_path)) {
    return 1;
  }

  return 0;
}
