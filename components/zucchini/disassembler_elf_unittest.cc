// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/disassembler_elf.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/disassembler.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/test_utils.h"
#include "components/zucchini/type_elf.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace zucchini {

TEST(DisassemblerElfTest, IsTargetOffsetInElfSectionList) {
  // Minimal required fields for IsTargetOffsetInElfSectionList().
  struct FakeElfShdr {
    offset_t sh_offset;
    offset_t sh_size;
  };

  // Calls IsTargetOffsetInElfSectionList() for fixed |sorted_list|, and sweeps
  // offsets in [lo, hi). Renders results into a string consisting of '.' (not
  // in list) and '*' (in list).
  auto test = [&](const std::vector<FakeElfShdr>& sorted_list, offset_t lo,
                  offset_t hi) -> std::string {
    // Ensure |sorted_list| is indeed sorted, without overlaps.
    for (size_t i = 1; i < sorted_list.size(); ++i) {
      if (sorted_list[i].sh_offset <
          sorted_list[i - 1].sh_offset + sorted_list[i - 1].sh_size) {
        return "(Bad input)";
      }
    }
    // The interface to IsTargetOffsetInElfSectionList() takes a list of
    // pointers (since data can be casted from images), so make the conversion.
    std::vector<raw_ptr<const FakeElfShdr>> ptr_list;
    for (const FakeElfShdr& header : sorted_list)
      ptr_list.push_back(&header);
    std::string result;
    for (offset_t offset = lo; offset < hi; ++offset) {
      result += IsTargetOffsetInElfSectionList(ptr_list, offset) ? '*' : '.';
    }
    return result;
  };

  EXPECT_EQ("..........", test(std::vector<FakeElfShdr>(), 0, 10));
  EXPECT_EQ("*.........", test({{0, 1}}, 0, 10));
  EXPECT_EQ("...*......", test({{3, 1}}, 0, 10));
  EXPECT_EQ("...****...", test({{3, 4}}, 0, 10));
  EXPECT_EQ("...****...", test({{10003, 4}}, 10000, 10010));
  EXPECT_EQ("...********...", test({{3, 4}, {7, 4}}, 0, 14));
  EXPECT_EQ("...****.****...", test({{3, 4}, {8, 4}}, 0, 15));
  EXPECT_EQ("...****..****...", test({{3, 4}, {9, 4}}, 0, 16));
  EXPECT_EQ("..****...*****..", test({{2, 4}, {9, 5}}, 0, 16));
  EXPECT_EQ("...***......***..", test({{3, 3}, {12, 3}}, 0, 17));

  // Many small ranges.
  EXPECT_EQ("..**.**.*.*...*.*.**...**.*.**.*..",  // (Comment strut).
            test({{2, 2},
                  {5, 2},
                  {8, 1},
                  {10, 1},
                  {14, 1},
                  {16, 1},
                  {18, 2},
                  {23, 2},
                  {26, 1},
                  {28, 2},
                  {31, 1}},
                 0, 34));
  EXPECT_EQ("..*****.****.***.**.*..",
            test({{137, 5}, {143, 4}, {148, 3}, {152, 2}, {155, 1}}, 135, 158));
  // Consecutive.
  EXPECT_EQ("..***************..",
            test({{137, 5}, {142, 4}, {146, 3}, {149, 2}, {151, 1}}, 135, 154));
  // Hover around 32 (power of 2).
  EXPECT_EQ("..*******************************..",
            test({{2002, 31}}, 2000, 2035));
  EXPECT_EQ("..********************************..",
            test({{5002, 32}}, 5000, 5036));
  EXPECT_EQ("..*********************************..",
            test({{8002, 33}}, 8000, 8037));
  // Consecutive + small gap.
  EXPECT_EQ(
      "..*****************.***********..",
      test({{9876543, 8}, {9876551, 9}, {9876561, 11}}, 9876541, 9876574));
  // Sample internal of big range.
  EXPECT_EQ("**************************************************",
            test({{100, 1000000}}, 5000, 5050));
  // Sample boundaries of big range.
  EXPECT_EQ(".........................*************************",
            test({{100, 1000000}}, 75, 125));
  EXPECT_EQ("*************************.........................",
            test({{100, 1000000}}, 1000075, 1000125));
  // 1E9 is still good.
  EXPECT_EQ(".....*.....", test({{1000000000, 1}}, 999999995, 1000000006));
}

