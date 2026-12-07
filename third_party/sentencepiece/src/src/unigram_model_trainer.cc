// Copyright 2016 Google Inc.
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

#include "unigram_model_trainer.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/flags/flag.h"
#include "absl/log/absl_check.h"
#include "absl/log/absl_log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "filesystem.h"
#include "libsais.h"
#include "ret_check.h"
#include "sentencepiece_trainer.h"
#include "trainer_interface.h"
#include "util.h"

namespace sentencepiece {
namespace unigram {
namespace {

double Digamma(double x) {
  double result = 0.0;
  for (; x < 7; ++x) result -= 1 / x;
  x -= 1.0 / 2.0;
  const double xx = 1.0 / x;
  const double xx2 = xx * xx;
  const double xx4 = xx2 * xx2;
  result += std::log(x) + (1.0 / 24.0) * xx2 - (7.0 / 960.0) * xx4 +
            (31.0 / 8064.0) * xx4 * xx2 - (127.0 / 30720.0) * xx4 * xx4;
  return result;
}

template <typename IT>
void ToLogProb(IT begin, IT end) {
  double sum = 0.0;
  for (auto it = begin; it != end; ++it) {
    sum += it->second;
  }
  const double logsum = std::log(sum);
  for (auto it = begin; it != end; ++it) {
    it->second =
        static_cast<float>(std::log(static_cast<double>(it->second)) - logsum);
  }
}

class BoundedPriorityQueue {
 public:
  explicit BoundedPriorityQueue(size_t size)
      : max_capacity_(size), gc_keep_capacity_(8 * size) {}

  void Add(absl::string_view key_view, uint64_t freq_delta) {
    auto it = data_.find(key_view);
    if (it != data_.end()) {
      it->second += freq_delta;
    } else {
      data_.emplace(std::string(key_view), freq_delta);
    }
  }

  void MaybeGc() {
    if (data_.size() > 2 * gc_keep_capacity_) {
      Gc();
    }
  }

  const absl::flat_hash_map<std::string, uint64_t>& data() const {
    return data_;
  }

  std::vector<std::pair<std::string, float>> Get() {
    struct ItemScore {
      std::string* key;
      float score;
    };

    std::vector<ItemScore> items;
    items.reserve(data_.size());
    const float power = absl::GetFlag(FLAGS_seed_piece_length_power);

    for (auto& [key, freq] : data_) {
      if (freq < 2) continue;
      const float score = CalculatePieceScore(key, freq, power);
      items.push_back({const_cast<std::string*>(&key), score});
    }

    std::sort(
        items.begin(), items.end(),
        [](const ItemScore& lhs, const ItemScore& rhs) {
          return std::forward_as_tuple(rhs.score, rhs.key->size(), *lhs.key) <
                 std::forward_as_tuple(lhs.score, lhs.key->size(), *rhs.key);
        });

    std::vector<std::pair<std::string, float>> results;
    const size_t keep = std::min(items.size(), max_capacity_);
    results.reserve(keep);
    for (size_t i = 0; i < keep; ++i) {
      results.emplace_back(std::move(*items[i].key), items[i].score);
    }
    data_.clear();
    return results;
  }

 private:
  static float CalculateScore(uint64_t freq, float len, float power) {
    if (power == 1.0f) {
      return static_cast<float>(freq) * len;
    } else if (power == 0.5f) {
      return static_cast<float>(freq) * std::sqrt(len);
    } else if (power == 0.0f) {
      return static_cast<float>(freq);
    }
    return static_cast<float>(freq) * std::pow(len, power);
  }

  static float CalculatePieceScore(absl::string_view key, uint64_t freq,
                                   float power) {
    return CalculateScore(freq, static_cast<float>(string_util::UTF8Len(key)),
                          power);
  }

  void Gc() {
    ABSL_LOG(INFO) << "Running Score-Based QuickSelect GC (current_size="
              << data_.size() << ", keeping top " << gc_keep_capacity_
              << " highest-scoring items)...";
    using MapPair = std::pair<const std::string, uint64_t>;
    struct GcItem {
      const MapPair* kv;
      float score;
    };
    const float power = absl::GetFlag(FLAGS_seed_piece_length_power);
    std::vector<GcItem> tmp;
    tmp.reserve(data_.size());
    for (const auto& kv : data_) {
      tmp.push_back({&kv, CalculatePieceScore(kv.first, kv.second, power)});
    }

    const size_t keep = std::min(tmp.size(), gc_keep_capacity_);
    std::nth_element(
        tmp.begin(), tmp.begin() + keep, tmp.end(),
        [](const GcItem& lhs, const GcItem& rhs) {
          return std::forward_as_tuple(rhs.score, rhs.kv->first.size(),
                                       lhs.kv->first) <
                 std::forward_as_tuple(lhs.score, lhs.kv->first.size(),
                                       rhs.kv->first);
        });

    absl::flat_hash_map<std::string, uint64_t> new_data;
    new_data.reserve(keep);
    for (size_t i = 0; i < keep; ++i) {
      auto& mutable_kv = const_cast<MapPair&>(*tmp[i].kv);
      new_data.emplace(std::move(mutable_kv.first), mutable_kv.second);
    }
    data_ = std::move(new_data);
  }

