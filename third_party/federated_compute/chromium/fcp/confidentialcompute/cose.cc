// Copyright 2024 Google LLC
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "fcp/confidentialcompute/cose.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/containers/span.h"
#include "components/cbor/reader.h"
#include "components/cbor/values.h"
#include "components/cbor/writer.h"

namespace fcp::confidential_compute {

namespace {

// CWT Claims; see https://www.iana.org/assignments/cwt/cwt.xhtml.
enum CwtClaim {
  kExp = 4,  // Expiration time.
  kNbf = 5,  // Not before.
  kIat = 6,  // Issued at.

  // Claims in the private space (-65537 and below).
  // See ../protos/confidentialcompute/cbor_ids.md for claims originating from
  // this project and
  // https://github.com/project-oak/oak/blob/main/oak_dice/src/cert.rs for Oak
  // claims.
  kPublicKey = -65537,            // Claim containing serialized public key.
  kConfigProperties = -65538,     // Claim containing configuration properties.
  kLogicalPipelineName = -65539,  // Claim containing logical pipeline name.
  kInvocationId = -65540,         // Claim containing pipeline invocation ID.
  kTransformIndex = -65541,       // Claim containing transform index in policy.
  kDstNodeIds = -65542,           // Claim containing transform dst node IDs.
  kAccessPolicySha256 = -65543,   // Claim containing access policy hash.
  kOakPublicKey = -4670552,       // Oak claim containing serialized public key.
};

// COSE Header parameters; see https://www.iana.org/assignments/cose/cose.xhtml.
enum CoseHeaderParameter {
  kHdrAlg = 1,
  kHdrKid = 4,

  // Parameters in the private space (-65537 and below).
  // See ../protos/confidentialcompute/cbor_ids.md.
  kEncapsulatedKey = -65537,
  kSrcState = -65538,
  kDstState = -65539,
};

// COSE Key parameters; see https://www.iana.org/assignments/cose/cose.xhtml.
enum CoseKeyParameter {
  // Common parameters.
  kKty = 1,
  kKid = 2,
  kAlg = 3,
  kKeyOps = 4,

  // OKP parameters.
  kOkpCrv = -1,
  kOkpX = -2,
  kOkpD = -4,

  // EC2 parameters.
  kEc2Crv = -1,
  kEc2X = -2,
  kEc2Y = -3,
  kEc2D = -4,

