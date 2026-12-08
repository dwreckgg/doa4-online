// Suit converter (Plan 2): the recipe tables. See doa4_suitconv_recipe.h. The rows were built from the per-suit
// and per-girl tables, from the 0.4.0 oracle's output manifest (<doax2_work>/oracle_058/manifest.txt, SHA-1
// a07ebf2799329cf8b3121e3c71b8ed03f792f7bc, listed in its SHA1SUMS.txt, SHA-1 07b838c2ddfdc694be405b228185a3bc776c6874;
// its first 34 suits are oracle_040's)
// and from the reference converter's bust strengths file, and are checked against them again by
// tests/host/suitconv_inputs_host_test.cpp (DOA4_SUITCONV_ORACLE040_DIR, DOA4_SUITCONV_BUST_FILE) and against the picks
// table (doa4_suits_picks.h). Python's file names are in comments.

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_recipe.h"

#include <array>

namespace doa4::suitconv {

std::string EntryLabel(const EntryRef& e) { return std::string(ArcName(e.arc)) + " " + std::to_string(e.index); }

namespace {

// DOA4 game files: archive, entry, size, SHA-1.
constexpr EntryRef kGameEntries[] = {
    {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"},  // kas00.tpr
    {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},  // kas00.cat
    {ArcId::kChrone, 11, 14624768, "d8dce130e6381f9e4d8d31cb2cd0c019ee931319"},  // tin00.tpr
    {ArcId::kChrone, 12, 1053392, "bf6b9f17ab556c5feee87a11284ae89bf190a590"},  // tin00.cat
    {ArcId::kChrone, 13, 15509504, "4c377f1e74c0411bb85267b82aa74c681fb07b27"},  // tin01.tpr
    {ArcId::kChrone, 14, 1056320, "5b820422d0559dbb24563cfaf566a845ac019727"},  // tin01.cat
    {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"},  // hel05.tpr
    {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},  // hel05.cat
    {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"},  // hak00.tpr
    {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},  // hak00.cat
    {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"},  // lei06.tpr
    {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},  // lei06.cat
    {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"},  // aya00.tpr
    {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},  // aya00.cat
    {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"},  // lis00.tpr
    {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},  // lis00.cat
    {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"},  // cri00.tpr
    {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},  // cri00.cat
    {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"},  // kor02.tpr
    {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},  // kor02.cat
    {ArcId::kChrthree, 91, 650768, "00b02a74e4c93171b681e23daad29d9c5b2ad1c8"},  // rtm01.cat
};
static_assert(std::size(kGameEntries) == 21);

// DOAX2 disc: the 9 girls' bodies (18), then the 58 suits' .tpr and .cat (116), picks order.
constexpr EntryRef kDiscEntries[] = {
    {ArcId::kChr, 0, 5138432, "6869caa37da1d94233e5aa18738d7fb3ace84361"},  // vtn1.tpr
    {ArcId::kChr, 1, 604, "e7c4bdfa1676385c1a21189fc26a1c3a795ebdbd"},  // vtn1.cat
    {ArcId::kChr, 2, 5138432, "a71b3bba0ac0aef53d30e2ba8182b9aeefc0cb6f"},  // vks1.tpr
    {ArcId::kChr, 3, 668, "63869f6eb61fd96b0d3ead691b58cf6fabd9c781"},  // vks1.cat
    {ArcId::kChr, 4, 5126144, "2635633097f17f32a2d851d4d3c0cb10f9cb59a3"},  // vhe1.tpr
    {ArcId::kChr, 5, 668, "91bd997aefcd43c07736928fdda8044bdffb5d85"},  // vhe1.cat
    {ArcId::kChr, 6, 5105664, "b4f46aec2192491dfd316442a60312e907c56813"},  // vco1.tpr
    {ArcId::kChr, 7, 804, "f9a1b60a1c48f7b4efcb3792639e5bbee11fa71d"},  // vco1.cat
    {ArcId::kChr, 8, 5130240, "9ff4feda42616ac5a6ae80ab4e0b312c30935896"},  // vle1.tpr
    {ArcId::kChr, 9, 740, "aab929254570a19c6dc776890e2e4ea71d16bebb"},  // vle1.cat
    {ArcId::kChr, 10, 5142528, "d59c9935909b8aee9358e3b8f7d7aa0af62f93f6"},  // vay1.tpr
    {ArcId::kChr, 11, 604, "07a9a80875164e8895cb3869809468272284506c"},  // vay1.cat
    {ArcId::kChr, 12, 5122048, "1ff0748b0a025bdff2c854247a2c0a8edc1a1c07"},  // vls1.tpr
    {ArcId::kChr, 13, 604, "eb8e9b1044bc3732a62dc6371b0f7101622393d4"},  // vls1.cat
    {ArcId::kChr, 14, 5122048, "0075d9b08184b185e527950aafde8471820261d4"},  // vcr1.tpr
    {ArcId::kChr, 15, 860, "75bb2ae29b372e701f6ec716cef77251de7230a8"},  // vcr1.cat
    {ArcId::kChr, 16, 5105664, "dc71c50e1b25ede83ee948a2e62b9efc9e10f34d"},  // vht1.tpr
    {ArcId::kChr, 17, 740, "71124ad920790a57266f87409a999eb0a4b1bdd9"},  // vht1.cat
    {ArcId::kWertwo, 26, 6793216, "71323f2e978cb5e1afa9cc306f60c0c3c8ae438a"},  // vks_ch_d
    {ArcId::kWertwo, 27, 328004, "a048e3814fec7bcbbe53e6b63945c94ba0dfe6c2"},
    {ArcId::kWertwo, 40, 2324480, "e8bfb9b3a24f6527867035b7d3cc23d416c3f718"},  // vks_cs_a
    {ArcId::kWertwo, 41, 75876, "632f1990c62508fbc3f884b8cf53b615404dc17f"},
    {ArcId::kWertwo, 70, 8001536, "eb61ae159c3ff4c6f50b2f287e5d46740cbdcace"},  // vks_on_o
    {ArcId::kWertwo, 71, 343184, "5feffee87a48ce220c0a87c3ec2cbf3d53388d06"},
    {ArcId::kWertwo, 64, 2004992, "6ca74b331fa8f9fc9994dc94482d9e5be06acb8d"},  // vks_hn_i
    {ArcId::kWertwo, 65, 75428, "053d36c88bd4f580caa73b955307de46d13e52cd"},
    {ArcId::kWerone, 14, 1878016, "b29ccd5c8b31f0ca5e1617fd459339e924fb3bb1"},  // vay_cs_b
    {ArcId::kWerone, 15, 74836, "e0c02b5753b2550fdec028b27563db1b7659f248"},
    {ArcId::kWerone, 50, 7256064, "586bb8473cac3f4ad63feae598fb4d3c0c5f6a1b"},  // vay_on_k
    {ArcId::kWerone, 51, 328164, "d98dbeba401aee82bf65b7fde8f760517322f04b"},
    {ArcId::kWerone, 56, 7559168, "c65a8f29969742af04ab8b72dc42a03ce463cff1"},  // vay_sk_d
    {ArcId::kWerone, 57, 352824, "f87ba3b7ab078cfc5b0f9c26be64e9510546d0e6"},
    {ArcId::kWerone, 300, 1898496, "4dfac3c0f4785b775605d6d45ab49b8f07e8eae6"},  // vht_cs_f
    {ArcId::kWerone, 301, 67684, "3abb60baaf20d6475230b73b9866d5cafcf61cc3"},
    {ArcId::kWertwo, 20, 5709824, "3a10459ce8c16ead1de8b21fbbd966718a6d09f5"},  // vht_sp_h
    {ArcId::kWertwo, 21, 387988, "d49d4b08986c8daa6677df9760788dfe3c039915"},
    {ArcId::kWerone, 314, 8071168, "d6e8f1224f91237d2f1371268b63fd34774bca75"},  // vht_on_e
    {ArcId::kWerone, 315, 328076, "8479dbd22810ca5e420f13676625eb084a554866"},
    {ArcId::kWertwo, 106, 7356416, "4ece8f5128ab6189dce794544a4bc541ca90d2ec"},  // vks_wi_b
    {ArcId::kWertwo, 107, 328108, "2b9fd1a8e15038cd2a959aff201c39ba473838a3"},
    {ArcId::kWerone, 104, 2041856, "3aaf120908c3ca2e3f9d18e8731fdc7cbea719fc"},  // vco_cs_i
    {ArcId::kWerone, 105, 80636, "0c6d912498e68c7dab475051fced29d9c0ebd7cc"},
    {ArcId::kWerone, 148, 8110080, "35ff967dfe1a24e6c7b94e15d8cbc4e12983a54f"},  // vco_sk_c
    {ArcId::kWerone, 149, 951616, "1d30a9b7b2f7c10473b6837b4d612fb357de1b01"},
    {ArcId::kWerone, 256, 7483392, "718e2cb917869ad5907280bfe885dfc9a478be49"},  // vhe_on_c
    {ArcId::kWerone, 257, 399388, "8eaf3c195ffc787e8ac320fb1e8f20e5f93141db"},
    {ArcId::kWerone, 98, 5888000, "6bbdf26aa51e250550c7f8ec4134e3cc708ef8a6"},  // vco_ch_f
    {ArcId::kWerone, 99, 513788, "e6ee6a1347bb5e8eaf32aa34b9725f3aae5c2745"},
    {ArcId::kWerone, 230, 6137856, "529903dc435f269cc1f7bc2aa808d687d4bde96f"},  // vhe_cm_a
    {ArcId::kWerone, 231, 328076, "2de8664b67bbb9b9f9676c337a78537d44f31fe2"},
    {ArcId::kWerone, 264, 6207488, "faa817610cee1cdd5aefcdb58beec1da36b2e777"},  // vhe_on_d
    {ArcId::kWerone, 265, 327996, "bae355dceadd33e35236717cc4c848741825b124"},
    {ArcId::kWerone, 282, 6502400, "6316d21bfaa5125240b60107c66ec5a7c15d010d"},  // vhe_sk_a
    {ArcId::kWerone, 283, 951312, "3e72583a2644dd21e60d2e54660f69220b1d395c"},  // also the generated cloth's donor
    {ArcId::kWerone, 244, 7682048, "ea32c4c219108093c4529e06b58be9a0b3fcf46e"},  // vhe_dl_l
    {ArcId::kWerone, 245, 491720, "960f09118cadf501a3057f2e5100feb81fa48826"},
    {ArcId::kWertwo, 220, 1943552, "66de500712ffd31cd6ae34bdc684343beb2c8c1a"},  // vls_cs_h
    {ArcId::kWertwo, 221, 76084, "b7030f790081398f5657dcaaf97272fc8946f8a8"},
    {ArcId::kWertwo, 254, 3725312, "61059b53dd740c4cd33c481bffecab6365f70d4f"},  // vls_on_j c1
    {ArcId::kWertwo, 255, 328028, "e7cbfd8fee37fe5803116706643b60c1ad33672f"},
    {ArcId::kWertwo, 258, 7809024, "06ae4f43dce1a8441017c0ad767c67319cc20b86"},  // vls_sp_a
    {ArcId::kWertwo, 259, 328052, "07708004f8476016e2d29a6dbd939de72133009f"},
    {ArcId::kWerone, 184, 1562624, "15792576511e0cd5606c619590f50ec38bf0ebad"},  // vcr_cs_g
    {ArcId::kWerone, 185, 73996, "d2260e094e42f2b2fd6fadc316fbc86969bbcefb"},
    {ArcId::kWerone, 206, 5175296, "646983a8c7eee60a1d8a613bc991aa564be926b5"},  // vcr_on_n
    {ArcId::kWerone, 207, 328060, "0ce8e7c9b9c1f17b27fd73ae53a716e0f09d578e"},
    {ArcId::kWerone, 172, 5613568, "71f346d369d035842024ec7900e9a20cffd27951"},  // vcr_ch_e
    {ArcId::kWerone, 173, 327908, "f253e57cd401b658628ed6f91526526547fffc72"},
    {ArcId::kWerone, 178, 6187008, "2ef1b27e2f4c34aa983f25b65bb26c3a989e6dc1"},  // vcr_cm_c
    {ArcId::kWerone, 179, 687936, "e569d157117362926ccbbcdec743dd3614cd8f08"},
    {ArcId::kWertwo, 120, 1974272, "741c34da4598cd3f7f5449130089adacde384e96"},  // vle_cs_c
    {ArcId::kWertwo, 121, 65700, "cb16dd8d33ff2433788993ffadc5193c0a5ac72d"},
    {ArcId::kWertwo, 168, 3774464, "14cccbccb6015829723a095929b14f0f0d53ac23"},  // vle_on_i c2
    {ArcId::kWertwo, 169, 201600, "0a8358ec0c20e8cd439af99f4a40669a075b75d8"},
    {ArcId::kWertwo, 202, 8241152, "923cc2670dfb8557cd30f709c7d94f45c436e69e"},  // vle_sk_h
    {ArcId::kWertwo, 203, 381904, "ab9bb997153df18f1b58e28645f4966b6fc2cfc7"},
    {ArcId::kWertwo, 122, 7329792, "5d71292c35ce0a7494a811c3817422264d6057ee"},  // vle_dl_a
    {ArcId::kWertwo, 123, 641236, "39c93dfa427d20f1379a2d979263f2ab5c4a2db9"},
    {ArcId::kWertwo, 290, 1701888, "17ce10081be11caf6f866f39a0fc5f701b648c8a"},  // vtn_cs_e
    {ArcId::kWertwo, 291, 98596, "3412450e9b719264204d295f4081ff651a27d6eb"},
    {ArcId::kWertwo, 284, 5564416, "c2ac56726fa17d7b00a0d382b677c607fa13347e"},  // vtn_ch_i
    {ArcId::kWertwo, 285, 400708, "2e2265edb5eb2cf5000f9ac3e9dbf7c29e0dd4f8"},
    {ArcId::kWertwo, 320, 7407616, "406eb8ccd5d4434c47e5d089bc58433c7b6e25c6"},  // vtn_sh_c
    {ArcId::kWertwo, 321, 730208, "daa09ca50e2341296ba7a81c45d87724303c1cbe"},
    {ArcId::kWertwo, 242, 6600704, "7cc3928e9544c06db5952c61b327d41287adfc23"},  // vls_on_b c1
    {ArcId::kWertwo, 243, 348432, "6b18080338dce6d8a45579f9b80f0e68051c1440"},
    {ArcId::kWertwo, 100, 8181760, "a42774afd1de523c662e53972db760c678f11b2b"},  // vks_sp_d
    {ArcId::kWertwo, 101, 328084, "0612417ea67494d63b8da4abf992cfb21d68ccd2"},
    {ArcId::kWertwo, 28, 7116800, "86422e596e2be0717a7c24fdc3c162a15f42b3c0"},  // vks_ch_d c1
    {ArcId::kWertwo, 29, 328004, "a048e3814fec7bcbbe53e6b63945c94ba0dfe6c2"},
    {ArcId::kWertwo, 128, 7862272, "770da332ab124061c9d22cedc951123b58b8c691"},  // vle_hn_a
    {ArcId::kWertwo, 129, 447676, "70550d3b8f3786eb1d142bb2896024c3c0f19da6"},
    {ArcId::kWerone, 334, 7419904, "4d5636395337e801ff600fbb53c91f3e8254b66e"},  // vht_sh_g c2
    {ArcId::kWerone, 335, 328068, "20a072adadd11ad2615566ad86f4e2ea71ba9de0"},
    {ArcId::kWerone, 320, 7940096, "fe847d1f86d4ca95d348f17be9e9ccec999f6bf4"},  // vht_on_e c3
    {ArcId::kWerone, 321, 328076, "8479dbd22810ca5e420f13676625eb084a554866"},
    {ArcId::kWerone, 142, 8165376, "7d13c820745ffcfb8fa8e787581dcf6f47af07ef"},  // vco_sh_f
    {ArcId::kWerone, 143, 328172, "076cc94769a617e8922c1eff37c7e56032d6216d"},
    {ArcId::kWerone, 270, 8136704, "e413b4157bb1291547dff17e69a515d3dc119723"},  // vhe_on_l
    {ArcId::kWerone, 271, 328036, "786865151f4cdae8aeb671951da0b1dd8af83c89"},
    {ArcId::kWerone, 100, 7526400, "db5acd173f41fe3b2902a96d9dac639925482bfb"},  // vco_ch_f c1
    {ArcId::kWerone, 101, 513788, "44840a7bf08c254e1c2d00e684b99cab90757d5a"},
    {ArcId::kWerone, 102, 7526400, "087df9d8be04efe7a70d5c3fbc913403d588693f"},  // vco_ch_f c2
    {ArcId::kWerone, 103, 513788, "d31130819ef5bc93c7ac6a429869d35f8a57991a"},
    {ArcId::kWerone, 274, 8144896, "ea22f5d0ae2af750e3c3de489ea3dc73abcf67be"},  // vhe_on_l c2
    {ArcId::kWerone, 275, 328036, "ede8af6fe06fcd9a91337be8fe90cc08791da8f2"},
    {ArcId::kWerone, 232, 6137856, "0bac8a196b39d4703e50855d3f4914d91db15bcc"},  // vhe_cm_a c1
    {ArcId::kWerone, 233, 328076, "2de8664b67bbb9b9f9676c337a78537d44f31fe2"},
    {ArcId::kWerone, 236, 1771520, "e0b47e97f31593abb5d982cf35f00d57343f2539"},  // vhe_cs_d
    {ArcId::kWerone, 237, 72948, "ea33c113fd37f12373456aafbc9fa64e80823d8a"},
    {ArcId::kWerone, 76, 7559168, "c4f0311890f870335e63ab957411fb785da65f58"},  // vay_wi_c c1
    {ArcId::kWerone, 77, 327956, "d7cd27b2db2df159c93b917a51d6f5146d04f7d9"},
    {ArcId::kWertwo, 268, 6739968, "3bdaee06c4e8679ece271cfb34e673bd25f30360"},  // vls_tk_a c2
    {ArcId::kWertwo, 269, 328260, "bcf1d451055aee5131357a29e9bd7873f2651393"},
    {ArcId::kWertwo, 266, 6739968, "8d1029554c1d66f062e18045c419dbfd25c71734"},  // vls_tk_a c1
    {ArcId::kWertwo, 267, 327996, "9b9548457c370c95d2a102345afcf8b8c80f7d96"},
    {ArcId::kWerone, 212, 7473152, "477cb436051d1de9a610e7d8328981db5fd667fe"},  // vcr_sp_c
    {ArcId::kWerone, 213, 328028, "d199149801d5fb22007bb56b2a2463af6c231687"},
    {ArcId::kWerone, 186, 6846464, "a474f29908bc0488d2265bad008bf6dcef1a4d90"},  // vcr_hn_c
    {ArcId::kWerone, 187, 328116, "7674f839870694479208f02497d94b0a685d1f9f"},
    {ArcId::kWertwo, 306, 7088128, "7be0b36c83220514cc062c47e4b7e63c1d73f3c5"},  // vtn_on_m c1
    {ArcId::kWertwo, 307, 354472, "c8cfb94ef64738b89c0395d1094350b21a6a0dfc"},
    {ArcId::kWertwo, 210, 7712768, "9e92d60cf1ce25c9d159c0dbf8a9831a8f8822eb"},  // vle_tk_c c1
    {ArcId::kWertwo, 211, 451980, "c90e379706b5b8f6198a589ae0d2bf782b551910"},
    {ArcId::kWertwo, 198, 8093696, "08f8f539cd51023283abf979d9ea5e271c283ccb"},  // vle_sh_b c1
    {ArcId::kWertwo, 199, 328004, "9bdedd3633a3978d41ddc4a91e7ad801f7860b61"},
    {ArcId::kWertwo, 200, 8171520, "076c9ee7902e3b1ad9f9b24ec2fa534ef5be5b98"},  // vle_sh_b c2
    {ArcId::kWertwo, 201, 328004, "9bdedd3633a3978d41ddc4a91e7ad801f7860b61"},
    {ArcId::kWertwo, 314, 7948288, "1ec0693037020fa0664c58825d5299a669617110"},  // vtn_on_y
    {ArcId::kWertwo, 315, 327980, "e7059e5cd1f5a62b171a6575ba418f36a76b32b4"},
    {ArcId::kWertwo, 330, 7927808, "9a8957e2837bd95670a239b846a8249c58e48fda"},  // vtn_sp_e c2
    {ArcId::kWertwo, 331, 328116, "bda299d0f7ccada87308234588dd0295cff456b8"},
    {ArcId::kWertwo, 334, 7649280, "4ee34a84e5103eb46bf3f0a976eda0036f975ee0"},  // vtn_tk_b c1
    {ArcId::kWertwo, 335, 456084, "676783b4e40ffd65a74afa8413d531f9adabcddd"},
};
static_assert(std::size(kDiscEntries) == 134);

// The per-girl table. Reference = hand donor except Tina's hands.
constexpr GirlRecipe kGirls[] = {
    {"vks", 5, 2,
     {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"}, {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},
     {ArcId::kChrone, 51, 8574976, "4a269fd7203f6cf0be1e4ff78ad938f57ae6c88d"}, {ArcId::kChrone, 52, 840240, "5632438e49986549d1e8b54e06ba203b251234a4"},
     0xB00000, 0x200000, false, false, false, true},
    {"vay", 13, 10,
     {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"}, {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},
     {ArcId::kChrtwo, 116, 6625280, "43e8ed7c4e27303e70b7b768a2ce6c4cc97497fc"}, {ArcId::kChrtwo, 117, 704096, "bd684cd14799e2f29bce2c26e45756b305ee379b"},
     0x900000, 0x200000, false, false, false, false},
    {"vht", 21, 16,
     {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"}, {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},
     {ArcId::kChrthree, 72, 10311680, "6a6711bcc58a209c4dfdf5ac7a8292da087f7024"}, {ArcId::kChrthree, 73, 850832, "cc96e226f8930173a169e80865ad256198eaede5"},
     0xC00000, 0x200000, false, false, false, false},
    {"vco", 10, 6,
     {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"}, {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},
     {ArcId::kChrtwo, 40, 7481344, "dde5c97bd82900ab8aa1b6bb9af615b99e1eaf7c"}, {ArcId::kChrtwo, 41, 1129760, "5619b013e65fcaf721180232fbbcb18f96f6493c"},
     0xCB0000, 0x300000, false, false, false, true},
    {"vhe", 7, 4,
     {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"}, {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},
     {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"}, {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"},
     0xFA0000, 0x200000, false, false, false, false},
    {"vls", 15, 12,
     {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"}, {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},
     {ArcId::kChrthree, 10, 7575552, "d47be31cab77a819982c22760354fae6df46af2f"}, {ArcId::kChrthree, 11, 892880, "0e4756968dd5a38761220689f387b3908c57660a"},
     0xC00000, 0x200000, false, false, false, false},
    {"vcr", 20, 14,
     {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"}, {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},
     {ArcId::kChrthree, 54, 10745856, "b5c881d02362aba9f623b296a56e33b45c89365f"}, {ArcId::kChrthree, 55, 668384, "a72cc2ab91d36907439a9d87590a206415abd54e"},
     0xC40000, 0x200000, false, false, false, false},
    {"vle", 12, 8,
     {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"}, {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},
     {ArcId::kChrtwo, 102, 5240832, "2455e7474f14fc76dd957528830ed32552982ef9"}, {ArcId::kChrtwo, 103, 740736, "391df6b6242f35114fc84d217296c47a380ea8b3"},
     0xC00000, 0x200000, true, false, false, true},
    {"vtn", 1, 0,
     {ArcId::kChrone, 11, 14624768, "d8dce130e6381f9e4d8d31cb2cd0c019ee931319"}, {ArcId::kChrone, 12, 1053392, "bf6b9f17ab556c5feee87a11284ae89bf190a590"},
     {ArcId::kChrone, 13, 15509504, "4c377f1e74c0411bb85267b82aa74c681fb07b27"}, {ArcId::kChrone, 14, 1056320, "5b820422d0559dbb24563cfaf566a845ac019727"},
     0x1400000, 0x400000, false, true, true, false},
};
static_assert(std::size(kGirls) == 9);

// The 58 suits in picks order: design, colour, girl, DOAX2 archive, .tpr entry, bust strengths [down, up] from
// the reference converter's bust strengths file, the four cloth options, back margin, hamstring sink, strap fade, and the
// output .tpr and .cat size and SHA-1 from the 0.4.0 oracle's manifest.
constexpr SuitRecipe kSuits[] = {
    {"vks_ch_d", 0, "vks", ArcId::kWertwo, 26, 0.562, 0.704, false, false, false, false, 0.0, 0.0, 0.0,
     8732672, "39aedf9fa32b261241c7e1899d8cd36dea217ece", 1032032, "f6a7562bc7f59ec6ed2314fee3f875aac5410c37"},
    {"vks_cs_a", 0, "vks", ArcId::kWertwo, 40, 0.561, 0.706, false, false, false, false, 0.0, 0.0, 0.0,
     8609792, "d6154747531993bba74662234d7446f7c63c1d59", 1020848, "67d2c7a467b042c92751bbbf18d010934ce4a0b1"},
    {"vks_on_o", 0, "vks", ArcId::kWertwo, 70, 0.564, 0.712, false, true, false, false, 0.0, 0.0, 0.0,
     8974336, "2adb2221c7a8e5ce75abb047c6c9d9ebb0bd0d28", 1050448, "06374e8c2f53b0336fb44fa42c294847d0e4d14f"},
    {"vks_hn_i", 0, "vks", ArcId::kWertwo, 64, 0.564, 0.712, false, false, false, false, 0.0, 0.0, 0.0,
     8060928, "b140467ead7da88a769c8cc0f5a1286cfebf4e72", 987360, "6a56d8a3041854d609d2b2032cdc3c5a345332af"},
    {"vay_cs_b", 0, "vay", ArcId::kWerone, 14, 0.557, 0.422, false, false, false, false, 0.0, 0.0, 0.0,
     8036352, "7b3288a487f1c4b7a251337ce0a74f232fbc3ee0", 895568, "f35518d4006eda59cc1ef141f704c130b08635ac"},
    {"vay_on_k", 0, "vay", ArcId::kWerone, 50, 0.552, 0.416, false, false, false, false, 0.0, 0.0, 0.0,
     8544256, "eb904d8cc32bc9dd4435d3206e30aa57034f3a6f", 877552, "daef67de9cede51e0ede53d81ab3e1adaa984872"},
    {"vay_sk_d", 0, "vay", ArcId::kWerone, 56, 0.563, 0.427, false, false, false, false, 0.0, 0.0, 0.0,
     8142848, "2ab1030d8d867c89b9c8224e13170f57f0444845", 853600, "41150f29dd04b9894b125fb6255af82e96c40d83"},
    {"vht_cs_f", 0, "vht", ArcId::kWerone, 300, 0.417, 0.343, false, false, false, false, 0.0, 0.0, 0.0,
     7573504, "192fdb8da0dc79eb591682dc12805202829dd107", 833968, "462a8efab99dd85ee5767a07e64a1da5e19b58d8"},
    {"vht_sp_h", 0, "vht", ArcId::kWertwo, 20, 0.418, 0.342, false, false, false, false, 0.0, 0.0, 0.0,
     7872512, "07c1b65c32102d94cb4479800eb00b727afed389", 848848, "5f9b9d40c034edac2aada3aa8dd1c629ff502c08"},
    {"vht_on_e", 0, "vht", ArcId::kWerone, 314, 0.419, 0.344, false, false, false, false, 0.0, 0.0, 0.0,
     9187328, "8c9fba480656dad78703f083d5a78437f16c8976", 859952, "6b650bb4180c44286a1f3080f962ece5500ebb51"},
    {"vks_wi_b", 0, "vht", ArcId::kWertwo, 106, 0.583, 0.575, false, false, false, false, 0.0, 0.0, 0.0,
     8949760, "5bf3acff2682e82d9dce5731d27635e86530f64c", 910976, "01ab0faf557802e117d46fb59d54e9224a136c92"},
    {"vco_cs_i", 0, "vco", ArcId::kWerone, 104, 0.606, 0.408, false, false, false, false, 0.0, 0.0, 0.0,
     7958528, "02d55b632b35e789ac6ef6397abbb653884adccf", 1081232, "9c022df867883a5f6f3262b62af622ec6bff4f0e"},
    {"vco_sk_c", 0, "vco", ArcId::kWerone, 148, 0.601, 0.403, true, false, true, false, 0.0, 0.0, 0.0,
     8368128, "ae63850fa4366b27b39769182f6bc2d846aee765", 1248720, "60d8b1a47a09a75728d0a839d64b087e5845fa59"},
    {"vhe_on_c", 0, "vco", ArcId::kWerone, 256, 0.525, 0.425, false, false, false, false, 0.0, 0.0, 0.0,
     8056832, "c89e23dab9bbf89d8fc36fd453f6efa9f4a31ea8", 1234752, "a836a5ed0718f3469608e0c6c57bb96ba648d349"},
    {"vco_ch_f", 0, "vco", ArcId::kWerone, 98, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     8056832, "99956ac24a121cb0fc060aca4ff9e82bc1f13687", 1125472, "9b8a3d460b70d65b0887abe0902ae904998011f5"},
    {"vhe_cm_a", 0, "vhe", ArcId::kWerone, 230, 0.748, 0.474, false, false, false, false, 0.0, 0.0, 0.0,
     7860224, "a0486b344a550a481d5c3c3e66f27c2d49b849a1", 787680, "01bf9bd1f67fc29cd934ae854b188ca32bc524c1"},
    {"vhe_on_d", 0, "vhe", ArcId::kWerone, 264, 0.749, 0.475, false, false, false, false, 0.0, 0.0, 0.0,
     8269824, "f2bea84b6c92ebc23fc2dc37e9c82e2511e3831f", 779456, "5a3a57023c281f35178399d2c49ed16306fb16d2"},
    {"vhe_sk_a", 0, "vhe", ArcId::kWerone, 282, 0.75, 0.475, true, false, false, false, 0.0, 0.0, 0.0,
     7925760, "e9efe8108f3e63867087c7754697d755ad25a9a1", 932480, "a22fab742bf87b6de55aa37bd118ded1590d8062"},
    {"vhe_dl_l", 0, "vhe", ArcId::kWerone, 244, 0.745, 0.469, false, false, false, false, 0.0, 0.0, 0.0,
     8056832, "c25b6a557d57aeccc79627fe35f00747bb7b10b0", 918336, "085f764441fc0e769747690690c3465420da204a"},
    {"vls_cs_h", 0, "vls", ArcId::kWertwo, 220, 1.0, 0.488, false, false, false, false, 0.0, 0.0, 0.0,
     7639040, "1e8e8ae89649626ba21d29990cf9c6c2f93b2b96", 984208, "e6fa743f95675ad425bc05de513f55211e01b87c"},
    {"vls_on_j", 1, "vls", ArcId::kWertwo, 254, 1.0, 0.491, false, false, false, false, 0.0, 0.0, 0.0,
     6774784, "b782b500b7b169516735ffb2eab856dba910cc0c", 916256, "2c06877ae285c5fc01f042ff80d47125e3fc2994"},
    {"vls_sp_a", 0, "vls", ArcId::kWertwo, 258, 1.0, 0.487, false, false, false, false, 0.0, 0.0, 0.0,
     9760768, "70fb3c99d7ec7ca8a20361eea445d258af069fa6", 1004848, "c409312ac14ef425446799ce0b36697289a14a86"},
    {"vcr_cs_g", 0, "vcr", ArcId::kWerone, 184, 0.873, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     7274496, "c41455e238392559eb52c105068fc9a3c0a4772b", 792224, "605a311170f49a0a35687f2d3536b7914c082b4c"},
    {"vcr_on_n", 0, "vcr", ArcId::kWerone, 206, 0.875, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     6701056, "ae427d7288ee9ef9b84021a44154ae4c09a8ff92", 739744, "0ae1a7f661cb6f73e8b882e56577d80ed8c0c113"},
    {"vcr_ch_e", 0, "vcr", ArcId::kWerone, 172, 0.874, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     7712768, "b89e4e015d04760f52161931c1b6f437629c8fd0", 834784, "47e352f5c81da2e8db293f923106a2465079657d"},
    {"vcr_cm_c", 0, "vcr", ArcId::kWerone, 178, 0.859, 0.377, true, false, true, true, 0.0, 0.0, 0.035,
     7970816, "4ad18b6abdee92791997b0d7fedd86e1802591ef", 855136, "73f975ef89ab1f0e2f2bfb77f0089a7ca9199219"},
    {"vle_cs_c", 0, "vle", ArcId::kWertwo, 120, 0.493, 0.458, false, false, false, false, 0.0, 0.0, 0.0,
     7704576, "5abc0d083632e7c5f50944f5a4fbc5bbe29fbbff", 761616, "e23c58b93448daae01a0a1d7c1ef2922cfe76d76"},
    {"vle_on_i", 2, "vle", ArcId::kWertwo, 168, 0.495, 0.46, true, false, true, true, 0.012, 0.008, 0.0,
     9863168, "c3fb3eefeefbfbf39d046a919c86feb531d9fa4a", 890224, "ed33eba92764920abe7730e6ef19f052fe674982"},
    {"vle_sk_h", 0, "vle", ArcId::kWertwo, 202, 0.497, 0.464, false, true, false, true, 0.0, 0.0, 0.0,
     8929280, "ae2197ec014bf2e833c19645cac5d4badb6db247", 851776, "b40b9ec0b173a8f1808af0672a2188b9b0469cd9"},
    {"vle_dl_a", 0, "vle", ArcId::kWertwo, 122, 0.484, 0.444, false, false, false, false, 0.0, 0.0, 0.0,
     8630272, "ffa2bc37c4d03fc8982d6cd8103416e4192721e6", 823440, "5ffc51e20b061513ab6b893694884186fe5744fe"},
    {"vtn_cs_e", 0, "vtn", ArcId::kWertwo, 290, 0.75, 0.527, false, false, false, false, 0.0, 0.0, 0.0,
     10457088, "5bc2fb730ec4aa59235eb21b5cff3b7b59c43f66", 1299392, "4dbcdd6defde1d216e999edf076f6764949e0ea3"},
    {"vtn_ch_i", 0, "vtn", ArcId::kWertwo, 284, 0.747, 0.523, false, false, false, false, 0.0, 0.0, 0.0,
     9977856, "975615e775fc2cb9914ef83a01d03f5778f8e51b", 1327584, "2f51717f0f700a62c669f2dbb4813a61402dbc30"},
    {"vtn_sh_c", 0, "vtn", ArcId::kWertwo, 320, 0.751, 0.53, true, false, false, false, 0.0, 0.0, 0.0,
     10846208, "f8293fceb5b149ae8551ee42fa88dd2a651a6547", 1319936, "23171ec3a3d43fefd77914e506e388814a9bec3e"},
    {"vls_on_b", 1, "vtn", ArcId::kWertwo, 242, 0.708, 0.42, false, false, false, false, 0.0, 0.0, 0.0,
     10219520, "2331dddef539b7b4b75e67a55750b5ebef1f7f32", 1249504, "bf851c81265b8c7c0ca0c761032b4d6067837a6c"},
    {"vks_sp_d", 0, "vks", ArcId::kWertwo, 100, 0.564, 0.71, false, false, false, false, 0.0, 0.0, 0.0,
     10416128, "ae19a66e0e843e662ad66fbf247137f18f65b0e6", 1008256, "3c75bc97f9f2d03b3a9fcf95bb93934edfb71353"},
    {"vks_ch_d", 1, "vks", ArcId::kWertwo, 28, 0.562, 0.704, false, false, false, false, 0.0, 0.0, 0.0,
     8757248, "8a0ad52ab93de2331dad54994bc2cd23a2648bf4", 1032032, "771b93999c807a9adfc7c0ab3b007b5d22fcd6e4"},
    {"vle_hn_a", 0, "vks", ArcId::kWertwo, 128, 0.566, 0.709, false, false, false, false, 0.0, 0.0, 0.0,
     9162752, "7a5cddfa15acb7c274c936f524a66a6a1abb978f", 1070384, "314e6da07c5ef8b9baa95fa4f95897567665db65"},
    {"vht_sh_g", 2, "vht", ArcId::kWerone, 334, 0.418, 0.342, false, false, false, false, 0.0, 0.0, 0.0,
     8278016, "c0d9274070cccaca3f5ebf262063c5f14158e9a2", 910608, "233f45682a926787c07cf5cd07b1322c7fc7a18f"},
    {"vht_on_e", 3, "vht", ArcId::kWerone, 320, 0.419, 0.344, false, false, false, false, 0.0, 0.0, 0.0,
     9056256, "e66b9d16017bc53fb4c4ae42d6441e52c768a609", 859952, "6b650bb4180c44286a1f3080f962ece5500ebb51"},
    {"vco_sh_f", 0, "vco", ArcId::kWerone, 142, 0.603, 0.404, false, false, false, false, 0.0, 0.0, 0.0,
     7933952, "7e94ab1cfc3e94500cbddafc32b5b46e316038f3", 1097424, "26824700494fdde1b63864a980cf6abb5ed40a59"},
    {"vhe_on_l", 0, "vco", ArcId::kWerone, 270, 0.592, 0.394, false, false, false, false, 0.0, 0.0, 0.0,
     9412608, "6f2016b767ae147469eb2ff41e453a7c7d119406", 1065152, "96c747c94cb3c14be8f53710bd2b16f620788f3e"},
    {"vco_ch_f", 1, "vco", ArcId::kWerone, 100, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     9695232, "55ec8af3b50408028b81a0802e0853a8803cc829", 1125472, "ad2c3e86442339660e6ee72ea6adcbdef6cefa8b"},
    {"vco_ch_f", 2, "vco", ArcId::kWerone, 102, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     9695232, "3903bf57a20cc3ecb27c262417b2a3ba9ac29759", 1125472, "7ed4ab8fec014ee1ef50a5e087458b49b09d9f28"},
    {"vhe_on_l", 2, "vhe", ArcId::kWerone, 274, 0.747, 0.468, false, false, false, false, 0.0, 0.0, 0.0,
     9347072, "33fe84dfae8345f2145c1bb013b7f52ad1fb7130", 766176, "0f160ca2c2cd084c7355a6de3fa59c2b4ebc1814"},
    {"vhe_cm_a", 1, "vhe", ArcId::kWerone, 232, 0.748, 0.474, false, false, false, false, 0.0, 0.0, 0.0,
     7860224, "bf34805200fbb4df1a19256474e859dde3245186", 787680, "01bf9bd1f67fc29cd934ae854b188ca32bc524c1"},
    {"vhe_cs_d", 0, "vhe", ArcId::kWerone, 236, 0.75, 0.475, false, false, false, false, 0.0, 0.0, 0.0,
     7528448, "44b7b380d47cc74885d9de9e7785bbd7538a918a", 799264, "5c4b48f8c1528512c91be95cdc9d09de7461a99c"},
    {"vay_wi_c", 1, "vls", ArcId::kWerone, 76, 1.0, 0.491, false, false, false, false, 0.0, 0.0, 0.0,
     8925184, "62d946f4f357a2dc3377accb827ad2d90353fddf", 1030976, "e9dafd29ef4a1040e50481e6ad7a2cfb13ff53cc"},
    {"vls_tk_a", 2, "vls", ArcId::kWertwo, 268, 1.0, 0.489, false, false, false, false, 0.0, 0.0, 0.0,
     8212480, "858077d2c2a427268fb5e36569b646c6de540aa5", 989376, "e7730002f24a93a63bee55fbd9476d2378f8f4a9"},
    {"vls_tk_a", 1, "vls", ArcId::kWertwo, 266, 1.0, 0.489, false, false, false, false, 0.0, 0.0, 0.0,
     8212480, "685ce97446e93ad4e5975d0b22d04d82346ed99c", 989376, "e7730002f24a93a63bee55fbd9476d2378f8f4a9"},
    {"vcr_sp_c", 0, "vcr", ArcId::kWerone, 212, 0.878, 0.387, false, false, false, false, 0.0, 0.0, 0.0,
     9502720, "1e0cae3d99004fc978b959f4eee87aba871306a3", 862832, "b25d9b9ff90f329ba1d75b131222c774e1f0531d"},
    {"vcr_hn_c", 0, "vcr", ArcId::kWerone, 186, 0.874, 0.384, false, false, false, false, 0.0, 0.0, 0.0,
     8880128, "79dfe3de2376b0cd22c39b5596f4ea743012e729", 805024, "0e3fe4d9df0df665ded7a8186938b5eab461de35"},
    {"vtn_on_m", 1, "vcr", ArcId::kWertwo, 306, 0.875, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     8830976, "4141a4a29acf57fecc6721c2021dc3d838cb2b47", 761504, "2a62bb4d06a6b7e5b646005048102c6327893cc6"},
    {"vle_tk_c", 1, "vle", ArcId::kWertwo, 210, 0.494, 0.461, false, false, false, false, 0.0, 0.0, 0.0,
     8097792, "36a8a1771abd6e8858054e0e773a682dbe43a16a", 789824, "fa048b500239c591ca2c3c45a3fe91bcaac24c78"},
    {"vle_sh_b", 1, "vle", ArcId::kWertwo, 198, 0.495, 0.46, false, false, false, false, 0.0, 0.0, 0.0,
     7749632, "f23b8983f692bf630ca5ce5b2d901e2e3d44067b", 752288, "1dfa0ab73cd4d5e8e16ffbf117c6539dd1f54d82"},
    {"vle_sh_b", 2, "vle", ArcId::kWertwo, 200, 0.495, 0.46, false, false, false, false, 0.0, 0.0, 0.0,
     7782400, "b6fd830e2636b62c4b6265e8e9a6674bee6df558", 752288, "4f56ac60899de30e18f7d17f458e3dc395e64374"},
    {"vtn_on_y", 0, "vtn", ArcId::kWertwo, 314, 0.744, 0.516, false, false, false, false, 0.0, 0.0, 0.0,
     10346496, "79864d7db1c5d3be35648a7bcee23b410b1f7bd1", 1319264, "b9973394a57483ebf9f8cdc7828c2ddc91192c42"},
    {"vtn_sp_e", 2, "vtn", ArcId::kWertwo, 330, 0.752, 0.531, false, false, false, false, 0.0, 0.0, 0.0,
     12636160, "213d4b77386799f742d6cb7f54f72acb3b0f7e5b", 1275904, "222a5ba42f6074a2ae70ba81dbef9797b6e7bc5c"},
    {"vtn_tk_b", 1, "vtn", ArcId::kWertwo, 334, 0.75, 0.528, false, false, false, false, 0.0, 0.0, 0.0,
     10768384, "abf104f9ad97a0fca759cc718246bc8e6d4cf95d", 1288928, "344c87eafa793e90ff05f5eb900e7ff670c8ad1c"},
};
static_assert(std::size(kSuits) == 58);

}  // namespace

std::span<const GirlRecipe> Girls() { return kGirls; }
std::span<const SuitRecipe> Suits() { return kSuits; }
std::span<const EntryRef> DiscEntries() { return kDiscEntries; }
std::span<const EntryRef> GameEntries() { return kGameEntries; }

EntryRef WaistTemplate(bool tpr) {
  if (tpr) return {ArcId::kChrtwo, 20, 15628288, "4f1826ed62453c616c6ccb6abb6d5c8e017a45b3"};
  return {ArcId::kChrtwo, 21, 706208, "6a2e11883d7acbdf1fc9c4d2931f1b22ff14fef4"};
}
EntryRef GenDonor() { return {ArcId::kWerone, 283, 951312, "3e72583a2644dd21e60d2e54660f69220b1d395c"}; }
EntryRef GenBend() { return {ArcId::kChrthree, 91, 650768, "00b02a74e4c93171b681e23daad29d9c5b2ad1c8"}; }

namespace {

// X040: the entries the 0.4.0 fixes read, beside (not inside) the tables above. SHA-1s hashed from the archives
// (plan ledger X040-E40); index and size from doax2_work/lists_doa4_chrthree.txt:106,140,154 and lists_chr.txt:24,55,74.
constexpr EntryRef kFixGameEntries[] = {
    {ArcId::kChrthree, 104, 4048896, "a500f93524659c552873126e17c4e7eee66070e4"},  // kasAA.tpr (neck cover, head fit)
    {ArcId::kChrthree, 138, 2394112, "e5159b5e1a12a2a8a7d961150006cb38b1719b99"},  // ayaAA.tpr (neck cover)
    {ArcId::kChrthree, 152, 3287040, "64a5378821ee649da9e0926a7bc67cbc644c84b1"},  // criAA.tpr (head fit)
};
static_assert(std::size(kFixGameEntries) == 3);
constexpr EntryRef kFixDiscEntries[] = {
    {ArcId::kChr, 22, 5457920, "05e9c201ea125a18f86b1f9df127c03b14466e39"},  // vksAA.tpr (head fit)
    {ArcId::kChr, 72, 3971072, "5bb8bdf0e6cad300c1ce7eb0621631fa46a14b09"},  // vcrAA.tpr (head fit)
    {ArcId::kChr, 53, 582176, "462c810dcc15ccab5bb0cf94408f812db8a90b54"},   // vleAA.cat (hair shapes)
};
static_assert(std::size(kFixDiscEntries) == 3);

template <size_t N, size_t M>
constexpr std::array<EntryRef, N + M> Joined(const EntryRef (&a)[N], const EntryRef (&b)[M]) {
  std::array<EntryRef, N + M> r{};
  for (size_t i = 0; i < N; ++i) r[i] = a[i];
  for (size_t i = 0; i < M; ++i) r[N + i] = b[i];
  return r;
}
constexpr auto kCheckedDiscEntries = Joined(kDiscEntries, kFixDiscEntries);
constexpr auto kCheckedGameEntries = Joined(kGameEntries, kFixGameEntries);
static_assert(kCheckedDiscEntries.size() == 137 && kCheckedGameEntries.size() == 24);

constexpr T1Layout A = T1Layout::kA, B = T1Layout::kB;
constexpr NeckHead nN = NeckHead::kNone, nK = NeckHead::kKasAA, nA = NeckHead::kAyaAA;
constexpr HeadFit hN = HeadFit::kNone, hV = HeadFit::kVks, hC = HeadFit::kVcr;

// The per-suit fixes in picks order, one row per (design, colour), from doax2_work/oracle_058/flags.tsv (the flags of the
// Python builds that made the 0.4.0 oracle) plus the Stage 1 (X041) flags. t1: layout B on the 16 suits whose forearm is
// already drawn 0x9120/0x9121 (fixes_w/wrist_twist_w.py:84-87; 10 of the first 34, ledger X040-E4, and the extra suits of
// Lisa and Lei). vls_cs_h's "36" builds the live tpr (ledger X040-R28). Columns: design, colour, t1, wrist_w,
// holder_palette_ref, neck, port_chains, chain_head_on_neck, head_fit, chain_rest_pull, hair_shapes, slim, soft_hem,
// skirt_k1, bust_cover, sarong_s2f.
constexpr SuitFix kSuitFixes[] = {
    {"vks_ch_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vks_cs_a", 0, A, false, false, nK, "", true, hV, false, false, true, false, false, false, false},
    {"vks_on_o", 0, A, false, false, nK, nullptr, false, hN, false, false, true, true, true, true, false},
    {"vks_hn_i", 0, A, false, false, nK, "", false, hN, false, false, true, false, false, false, false},
    {"vay_cs_b", 0, B, false, false, nA, "36", false, hN, false, false, true, false, false, false, false},
    {"vay_on_k", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vay_sk_d", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vht_cs_f", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vht_sp_h", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vht_on_e", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vks_wi_b", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vco_cs_i", 0, A, true, true, nN, "36", false, hN, true, false, true, false, false, false, false},
    {"vco_sk_c", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, true},
    {"vhe_on_c", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vco_ch_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_cm_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_on_d", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_sk_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_dl_l", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vls_cs_h", 0, B, false, false, nN, "36", false, hN, false, false, true, false, false, false, false},
    {"vls_on_j", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vls_sp_a", 0, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vcr_cs_g", 0, A, false, false, nN, "36", false, hC, false, false, true, false, false, false, false},
    {"vcr_on_n", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vcr_ch_e", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vcr_cm_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vle_cs_c", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vle_on_i", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vle_sk_h", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vle_dl_a", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vtn_cs_e", 0, A, false, false, nN, "0,1,38", false, hN, false, false, true, false, false, false, false},
    {"vtn_ch_i", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vtn_sh_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vls_on_b", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vks_sp_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vks_ch_d", 1, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vle_hn_a", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vht_sh_g", 2, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vht_on_e", 3, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vco_sh_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_on_l", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vco_ch_f", 1, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vco_ch_f", 2, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_on_l", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_cm_a", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vhe_cs_d", 0, A, false, false, nN, "36", false, hN, false, false, true, false, false, false, false},
    {"vay_wi_c", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vls_tk_a", 2, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vls_tk_a", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vcr_sp_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vcr_hn_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vtn_on_m", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vle_tk_c", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vle_sh_b", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vle_sh_b", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false},
    {"vtn_on_y", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vtn_sp_e", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
    {"vtn_tk_b", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false},
};
static_assert(std::size(kSuitFixes) == 58);
static_assert(std::size(kSuitFixes) == std::size(kSuits));
constexpr bool NoPairRepeats() {
  for (size_t i = 0; i < std::size(kSuitFixes); ++i)
    for (size_t j = i + 1; j < std::size(kSuitFixes); ++j)
      if (kSuitFixes[i].colour == kSuitFixes[j].colour &&
          std::string_view(kSuitFixes[i].design) == std::string_view(kSuitFixes[j].design))
        return false;
  return true;
}
static_assert(NoPairRepeats());  // FixFor looks up (design, colour)

// A (design, colour) not in the table: nothing but T1 at layout A.
constexpr SuitFix kNoFix{"", 0, A, false, false, nN, nullptr, false, hN, false, false, false, false, false, false, false};

}  // namespace

std::span<const EntryRef> FixGameEntries() { return kFixGameEntries; }
std::span<const EntryRef> FixDiscEntries() { return kFixDiscEntries; }
std::span<const EntryRef> CheckedDiscEntries() { return kCheckedDiscEntries; }
std::span<const EntryRef> CheckedGameEntries() { return kCheckedGameEntries; }
std::span<const SuitFix> SuitFixes() { return kSuitFixes; }
const SuitFix& FixFor(const SuitRecipe& suit) {
  const std::string_view d = suit.design ? suit.design : "";
  for (const SuitFix& f : kSuitFixes)
    if (suit.colour == f.colour && d == f.design) return f;
  return kNoFix;
}

}  // namespace doa4::suitconv