TEST(DisassemblerElfTest, QuickDetect) {
  std::vector<uint8_t> image_data;
  ConstBufferView image;

  // Empty.
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Unrelated.
  image_data = ParseHexString("DE AD");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Only Magic.
  image_data = ParseHexString("7F 45 4C 46");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Only identification.
  image_data =
      ParseHexString("7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00");
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Large enough, filled with zeros.
  image_data.assign(sizeof(elf::Elf32_Ehdr), 0);
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Random.
  std::random_device rd;
  std::mt19937 gen{rd()};
  std::generate(image_data.begin(), image_data.end(), gen);
  image = {image_data.data(), image_data.size()};
  EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
  EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));

  // Typical x86 elf header.
  {
    elf::Elf32_Ehdr header = {};
    auto e_ident =
        ParseHexString("7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00");
    std::ranges::copy(e_ident, header.e_ident);
    header.e_type = elf::ET_EXEC;
    header.e_machine = elf::EM_386;
    header.e_version = 1;
    header.e_shentsize = sizeof(elf::Elf32_Shdr);
    image = {reinterpret_cast<const uint8_t*>(&header), sizeof(header)};
    EXPECT_TRUE(DisassemblerElfX86::QuickDetect(image));
    EXPECT_FALSE(DisassemblerElfX64::QuickDetect(image));
  }

  // Typical x64 elf header.
  {
    elf::Elf64_Ehdr header = {};
    auto e_ident =
        ParseHexString("7F 45 4C 46 02 01 01 00 00 00 00 00 00 00 00 00");
    std::ranges::copy(e_ident, header.e_ident);
    header.e_type = elf::ET_EXEC;
    header.e_machine = elf::EM_X86_64;
    header.e_version = 1;
    header.e_shentsize = sizeof(elf::Elf64_Shdr);
    image = {reinterpret_cast<const uint8_t*>(&header), sizeof(header)};
    EXPECT_FALSE(DisassemblerElfX86::QuickDetect(image));
    EXPECT_TRUE(DisassemblerElfX64::QuickDetect(image));
  }
}