  // Symmetric parameters.
  kSymmetricK = -1,
};

// COSE Key types; see https://www.iana.org/assignments/cose/cose.xhtml.
enum CoseKeyType {
  kOkp = 1,
  kEc2 = 2,
  kSymmetric = 4,
};

// Builds the protected header for a COSE structure, which is a map encoded as a
// bstr.
std::vector<uint8_t> BuildProtectedHeader(
    std::optional<int64_t> algorithm,
    const std::optional<std::optional<std::string>>& src_state,
    const std::optional<std::string>& dst_state) {
  cbor::Value::MapValue map;
  if (algorithm) {
    map.emplace(CoseHeaderParameter::kHdrAlg, *algorithm);
  }
  if (src_state) {
    map.emplace(CoseHeaderParameter::kSrcState,
                *src_state ? cbor::Value(base::as_byte_span(**src_state))
                           : cbor::Value(cbor::Value::Null()));
  }
  if (dst_state) {
    map.emplace(CoseHeaderParameter::kDstState, base::as_byte_span(*dst_state));
  }
  std::optional<std::vector<uint8_t>> encoded_protected_header =
      cbor::Writer::Write(map);
  if (!encoded_protected_header) {
    return {};
  }
  return *std::move(encoded_protected_header);
}

// Builds the payload for a CWT, which is a map of CWT claims encoded as a bstr.
// See RFC 8392 section 7.1.
template <typename T>
absl::StatusOr<std::vector<uint8_t>> BuildCwtPayload(
    const cose_internal::BaseCwt<T>& cwt) {
  cbor::Value::MapValue map;
  if (cwt.expiration_time) {
    map.emplace(CwtClaim::kExp, absl::ToUnixSeconds(*cwt.expiration_time));
  }
  if (cwt.not_before) {
    map.emplace(CwtClaim::kNbf, absl::ToUnixSeconds(*cwt.not_before));
  }
  if (cwt.issued_at) {
    map.emplace(CwtClaim::kIat, absl::ToUnixSeconds(*cwt.issued_at));
  }
  if (cwt.public_key) {
    ABSL_ASSIGN_OR_RETURN(std::string encoded_public_key,
                          cwt.public_key->Encode());
    map.emplace(CwtClaim::kPublicKey, base::as_byte_span(encoded_public_key));
  }
  if (!cwt.config_properties.empty()) {
    map.emplace(CwtClaim::kConfigProperties,
                base::as_byte_span(cwt.config_properties));
  }
  if (!cwt.logical_pipeline_name.empty()) {
    map.emplace(CwtClaim::kLogicalPipelineName, cwt.logical_pipeline_name);
  }
  if (!cwt.invocation_id.empty()) {
    map.emplace(CwtClaim::kInvocationId, base::as_byte_span(cwt.invocation_id));
  }
  if (cwt.transform_index) {
    map.emplace(CwtClaim::kTransformIndex,
                static_cast<int64_t>(*cwt.transform_index));
  }
  if (!cwt.dst_node_ids.empty()) {
    cbor::Value::ArrayValue dst_node_ids_array;
    for (uint32_t dst_node_id : cwt.dst_node_ids) {
      dst_node_ids_array.emplace_back(static_cast<int64_t>(dst_node_id));
    }
    map.emplace(CwtClaim::kDstNodeIds, std::move(dst_node_ids_array));
  }
  if (!cwt.access_policy_sha256.empty()) {
    map.emplace(CwtClaim::kAccessPolicySha256,
                base::as_byte_span(cwt.access_policy_sha256));
  }

  std::optional<std::vector<uint8_t>> encoded_cwt_payload =
      cbor::Writer::Write(map);
  if (!encoded_cwt_payload) {
    return absl::InternalError("failed to build cwt payload");
  }
  return *std::move(encoded_cwt_payload);
}

// Parses a serialized protected header from a COSE structure and sets the
// corresponding output variables (if non-null).
absl::Status ParseProtectedHeader(
    const std::vector<uint8_t>& serialized_header,
    std::optional<int64_t>* algorithm,
    std::optional<std::optional<std::string>>* src_state,
    std::optional<std::string>* dst_state) {
  std::optional<cbor::Value> header = cbor::Reader::Read(serialized_header);
  if (!header || !header->is_map()) {
    return absl::InvalidArgumentError("protected header is invalid");
  }

  // Process the parameters map.
  const cbor::Value::MapValue& map = header->GetMap();
  for (const auto& [key, value] : map) {
    if (!key.is_integer()) {
      continue;
    }
    switch (key.GetInteger()) {
      case CoseHeaderParameter::kHdrAlg:
        if (algorithm) {
          if (!value.is_integer()) {
            return absl::InvalidArgumentError(absl::StrCat(
                "unsupported algorithm parameter type ", value.type()));
          }
          *algorithm = value.GetInteger();
        }
        break;

      case CoseHeaderParameter::kSrcState:
        if (src_state) {
          if (value.is_null()) {
            *src_state = std::optional<std::string>(std::nullopt);
          } else if (value.is_bytestring()) {
            *src_state = value.GetBytestringAsString();
          } else {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported src_state type ", value.type()));
          }
        }
        break;

      case CoseHeaderParameter::kDstState:
        if (dst_state) {
          if (!value.is_bytestring()) {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported dst_state type ", value.type()));
          }
          *dst_state = value.GetBytestringAsString();
        }
        break;

      default:
        break;
    }
  }
  return absl::OkStatus();
}

// Parses a serialized CWT payload and updates the CWT.
template <typename T>
absl::Status ParseCwtPayload(const std::vector<uint8_t>& serialized_payload,
                             cose_internal::BaseCwt<T>& cwt) {
  std::optional<cbor::Value> payload = cbor::Reader::Read(serialized_payload);
  if (!payload || !payload->is_map()) {
    return absl::InvalidArgumentError("cwt payload is invalid");
  }

  // Process the claims map.
  const cbor::Value::MapValue& map = payload->GetMap();
  for (const auto& [key, value] : map) {
    if (!key.is_integer()) {
      continue;
    }
    switch (key.GetInteger()) {
      case CwtClaim::kExp:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported exp type ", value.type()));
        }
        cwt.expiration_time = absl::FromUnixSeconds(value.GetInteger());
        break;

      case CwtClaim::kNbf:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported nbf type ", value.type()));
        }
        cwt.not_before = absl::FromUnixSeconds(value.GetInteger());
        break;

      case CwtClaim::kIat:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported iat type ", value.type()));
        }
        cwt.issued_at = absl::FromUnixSeconds(value.GetInteger());
        break;

      case CwtClaim::kOakPublicKey:
      case CwtClaim::kPublicKey: {
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported public_key type ", value.type()));
        }
        ABSL_ASSIGN_OR_RETURN(cwt.public_key,
                              T::Decode(value.GetBytestringAsString()));
        break;
      }

