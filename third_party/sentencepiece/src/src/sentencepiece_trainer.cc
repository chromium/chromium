// Copyright 2018 Google Inc.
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
// limitations under the License.!

#include "sentencepiece_trainer.h"

#include <string>
#include <vector>

#include "absl/log/absl_check.h"
#include "absl/log/absl_log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "builder.h"
#include "normalizer.h"
#include "ret_check.h"
#include "sentencepiece.pb.h"
#include "sentencepiece_model.pb.h"
#include "spec_parser.h"
#include "trainer_factory.h"
#include "util.h"

namespace sentencepiece {
namespace {
static constexpr char kDefaultNormalizerName[] = "nmt_nfkc";
static constexpr char kSerializedNormalizerSpecKey[] =
    "_serialized_normalizer_spec";

static constexpr const char* kNormalizerKeys[] = {
    "normalization_rule_name", "normalization_rule_tsv",   "add_dummy_prefix",
    "escape_whitespaces",      "remove_extra_whitespaces", "name",
    "precompiled_charsmap",
};

bool ContainsNormalizerKeys(
    const std::unordered_map<std::string, std::string>& kwargs,
    std::string* conflicting_key) {
  for (const char* key : kNormalizerKeys) {
    if (kwargs.find(key) != kwargs.end()) {
      if (conflicting_key) {
        *conflicting_key = key;
      }
      return true;
    }
  }
  return false;
}
}  // namespace

struct TrainerComponents::Impl {
  TrainerSpec trainer_spec;
  NormalizerSpec normalizer_spec;
  NormalizerSpec denormalizer_spec;
};

TrainerComponents::TrainerComponents() : impl_(std::make_unique<Impl>()) {}

TrainerComponents::~TrainerComponents() = default;

TrainerComponents::TrainerComponents(const TrainerComponents& other)
    : sentence_iterator(other.sentence_iterator),
      pretokenizer(other.pretokenizer),
      allow_inconsistent_pretokenization(
          other.allow_inconsistent_pretokenization),
      impl_(other.impl_ ? std::make_unique<Impl>(*other.impl_)
                        : std::make_unique<Impl>()) {}

TrainerComponents::TrainerComponents(TrainerComponents&& other) noexcept =
    default;

TrainerComponents& TrainerComponents::operator=(
    const TrainerComponents& other) {
  if (this != &other) {
    if (other.impl_) {
      if (!impl_) impl_ = std::make_unique<Impl>();
      *impl_ = *other.impl_;
    } else {
      impl_ = std::make_unique<Impl>();
    }
    sentence_iterator = other.sentence_iterator;
    pretokenizer = other.pretokenizer;
    allow_inconsistent_pretokenization =
        other.allow_inconsistent_pretokenization;
  }
  return *this;
}

TrainerComponents& TrainerComponents::operator=(
    TrainerComponents&& other) noexcept = default;

TrainerSpec* TrainerComponents::mutable_trainer_spec() {
  return &impl_->trainer_spec;
}

const TrainerSpec& TrainerComponents::trainer_spec() const {
  return impl_->trainer_spec;
}

NormalizerSpec* TrainerComponents::mutable_normalizer_spec() {
  return &impl_->normalizer_spec;
}

const NormalizerSpec& TrainerComponents::normalizer_spec() const {
  return impl_->normalizer_spec;
}

NormalizerSpec* TrainerComponents::mutable_denormalizer_spec() {
  return &impl_->denormalizer_spec;
}

const NormalizerSpec& TrainerComponents::denormalizer_spec() const {
  return impl_->denormalizer_spec;
}

// static
absl::Status SentencePieceTrainer::Train(const TrainerComponents& components,
                                         std::string* serialized_model_proto) {
  auto copied_normalizer_spec = components.normalizer_spec();
  ABSL_RETURN_IF_ERROR(PopulateNormalizerSpec(&copied_normalizer_spec, false));
  auto copied_denormalizer_spec = components.denormalizer_spec();
  ABSL_RETURN_IF_ERROR(PopulateNormalizerSpec(&copied_denormalizer_spec, true));
  auto trainer =
      TrainerFactory::Create(components.trainer_spec(), copied_normalizer_spec,
                             copied_denormalizer_spec);
  std::string info =
      absl::StrCat(PrintProto(components.trainer_spec(), "trainer_spec"),
                   PrintProto(copied_normalizer_spec, "normalizer_spec"));
  if (!copied_denormalizer_spec.precompiled_charsmap().empty()) {
    info += PrintProto(copied_denormalizer_spec, "denormalizer_spec");
  } else {
    info += "denormalizer_spec {}";
  }

  ABSL_LOG(INFO) << "Starts training with : \n" << info;

  if (serialized_model_proto) {
    ModelProto model_proto;
    ABSL_RETURN_IF_ERROR(trainer->Train(components, &model_proto));
    *serialized_model_proto = model_proto.SerializeAsString();
  } else {
    ABSL_RETURN_IF_ERROR(trainer->Train(components, nullptr));
  }

  return absl::OkStatus();
}

// static
absl::Status SentencePieceTrainer::Train(absl::string_view args,
                                         const TrainerComponents& components,
                                         std::string* serialized_model_proto) {
  ABSL_LOG(INFO) << "Running command: " << args.data();
  TrainerComponents copied_components = components;
  ABSL_RETURN_IF_ERROR(MergeSpecsFromArgs(args, &copied_components));
  return Train(copied_components, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(
    const std::unordered_map<std::string, std::string>& kwargs,
    const TrainerComponents& components, std::string* serialized_model_proto) {
  TrainerComponents copied_components = components;
  ABSL_RETURN_IF_ERROR(MergeSpecsFromArgs(kwargs, &copied_components));
  return Train(copied_components, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(const TrainerSpec& trainer_spec,
                                         SentenceIterator* sentence_iterator,
                                         std::string* serialized_model_proto) {
  TrainerComponents components;
  *components.mutable_trainer_spec() = trainer_spec;
  components.sentence_iterator = sentence_iterator;
  return Train(components, serialized_model_proto);
}

absl::Status SentencePieceTrainer::Train(const TrainerSpec& trainer_spec,
                                         const NormalizerSpec& normalizer_spec,
                                         SentenceIterator* sentence_iterator,
                                         std::string* serialized_model_proto) {
  TrainerComponents components;
  *components.mutable_trainer_spec() = trainer_spec;
  *components.mutable_normalizer_spec() = normalizer_spec;
  components.sentence_iterator = sentence_iterator;
  return Train(components, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(
    const TrainerSpec& trainer_spec, const NormalizerSpec& normalizer_spec,
    const NormalizerSpec& denormalizer_spec,
    SentenceIterator* sentence_iterator, std::string* serialized_model_proto) {
  TrainerComponents components;
  *components.mutable_trainer_spec() = trainer_spec;
  *components.mutable_normalizer_spec() = normalizer_spec;
  *components.mutable_denormalizer_spec() = denormalizer_spec;
  components.sentence_iterator = sentence_iterator;
  return Train(components, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(absl::string_view args,
                                         SentenceIterator* sentence_iterator,
                                         std::string* serialized_model_proto) {
  TrainerComponents components;
  components.sentence_iterator = sentence_iterator;
  return Train(args, components, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(
    const std::unordered_map<std::string, std::string>& kwargs,
    SentenceIterator* sentence_iterator, std::string* serialized_model_proto) {
  TrainerComponents components;
  components.sentence_iterator = sentence_iterator;
  return Train(kwargs, components, serialized_model_proto);
}

// static
NormalizerSpec SentencePieceTrainer::GetNormalizerSpec(absl::string_view name) {
  NormalizerSpec spec;
  spec.set_name(name.data(), name.size());
  ABSL_CHECK_OK(normalizer::Builder::GetPrecompiledCharsMap(
      spec.name(), spec.mutable_precompiled_charsmap()));
  return spec;
}

// static
absl::Status SentencePieceTrainer::MergeSpecsFromArgs(
    absl::string_view args, TrainerSpec* trainer_spec,
    NormalizerSpec* normalizer_spec, NormalizerSpec* denormalizer_spec) {
  RET_CHECK(trainer_spec) << "`trainer_spec` must not be null.";
  RET_CHECK(normalizer_spec) << "`normalizer_spec` must not be null.";
  RET_CHECK(denormalizer_spec) << "`denormalizer_spec` must not be null.";

  if (args.empty()) return absl::OkStatus();

  std::unordered_map<std::string, std::string> kwargs;
  for (auto arg : absl::StrSplit(args, " ")) {
    absl::ConsumePrefix(&arg, "--");
    std::string key, value;
    const auto pos = arg.find('=');
    if (pos == absl::string_view::npos) {
      key = std::string(arg);
    } else {
      key = std::string(arg.substr(0, pos));
      value = std::string(arg.substr(pos + 1));
    }
    kwargs.emplace(key, value);
  }

  return MergeSpecsFromArgs(kwargs, trainer_spec, normalizer_spec,
                            denormalizer_spec);
}

// static
absl::Status SentencePieceTrainer::MergeSpecsFromArgs(
    const std::unordered_map<std::string, std::string>& kwargs,
    TrainerSpec* trainer_spec, NormalizerSpec* normalizer_spec,
    NormalizerSpec* denormalizer_spec) {
  RET_CHECK(trainer_spec) << "`trainer_spec` must not be null.";
  RET_CHECK(normalizer_spec) << "`normalizer_spec` must not be null.";
  RET_CHECK(denormalizer_spec) << "`denormalizer_spec` must not be null.";

  const auto it_spec = kwargs.find(kSerializedNormalizerSpecKey);
  const bool has_serialized_normalizer = (it_spec != kwargs.end());

  if (has_serialized_normalizer) {
    std::string conflicting_key;
    if (ContainsNormalizerKeys(kwargs, &conflicting_key)) {
      return absl::InvalidArgumentError(
          absl::StrCat("Cannot specify both ", kSerializedNormalizerSpecKey,
                       " and normalizer-specific argument: ", conflicting_key));
    }
  }

  // 1. Process serialized normalizer FIRST to load the base specs.
  // This is used by the Python module to support the 'normalizer' parameter.
  if (it_spec != kwargs.end()) {
    sentencepiece::NormalizerSpec spec;
    RET_CHECK(spec.ParseFromString(it_spec->second))
        << "Failed to parse " << kSerializedNormalizerSpecKey << ".";
    *normalizer_spec = spec;
  }

  for (const auto& [key, value] : kwargs) {
    if (key == kSerializedNormalizerSpecKey) {
      continue;
    }
    // Exceptions.
    if (key == "normalization_rule_name") {
      normalizer_spec->set_name(value);
      continue;
    } else if (key == "denormalization_rule_tsv") {
      denormalizer_spec->set_normalization_rule_tsv(value);
      denormalizer_spec->set_add_dummy_prefix(false);
      denormalizer_spec->set_remove_extra_whitespaces(false);
      denormalizer_spec->set_escape_whitespaces(false);
      continue;
    } else if (key == "minloglevel") {
      int v = 0;
      RET_CHECK(absl::SimpleAtoi(value, &v));
      SetMinLogLevel(v);
      continue;
    }

    const auto status_train = SetProtoField(key, value, trainer_spec);
    if (status_train.ok()) continue;
    if (!absl::IsNotFound(status_train)) return status_train;

    const auto status_norm = SetProtoField(key, value, normalizer_spec);
    if (status_norm.ok()) continue;
    if (!absl::IsNotFound(status_norm)) return status_norm;

    // Not found both in trainer_spec and normalizer_spec.
    if (absl::IsNotFound(status_train) && absl::IsNotFound(status_norm)) {
      return status_train;
    }
  }

  return absl::OkStatus();
}

// static
absl::Status SentencePieceTrainer::MergeSpecsFromArgs(
    const std::unordered_map<std::string, std::string>& kwargs,
    TrainerComponents* components) {
  RET_CHECK(components) << "`components` must not be null.";
  return MergeSpecsFromArgs(kwargs, components->mutable_trainer_spec(),
                            components->mutable_normalizer_spec(),
                            components->mutable_denormalizer_spec());
}

// static
absl::Status SentencePieceTrainer::MergeSpecsFromArgs(
    absl::string_view args, TrainerComponents* components) {
  RET_CHECK(components) << "`components` must not be null.";
  return MergeSpecsFromArgs(args, components->mutable_trainer_spec(),
                            components->mutable_normalizer_spec(),
                            components->mutable_denormalizer_spec());
}

namespace {
class VectorSentenceIterator : public SentenceIterator {
 public:
  explicit VectorSentenceIterator(const std::vector<std::string>& values)
      : iter_(values.begin()), end_(values.end()) {}
  virtual ~VectorSentenceIterator() {}
  virtual bool done() const { return iter_ == end_; }
  void Next() override { ++iter_; }
  const std::string& value() const override { return *iter_; }
  absl::Status status() const override { return absl::OkStatus(); }

 private:
  std::vector<std::string>::const_iterator iter_;
  std::vector<std::string>::const_iterator end_;
};
}  // namespace

// static
absl::Status SentencePieceTrainer::Train(
    absl::string_view args, const std::vector<std::string>& sentences,
    std::string* serialized_model_proto) {
  VectorSentenceIterator iter(sentences);
  return Train(args, &iter, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::Train(
    const std::unordered_map<std::string, std::string>& kwargs,
    const std::vector<std::string>& sentences,
    std::string* serialized_model_proto) {
  VectorSentenceIterator iter(sentences);
  return Train(kwargs, &iter, serialized_model_proto);
}

// static
absl::Status SentencePieceTrainer::PopulateNormalizerSpec(
    NormalizerSpec* normalizer_spec, bool is_denormalizer) {
  RET_CHECK(normalizer_spec);

  if (!normalizer_spec->normalization_rule_tsv().empty()) {
    RET_CHECK(normalizer_spec->precompiled_charsmap().empty())
        << "precompiled_charsmap is already defined.";
    normalizer::Builder::CharsMap chars_map;
    ABSL_RETURN_IF_ERROR(normalizer::Builder::LoadCharsMap(
        normalizer_spec->normalization_rule_tsv(), &chars_map));
    ABSL_RETURN_IF_ERROR(normalizer::Builder::CompileCharsMap(
        chars_map, normalizer_spec->mutable_precompiled_charsmap()));
    normalizer_spec->set_name("user_defined");
  } else if (!is_denormalizer) {
    if (normalizer_spec->name().empty()) {
      normalizer_spec->set_name(kDefaultNormalizerName);
    }
    if (normalizer_spec->precompiled_charsmap().empty()) {
      ABSL_RETURN_IF_ERROR(normalizer::Builder::GetPrecompiledCharsMap(
          normalizer_spec->name(),
          normalizer_spec->mutable_precompiled_charsmap()));
    }
  }

  return absl::OkStatus();
}

// static
absl::Status SentencePieceTrainer::PopulateModelTypeFromString(
    absl::string_view type, TrainerSpec* spec) {
  static const std::unordered_map<std::string, TrainerSpec::ModelType>
      kModelTypeMap = {{"unigram", TrainerSpec::UNIGRAM},
                       {"bpe", TrainerSpec::BPE},
                       {"word", TrainerSpec::WORD},
                       {"char", TrainerSpec::CHAR}};
  const auto it = kModelTypeMap.find(absl::AsciiStrToLower(type));
  if (it != kModelTypeMap.end()) {
    spec->set_model_type(it->second);
    return absl::OkStatus();
  }

  return absl::StatusBuilder(absl::StatusCode::kInternal)
         << "\"" << type << "\" is not found in TrainerSpec";
}

SentencePieceNormalizer::SentencePieceNormalizer()
    : normalizer_spec_(std::make_unique<NormalizerSpec>()) {}
SentencePieceNormalizer::~SentencePieceNormalizer() {}

absl::Status SentencePieceNormalizer::Load(
    std::unique_ptr<ModelProto> model_proto) {
  RET_CHECK(model_proto) << "model_proto is null";
  return Load(std::make_unique<NormalizerSpec>(model_proto->normalizer_spec()));
}

absl::Status SentencePieceNormalizer::Load(
    std::unique_ptr<NormalizerSpec> normalizer_spec) {
  RET_CHECK(normalizer_spec) << "normalizer_spec is null";
  normalizer_spec_ = std::move(normalizer_spec);
  normalizer_ = std::make_unique<normalizer::Normalizer>(*normalizer_spec_);
  RET_CHECK(normalizer_);
  return normalizer_->status();
}

absl::Status SentencePieceNormalizer::Load(absl::string_view filename) {
  auto model_proto = std::make_unique<ModelProto>();
  ABSL_RETURN_IF_ERROR(io::LoadModelProto(filename, model_proto.get()));
  return Load(std::move(model_proto));
}

absl::Status SentencePieceNormalizer::LoadFromSerializedProto(
    absl::string_view serialized) {
  auto model_proto = std::make_unique<ModelProto>();
  RET_CHECK(model_proto->ParseFromArray(serialized.data(), serialized.size()));
  return Load(std::move(model_proto));
}

absl::Status SentencePieceNormalizer::LoadFromSerializedNormalizerSpec(
    absl::string_view serialized) {
  auto spec = std::make_unique<NormalizerSpec>();
  RET_CHECK(spec->ParseFromArray(serialized.data(), serialized.size()));
  return Load(std::move(spec));
}

absl::Status SentencePieceNormalizer::LoadFromRuleTSV(
    absl::string_view filename) {
  auto spec = std::make_unique<NormalizerSpec>();
  spec->set_normalization_rule_tsv(filename.data(), filename.size());
  ABSL_RETURN_IF_ERROR(
      SentencePieceTrainer::PopulateNormalizerSpec(spec.get()));
  return Load(std::move(spec));
}

absl::Status SentencePieceNormalizer::LoadFromRuleName(absl::string_view name) {
  auto spec = std::make_unique<NormalizerSpec>();
  spec->set_name(name.data(), name.size());
  ABSL_RETURN_IF_ERROR(
      SentencePieceTrainer::PopulateNormalizerSpec(spec.get()));
  return Load(std::move(spec));
}

absl::Status SentencePieceNormalizer::LoadFromMap(
    absl::Span<const std::pair<std::string, std::string>> norm_map) {
  normalizer::Builder::CharsMap chars_map;
  for (const auto& [src, trg] : norm_map) {
    if (!string_util::IsStructurallyValid(src)) {
      return absl::InvalidArgumentError(
          absl::StrCat("Invalid UTF-8 sequence in source: ", src));
    }
    if (!string_util::IsStructurallyValid(trg)) {
      return absl::InvalidArgumentError(
          absl::StrCat("Invalid UTF-8 sequence in target: ", trg));
    }
    auto src_uni = string_util::UTF8ToUnicodeText(src);
    auto trg_uni = string_util::UTF8ToUnicodeText(trg);
    if (!chars_map.emplace(std::move(src_uni), std::move(trg_uni)).second) {
      return absl::InvalidArgumentError(
          absl::StrCat("Duplicate source string in map: ", src));
    }
  }
  std::string blob;
  ABSL_RETURN_IF_ERROR(normalizer::Builder::CompileCharsMap(chars_map, &blob));
  auto spec = std::make_unique<NormalizerSpec>();
  spec->set_precompiled_charsmap(blob);
  return Load(std::move(spec));
}

absl::Status SentencePieceNormalizer::Decompile(
    std::vector<std::pair<std::string, std::string>>* norm_map) const {
  RET_CHECK(normalizer_spec_);
  const auto& blob = normalizer_spec_->precompiled_charsmap();
  RET_CHECK(!blob.empty()) << "No precompiled charsmap found in model.";
  normalizer::Builder::CharsMap chars_map;
  ABSL_RETURN_IF_ERROR(
      normalizer::Builder::DecompileCharsMap(blob, &chars_map));
  norm_map->clear();
  for (const auto& [key, val] : chars_map) {
    std::string src = string_util::UnicodeTextToUTF8(key);
    std::string trg = string_util::UnicodeTextToUTF8(val);
    norm_map->emplace_back(std::move(src), std::move(trg));
  }
  return absl::OkStatus();
}

absl::Status SentencePieceNormalizer::Normalize(absl::string_view input,
                                                std::string* normalized) const {
  RET_CHECK(normalizer_);
  return normalizer_->Normalize(input, normalized, /*norm_to_orig=*/nullptr);
}

absl::Status SentencePieceNormalizer::Normalize(
    absl::string_view input, std::string* normalized,
    std::vector<size_t>* norm_to_orig) const {
  RET_CHECK(normalizer_);
  return normalizer_->Normalize(input, normalized, norm_to_orig);
}

std::string SentencePieceNormalizer::Normalize(absl::string_view input) const {
  std::string normalized;
  Normalize(input, &normalized).IgnoreError();
  return normalized;
}

NormalizerSpec* SentencePieceNormalizer::mutable_normalizer_spec() {
  return normalizer_spec_.get();
}

std::string SentencePieceNormalizer::serialized_model_proto() const {
  if (!normalizer_spec_) return "";
  ModelProto model_proto;
  *model_proto.mutable_normalizer_spec() = *normalizer_spec_;
  return model_proto.SerializeAsString();
}

std::string SentencePieceNormalizer::serialized_normalizer_spec() const {
  return normalizer_spec_ ? normalizer_spec_->SerializeAsString() : "";
}

void ConvertToUnicodeAlignment(absl::string_view orig, absl::string_view norm,
                               std::vector<size_t>* norm_to_orig) {
  if (norm_to_orig == nullptr) return;
  const auto orig_offsets = string_util::UTF8ToUnicodeOffsets(orig);
  const auto norm_offsets = string_util::UTF8ToUnicodeOffsets(norm);
  if (orig_offsets.empty() || norm_offsets.empty()) return;

  std::vector<size_t> result(norm_offsets.back() + 1, 0);
  for (size_t i = 0; i < norm_to_orig->size(); ++i) {
    if (i < norm_offsets.size() && (*norm_to_orig)[i] < orig_offsets.size()) {
      result[norm_offsets[i]] = orig_offsets[(*norm_to_orig)[i]];
    }
  }
  *norm_to_orig = std::move(result);
}

}  // namespace sentencepiece