  size_t max_capacity_;
  size_t gc_keep_capacity_;
  absl::flat_hash_map<std::string, uint64_t> data_;
};
}  // namespace

TrainerModel::TrainerModel(const TrainerSpec& trainer_spec,
                           const NormalizerSpec& normalizer_spec) {}

TrainerModel::~TrainerModel() {}

const TrainerModel::SentencePieces& TrainerModel::GetSentencePieces() const {
  return sentencepieces_;
}

absl::Status TrainerModel::SetSentencePieces(SentencePieces&& sentencepieces) {
  sentencepieces_ = std::move(sentencepieces);

  min_score_ = FLT_MAX;
  model_proto_data_.Clear();
  model_proto_ = &model_proto_data_;
  std::vector<std::pair<absl::string_view, int>> pieces;

  for (size_t i = 0; i < sentencepieces_.size(); ++i) {
    const absl::string_view w = sentencepieces_[i].first;  // piece
    const float score = sentencepieces_[i].second;         // score.
    RET_CHECK(std::isfinite(score));
    pieces.emplace_back(w, i);
    min_score_ = std::min(min_score_, score);
    auto* piece = model_proto_data_.add_pieces();
    piece->set_piece(w.data(), w.size());
    piece->set_score(score);
  }

  BuildTrie(&pieces);
  return status();
}

TrainerModel::SentencePieces Trainer::MakeSeedSentencePieces() {
  if (sentences_.empty() ||
      (!trainer_spec_.auto_character_coverage() && required_chars_.empty())) {
    return {};
  }

  absl::flat_hash_map<std::string, int64_t> all_chars;
  for (const auto& w : sentences_) {
    for (const char32_t c : string_util::UTF8ToUnicodeText(w.first)) {
      if (c != kUNKChar &&
          c != TrainerInterface::kPretokenizationBoundaryChar) {
        all_chars[string_util::UnicodeCharToUTF8(c)] += w.second;
      }
    }
  }

  if (!trainer_spec_.seed_sentencepieces_file().empty()) {
    return LoadSeedSentencePiecesFromFile(all_chars);
  } else {
    return MakeSeedSentencePiecesFromCorpus(all_chars);
  }
}

TrainerModel::SentencePieces Trainer::LoadSeedSentencePiecesFromFile(
    const absl::flat_hash_map<std::string, int64_t>& all_chars) {
  // all_chars must be included in the seed sentencepieces.
  TrainerModel::SentencePieces seed_sentencepieces;
  absl::flat_hash_set<std::string> seen_pieces;
  for (const auto& it : Sorted(all_chars)) {
    seed_sentencepieces.emplace_back(it);
    seen_pieces.insert(it.first);
  }

  auto seed_sentencepieces_file = sentencepiece::filesystem::NewReadableFile(
      trainer_spec_.seed_sentencepieces_file());
  std::string line;
  int64_t freq = 1;
  int skipped_sentencepieces = 0;
  while (seed_sentencepieces_file->ReadLine(&line)) {
    const std::vector<std::string> fields = absl::StrSplit(line, '\t');
    if (fields.size() < 2) {
      ABSL_LOG(ERROR) << "Format error: must be <piece> <tab> <freq>";
      return {};
    }
    const auto& seed_sentencepiece = fields[0];
    if (!absl::SimpleAtoi(fields[1], &freq) || freq <= 0) {
      ABSL_LOG(ERROR) << "Could not parse the frequency; line: " << line;
      return {};
    }
    const UnicodeText uw = string_util::UTF8ToUnicodeText(seed_sentencepiece);
    if (!IsValidSentencePiece(uw) ||
        !seen_pieces.insert(seed_sentencepiece).second) {
      ++skipped_sentencepieces;
      continue;
    }
    if (seed_sentencepieces.size() >=
        static_cast<size_t>(trainer_spec_.seed_sentencepiece_size())) {
      ABSL_LOG(WARNING) << "Exceeded seed_sentencepiece_size ("
                   << trainer_spec_.seed_sentencepiece_size()
                   << "); ignoring remaining pieces in file.";
      break;
    }
    // Initialise score of a piece by character coverage.
    seed_sentencepieces.emplace_back(seed_sentencepiece, freq * uw.size());
  }

  ABSL_LOG(INFO) << "skipped " << skipped_sentencepieces << " seed sentencepieces";

  // Take highest scoring pieces as initial vocab.
  seed_sentencepieces = Sorted(seed_sentencepieces);

  ABSL_LOG(INFO) << "Initialized " << seed_sentencepieces.size()
            << " seed sentencepieces from file.";

  ToLogProb(seed_sentencepieces.begin(), seed_sentencepieces.end());

  return seed_sentencepieces;
}

TrainerModel::SentencePieces Trainer::MakeSeedSentencePiecesFromCorpus(
    const absl::flat_hash_map<std::string, int64_t>& all_chars) {
  // all_chars must be included in the seed sentencepieces.
  TrainerModel::SentencePieces seed_sentencepieces;
  for (const auto& it : Sorted(all_chars)) {
    seed_sentencepieces.emplace_back(it);
  }

  size_t effective_seed_size =
      static_cast<size_t>(trainer_spec_.seed_sentencepiece_size());
  if (effective_seed_size == 0) {
    const size_t vocab_size = trainer_spec_.vocab_size();
    effective_seed_size = std::max<size_t>(100000, vocab_size * 8);
    ABSL_LOG(INFO) << "Dynamically scaled seed_sentencepiece_size to "
              << effective_seed_size << " (8x target_vocab_size=" << vocab_size
              << ")";
  } else {
    ABSL_LOG(INFO) << "Using explicit seed_sentencepiece_size="
              << effective_seed_size;
  }

  constexpr size_t kMaxChunkBytes = 500 * 1024 * 1024;  // 500 MB per chunk

#if defined(LIBSAIS_OPENMP)
  const int num_threads = trainer_spec_.num_threads();
  ABSL_LOG(INFO) << "Extracting seed sentencepieces (libsais_omp, " << num_threads
            << " threads)";
#else
  ABSL_LOG(INFO) << "Extracting seed sentencepieces (libsais)";
#endif

  BoundedPriorityQueue queue(effective_seed_size);

  size_t sentence_idx = 0;
  size_t chunk_id = 0;

  // Concatenate corpus sentences into contiguous 500 MB buffers.
  // Each sentence is terminated by a null byte ('\0') to act as a hard
  // boundary, ensuring suffix array intervals cannot match subwords across
  // distinct sentences or documents.
  while (sentence_idx < sentences_.size()) {
    std::string chunk_bytes;
    while (sentence_idx < sentences_.size() &&
           chunk_bytes.size() < kMaxChunkBytes) {
      const auto& w = sentences_[sentence_idx++];
      for (int64_t i = 0; i < w.second && chunk_bytes.size() < kMaxChunkBytes;
           ++i) {
        chunk_bytes.append(w.first);
        chunk_bytes.push_back('\0');  // Sentence boundary delimiter
      }
    }

    const int32_t n32 = static_cast<int32_t>(chunk_bytes.size());
    if (n32 == 0) break;

    chunk_id++;

    // Analytical dynamic minimum frequency floor derived from Zipf law:
    // min_freq = max(2, alpha * N / (K * ln(K)))
    // where:
    //   N = current chunk byte size (n32)
    //   K = target vocabulary size (vocab_size)
    //   alpha = min_freq_alpha flag (default 0.0 -> min_freq = 2)
    const float alpha = absl::GetFlag(FLAGS_min_freq_alpha);
    const float vocab_size =
        static_cast<float>(std::max<int>(1, trainer_spec_.vocab_size()));
    const float k_log_k = vocab_size * std::log(vocab_size);
    const uint64_t min_freq = std::max<uint64_t>(
        2ULL, static_cast<uint64_t>(alpha * static_cast<float>(n32) /
                                    std::max(1.0f, k_log_k)));

    ABSL_LOG(INFO) << "[Chunk #" << chunk_id << "] Start processing " << n32
              << " bytes (base_min_freq=" << min_freq << ")...";

    const uint8_t* u_bytes =
        reinterpret_cast<const uint8_t*>(chunk_bytes.data());
    std::vector<int32_t> SA32(n32), LCP32(n32);

    // Construct Suffix Array (SA32) and Longest Common Prefix array (LCP32)
    // using induced-sorting algorithm (libsais) with OpenMP parallelization.
    // - SA32[i] stores the byte offset of the i-th lexicographically smallest
    // suffix.
    // - LCP32[i] stores the length of the longest common prefix between suffix
    // SA32[i-1] and SA32[i].
#if defined(LIBSAIS_OPENMP)
    {
      std::vector<int32_t> PLCP32(n32);
      libsais_omp(u_bytes, SA32.data(), n32, 0, NULL, num_threads);
      libsais_plcp_omp(u_bytes, SA32.data(), PLCP32.data(), n32, num_threads);
      libsais_lcp_omp(PLCP32.data(), SA32.data(), LCP32.data(), n32,
                      num_threads);
    }
#else
    {
      std::vector<int32_t> PLCP32(n32);
      libsais(u_bytes, SA32.data(), n32, 0, NULL);
      libsais_plcp(u_bytes, SA32.data(), PLCP32.data(), n32);
      libsais_lcp(PLCP32.data(), SA32.data(), LCP32.data(), n32);
    }
#endif

    // LCP Interval Tree Stack Traversal (Abouelhoda et al. linear-time
    // algorithm).
    //
    // Concept: Every internal node in the LCP interval tree corresponds to a
    // maximal recurring substring in the corpus.
    // A subword appearing at interval [l, r] with LCP depth `depth` occurs
    // exact `freq = r - l + 1` times in the text.
    struct LCPInterval {
      int32_t l;  // Leftmost index in the suffix array for this LCP interval
      int32_t depth;  // Length of the common prefix for all suffixes in [l, r]
    };

    std::vector<LCPInterval> stack;
    stack.push_back({0, 0});

    int64_t node_num = 0;

    for (int32_t i = 1; i <= n32; ++i) {
      int32_t lcp_val = (i < n32) ? LCP32[i] : 0;
      int32_t last_l = i - 1;

      // When LCP drops below the stack top's depth, all intervals deeper than
      // lcp_val have terminated. Pop and process them in post-order.
      while (lcp_val < stack.back().depth) {
        auto top = stack.back();
        stack.pop_back();
        last_l = top.l;

        int32_t l = top.l;
        int32_t r = i - 1;
        int32_t depth = top.depth;

        node_num++;

        auto process_interval = [&]() {
          const uint64_t freq = static_cast<uint64_t>(r - l + 1);
          // Skip single characters or pieces below minimum frequency threshold.
          // Candidate A: Length-clamped adaptive min_freq
          // Short subwords (depth <= 3 bytes) use min_freq = 2 to preserve
          // grammar/morphemes. Longer subwords (depth > 3 bytes) use
          // base_min_freq to prune long noise.
          const uint64_t eff_min_freq = (depth <= 3) ? 2ULL : min_freq;
          if (depth <= 1 || freq < eff_min_freq) return;

          const int32_t offset = SA32[l];
          // Skip invalid array range offsets.
          if (offset < 0 || offset + depth > n32) return;

          // Reject candidates that slice through multi-byte UTF-8 character
          // boundaries. In UTF-8, continuation bytes match binary pattern
          // 10xxxxxx (0x80..0xBF). A boundary is valid if neither the start
          // byte nor the byte immediately after the sequence is a UTF-8
          // continuation byte.
          const bool is_valid_utf8_boundary =
              ((u_bytes[offset] & 0xC0) != 0x80) &&
              (offset + depth == n32 ||
               (u_bytes[offset + depth] & 0xC0) != 0x80);
          if (!is_valid_utf8_boundary) return;

          absl::string_view piece(chunk_bytes.data() + offset, depth);
          // If piece ends with '\0' (sentence boundary), trim trailing '\0'
          while (!piece.empty() && piece.back() == '\0') {
            piece.remove_suffix(1);
          }
          // Skip candidate pieces crossing internal sentence boundary null
          // bytes ('\0').
          if (piece.find('\0') != absl::string_view::npos) return;

          // Fast zero-allocation character length validation using
          // register-based trail-byte checks.
          const size_t max_len =
              static_cast<size_t>(trainer_spec_.max_sentencepiece_length());
          const size_t utf8_len = string_util::UTF8Len(piece);
          if (utf8_len <= 1 || utf8_len > max_len) return;

          if (!IsValidSentencePiece(string_util::UTF8ToUnicodeText(piece))) {
            return;
          }

          queue.Add(piece, freq);
        };
        process_interval();

        if (lcp_val > stack.back().depth) {
          stack.push_back({top.l, lcp_val});
        }
      }

      if (lcp_val > stack.back().depth) {
        stack.push_back({last_l, lcp_val});
      }
    }

    queue.MaybeGc();

    ABSL_LOG(INFO) << "[Chunk #" << chunk_id << "] Finished: Traversed " << node_num
              << " LCP nodes -> total unique candidates in heap="
              << queue.data().size();
  }

  ABSL_LOG(INFO) << "Finished processing all " << chunk_id
            << " chunks. Filtering and sorting top candidates into seed "
               "pieces...";

  for (auto& [w, score] : queue.Get()) {
    ABSL_CHECK(!all_chars.contains(w));
    seed_sentencepieces.emplace_back(std::move(w), score);
  }

  ToLogProb(seed_sentencepieces.begin(), seed_sentencepieces.end());

  ABSL_LOG(INFO) << "Initialized " << seed_sentencepieces.size() << " seed pieces";

  return seed_sentencepieces;
}

std::vector<float> Trainer::RunEStep(const TrainerModel& model, float* obj,
                                     int64_t* num_tokens) const {
  std::vector<std::vector<float>> expected(trainer_spec_.num_threads());
  std::vector<float> objs(trainer_spec_.num_threads(), 0.0);
  std::vector<int64_t> ntokens(trainer_spec_.num_threads(), 0.0);

  auto pool = std::make_unique<ThreadPool>(trainer_spec_.num_threads());

  int64_t all_sentence_freq = 0;
  for (const auto& w : sentences_) {
    all_sentence_freq += w.second;
  }

  // Executes E step in parallel
  for (int n = 0; n < trainer_spec_.num_threads(); ++n) {
    pool->Schedule([&, n]() {
      Lattice lattice;
      expected[n].resize(model.GetPieceSize(), 0.0);
      for (size_t i = n; i < sentences_.size();
           i += trainer_spec_.num_threads()) {
        const std::string& w = sentences_[i].first;
        const int64_t freq = sentences_[i].second;
        lattice.SetSentence(w);
        model.PopulateNodes(&lattice);
        const float Z = lattice.PopulateMarginal(freq, &expected[n]);
        ntokens[n] += lattice.Viterbi().first.size() * freq;
        ABSL_CHECK(!std::isnan(Z))
            << "likelihood is NAN. Input sentence may be too long";
        objs[n] -= Z / all_sentence_freq;
      }
    });
  }
  pool.reset(nullptr);

  // Merges expectations
  for (int n = 1; n < trainer_spec_.num_threads(); ++n) {
    objs[0] += objs[n];
    ntokens[0] += ntokens[n];
    for (size_t k = 0; k < expected[0].size(); ++k) {
      expected[0][k] += expected[n][k];
    }
  }

  *obj = objs[0];
  *num_tokens = ntokens[0];
  ABSL_CHECK(!std::isnan(*obj));

  return expected[0];
}

TrainerModel::SentencePieces Trainer::RunMStep(
    const TrainerModel& model, const std::vector<float>& expected) const {
  const auto& sentencepieces = model.GetSentencePieces();
  ABSL_CHECK_EQ(sentencepieces.size(), expected.size());
  TrainerModel::SentencePieces new_sentencepieces;

  float sum = 0.0;
  for (size_t i = 0; i < expected.size(); ++i) {
    const float freq = expected[i];

    // Filter infrequent sentencepieces here.
    constexpr float kExpectedFrequencyThreshold = 0.5;
    if (freq < kExpectedFrequencyThreshold) {
      continue;
    }

    new_sentencepieces.emplace_back(sentencepieces[i].first, freq);
    sum += freq;
  }

  // Here we do not use the original EM, but use the
  // Bayesianified/DPified EM algorithm.
  // https://cs.stanford.edu/~pliang/papers/tutorial-acl2007-talk.pdf
  // This modification will act as a sparse prior.
  const float logsum = Digamma(sum);
  for (auto& w : new_sentencepieces) {
    w.second = Digamma(w.second) - logsum;
  }

  return new_sentencepieces;
}

TrainerModel::SentencePieces Trainer::PruneSentencePieces(
    const TrainerModel& model) const {
  const auto& sentencepieces = model.GetSentencePieces();

  Lattice lattice;
  std::vector<bool> always_keep(sentencepieces.size(), true);
  std::vector<std::vector<int>> alternatives(sentencepieces.size());

  // First, segments the current sentencepieces to know
  // how each sentencepiece is resegmented if this sentencepiece is removed
  // from the vocabulary.
  // To do so, we take the second best segmentation of sentencepiece[i].
  // alternatives[i] stores the sequence of second best sentencepieces.
  for (size_t i = 0; i < sentencepieces.size(); ++i) {
    const auto& w = sentencepieces[i];
    lattice.SetSentence(w.first);
    model.PopulateNodes(&lattice);
    const auto nbests = lattice.NBest(2, false, 0.0);
    if (nbests.size() == 1) {
      // No second-best result is found. always keep this sentencepiece.
      always_keep[i] = true;
      continue;
    } else if (nbests[0].first.size() >= 2) {
      // Can safely remove this sentencepiece if its Viterbi path is split.
      always_keep[i] = false;
    } else if (nbests[0].first.size() == 1) {
      always_keep[i] = true;
      for (const auto* node : nbests[1].first) {
        alternatives[i].push_back(node->id);
      }
    }
  }

  // Second, segment all sentences to compute token frequencies
  // with a unigram language model using the Viterbi path.
  std::vector<float> freq(sentencepieces.size(), 0.0);
  {
    std::vector<std::vector<float>> freqs(trainer_spec_.num_threads());

    auto pool = std::make_unique<ThreadPool>(trainer_spec_.num_threads());
    for (int n = 0; n < trainer_spec_.num_threads(); ++n) {
      freqs[n].resize(sentencepieces.size(), 0.0);

      pool->Schedule([&, n]() {
        Lattice lattice;
        for (size_t i = n; i < sentences_.size();
             i += trainer_spec_.num_threads()) {
          const auto& w = sentences_[i];
          lattice.SetSentence(w.first);
          model.PopulateNodes(&lattice);
          for (const auto* node : lattice.Viterbi().first) {
            if (node->id >= 0) {
              freqs[n][node->id] += w.second;
            }
          }
        }
      });
    }
    pool.reset(nullptr);

    for (int n = 0; n < trainer_spec_.num_threads(); ++n) {
      for (size_t i = 0; i < sentencepieces.size(); ++i) {
        freq[i] += freqs[n][i];
      }
    }
  }

  const float sum = std::accumulate(freq.begin(), freq.end(), 0.0);
  const float logsum = std::log(static_cast<double>(sum));
  std::vector<std::pair<int, float>> candidates;
  TrainerModel::SentencePieces new_sentencepieces;

  // Finally, computes how likely the LM likelihood is reduced if
  // the sentencepiece[i] is removed from the vocabulary.
  // Since the exact computation of loss is difficult, we compute the
  // loss approximately by assuming that all sentencepiece[i] in the sentences
  // are replaced with alternatives[i] when sentencepiece[i] is removed.
  for (size_t i = 0; i < sentencepieces.size(); ++i) {
    if (freq[i] == 0 || !always_keep[i]) {
      // not found in Viterbi path. Can remove this entry safely.
      continue;
    } else if (alternatives[i].empty()) {
      // no alternatives. Keeps this entry.
      new_sentencepieces.push_back(sentencepieces[i]);
    } else {
      // The logprob with the sentencepiece[i].
      const float logprob_sp = std::log(static_cast<double>(freq[i])) - logsum;

      // After removing the sentencepiece[i], its frequency freq[i] is
      // re-assigned to alternatives.
      // new_sum = current_sum - freq[i] + freq[i] * alternatives[i].size()
      //         = current_sum + freq[i] * (alternatives[i] - 1)
      const float logsum_alt = std::log(
          static_cast<double>(sum + freq[i] * (alternatives[i].size() - 1)));

      // The frequencies of altenatives are increased by freq[i].
      float logprob_alt = 0.0;
      for (const int n : alternatives[i]) {
        logprob_alt +=
            (std::log(static_cast<double>(freq[n] + freq[i])) - logsum_alt);
      }

      // loss: the diff of likelihood after removing the sentencepieces[i].
      float F = freq[i] / sum;  // normalized token frequency
      const float loss = F * (logprob_sp - logprob_alt);
      candidates.emplace_back(i, loss);
    }
  }

  const int pruned_size =
      std::max<int>(desired_vocab_size_,
                    trainer_spec_.shrinking_factor() * sentencepieces.size());

  // Keeps trainer_spec_.shrinking_factor * sentencepieces.size() pieces.
  // shrinking_factor is 0.75 by default.
  for (const auto& w : Sorted(candidates)) {
    if (new_sentencepieces.size() == static_cast<size_t>(pruned_size)) {
      break;
    }
    new_sentencepieces.emplace_back(sentencepieces[w.first]);
  }

  return new_sentencepieces;
}

TrainerModel::SentencePieces Trainer::PruneUnreachableSentencePieces(
    const TrainerModel& model) const {
  const auto& sentencepieces = model.GetSentencePieces();
  TrainerModel::SentencePieces new_sentencepieces;

  Lattice lattice;
  int unreachable_count = 0;

  for (size_t i = 0; i < sentencepieces.size(); ++i) {
    const auto& w = sentencepieces[i];
    lattice.SetSentence(w.first);
    model.PopulateNodes(&lattice);

    // Find the self-node covering the entire length of the sentencepiece.
    Lattice::Node* self_node = nullptr;
    for (Lattice::Node* node : lattice.begin_nodes(0)) {
      if (node->id == static_cast<int>(i) &&
          node->length == static_cast<uint32_t>(lattice.size())) {
        self_node = node;
        break;
      }
    }

    if (!self_node) continue;
    const float original_score = self_node->score;

    // Temporarily disable the self_node to force Viterbi to find an alternative
    // path.
    self_node->score = -std::numeric_limits<float>::infinity();

    const auto alt_path = lattice.Viterbi();

    // Restore original score.
    self_node->score = original_score;

    // If an alternative path exists and its score is strictly higher than
    // original_score, then the piece is shadowed by its decomposition and
    // unreachable in Viterbi.
    if (!alt_path.first.empty() && alt_path.second > original_score) {
      ++unreachable_count;
      ABSL_LOG(INFO) << "Pruned unreachable piece: ID=" << i << " piece='" << w.first
                << "' (score=" << original_score
                << " vs alt_score=" << alt_path.second << ")";
      continue;
    }

    new_sentencepieces.push_back(w);
  }

  ABSL_LOG(INFO) << "PruneUnreachableSentencePieces pruned " << unreachable_count
            << " unreachable pieces out of " << sentencepieces.size();

  return new_sentencepieces;
}

TrainerModel::SentencePieces Trainer::FinalizeSentencePieces(
    const TrainerModel& model) const {
  const auto& sentencepieces = model.GetSentencePieces();
  absl::flat_hash_map<std::string, float> final_sentencepieces;
  absl::flat_hash_map<std::string, float> sp(sentencepieces.begin(),
                                             sentencepieces.end());

  // required_chars_ must be included in the final sentencepieces ONLY IF
  // auto_character_coverage is false.
  if (!trainer_spec_.auto_character_coverage()) {
    float min_score_penalty = 0.0;
    constexpr float kMinScorePenaltyDelta = 0.0001;
    for (const auto& w : Sorted(required_chars_)) {
      const std::string s = string_util::UnicodeCharToUTF8(w.first);
      if (const auto it = sp.find(s); it != sp.end()) {
        final_sentencepieces[s] = it->second;
      } else {
        // Add penalty to avoid required pieces from having the same score.
        // Since the required_chars_ is sorted, frequent pieces have
        // less penalties.
        final_sentencepieces[s] = model.min_score() + min_score_penalty;
        min_score_penalty += kMinScorePenaltyDelta;
      }
    }
  }

  const int vocab_size_size = trainer_spec_.vocab_size() - meta_pieces_.size();
  if (vocab_size_size <= 0) return {};

  // Then keeps sentencepieces with higher scores.
  for (const auto& w : Sorted(sentencepieces)) {
    if (final_sentencepieces.contains(w.first)) {
      continue;
    }
    if (static_cast<size_t>(vocab_size_size) == final_sentencepieces.size()) {
      break;
    }
    final_sentencepieces[w.first] = w.second;
  }

  return Sorted(final_sentencepieces);
}

absl::Status Trainer::Train() {
  ABSL_RETURN_IF_ERROR(status());

  RET_CHECK_EQ(TrainerSpec::UNIGRAM, trainer_spec_.model_type());
  RET_CHECK(normalizer_spec_.escape_whitespaces());

  TrainerModel model(trainer_spec_, normalizer_spec_);

  ABSL_RETURN_IF_ERROR(model.status());
  ABSL_RETURN_IF_ERROR(LoadSentences());
  // Note: Prerequisites for auto_character_coverage (e.g.,
  // --use_sparse_pruning=true and --byte_fallback=true) are already validated
  // in VerifySpec() during TrainerInterface initialization / LoadSentences().
  if (!trainer_spec_.auto_character_coverage()) {
    RET_CHECK(!required_chars_.empty());
  }

  auto seed_sentencepieces = MakeSeedSentencePieces();
  RET_CHECK(!seed_sentencepieces.empty());

  ABSL_RETURN_IF_ERROR(model.SetSentencePieces(std::move(seed_sentencepieces)));

  // Seed pieces are extracted from whole sentences above. EM only needs
  // per-word frequencies when pieces cannot cross whitespace, so collapse
  // sentences into a deduplicated word-frequency list. This drastically
  // reduces the EM cost on whitespace-delimited languages.
  if (trainer_spec_.split_by_whitespace()) {
    SplitSentencesByWhitespace();
  }

  ABSL_LOG(INFO) << "Using " << sentences_.size() << " sentences for EM training";

  desired_vocab_size_ = static_cast<size_t>(trainer_spec_.vocab_size() * 1.1);

  const bool use_sparse = absl::GetFlag(FLAGS_use_sparse_pruning);
  if (use_sparse) {
    ABSL_RETURN_IF_ERROR(TrainSparsePruning(&model));
  } else {
    ABSL_RETURN_IF_ERROR(TrainDiscretePruning(&model));
  }

  auto reachable_pieces = PruneUnreachableSentencePieces(model);
  ABSL_RETURN_IF_ERROR(model.SetSentencePieces(std::move(reachable_pieces)));

  // Finally, adjusts the size of sentencepices to be |vocab_size|.
  final_pieces_ = FinalizeSentencePieces(model);

  return Save();
}

namespace {
int64_t ComputeTotalCorpusBytes(const TrainerInterface::Sentences& sentences) {
  int64_t total_corpus_bytes = 0;
  for (const auto& w : sentences) {
    total_corpus_bytes += w.first.size() * w.second;
  }
  return total_corpus_bytes;
}
}  // namespace

absl::Status Trainer::TrainDiscretePruning(TrainerModel* model) {
  const int64_t total_corpus_bytes = ComputeTotalCorpusBytes(sentences_);
  auto calc_bytes_per_tok = [&](int64_t tokens) -> float {
    return (tokens > 0) ? static_cast<float>(total_corpus_bytes) / tokens
                        : 0.0f;
  };
  while (true) {
    // Sub-EM iteration.
    for (int iter = 0; iter < trainer_spec_.num_sub_iterations(); ++iter) {
      // Executes E step
      float objective = 0.0;
      int64_t num_tokens = 0;
      const auto expected = RunEStep(*model, &objective, &num_tokens);

      // Executes M step.
      auto new_sentencepieces = RunMStep(*model, expected);
      ABSL_RETURN_IF_ERROR(
          model->SetSentencePieces(std::move(new_sentencepieces)));

      ABSL_LOG(INFO) << "EM sub_iter=" << iter << " size=" << model->GetPieceSize()
                << " obj=" << objective << " num_tokens=" << num_tokens
                << " bytes/tok=" << calc_bytes_per_tok(num_tokens);
    }  // end of Sub EM iteration

    // Prunes pieces (eliminates unreachable/zero-frequency pieces created in
    // M-step).
    auto new_sentencepieces = PruneSentencePieces(*model);
    ABSL_RETURN_IF_ERROR(
        model->SetSentencePieces(std::move(new_sentencepieces)));

    // Stops the iteration when the size of sentences reaches to the
    // desired symbol size.
    if (model->GetPieceSize() <= desired_vocab_size_) {
      break;
    }
  }  // end of EM iteration

  return absl::OkStatus();
}

absl::Status Trainer::TrainSparsePruning(TrainerModel* model) {
  const int64_t total_corpus_bytes = ComputeTotalCorpusBytes(sentences_);
  auto calc_bytes_per_tok = [&](int64_t tokens) -> float {
    return (tokens > 0) ? static_cast<float>(total_corpus_bytes) / tokens
                        : 0.0f;
  };
  float lambda = 0.0f;
  ABSL_LOG(INFO) << "Starting Sparse Pruning (target K=" << desired_vocab_size_
            << ")";
  int epoch = 0;
  const size_t target_size = desired_vocab_size_;
  std::vector<float> expected;
  while (true) {
    // Step 1: E-step & Log evaluation.
    float objective = 0.0;
    int64_t num_tokens = 0;
    expected = RunEStep(*model, &objective, &num_tokens);

    // Step 2: Primal-Dual feedback control (dynamic quantile annealing).
    // Anneals shadow price (lambda) at a 25% geometric decay rate per epoch
    // (kShrinkingFactor = 0.75f) to find market-clearing exchange rate for
    // budget K.
    if (expected.size() > target_size * 1.05) {
      constexpr float kShrinkingFactor = 0.75f;
      const size_t desired_active = std::max(
          target_size, static_cast<size_t>(expected.size() * kShrinkingFactor));
      // Copy expected to active_counts because std::nth_element is destructive,
      // preserving the indexed alignment of expected with model pieces for
      // Step 3.
      std::vector<float> active_counts = expected;
      std::nth_element(active_counts.begin(),
                       active_counts.begin() + desired_active,
                       active_counts.end(), std::greater<float>());
      lambda = std::max(lambda, active_counts[desired_active]);
    }

    ABSL_LOG(INFO) << "Sparse epoch=" << epoch << " active=" << expected.size()
              << " lambda=" << lambda << " obj=" << objective
              << " |w|=" << num_tokens
              << " bytes/tok=" << calc_bytes_per_tok(num_tokens);

    // Step 3: M-step with proximal soft-thresholding (w - lambda).
    // Using expected[i] >= lambda guarantees retaining at least desired_active
    // (>= target_size) active pieces determined by nth_element in Step 2,
    // eliminating loop side-effects and vector index-order dependencies.
    TrainerModel::SentencePieces new_pieces;
    for (size_t i = 0; i < expected.size(); ++i) {
      if (expected[i] >= lambda) {
        const float c = std::max(1e-4f, expected[i] - lambda);
        new_pieces.emplace_back(model->GetSentencePieces()[i].first, c);
      }
    }
    ToLogProb(new_pieces.begin(), new_pieces.end());
    ABSL_RETURN_IF_ERROR(model->SetSentencePieces(std::move(new_pieces)));

    // Step 4: Convergence check (target reached or max epochs).
    if (expected.size() <= target_size || epoch >= 50) {
      break;
    }
    epoch++;
  }

  // Step 5: Post-Lasso debiased refit (unpenalized lambda=0 MLE).
  // Eliminates L1 shrinkage bias and Bayesian prior bias on surviving active
  // vocabulary V* via unpenalized MLE normalization (ToLogProb), restoring
  // exact Maximum Likelihood estimates without subtracting lambda or applying
  // Digamma.
  const bool debias = absl::GetFlag(FLAGS_post_l1_debias);
  if (debias) {
    ABSL_LOG(INFO) << "Post-Lasso Refit...";
    float post_obj = 0.0;
    int64_t post_tokens = 0;
    const auto post_expected = RunEStep(*model, &post_obj, &post_tokens);
    TrainerModel::SentencePieces refit_pieces;
    refit_pieces.reserve(post_expected.size());
    for (size_t i = 0; i < post_expected.size(); ++i) {
      refit_pieces.emplace_back(model->GetSentencePieces()[i].first,
                                std::max(1e-4f, post_expected[i]));
    }
    ToLogProb(refit_pieces.begin(), refit_pieces.end());
    ABSL_RETURN_IF_ERROR(model->SetSentencePieces(std::move(refit_pieces)));
    ABSL_LOG(INFO) << "Post-Lasso Refit Done: size=" << model->GetPieceSize()
              << " obj=" << post_obj << " |w|=" << post_tokens
              << " bytes/tok=" << calc_bytes_per_tok(post_tokens);
  }
  return absl::OkStatus();
}
}  // namespace unigram
}  // namespace sentencepiece