      case CwtClaim::kConfigProperties:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported configuration type ", value.type()));
        }
        cwt.config_properties = value.GetBytestringAsString();
        break;

      case CwtClaim::kLogicalPipelineName:
        if (!value.is_string()) {
          return absl::InvalidArgumentError(absl::StrCat(
              "unsupported logical_pipeline_name type ", value.type()));
        }
        cwt.logical_pipeline_name = value.GetString();
        break;

      case CwtClaim::kInvocationId:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported invocation_id type ", value.type()));
        }
        cwt.invocation_id = value.GetBytestringAsString();
        break;

      case CwtClaim::kTransformIndex:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported transform_index type ", value.type()));
        }
        cwt.transform_index = value.GetInteger();
        break;

      case CwtClaim::kDstNodeIds:
        if (!value.is_array()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported dst_node_ids type ", value.type()));
        }
        for (const auto& element : value.GetArray()) {
          if (!element.is_integer()) {
            return absl::InvalidArgumentError(absl::StrCat(
                "unsupported dst_node_ids element type ", element.type()));
          }
          cwt.dst_node_ids.push_back(
              static_cast<uint32_t>(element.GetInteger()));
        }
        break;

      case CwtClaim::kAccessPolicySha256:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(absl::StrCat(
              "unsupported access_policy_sha256 type ", value.type()));
        }
        cwt.access_policy_sha256 = value.GetBytestringAsString();
        break;

      default:
        break;
    }
  }
  return absl::OkStatus();
}

// Builds a Sig_structure object for a COSE_Sign or COSE_Sign1 structure.
// See RFC 9052 section 4.4 for the contents of the Sig_structure.
std::string BuildSigStructure(
    std::vector<uint8_t> body_protected,
    std::optional<std::vector<uint8_t>> sign_protected,
    absl::string_view aad,
    std::vector<uint8_t> payload) {
  cbor::Value::ArrayValue sig_structure;
  sig_structure.emplace_back(sign_protected ? "Signature" : "Signature1");
  sig_structure.emplace_back(std::move(body_protected));
  if (sign_protected) {
    sig_structure.emplace_back(std::move(*sign_protected));
  }
  sig_structure.emplace_back(base::as_byte_span(aad));
  sig_structure.emplace_back(std::move(payload));

  std::optional<std::vector<uint8_t>> encoded_sig_structure =
      cbor::Writer::Write(sig_structure);
  if (!encoded_sig_structure) {
    return {};
  }
  return std::string(encoded_sig_structure->begin(),
                     encoded_sig_structure->end());
}

// Parses a serialized COSE_Sign or COSE_Sign1 structure and returns the
// protected header, signer protected header (COSE_Sign only), payload, and
// signature.
absl::StatusOr<std::tuple<std::vector<uint8_t>,
                          std::optional<std::vector<uint8_t>>,
                          std::vector<uint8_t>,
                          std::vector<uint8_t>>>
ParseCoseSign(absl::string_view encoded) {
  std::optional<cbor::Value> value =
      cbor::Reader::Read(std::vector<uint8_t>(encoded.begin(), encoded.end()));
  if (!value || !value->is_array()) {
    return absl::InvalidArgumentError("COSE_Sign is invalid");
  }

  const cbor::Value::ArrayValue& array = value->GetArray();
  if (array.size() != 4 || !array[0].is_bytestring() || !array[1].is_map() ||
      !array[2].is_bytestring()) {
    return absl::InvalidArgumentError("COSE_Sign is invalid");
  }

  // Extract the signature and signer protected header (COSE_Sign only).
  std::optional<std::vector<uint8_t>> sign_protected;
  std::optional<std::vector<uint8_t>> signature;
  const cbor::Value& signature_component = array[3];
  if (signature_component.is_bytestring()) {
    // If the 4th element is a bstr, we're decoding a COSE_Sign1 structure.
    signature = std::move(signature_component.GetBytestring());
  } else if (signature_component.is_array() &&
             signature_component.GetArray().size() > 0) {
    // If the 4th element is an array, we're decoding a COSE_Sign structure.
    // Use the signature and protected header from the first COSE_Signature,
    // which is a (protected header, unprotected header, signature) tuple.
    const cbor::Value::ArrayValue& sigs = signature_component.GetArray();
    if (sigs[0].is_array() && sigs[0].GetArray().size() == 3 &&
        sigs[0].GetArray()[0].is_bytestring() &&
        sigs[0].GetArray()[2].is_bytestring()) {
      sign_protected = std::move(sigs[0].GetArray()[0].GetBytestring());
      signature = std::move(sigs[0].GetArray()[2].GetBytestring());
    }
  }

  if (!signature) {
    return absl::InvalidArgumentError("COSE_Sign is invalid");
  }

  return std::make_tuple(
      std::move(array[0].GetBytestring()), std::move(sign_protected),
      std::move(array[2].GetBytestring()), std::move(*signature));
}