namespace {

std::vector<Reference> ReadAllGroupRefs(Disassembler* disasm,
                                        const ReferenceGroup& group) {
  std::vector<Reference> refs;
  auto reader = group.GetReader(disasm);
  for (auto ref = reader->GetNext(); ref.has_value(); ref = reader->GetNext()) {
    refs.push_back(*ref);
  }
  return refs;
}

template <typename T>
void WritePod(std::vector<uint8_t>* buf, size_t offset, const T& value) {
  ASSERT_LE(offset + sizeof(T), buf->size());
  MutableBufferView(buf->data(), buf->size()).write<T>(offset, value);
}

// Builds a minimal 64-bit ELF image with .text (offset 0x1000, size 0x40),
// .data (offset 0x2000, size 0x10, 1 abs32 pointer to .text+0x20), and
// .rela.dyn (offset 0x2100, 1 relative relocation targeting .data+0).
std::vector<uint8_t> BuildMinimalElf64(elf::MachineArchitecture machine,
                                       uint32_t rel_type,
                                       const std::vector<uint8_t>& text_bytes) {
  constexpr size_t kTextOff = 0x1000;
  constexpr size_t kTextSize = 0x40;
  constexpr size_t kDataOff = 0x2000;
  constexpr size_t kDataSize = 0x10;
  constexpr size_t kRelaOff = 0x2100;
  constexpr size_t kRelaSize = sizeof(elf::Elf64_Rela);
  constexpr size_t kStrtabOff = 0x2200;
  constexpr size_t kShdrOff = 0x2300;
  constexpr size_t kNumSections = 5;
  constexpr size_t kImageSize =
      kShdrOff + kNumSections * sizeof(elf::Elf64_Shdr);

  std::vector<uint8_t> buf(kImageSize, 0);

  elf::Elf64_Ehdr ehdr = {};
  ehdr.e_ident[0] = 0x7F;
  ehdr.e_ident[1] = 'E';
  ehdr.e_ident[2] = 'L';
  ehdr.e_ident[3] = 'F';
  ehdr.e_ident[elf::EI_CLASS] = elf::ELFCLASS64;
  ehdr.e_ident[elf::EI_DATA] = 1;  // ELFDATA2LSB.
  ehdr.e_ident[elf::EI_VERSION] = 1;
  ehdr.e_type = elf::ET_DYN;
  ehdr.e_machine = machine;
  ehdr.e_version = 1;
  ehdr.e_shoff = kShdrOff;
  ehdr.e_ehsize = sizeof(elf::Elf64_Ehdr);
  ehdr.e_phentsize = sizeof(elf::Elf64_Phdr);
  ehdr.e_phnum = 0;
  ehdr.e_shentsize = sizeof(elf::Elf64_Shdr);
  ehdr.e_shnum = kNumSections;
  ehdr.e_shstrndx = 4;
  WritePod(&buf, 0, ehdr);

  // Copy executable instructions into .text.
  EXPECT_LE(text_bytes.size(), kTextSize);
  std::copy(text_bytes.begin(), text_bytes.end(), buf.begin() + kTextOff);

  // Store an abs32 target RVA pointing to .text + 0x20.
  const uint64_t abs32_target = kTextOff + 0x20;
  WritePod(&buf, kDataOff, abs32_target);

  // Store one relative relocation pointing to .data + 0.
  elf::Elf64_Rela rela = {};
  rela.r_offset = kDataOff;
  rela.r_info = rel_type;
  rela.r_addend = 0;
  WritePod(&buf, kRelaOff, rela);

  // Section 0: SHT_NULL (already zeroed).
  // Section 1: .text (ALLOC | EXECINSTR).
  elf::Elf64_Shdr sh_text = {};
  sh_text.sh_type = elf::SHT_PROGBITS;
  sh_text.sh_flags = elf::SHF_ALLOC | elf::SHF_EXECINSTR;
  sh_text.sh_addr = kTextOff;
  sh_text.sh_offset = kTextOff;
  sh_text.sh_size = kTextSize;
  WritePod(&buf, kShdrOff + 1 * sizeof(elf::Elf64_Shdr), sh_text);

  // Section 2: .data (ALLOC | WRITE).
  elf::Elf64_Shdr sh_data = {};
  sh_data.sh_type = elf::SHT_PROGBITS;
  sh_data.sh_flags = elf::SHF_ALLOC | elf::SHF_WRITE;
  sh_data.sh_addr = kDataOff;
  sh_data.sh_offset = kDataOff;
  sh_data.sh_size = kDataSize;
  WritePod(&buf, kShdrOff + 2 * sizeof(elf::Elf64_Shdr), sh_data);

  // Section 3: .rela.dyn (SHT_RELA).
  elf::Elf64_Shdr sh_rela = {};
  sh_rela.sh_type = elf::SHT_RELA;
  sh_rela.sh_flags = elf::SHF_ALLOC;
  sh_rela.sh_addr = kRelaOff;
  sh_rela.sh_offset = kRelaOff;
  sh_rela.sh_size = kRelaSize;
  sh_rela.sh_entsize = sizeof(elf::Elf64_Rela);
  WritePod(&buf, kShdrOff + 3 * sizeof(elf::Elf64_Shdr), sh_rela);

  // Section 4: .shstrtab (1 null byte).
  elf::Elf64_Shdr sh_strtab = {};
  sh_strtab.sh_type = elf::SHT_STRTAB;
  sh_strtab.sh_offset = kStrtabOff;
  sh_strtab.sh_size = 1;
  WritePod(&buf, kShdrOff + 4 * sizeof(elf::Elf64_Shdr), sh_strtab);

  return buf;
}

// Builds three AArch64 branch instructions placed at 0x1000..0x100C in .text
// all targeting 0x1020:
//   0x1000: tbz  x0, #0, +0x20  (Immd14: 0x36000100)
//   0x1004: b.eq +0x1C          (Immd19: 0x540000E0)
//   0x1008: bl   +0x18          (Immd26: 0x94000006)
std::vector<uint8_t> BuildMinimalAArch64Text() {
  std::vector<uint8_t> text(12, 0);
  WritePod(&text, 0, uint32_t{0x36000100U});
  WritePod(&text, 4, uint32_t{0x540000E0U});
  WritePod(&text, 8, uint32_t{0x94000006U});
  return text;
}

}  // namespace

