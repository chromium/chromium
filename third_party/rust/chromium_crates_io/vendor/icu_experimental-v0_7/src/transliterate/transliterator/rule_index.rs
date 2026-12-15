// This file is part of ICU4X. For terms of use, please see the file
// called LICENSE at the top level of the ICU4X source tree
// (online at: https://github.com/unicode-org/icu4x/blob/main/LICENSE ).

//! Runtime first-character indexing for UTS #35 [`RuleGroup`](super::RuleGroup)s.

use crate::transliterate::provider::{Rule, RuleULE, VarTable};
use alloc::boxed::Box;
use alloc::vec::Vec;
use icu_provider::prelude::zerofrom::ZeroFrom;
use zerovec::VarZeroSlice;
use zerovec::vecs::Index32;

/// Maps each input `char` to the subset of rules in a [`RuleGroup`](super::RuleGroup) that can match at it.
#[derive(Debug)]
pub(super) struct RuleGroupIndex {
    /// Sorted by `(first_char, rule_idx)` for rules with a known single literal first `char`.
    exact: Box<[(char, u32)]>,
    /// Ascending rule indices for rules without a single literal first `char` (such as `UnicodeSet`s).
    fallback: Box<[u32]>,
}

/// Returns the single literal first `char` required by `pattern` after peeling leading
/// start anchors and compound variables, or `None` if `pattern` starts with a set,
/// quantifier, segment, or empty key.
fn leading_literal_char<'a>(mut pattern: &'a str, vt: &'a VarTable<'a>) -> Option<char> {
    for _ in 0..=64 {
        let c = pattern.chars().next()?;
        if !VarTable::ENCODE_RANGE.contains(&c) {
            return Some(c);
        }
        if c == VarTable::RESERVED_ANCHOR_START {
            pattern = pattern.get(c.len_utf8()..)?;
            continue;
        }
        let idx = (c as u32).checked_sub(VarTable::BASE as u32)? as usize;
        pattern = vt.compounds.get(idx)?;
    }
    None
}

impl RuleGroupIndex {
    pub(super) fn build(rules: &VarZeroSlice<RuleULE, Index32>, vt: &VarTable) -> Self {
        let mut exact = Vec::new();
        let mut fallback = Vec::new();

        for (rule_idx, raw_rule) in rules.iter().enumerate() {
            let rule = Rule::zero_from(raw_rule);
            let rule_idx = rule_idx as u32;
            if let Some(ch) = leading_literal_char(&rule.key, vt) {
                exact.push((ch, rule_idx));
            } else {
                fallback.push(rule_idx);
            }
        }

        exact.sort_unstable();
        Self {
            exact: exact.into_boxed_slice(),
            fallback: fallback.into_boxed_slice(),
        }
    }

    pub(super) fn is_empty(&self) -> bool {
        self.exact.is_empty() && self.fallback.is_empty()
    }

    /// Yields candidate rule indices that can match at `ch`, in ascending rule-priority order.
    pub(super) fn candidates(&self, ch: char) -> impl Iterator<Item = u32> + '_ {
        let start = self.exact.partition_point(|&(c, _)| c < ch);
        let rest = self.exact.get(start..).unwrap_or_default();
        let len = rest.iter().take_while(|&&(c, _)| c == ch).count();
        Candidates {
            exact: rest.get(..len).unwrap_or_default(),
            fallback: &self.fallback,
        }
    }
}

struct Candidates<'a> {
    exact: &'a [(char, u32)],
    fallback: &'a [u32],
}

impl Iterator for Candidates<'_> {
    type Item = u32;

    fn next(&mut self) -> Option<u32> {
        match (self.exact.split_first(), self.fallback.split_first()) {
            (Some((&(_, e), e_rest)), Some((&f, f_rest))) => {
                if e <= f {
                    self.exact = e_rest;
                    Some(e)
                } else {
                    self.fallback = f_rest;
                    Some(f)
                }
            }
            (Some((&(_, e), e_rest)), None) => {
                self.exact = e_rest;
                Some(e)
            }
            (None, Some((&f, f_rest))) => {
                self.fallback = f_rest;
                Some(f)
            }
            (None, None) => None,
        }
    }
}

#[cfg(all(test, feature = "compiled_data"))]
mod tests {
    #![allow(unused_qualifications)]
    use super::*;
    use crate::transliterate::provider::TransliteratorRulesV1;
    use crate::transliterate::{RuleCollection, Transliterator, TransliteratorBuilder};
    use alloc::string::ToString;
    use icu_collections::codepointinvlist::{
        CodePointInversionList, CodePointInversionListBuilder,
    };
    use icu_collections::codepointinvliststringlist::CodePointInversionListAndStringList;
    use icu_provider::prelude::*;
    use zerovec::VarZeroVec;

    fn build_collection(rules: &str) -> RuleCollection {
        let mut collection = RuleCollection::default();
        collection.register_source(&"und-x-test".parse().unwrap(), rules, [], false, true);
        collection
    }