// Builds the payload for a ReleaseToken, which is a COSE_Encrypt0 object
// encoded as a bstr. See also RFC 9052 section 5.2.
std::vector<uint8_t> BuildReleaseTokenPayload(const ReleaseToken& token) {
  cbor::Value::ArrayValue array_value;
  array_value.emplace_back(BuildProtectedHeader(
      token.encryption_algorithm, token.src_state, token.dst_state));

  cbor::Value::MapValue unprotected_header;
  if (token.encryption_key_id) {
    unprotected_header.emplace(CoseHeaderParameter::kHdrKid,
                               base::as_byte_span(*token.encryption_key_id));
  }
  if (token.encapped_key) {
    unprotected_header.emplace(CoseHeaderParameter::kEncapsulatedKey,
                               base::as_byte_span(*token.encapped_key));
  }
  array_value.emplace_back(std::move(unprotected_header));
  array_value.emplace_back(base::as_byte_span(token.encrypted_payload));
  std::optional<std::vector<uint8_t>> encoded_array =
      cbor::Writer::Write(array_value);
  if (!encoded_array) {
    return {};
  }
  return *std::move(encoded_array);
}

// Builds a Enc_structure object for a COSE_Encrypt0 structure.
// See RFC 9052 section 5.3 for the contents of the Enc_structure.
std::string BuildEncStructure(std::vector<uint8_t> protected_header,
                              absl::string_view aad) {
  cbor::Value::ArrayValue enc_structure;
  enc_structure.emplace_back("Encrypt0");
  enc_structure.emplace_back(std::move(protected_header));
  enc_structure.emplace_back(base::as_byte_span(aad));
  auto result = cbor::Writer::Write(enc_structure);
  if (!result) {
    return {};
  }
  return std::string(result->begin(), result->end());
}

// Parses a serialized ReleaseToken payload and updated the ReleaseToken.
absl::StatusOr<
    std::tuple<std::vector<uint8_t>, cbor::Value, std::vector<uint8_t>>>
ParseCoseEncrypt0(const std::vector<uint8_t>& encoded) {
  std::optional<cbor::Value> value =
      cbor::Reader::Read(std::vector<uint8_t>(encoded.begin(), encoded.end()));
  if (!value || !value->is_array()) {
    return absl::InvalidArgumentError("COSE_Sign is invalid");
  }

  const cbor::Value::ArrayValue& array = value->GetArray();
  if (array.size() != 3) {
    return absl::InvalidArgumentError(
        "COSE_Encrypt0 is invalid: not an array of size 3.");
  }

  if (!array[0].is_bytestring() || !array[1].is_map() ||
      !array[2].is_bytestring()) {
    return absl::InvalidArgumentError(
        "COSE_Encrypt0 is invalid: wrong element types.");
  }

  return std::make_tuple(array[0].GetBytestring(), array[1].Clone(),
                         array[2].GetBytestring());
}

}  // namespace

absl::StatusOr<OkpKey> OkpKey::Decode(absl::string_view encoded) {
  std::optional<cbor::Value> encoded_value =
      cbor::Reader::Read(std::vector<uint8_t>(encoded.begin(), encoded.end()));
  if (!encoded_value || !encoded_value->is_map()) {
    return absl::InvalidArgumentError("okpkey is invalid");
  }

  std::optional<int64_t> kty;
  OkpKey okp_key;
  const cbor::Value::MapValue& map = encoded_value->GetMap();
  for (const auto& [key, value] : map) {
    if (!key.is_integer()) {
      continue;
    }
    switch (key.GetInteger()) {
      case CoseKeyParameter::kKty:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported kty type ", value.type()));
        }
        kty = value.GetInteger();
        break;

      case CoseKeyParameter::kKid:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported kid type ", value.type()));
        }
        okp_key.key_id = value.GetBytestringAsString();
        break;

      case CoseKeyParameter::kAlg:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported alg type ", value.type()));
        }
        okp_key.algorithm = value.GetInteger();
        break;

      case CoseKeyParameter::kKeyOps:
        if (!value.is_array()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported key_ops type ", value.type()));
        }
        for (const cbor::Value& op : value.GetArray()) {
          if (!op.is_integer()) {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported key_ops entry type", op.type()));
          }
          okp_key.key_ops.push_back(op.GetInteger());
        }
        break;

      case CoseKeyParameter::kOkpCrv:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported curve type ", value.type()));
        }
        okp_key.curve = value.GetInteger();
        break;

      case CoseKeyParameter::kOkpX:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported x type ", value.type()));
        }
        okp_key.x = value.GetBytestringAsString();
        break;

      case CoseKeyParameter::kOkpD:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported d type ", value.type()));
        }
        okp_key.d = value.GetBytestringAsString();
        break;

      default:
        break;
    }
  }

  if (!kty.has_value() || *kty != CoseKeyType::kOkp) {
    return absl::InvalidArgumentError("missing or wrong Cose_Key type");
  }
  return okp_key;
}