TEST(DisassemblerElfTest, AArch64Rel32AndMix) {
  std::vector<uint8_t> buf = BuildMinimalElf64(
      elf::EM_AARCH64, elf::R_AARCH64_RELATIVE, BuildMinimalAArch64Text());
  ConstBufferView image(buf.data(), buf.size());

  auto disasm = Disassembler::Make<DisassemblerElfAArch64>(image);
  ASSERT_TRUE(disasm);
  const auto groups = disasm->MakeReferenceGroups();
  ASSERT_EQ(groups.size(), size_t{AArch64ReferenceType::kTypeCount});

  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd14]),
            (std::vector<Reference>{{0x1000U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd19]),
            (std::vector<Reference>{{0x1004U, 0x1020U}}));
  EXPECT_EQ(ReadAllGroupRefs(disasm.get(),
                             groups[AArch64ReferenceType::kRel32_Immd26]),
            (std::vector<Reference>{{0x1008U, 0x1020U}}));

  // Exercise MakeMixRel32() with distinct src/dst instructions (different
  // opcode/condition/register and displacement) so mixing must combine dst's
  // operation bits with src's displacement payload.
  std::vector<uint8_t> dst_buf = buf;
  //   0x1000: tbnz x1, #0, +0x24 (Immd14: 0x37000121) -> mix yields 0x37000101
  //   0x1004: b.ne +0x20         (Immd19: 0x54000101) -> mix yields 0x540000E1
  //   0x1008: b    +0x1C         (Immd26: 0x14000007) -> mix yields 0x14000006
  WritePod(&dst_buf, 0x1000U, uint32_t{0x37000121U});
  WritePod(&dst_buf, 0x1004U, uint32_t{0x54000101U});
  WritePod(&dst_buf, 0x1008U, uint32_t{0x14000007U});
  ConstBufferView dst_image(dst_buf.data(), dst_buf.size());

  const std::array<offset_t, 3> locs = {0x1000U, 0x1004U, 0x1008U};
  const std::array<size_t, 3> type_indices = {
      AArch64ReferenceType::kRel32_Immd14, AArch64ReferenceType::kRel32_Immd19,
      AArch64ReferenceType::kRel32_Immd26};
  const std::array<uint32_t, 3> expected_mixed = {0x37000101U, 0x540000E1U,
                                                  0x14000006U};
  for (size_t i = 0; i < 3; ++i) {
    auto mixer =
        groups[type_indices[i]].GetMixer(image, dst_image, disasm.get());
    ASSERT_TRUE(mixer);
    ConstBufferView mixed = mixer->Mix(locs[i], locs[i]);
    ASSERT_EQ(mixed.size(), 4U);
    EXPECT_EQ(mixed.read<uint32_t>(0), expected_mixed[i]);
  }
}

}  // namespace zucchini