    fn translit_from_source(rules: &str) -> Transliterator {
        let collection = build_collection(rules);
        Transliterator::try_new_unstable(
            &collection.as_provider(),
            &icu_normalizer::provider::Baked,
            &icu_casemap::provider::Baked,
            &"und-x-test".parse().unwrap(),
        )
        .unwrap()
    }

    fn build_index_from_source(rules: &str) -> RuleGroupIndex {
        let collection = build_collection(rules);
        let req = DataRequest {
            id: DataIdentifierBorrowed::for_marker_attributes(
                DataMarkerAttributes::try_from_str("und-x-test").unwrap(),
            ),
            ..Default::default()
        };
        let payload = DataProvider::<TransliteratorRulesV1>::load(&collection.as_provider(), req)
            .unwrap()
            .payload;
        let rbt = payload.get();
        RuleGroupIndex::build(rbt.rule_group_list.get(0).unwrap(), &rbt.variable_table)
    }

    #[test]
    fn test_exact_and_fallback_priority_interleaving() {
        // `[a-z]` is a `UnicodeSet`, so rule 1 lands in `fallback`,
        // interleaved in priority between exact rules 0 (`ab`) and 2 (`a`).
        let rules = r#"
            ab > AB;
            [a-z] > LOW;
            a > A;
        "#;
        let index = build_index_from_source(rules);
        assert_eq!(&*index.fallback, &[1]);
        assert_eq!(index.candidates('a').collect::<Vec<_>>(), [0, 1, 2]);
        assert_eq!(index.candidates('m').collect::<Vec<_>>(), [1]);

        let t = translit_from_source(rules);
        assert_eq!(t.transliterate("ab a m".to_string()), "AB LOW LOW");
    }

    #[test]
    fn test_leading_literal_compound_and_anchor_indexing() {
        let rules = r#"
            $v = q;
            $v2 = $v;
            $e = ;
            ab > AB;
            ^start > START;
            $v2 x > QX;
            $v > Q;
            $e c > EC;
            [m-o] > MNO;
            x? y > Y;
            (k+) > $1;
            a {} b > B;
        "#;
        let index = build_index_from_source(rules);
        assert_eq!(&*index.exact, &[('a', 0), ('q', 2), ('q', 3), ('s', 1)]);
        assert_eq!(&*index.fallback, &[4, 5, 6, 7, 8]);
        assert_eq!(
            index.candidates('q').collect::<Vec<_>>(),
            [2, 3, 4, 5, 6, 7, 8]
        );

        let t = translit_from_source(rules);
        assert_eq!(
            t.transliterate("start q qx c ab m y kk".to_string()),
            "START Q QX EC AB MNO Y kk"
        );
    }

    #[test]
    fn test_rule_group_index_matcher_edge_cases() {
        let rules = r#"
            ::[[:Latin:][:Mark:] a b c x y z \^ \$ \u00F6 \u0161];
            ^start > START;
            end$ > END;
            ab > AB;
            a > A;
            \u0161 > s;
            x? y > Y;
            [ö {o \u0308}] > oe;
            b {} z > MATCH;
            [c d] > CD;
            $var = q;
            $var > Q;
        "#;
        let t = translit_from_source(rules);
        assert_eq!(
            t.transliterate("start ab a \u{0161} xy y ö o\u{0308} bz c q end".to_string()),
            "START AB A s Y Y oe oe bMATCHz CD Q END"
        );

        let quantifiers = translit_from_source(
            r#"
            (x+) > '[' $1 ']';
            m {} n > N;
            (a* b) > '<' $1 '>';
            ^z > Z;
        "#,
        );
        assert_eq!(
            quantifiers.transliterate("z xxx mn ab b \u{F0000}\u{FFFFD}\0".to_string()),
            "Z [xxx] mNn <ab> <b> \u{F0000}\u{FFFFD}\0"
        );

        // Wildcard rule (empty key + empty post with ante context) matches any code point.
        let wildcard = translit_from_source("a {} > X;");
        assert_eq!(wildcard.transliterate("ab".to_string()), "aXb");
    }

    #[test]
    fn test_builder_with_index() {
        let mut cp_builder = CodePointInversionListBuilder::new();
        cp_builder.add_char('ü');
        let cp_list = cp_builder.build();
        let matcher =
            CodePointInversionListAndStringList::from_parts_unchecked(cp_list, VarZeroVec::new());
        let t = TransliteratorBuilder::default()
            .null()
            .replace(matcher, "ue".to_string())
            .call(
                crate::provider::Baked::TRANSLITERATOR_RULES_V1_UND_UND_HIRA_T_UND_KANA,
                CodePointInversionList::all(),
            )
            .load_nfc()
            .load_nfkc()
            .build()
            .unwrap();
        assert_eq!(
            t.transliterate("über カタカナ".to_string()),
            "ueber かたかな"
        );
    }
}