absl::StatusOr<std::string> OkpKey::Encode() const {
  // Generate a map containing the parameters that are set.
  cbor::Value::MapValue map;
  map.emplace(CoseKeyParameter::kKty, CoseKeyType::kOkp);
  if (!key_id.empty()) {
    map.emplace(CoseKeyParameter::kKid, base::as_byte_span(key_id));
  }
  if (algorithm) {
    map.emplace(CoseKeyParameter::kAlg, *algorithm);
  }
  if (!key_ops.empty()) {
    cbor::Value::ArrayValue array;
    for (int64_t key_op : key_ops) {
      array.emplace_back(key_op);
    }
    map.emplace(CoseKeyParameter::kKeyOps, std::move(array));
  }
  if (curve) {
    map.emplace(CoseKeyParameter::kOkpCrv, *curve);
  }
  if (!x.empty()) {
    map.emplace(CoseKeyParameter::kOkpX, base::as_byte_span(x));
  }
  if (!d.empty()) {
    map.emplace(CoseKeyParameter::kOkpD, base::as_byte_span(d));
  }
  std::optional<std::vector<uint8_t>> encoded_key =
      cbor::Writer::Write(map);
  if (!encoded_key) {
    return absl::InternalError("failed to encode OkpKey");
  }
  return std::string(encoded_key->begin(), encoded_key->end());
}

absl::StatusOr<Ec2Key> Ec2Key::Decode(absl::string_view encoded) {
  std::optional<cbor::Value> item =
      cbor::Reader::Read(std::vector<uint8_t>(encoded.begin(), encoded.end()));
  if (!item || !item->is_map()) {
    return absl::InvalidArgumentError("Ec2Key is invalid");
  }

  // Process the parameters map.
  std::optional<uint64_t> kty;
  Ec2Key ec2_key;
  for (const auto& [key, value] : item->GetMap()) {
    if (!key.is_integer()) {
      continue;  // Ignore other key types.
    }
    switch (key.GetInteger()) {
      case CoseKeyParameter::kKty:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported kty type ", value.type()));
        }
        kty = value.GetInteger();
        break;

      case CoseKeyParameter::kKid:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported kid type ", value.type()));
        }
        ec2_key.key_id = value.GetBytestringAsString();
        break;

      case CoseKeyParameter::kAlg:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported alg type ", value.type()));
        }
        ec2_key.algorithm = value.GetInteger();
        break;

      case CoseKeyParameter::kKeyOps:
        if (!value.is_array()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported key_ops type ", value.type()));
        }
        for (const auto& entry : value.GetArray()) {
          if (!entry.is_integer()) {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported key_ops entry type", entry.type()));
          }
          ec2_key.key_ops.push_back(entry.GetInteger());
        }
        break;

      case CoseKeyParameter::kEc2Crv:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported curve type ", value.type()));
        }
        ec2_key.curve = value.GetInteger();
        break;

      case CoseKeyParameter::kEc2X:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported x type ", value.type()));
        }
        ec2_key.x = value.GetBytestringAsString();
        break;

      case CoseKeyParameter::kEc2Y:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported y type ", value.type()));
        }
        ec2_key.y = value.GetBytestringAsString();
        break;

      case CoseKeyParameter::kEc2D:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported d type ", value.type()));
        }
        ec2_key.d = value.GetBytestringAsString();
        break;

      default:
        break;
    }
  }

  if (!kty.has_value() || *kty != CoseKeyType::kEc2) {
    return absl::InvalidArgumentError("missing or wrong Cose_Key type");
  }
  return ec2_key;
}

