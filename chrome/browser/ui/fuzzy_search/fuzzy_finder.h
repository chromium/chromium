// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_FUZZY_SEARCH_FUZZY_FINDER_H_
#define CHROME_BROWSER_UI_FUZZY_SEARCH_FUZZY_FINDER_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "ui/gfx/range/range.h"

class FuzzySearchItem;

// Represents a search match returned by FuzzyFinder, containing the matching
// item and associated metadata for UI rendering.
struct FuzzySearchResult {
  // Identifies which field or strategy produced the winning match score.
  enum class MatchSource {
    // Title produced the winning single-query score (or matched via Find()) and
    // contains the query as a contiguous case- and accent-insensitive
    // substring.
    kExactTitle,
    // Title produced the winning single-query score via fuzzy alignment without
    // a contiguous substring match.
    kFuzzyTitle,
    // Secondary text produced the winning single-query score.
    kSecondaryText,
    // A synonym produced the winning single-query score.
    kSynonym,
    // Per-token multi-word scoring outscored whole-query matching.
    kMultiToken,
  };

  raw_ptr<FuzzySearchItem> item = nullptr;
  // For FuzzyFind(), the item's match score in [0.0, 1.0] (before
  // FuzzySearchItem::GetBonusWeight()).
  double score = 0.0;
  // Character ranges of the fuzzy alignment of the query against
  // `item->GetTitle()`, used for scoring; empty if secondary text or a synonym
  // produced the best match.
  std::vector<gfx::Range> match_ranges;
  // Sorted, non-overlapping character ranges in `item->GetTitle()` to render
  // in bold: the first contiguous case- and accent-insensitive match of the
  // whole query or, failing that for a multi-word query, of each word
  // regardless of order. Single-character words only match at word starts.
  // Empty if the title has no such match (e.g. a fuzzy or synonym match).
  std::vector<gfx::Range> highlight_ranges;
  MatchSource match_source = MatchSource::kExactTitle;
};

// Performs fuzzy search over a collection of FuzzySearchItems (matching against
// fields such as title, secondary text, and synonyms) to find relevant items
// for a user query.
class FuzzyFinder {
 public:
  // Tunable scoring parameters. All values are clamped to [0.0, 1.0].
  struct ScoringParams {
    // Multipliers applied to a field's match score. A higher weight gives that
    // field more influence on an item's final score.
    double title = 1.00;
    double secondary_text = 0.80;
    double synonym = 0.85;
    // Minimum final score required for an item to be returned. Results with a
    // lower score are dropped to filter out weak or low-confidence matches.
    double min_score = 0.60;
  };

  explicit FuzzyFinder(std::vector<raw_ptr<FuzzySearchItem>> searchable_items);
  FuzzyFinder(std::vector<raw_ptr<FuzzySearchItem>> searchable_items,
              ScoringParams params);

  FuzzyFinder(const FuzzyFinder&) = delete;
  FuzzyFinder& operator=(const FuzzyFinder&) = delete;
  ~FuzzyFinder();

  // Returns true if `trimmed_query` has at least two Unicode code points or
  // contains a standalone CJK character (Han, Katakana, or composed Hangul).
  // `trimmed_query` must already have leading and trailing whitespace removed.
  static bool HasMinQueryLength(std::u16string_view trimmed_query);

  // Searches searchable_items_ for items matching query via case- and
  // accent-insensitive substring matching against item titles.
  //
  // Parameters:
  //   query: The user-provided string to search for.
  //   max_results: The maximum number of results to return. Callers must
  //                explicitly set this to match their UI capacity, which
  //                prevents unbounded searches and saves CPU cycles.
  //
  // Returns up to max_results matching items. Returns an empty vector if:
  // - The query does not meet the minimum non-whitespace character threshold.
  // - No items match.
  // - searchable_items_ is empty or max_results is 0.
  std::vector<FuzzySearchResult> Find(std::u16string_view query,
                                      size_t max_results);

  // Performs a fuzzy search / string approximation over `searchable_items_`
  // which takes into account typos, letter transpositions, and word boundary
  // tolerances. Each field in a `FuzzySearchItem` is weighted differently (i.e.
  // titles have a higher influence on an item's score than synonyms or
  // secondary text). Any match with score below a minimum confidence threshold
  // is dropped.
  //
  // Returns up to max_results matching items ordered by descending
  // `score + item->GetBonusWeight()`.
  std::vector<FuzzySearchResult> FuzzyFind(std::u16string_view query,
                                           size_t max_results);

 private:
  // Represents the character alignment decision made at each position when
  // matching a query against a candidate string. Used when backtracking from
  // the best match end position to extract exact matching character spans for
  // UI bolding.
  enum class MatchStep {
    kNone,
    // Candidate character was skipped (gap between query characters).
    kSkipCandidate,
    // Exact character match (e.g. query 'a' == candidate 'a'). Highlighted in
    // UI.
    kExactMatch,
    // Adjacent characters were transposed (e.g. "teh" vs "the"). Highlighted
    // in UI.
    kTransposition,
    // Character substitution / typo (e.g. 'g' -> 'f'). Valid alignment for
    // fuzzy scoring, but NOT an exact match so it is omitted from UI
    // highlighting.
    kSubstitution,
  };

  // One cell of the alignment matrix. The cell at row j, column i describes
  // the best alignment of query prefix 0..j with candidate prefix 0..i.
  struct AlignmentCell {
    // Optimal alignment score.
    int score = 0;
    // Length of the contiguous matching run ending at (j, i).
    int consecutive = 0;
    // Alignment step taken to reach (j, i), used for backtracking match
    // ranges.
    MatchStep step = MatchStep::kNone;
  };

  // Result of scoring an item against a single query or token.
  struct ItemScore {
    double score = 0.0;
    FuzzySearchResult::MatchSource source =
        FuzzySearchResult::MatchSource::kFuzzyTitle;
  };

  // Scores an item across its title, secondary text, and synonyms using the
  // fuzzy sequence alignment algorithm. Ties prefer title, then secondary text,
  // then synonyms. Always tags title wins as kFuzzyTitle (FuzzyFind() promotes
  // exact substring matches to kExactTitle afterward) and populates
  // `match_ranges` only when the title wins.
  ItemScore ScoreItem(const FuzzySearchItem* item,
                      std::u16string_view norm_query,
                      std::vector<gfx::Range>& match_ranges);

  // Evaluates a candidate string against a query with typo, transposition, and
  // boundary tolerance. Returns a normalized confidence score in [0.0, 1.0].
  // If `match_ranges` is provided, populates it with exact match character
  // spans via backtracking.
  double MatchCandidate(std::u16string_view query,
                        std::u16string_view candidate,
                        std::vector<gfx::Range>* match_ranges = nullptr);

  std::vector<raw_ptr<FuzzySearchItem>> searchable_items_;
  ScoringParams params_;

  // Alignment matrix scratch buffer, reused across MatchCandidate() calls so
  // that it is only reallocated when a larger matrix is needed.
  std::vector<AlignmentCell> alignment_matrix_;
};

#endif  // CHROME_BROWSER_UI_FUZZY_SEARCH_FUZZY_FINDER_H_
