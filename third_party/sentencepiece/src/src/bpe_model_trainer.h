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

#ifndef BPE_MODEL_TRAINER_H_
#define BPE_MODEL_TRAINER_H_

#include <cstdint>
#include <memory>
#include <queue>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/log/absl_check.h"
#include "absl/status/status.h"
#include "absl/types/span.h"
#include "sentencepiece_model.pb.h"
#include "trainer_interface.h"

namespace sentencepiece::bpe {

// Trainer class for BPE model.
class Trainer : public TrainerInterface {
 public:
  Trainer(const TrainerSpec& trainer_spec,
          const NormalizerSpec& normalizer_spec,
          const NormalizerSpec& denormalizer_spec)
      : TrainerInterface::TrainerInterface(trainer_spec, normalizer_spec,
                                           denormalizer_spec) {}

  absl::Status Train() override;

 private:
  struct Position {
    int sid;    // sentence id
    int left;   // left symbol index
    int right;  // right symbol index

    bool operator<(const Position& other) const {
      return std::tie(sid, left, right) <
             std::tie(other.sid, other.left, other.right);
    }
  };

  // Symbol represents a character or symbol bigram.
  struct Symbol {
    const Symbol* left = nullptr;   // left symbol in bigram
    const Symbol* right = nullptr;  // right symbol in bigram
    std::string piece;              // UTF-8 string or raw byte sequence
    size_t char_len = 1;            // character length (in codepoints)
    uint64_t fp = 0;                // fingerprint of this symbol.
    uint64_t freq = 0;              // frequency of this symbol.
    bool is_unk = false;            // true if this symbol is unknown.
    bool active = true;             // true if this symbol is active.
    bool pending = false;           // true if this symbol is pending push.
    bool needs_recomputation =
        true;  // true if this symbol needs recomputation.

    // Position list, kept in increasing order of occurrence.
    std::vector<Position> positions;

    Symbol() = default;
  };

  // Gets unary (character) symbol from the char code |c|.
  // The return value is cached.
  Symbol* GetCharSymbol(char32_t c);

  // Gets symbol pair from left/right symbols. The return value is cached.
  Symbol* GetPairSymbol(const Symbol* left, const Symbol* right);

  // Computes the frequency of |symbol| and update symbol->freq field.
  void ComputeFreq(Symbol* symbol) const;

  // Returns the valid index before symbols_[sid][index].
  int GetNextIndex(int sid, int index) const;

  // Returns the valid index after symbols_[sid][index].
  int GetPrevIndex(int sid, int index) const;

  // Makes a new bigram from [symbols_[sid][left], symbols_[sid][right]] and
  // adds it to symbols_cache_ and pending_queue_.
  void AddNewPair(int sid, int left, int right);

  // Resets the fequency of bigram [symbols_[sid][left] symbols_[sid][right]],
  // if this bigram is not |best|.
  void ResetFreq(int sid, int left, int right, const Symbol* best);

  // Initializes unary symbols_ and initial bigram symbols across sentences_.
  void InitSymbolsAndBigrams();

  absl::Status AcceptSymbol(Symbol* symbol);

  // All unique symbols. Key is a fingerprint of Symbol.
  absl::flat_hash_map<uint64_t, Symbol*> symbols_cache_;

  struct QueueEntry {
    uint64_t freq;
    Symbol* symbol;
  };

  struct QueueEntryComparator {
    bool operator()(const QueueEntry& e1, const QueueEntry& e2) const {
      if (e1.freq != e2.freq) {
        return e1.freq < e2.freq;
      }
      if (e1.symbol->char_len != e2.symbol->char_len) {
        return e1.symbol->char_len > e2.symbol->char_len;
      }
      return e1.symbol->piece > e2.symbol->piece;
    }
  };

  std::priority_queue<QueueEntry, std::vector<QueueEntry>, QueueEntryComparator>
      pq_;
  std::vector<Symbol*> pending_queue_;

  // Stores symbols allocated in heap so that they are automatically deleted.
  std::vector<std::unique_ptr<Symbol>> allocated_;

  // Sentences. symbols_[sid][index] stores a symbol in sentence_[sid][index].
  std::vector<std::vector<Symbol*>> symbols_;

  struct MergeCandidate {
    std::string piece;
    int64_t score = 0;
  };

  // Prunes merge candidates and selects an optimal set of subwords and single
  // characters using Global Search with Fenwick Tree.
  std::vector<std::pair<std::string, float>> PrunePiecesWithGlobalSearch(
      absl::Span<const MergeCandidate> merge_candidates,
      size_t target_final_pieces_size);
};
}  // namespace sentencepiece::bpe

#endif  // BPE_MODEL_TRAINER_H_