absl::StatusOr<std::string> Ec2Key::Encode() const {
  // Generate a map containing the parameters that are set.
  cbor::Value::MapValue map;
  map.emplace(CoseKeyParameter::kKty, CoseKeyType::kEc2);
  if (!key_id.empty()) {
    map.emplace(CoseKeyParameter::kKid, base::as_byte_span(key_id));
  }
  if (algorithm) {
    map.emplace(CoseKeyParameter::kAlg, *algorithm);
  }
  if (!key_ops.empty()) {
    cbor::Value::ArrayValue array;
    for (int64_t key_op : key_ops) {
      array.emplace_back(key_op);
    }
    map.emplace(CoseKeyParameter::kKeyOps, std::move(array));
  }
  if (curve) {
    map.emplace(CoseKeyParameter::kEc2Crv, *curve);
  }
  if (!x.empty()) {
    map.emplace(CoseKeyParameter::kEc2X, base::as_byte_span(x));
  }
  if (!y.empty()) {
    map.emplace(CoseKeyParameter::kEc2Y, base::as_byte_span(y));
  }
  if (!d.empty()) {
    map.emplace(CoseKeyParameter::kEc2D, base::as_byte_span(d));
  }

  std::optional<std::vector<uint8_t>> encoded_key =
      cbor::Writer::Write(map);
  if (!encoded_key) {
    return absl::InternalError("failed to encode Ec2Key");
  }
  return std::string(encoded_key->begin(), encoded_key->end());
}

absl::StatusOr<SymmetricKey> SymmetricKey::Decode(absl::string_view encoded) {
  std::optional<cbor::Value> symmetric_key_value =
      cbor::Reader::Read(std::vector<uint8_t>(encoded.begin(), encoded.end()));
  if (!symmetric_key_value || !symmetric_key_value->is_map()) {
    return absl::InvalidArgumentError("symmetric key is invalid");
  }

  std::optional<int64_t> kty;
  SymmetricKey symmetric_key;
  const cbor::Value::MapValue& map = symmetric_key_value->GetMap();
  for (const auto& [key, value] : map) {
    if (!key.is_integer()) {
      continue;
    }
    switch (key.GetInteger()) {
      case CoseKeyParameter::kKty:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported kty type ", value.type()));
        }
        kty = value.GetInteger();
        break;

      case CoseKeyParameter::kAlg:
        if (!value.is_integer()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported alg type ", value.type()));
        }
        symmetric_key.algorithm = value.GetInteger();
        break;

      case CoseKeyParameter::kKeyOps:
        if (!value.is_array()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported key_ops type ", value.type()));
        }
        for (const cbor::Value& op : value.GetArray()) {
          if (!op.is_integer()) {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported key_ops entry type", op.type()));
          }
          symmetric_key.key_ops.push_back(op.GetInteger());
        }
        break;

      case CoseKeyParameter::kSymmetricK:
        if (!value.is_bytestring()) {
          return absl::InvalidArgumentError(
              absl::StrCat("unsupported k type ", value.type()));
        }
        symmetric_key.k = value.GetBytestringAsString();
        break;

      default:
        break;
    }
  }

  if (!kty.has_value() || *kty != CoseKeyType::kSymmetric) {
    return absl::InvalidArgumentError("missing or wrong Cose_Key type");
  }
  return symmetric_key;
}

template <typename T>
absl::StatusOr<std::string>
cose_internal::BaseCwt<T>::BuildSigStructureForSigning(
    absl::string_view aad) const {
  std::vector<uint8_t> protected_header =
      BuildProtectedHeader(algorithm, /*src_state=*/std::nullopt,
                           /*dst_state=*/std::nullopt);
  ABSL_ASSIGN_OR_RETURN(std::vector<uint8_t> payload, BuildCwtPayload(*this));
  return BuildSigStructure(std::move(protected_header), std::nullopt, aad,
                           std::move(payload));
}

template <typename T>
absl::StatusOr<std::string>
cose_internal::BaseCwt<T>::GetSigStructureForVerifying(
    absl::string_view encoded,
    absl::string_view aad) {
  std::vector<uint8_t> body_protected, payload;
  std::optional<std::vector<uint8_t>> sign_protected;
  ABSL_ASSIGN_OR_RETURN(
      std::tie(body_protected, sign_protected, payload, std::ignore),
      ParseCoseSign(encoded));
  return BuildSigStructure(std::move(body_protected), std::move(sign_protected),
                           aad, std::move(payload));
}

template <typename T>
absl::StatusOr<cose_internal::BaseCwt<T>> cose_internal::BaseCwt<T>::Decode(
    absl::string_view encoded) {
  std::vector<uint8_t> body_protected, payload, signature;
  std::optional<std::vector<uint8_t>> sign_protected;
  ABSL_ASSIGN_OR_RETURN(
      std::tie(body_protected, sign_protected, payload, signature),
      ParseCoseSign(encoded));
  cose_internal::BaseCwt<T> cwt;
  // When decoding a COSE_Sign structure, information will be in the signer
  // protected header instead of the body protected header.
  ABSL_RETURN_IF_ERROR(ParseProtectedHeader(
      sign_protected ? *sign_protected : body_protected, &cwt.algorithm,
      /*src_state=*/nullptr,
      /*dst_state=*/nullptr));
  ABSL_RETURN_IF_ERROR(ParseCwtPayload(payload, cwt));
  cwt.signature = std::string(signature.begin(), signature.end());
  return cwt;
}

template <typename T>
absl::StatusOr<std::string> cose_internal::BaseCwt<T>::Encode() const {
  // See RFC 9052 section 4.2 for the contents of the COSE_Sign1 structure.
  cbor::Value::ArrayValue array;
  array.emplace_back(BuildProtectedHeader(algorithm, /*src_state=*/std::nullopt,
                                          /*dst_state=*/std::nullopt));
  array.emplace_back(cbor::Value::MapValue());  // unprotected header
  ABSL_ASSIGN_OR_RETURN(std::vector<uint8_t> payload, BuildCwtPayload(*this));
  array.emplace_back(std::move(payload));
  array.emplace_back(base::as_byte_span(signature));
  std::optional<std::vector<uint8_t>> encoded_array =
      cbor::Writer::Write(array);
  if (!encoded_array) {
    return absl::InternalError("failed to encode OkpCwt");
  }
  return std::string(encoded_array->begin(), encoded_array->end());
}

absl::StatusOr<std::string> ReleaseToken::BuildEncStructureForEncrypting(
    absl::string_view aad) const {
  std::vector<uint8_t> protected_header =
      BuildProtectedHeader(encryption_algorithm, src_state, dst_state);
  return BuildEncStructure(std::move(protected_header), aad);
}

absl::StatusOr<std::string> ReleaseToken::GetEncStructureForDecrypting(
    absl::string_view encoded,
    absl::string_view aad) {
  std::vector<uint8_t> payload;
  ABSL_ASSIGN_OR_RETURN(std::tie(std::ignore, std::ignore, payload, std::ignore),
                        ParseCoseSign(encoded));
  std::vector<uint8_t> protected_header;
  ABSL_ASSIGN_OR_RETURN(std::tie(protected_header, std::ignore, std::ignore),
                        ParseCoseEncrypt0(payload));
  return BuildEncStructure(std::move(protected_header), aad);
}

absl::StatusOr<std::string> ReleaseToken::BuildSigStructureForSigning(
    absl::string_view aad) const {
  std::vector<uint8_t> protected_header =
      BuildProtectedHeader(signing_algorithm, /*src_state=*/std::nullopt,
                           /*dst_state=*/std::nullopt);
  std::vector<uint8_t> payload = BuildReleaseTokenPayload(*this);
  return BuildSigStructure(std::move(protected_header), std::nullopt, aad,
                           std::move(payload));
}

absl::StatusOr<std::string> ReleaseToken::GetSigStructureForVerifying(
    absl::string_view encoded,
    absl::string_view aad) {
  // Like a CWT, a ReleaseToken is also a COSE_Sign1 object, so the
  // Sig_structure is the same.
  return OkpCwt::GetSigStructureForVerifying(encoded, aad);
}

absl::StatusOr<ReleaseToken> ReleaseToken::Decode(absl::string_view encoded) {
  ReleaseToken token;

  // Parse the outer COSE_Sign1 structure.
  std::vector<uint8_t> protected_header_sign, signature;
  std::optional<std::vector<uint8_t>> payload_sign;
  ABSL_ASSIGN_OR_RETURN(
      std::tie(protected_header_sign, std::ignore, payload_sign, signature),
      ParseCoseSign(encoded));

  if (!payload_sign) {
    return absl::InternalError(
        "empty payload sign when decoding release token");
  }

  ABSL_RETURN_IF_ERROR(
      ParseProtectedHeader(protected_header_sign, &token.signing_algorithm,
                           /*src_state=*/nullptr, /*dst_state=*/nullptr));
  token.signature = std::string(signature.begin(), signature.end());

  // Parse the inner COSE_Encrypt0 structure.
  ABSL_ASSIGN_OR_RETURN(
      (auto [protected_header_encrypt, unprotected_header, encrypted_payload]),
      ParseCoseEncrypt0(*payload_sign));

  ABSL_RETURN_IF_ERROR(ParseProtectedHeader(protected_header_encrypt,
                                            &token.encryption_algorithm,
                                            &token.src_state, &token.dst_state));
  token.encrypted_payload =
      std::string(encrypted_payload.begin(), encrypted_payload.end());

  // Process the COSE_Encrypt0 unprotected header.
  if (unprotected_header.is_map()) {
    for (const auto& [key, value] : unprotected_header.GetMap()) {
      if (!key.is_integer()) {
        continue;  // Ignore other key types.
      }
      switch (key.GetInteger()) {
        case CoseHeaderParameter::kHdrKid:
          if (!value.is_bytestring()) {
            return absl::InvalidArgumentError(
                absl::StrCat("unsupported kid type ", value.type()));
          }
          token.encryption_key_id = value.GetBytestringAsString();
          break;

        case CoseHeaderParameter::kEncapsulatedKey:
          if (!value.is_bytestring()) {
            return absl::InvalidArgumentError(absl::StrCat(
                "unsupported encapsulated key type ", value.type()));
          }
          token.encapped_key = value.GetBytestringAsString();
          break;

        default:
          break;
      }
    }
  }
  return token;
}

absl::StatusOr<std::string> ReleaseToken::Encode() const {
  // See RFC 9052 section 4.2 for the contents of the COSE_Sign1 structure.
  cbor::Value::ArrayValue array;
  array.emplace_back(BuildProtectedHeader(signing_algorithm,
                                          /*src_state=*/std::nullopt,
                                          /*dst_state=*/std::nullopt));
  array.emplace_back(cbor::Value::MapValue());  // unprotected header
  array.emplace_back(BuildReleaseTokenPayload(*this));
  array.emplace_back(base::as_byte_span(signature));
  std::optional<std::vector<uint8_t>> encoded_array =
      cbor::Writer::Write(array);
  if (!encoded_array) {
    return absl::InternalError("failed to build release token");
  }
  return std::string(encoded_array->begin(), encoded_array->end());
}

template struct cose_internal::BaseCwt<OkpKey>;
template struct cose_internal::BaseCwt<Ec2Key>;

// Encodes an integer as a CBOR integer, using the deterministic CBOR format
// (RFC 8994 Section 4.2.1). Not all ranges are currently supported.
static absl::Status EncodeInt(int64_t value, std::string& output) {
  if (value > 0x17 || value < -0x0100000000) {
    return absl::UnimplementedError("unsupported int range");
  }
  if (value >= 0) {
    output.push_back(value);  // inlined unsigned int
  } else {
    uint64_t n = -1 - value;
    if (n <= 0x17) {
      output.push_back(0x20 + n);  // inlined negative int
    } else if (n <= 0xff) {
      output.push_back(0x38);  // 1-byte negative int
      output.push_back(n);
    } else if (n <= 0xffff) {
      output.push_back(0x39);  // 2-byte negative int
      output.push_back((n >> 8) & 0xff);
      output.push_back(n & 0xff);
    } else {
      output.push_back(0x3a);  // 4-byte negative int
      output.push_back((n >> 24) & 0xff);
      output.push_back((n >> 16) & 0xff);
      output.push_back((n >> 8) & 0xff);
      output.push_back(n & 0xff);
    }
  }
  return absl::OkStatus();
}

// SymmetricKey encoding is hand-implemented to allow MessageEncryptor to
// function without a dependency on CBOR. See RFC 8949 for the encoding format.
absl::StatusOr<std::string> SymmetricKey::Encode() const {
  std::string output;
  output.reserve(30);  // Expected size with one key_op and a 128-bit key.
  int num_entries = 1 + algorithm.has_value() + !key_ops.empty() + !k.empty();
  output.push_back(0xa0 + num_entries);  // Map with num_entries elements.

  // Add the key type (kty) entry to the map.
  output.push_back(0x01);  // kty (1)
  output.push_back(0x04);  // symmetric (4)

  // Add the algorithm entry to the map if it is set.
  if (algorithm) {
    output.push_back(0x03);  // alg (3)
    ABSL_RETURN_IF_ERROR(EncodeInt(*algorithm, output));
  }

  // Add the key_ops entry to the map if it is non-empty.
  if (!key_ops.empty()) {
    // Since there shouldn't be many key_ops, don't both supporting larger
    // arrays, which use a different encoding.
    if (key_ops.size() > 0x17) {
      return absl::UnimplementedError("too many key_ops");
    }
    output.push_back(0x04);                   // key_ops (4)
    output.push_back(0x80 + key_ops.size());  // array with size key_ops.size()
    for (int64_t key_op : key_ops) {
      ABSL_RETURN_IF_ERROR(EncodeInt(key_op, output));
    }
  }

  // Add the key material entry to the map if it is non-empty.
  if (!k.empty()) {
    // All keys are currently 16 bytes or less; don't bother supporting larger
    // keys, which use a different encoding.
    if (k.size() > 0x17) {
      return absl::UnimplementedError("k is too large");
    }
    output.push_back(0x20);             // k (-1)
    output.push_back(0x40 + k.size());  // bstr with size k.size()
    absl::StrAppend(&output, k);
  }
  return output;
}

}  // namespace fcp::confidential_compute
