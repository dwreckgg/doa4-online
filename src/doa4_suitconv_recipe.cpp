// Suit converter (Plan 2): the recipe tables. See doa4_suitconv_recipe.h. The rows were built from the per-suit
// and per-girl tables, from the 0.4.1 oracle's output manifest (<doax2_work>/oracle_041/manifest.txt, SHA-1
// 97ce1284aa772c9216d543349af9e7545c5526b0, listed in its SHA1SUMS.txt, SHA-1 99ef45086c6f4670dc7805a7bcd3615d1f5ab725)
// and from the reference converter's bust strengths file, and are checked against them again by
// tests/host/suitconv_inputs_host_test.cpp (DOA4_SUITCONV_ORACLE041_DIR, DOA4_SUITCONV_BUST_FILE) and against the picks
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
// output .tpr and .cat size and SHA-1 from the 0.4.1 oracle's manifest.
constexpr SuitRecipe kSuits[] = {
    {"vks_ch_d", 0, "vks", ArcId::kWertwo, 26, 0.562, 0.704, false, false, false, false, 0.0, 0.0, 0.0,
     8998912, "47725d37ef4c0392d7a19c69793bf8da9f5c09b5", 1032128, "714f9e60895faf513c58aa09012f06d5b4016b18"},
    {"vks_cs_a", 0, "vks", ArcId::kWertwo, 40, 0.561, 0.706, false, false, false, false, 0.0, 0.0, 0.0,
     8884224, "bb0dc0a16f025deed88508093f06cca18c28cb84", 1020944, "f22c15b00bd5ed8b16dab3be11e2c1ae6e3e9b1f"},
    {"vks_on_o", 0, "vks", ArcId::kWertwo, 70, 0.564, 0.712, false, true, false, false, 0.0, 0.0, 0.0,
     9248768, "cbb575d8fa215fc26ede4622f54880e1916ce1c3", 1041280, "32e8941b2a4d5076ca1c30050fdfcb8ae05fe05d"},
    {"vks_hn_i", 0, "vks", ArcId::kWertwo, 64, 0.564, 0.712, false, false, false, false, 0.0, 0.0, 0.0,
     8327168, "c9bf1d51966fb7c38f86fe6671431f429a9d2908", 987456, "96e62d2e3dfbcefa945987487d987d6eef84c0ba"},
    {"vay_cs_b", 0, "vay", ArcId::kWerone, 14, 0.557, 0.422, false, false, false, false, 0.0, 0.0, 0.0,
     8380416, "540acecd41b6770168a5cbd0ba46f5c290819e9a", 895664, "e12f72308394919a0e00c8b22652f2a7f2de7d6c"},
    {"vay_on_k", 0, "vay", ArcId::kWerone, 50, 0.552, 0.416, false, false, false, false, 0.0, 0.0, 0.0,
     8896512, "2bc5220db2844e46a0e37d54c623c24d139f4575", 877648, "28072b6fc8130053fcf52eebf0dabbc36d852d78"},
    {"vay_sk_d", 0, "vay", ArcId::kWerone, 56, 0.563, 0.427, false, false, false, false, 0.0, 0.0, 0.0,
     8491008, "5eb212fb2caf3f5586050dabb3294f75df188e12", 853696, "001c3ab0f4ca0f0f94dee9b0797343ddea46d0f2"},
    {"vht_cs_f", 0, "vht", ArcId::kWerone, 300, 0.417, 0.343, false, false, false, false, 0.0, 0.0, 0.0,
     7983104, "4344788389cc980785533720f00a13d700d96715", 834048, "e1f9d2231c41abda85bf8c0172262cbc31edf05c"},
    {"vht_sp_h", 0, "vht", ArcId::kWertwo, 20, 0.418, 0.342, false, false, false, false, 0.0, 0.0, 0.0,
     8286208, "3d91e30e6e6a7d973a0175677cb5c77ac87beedb", 848928, "48fc2f40890e862678ceb7beccbdabf28809d428"},
    {"vht_on_e", 0, "vht", ArcId::kWerone, 314, 0.419, 0.344, false, false, false, false, 0.0, 0.0, 0.0,
     9613312, "7579d5579207f4ba3abbb584131f589d09494299", 860032, "0bd7822726fdd84007febf6c5636926c54053fb1"},
    {"vks_wi_b", 0, "vht", ArcId::kWertwo, 106, 0.583, 0.575, false, false, false, false, 0.0, 0.0, 0.0,
     9355264, "fa3a454c158d7bea0791d54b24ecc0faf4a713e1", 911056, "0a2ce5f6f302dd3278d5ca256247592030ab5248"},
    {"vco_cs_i", 0, "vco", ArcId::kWerone, 104, 0.606, 0.408, false, false, false, false, 0.0, 0.0, 0.0,
     8368128, "9a47279e8dbe8c6a5bef32d31e05ac4ad6a69841", 1081312, "742146fb8ca8d4e39b63df37bd9aa3450c04f9b8"},
    {"vco_sk_c", 0, "vco", ArcId::kWerone, 148, 0.601, 0.403, true, false, true, false, 0.0, 0.0, 0.0,
     8790016, "a80cc72a3fec90165072c0a5272677caf2f1fb19", 1248800, "cc6b602eb32657a69af72e4f4095a7595d9ab00b"},
    {"vhe_on_c", 0, "vco", ArcId::kWerone, 256, 0.525, 0.425, false, false, false, false, 0.0, 0.0, 0.0,
     8458240, "30b5a339c13959018f53c3a40627255637822454", 1234832, "7e6492847c98762781fb8a14b8d59ec54cee2d74"},
    {"vco_ch_f", 0, "vco", ArcId::kWerone, 98, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     8458240, "958276d3e7b3d3a52b83dade2c684d207d20a338", 1125552, "65557e9d8dc44bac6f20553254f9fdb03ead15eb"},
    {"vhe_cm_a", 0, "vhe", ArcId::kWerone, 230, 0.748, 0.474, false, false, false, false, 0.0, 0.0, 0.0,
     8298496, "2b15878dcb65267547e1073ca953b3cbcc607104", 787760, "1482a0eb21330d6e6ffca0960eee440a07674183"},
    {"vhe_on_d", 0, "vhe", ArcId::kWerone, 264, 0.749, 0.475, false, false, false, false, 0.0, 0.0, 0.0,
     8699904, "92d25b2fe7573f719291ba1141bdc66265318ed2", 779536, "5e8c9b1b46dd7dd001b179aa0a017222e6c13dd2"},
    {"vhe_sk_a", 0, "vhe", ArcId::kWerone, 282, 0.75, 0.475, true, false, false, false, 0.0, 0.0, 0.0,
     8376320, "22b362eae2e530470d675736976297e4f3245a2f", 932560, "006d11748bdf963d0ed76bce962385e8c0e7f71c"},
    {"vhe_dl_l", 0, "vhe", ArcId::kWerone, 244, 0.745, 0.469, false, false, false, false, 0.0, 0.0, 0.0,
     8486912, "4e21351a2dd4a844b86a33e888d4c1af51e0b512", 918416, "e1a5f56814355c0ced9955e9415018e4526538d6"},
    {"vls_cs_h", 0, "vls", ArcId::kWertwo, 220, 1.0, 0.488, false, false, false, false, 0.0, 0.0, 0.0,
     8273920, "fb340aae8b125a98e55401070709d9b00af195ed", 984304, "82214489e6c508f7cb116b29eed1c6640021934b"},
    {"vls_on_j", 1, "vls", ArcId::kWertwo, 254, 1.0, 0.491, false, false, false, false, 0.0, 0.0, 0.0,
     7352320, "83b749595218ebdb42cff1ebb6daab4643fd7bb2", 916352, "faef03be295bc43c1fcf5ea8aba265116c6bd9f2"},
    {"vls_sp_a", 0, "vls", ArcId::kWertwo, 258, 1.0, 0.487, false, false, false, false, 0.0, 0.0, 0.0,
     10379264, "bebec8a09d1aaa8599678a2d0fa40924e278e794", 1004944, "977cab8bec89ab80fe8cf91b37ad2a7d285e49a0"},
    {"vcr_cs_g", 0, "vcr", ArcId::kWerone, 184, 0.873, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     7917568, "c792adf3ff8bf56c83370ec38c477929dcc02da9", 792320, "44ebbfe37d5c24bc3bc1546d520cb6318f4ccef2"},
    {"vcr_on_n", 0, "vcr", ArcId::kWerone, 206, 0.875, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     7303168, "e65a6a48df0758ab71403f22b06ff7bb54cd4483", 739840, "9d91b05d94e407d810ff5161f381dab040603609"},
    {"vcr_ch_e", 0, "vcr", ArcId::kWerone, 172, 0.874, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     8343552, "bbc963e7dbfd3f7674d0f30d5632c43c5e7747b8", 834880, "27dd7302256d6490c19c9c6f49bc66e2d5fdf833"},
    {"vcr_cm_c", 0, "vcr", ArcId::kWerone, 178, 0.859, 0.377, true, false, true, true, 0.0, 0.0, 0.035,
     8593408, "0ea42e47a38f392534fabd13015c98e05caca0d0", 855232, "9f16e30680ad01548bcbfa55904c47f64d6161be"},
    {"vle_cs_c", 0, "vle", ArcId::kWertwo, 120, 0.493, 0.458, false, false, false, false, 0.0, 0.0, 0.0,
     8069120, "5f349cd07991aa091bc2dc4cfa5360839da3dddf", 761712, "99eef042c65f2d6f75911d52ccc8cf23a234e05f"},
    {"vle_on_i", 2, "vle", ArcId::kWertwo, 168, 0.495, 0.46, true, false, true, true, 0.012, 0.008, 0.0,
     10240000, "b4676a22fea50efb8fe05abc9dd73062e7df8231", 890320, "8a69e08dbc90a112118ba976905f37c30980f17d"},
    {"vle_sk_h", 0, "vle", ArcId::kWertwo, 202, 0.497, 0.464, false, true, false, true, 0.0, 0.0, 0.0,
     9297920, "9ececd0979c6a4526e497dbfa19f8111c36879dd", 851872, "9e1f30a0e384236f43d97e9a2f4dc4681376ed68"},
    {"vle_dl_a", 0, "vle", ArcId::kWertwo, 122, 0.484, 0.444, false, false, false, false, 0.0, 0.0, 0.0,
     8986624, "deb1fa0b0f0cb8aa5cd52f5799ca3f27c324082e", 823536, "a1c65c45d58c1422f5cf6a9b352c5852acd5370a"},
    {"vtn_cs_e", 0, "vtn", ArcId::kWertwo, 290, 0.75, 0.527, false, false, false, false, 0.0, 0.0, 0.0,
     11038720, "075025358a81dfe3bfc1929ec8512e196d116c28", 1299488, "ba02391003aacf7c2ffe8872d5cc16e9c8f72ffd"},
    {"vtn_ch_i", 0, "vtn", ArcId::kWertwo, 284, 0.747, 0.523, false, false, false, false, 0.0, 0.0, 0.0,
     10555392, "7714f14871486410ea2a7b8010ad8132b29b2e76", 1327680, "080e55fc870b510bad3af1227cff606bd4d1b7a0"},
    {"vtn_sh_c", 0, "vtn", ArcId::kWertwo, 320, 0.751, 0.53, true, false, false, false, 0.0, 0.0, 0.0,
     11436032, "a368cbda5e7722fb5ac26301c3be373167937ec5", 1320032, "b57f32dd698512bda71ae90845d8edc948bbd607"},
    {"vls_on_b", 1, "vtn", ArcId::kWertwo, 242, 0.708, 0.42, false, false, false, false, 0.0, 0.0, 0.0,
     10801152, "a51a2582bed54f45b6da14f0d3e03085e699223d", 1249600, "58f83b71d0c9faa0257b7e1aceedc89e886c5884"},
    {"vks_sp_d", 0, "vks", ArcId::kWertwo, 100, 0.564, 0.71, false, false, false, false, 0.0, 0.0, 0.0,
     10686464, "608f1b3c9445d08e39e6f57ae94bcdd3f9893f74", 1008352, "ec27f39f311eec6161a583312504cc6e2298fb8b"},
    {"vks_ch_d", 1, "vks", ArcId::kWertwo, 28, 0.562, 0.704, false, false, false, false, 0.0, 0.0, 0.0,
     9023488, "f7583f116ebbedce4bb6bc7e7c82e3a65709c560", 1032128, "7a1ae052f911a4af49748c76f32d5c00ff3c98fb"},
    {"vle_hn_a", 0, "vks", ArcId::kWertwo, 128, 0.566, 0.709, false, false, false, false, 0.0, 0.0, 0.0,
     9428992, "129f2de014c9537ef2385af0caf4a1dd4e4bff09", 1070480, "a9d51b134885b37116f809c0801679002e77479d"},
    {"vht_sh_g", 2, "vht", ArcId::kWerone, 334, 0.418, 0.342, false, false, false, false, 0.0, 0.0, 0.0,
     8683520, "f08b29c989c989605c6efba55e3dd31b1206ec1c", 910688, "0e5617eebdae8988c36eaca8f51d98d32ade08df"},
    {"vht_on_e", 3, "vht", ArcId::kWerone, 320, 0.419, 0.344, false, false, false, false, 0.0, 0.0, 0.0,
     9482240, "ddbd0a76e5f2e69b2579a2cca037a5860e48279f", 860032, "0bd7822726fdd84007febf6c5636926c54053fb1"},
    {"vco_sh_f", 0, "vco", ArcId::kWerone, 142, 0.603, 0.404, false, false, false, false, 0.0, 0.0, 0.0,
     8331264, "4f4b0cb4d2b10ccb8c3d35b959c8e0eaccd34308", 1097504, "7233eda43ba5193c2dde7b21c95e5ea84399b937"},
    {"vhe_on_l", 0, "vco", ArcId::kWerone, 270, 0.592, 0.394, false, false, false, false, 0.0, 0.0, 0.0,
     9822208, "9ca36c30d2767048ac8024f1660431243fbad56a", 1065232, "3ed2fc665c337243260074ff51ba4ae87272bbda"},
    {"vco_ch_f", 1, "vco", ArcId::kWerone, 100, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     10096640, "e09166ed3f371ac1f3f61171eb8b0dc8ce4c7b64", 1125552, "0266e5736c839e42a86cacb0d00d980ab6057c07"},
    {"vco_ch_f", 2, "vco", ArcId::kWerone, 102, 0.606, 0.407, false, false, false, false, 0.0, 0.0, 0.0,
     10096640, "bac1bcc7f9f8ae6f6d6b522c2b30afeef9082425", 1125552, "65834858f57fb24aeca4a5edd2631d0372fea92a"},
    {"vhe_on_l", 2, "vhe", ArcId::kWerone, 274, 0.747, 0.468, false, false, false, false, 0.0, 0.0, 0.0,
     9768960, "5efeff9f407d6fb625a36d0d88e300de5d95054b", 766256, "145ba59c2f6d522e422e4ff00c44d8e7770a9b76"},
    {"vhe_cm_a", 1, "vhe", ArcId::kWerone, 232, 0.748, 0.474, false, false, false, false, 0.0, 0.0, 0.0,
     8298496, "f7a702e716bfb22a1e75133c4be4feb0e5f4e3b7", 787760, "1482a0eb21330d6e6ffca0960eee440a07674183"},
    {"vhe_cs_d", 0, "vhe", ArcId::kWerone, 236, 0.75, 0.475, false, false, false, false, 0.0, 0.0, 0.0,
     7962624, "ddba7114c34ba202fc404856993c2601cec4e8cc", 799344, "8e224e5deba889ec5a2703fd966177f1c5f712b6"},
    {"vay_wi_c", 1, "vls", ArcId::kWerone, 76, 1.0, 0.491, false, false, false, false, 0.0, 0.0, 0.0,
     9547776, "9eab6ef6bc1e678f0aea616ca74f04850d21d6f5", 1031072, "304602acbea4bc529a04b64adbbe177103aaecf9"},
    {"vls_tk_a", 2, "vls", ArcId::kWertwo, 268, 1.0, 0.489, false, false, false, false, 0.0, 0.0, 0.0,
     8830976, "1e44e82014172cc8f0585421192096da1fbc6563", 989472, "ce0cba135d4c60f86eee98de07ce9c85021686b4"},
    {"vls_tk_a", 1, "vls", ArcId::kWertwo, 266, 1.0, 0.489, false, false, false, false, 0.0, 0.0, 0.0,
     8830976, "44bbd4eab2ee8933ed408005548179ea22a98c20", 989472, "ce0cba135d4c60f86eee98de07ce9c85021686b4"},
    {"vcr_sp_c", 0, "vcr", ArcId::kWerone, 212, 0.878, 0.387, false, false, false, false, 0.0, 0.0, 0.0,
     10108928, "7f07405bdacf7011343dab03c1595ca7af9e26a8", 862928, "bc554616fdef603ad824ad2f2b462218f5641641"},
    {"vcr_hn_c", 0, "vcr", ArcId::kWerone, 186, 0.874, 0.384, false, false, false, false, 0.0, 0.0, 0.0,
     9490432, "131fedb31129babeb131ae182cf53b447cbe5b84", 805120, "14e9997fecd43a515adab824d4ff30971de1541e"},
    {"vtn_on_m", 1, "vcr", ArcId::kWertwo, 306, 0.875, 0.385, false, false, false, false, 0.0, 0.0, 0.0,
     9474048, "86f4b171fc203c5940185288efd99e0a18aae95e", 761600, "d7d89bd37965ebaef41bd0816cbd794f695485aa"},
    {"vle_tk_c", 1, "vle", ArcId::kWertwo, 210, 0.494, 0.461, false, false, false, false, 0.0, 0.0, 0.0,
     8458240, "68b2d768b51605dd75a1f29328aed7b64fe0f7eb", 789920, "416516de86b1d28c035e39719d649483ac4211c0"},
    {"vle_sh_b", 1, "vle", ArcId::kWertwo, 198, 0.495, 0.46, false, false, false, false, 0.0, 0.0, 0.0,
     8126464, "124bb7969b01de73122ab6f9dfc5e46a85d14736", 752384, "78643942ea559a53d10bcb0573742780949011cc"},
    {"vle_sh_b", 2, "vle", ArcId::kWertwo, 200, 0.495, 0.46, false, false, false, false, 0.0, 0.0, 0.0,
     8159232, "72f624c402fc37bb2fa2345b487104cb45d86aa5", 752384, "30ee4f1a0689e8ab91a1c449cee14bfa05ce4dee"},
    {"vtn_on_y", 0, "vtn", ArcId::kWertwo, 314, 0.744, 0.516, false, false, false, false, 0.0, 0.0, 0.0,
     10936320, "32ce5cc4ab0ea72726386755cdd6bf05b5caa4c0", 1319360, "58bd322684290eeb5cee53fb417af39389ea3e2d"},
    {"vtn_sp_e", 2, "vtn", ArcId::kWertwo, 330, 0.752, 0.531, false, false, false, false, 0.0, 0.0, 0.0,
     13213696, "4e6c05fb652721e9b9773b5104520d32802b0169", 1276000, "27c64c7836deb5c4512a6161124b0c882a6ca001"},
    {"vtn_tk_b", 1, "vtn", ArcId::kWertwo, 334, 0.75, 0.528, false, false, false, false, 0.0, 0.0, 0.0,
     11354112, "b217815459d86e7ab8395a2698babc6f97651ac0", 1289024, "d5265be258f0043ff784f57f54187573502d6c8b"},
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

// X040 + X042: the entries the 0.4.0 and 0.4.2 fixes read, beside (not inside) the tables above. SHA-1s hashed from the
// archives (plan ledger X040-E40; X042 Stage 2 brief); index and size from doax2_work/lists_doa4_chrthree.txt:106,140,154,
// lists_chr.txt:24,55,74, and doax2_work/doa4_unpacked/chrtwo/{00094_lei02,00122_aya03,00125_aya04}.
constexpr EntryRef kFixGameEntries[] = {
    {ArcId::kChrthree, 104, 4048896, "a500f93524659c552873126e17c4e7eee66070e4"},  // kasAA.tpr (neck cover, head fit)
    {ArcId::kChrthree, 138, 2394112, "e5159b5e1a12a2a8a7d961150006cb38b1719b99"},  // ayaAA.tpr (neck cover)
    {ArcId::kChrthree, 152, 3287040, "64a5378821ee649da9e0926a7bc67cbc644c84b1"},  // criAA.tpr (head fit)
    {ArcId::kChrtwo, 94, 11364352, "793a96fe9b9b76fc7ed11b8480427812caae9214"},   // lei02.tpr (X042 Lei retail sheet ref)
    {ArcId::kChrtwo, 95, 864912, "a75efa65c50513940df28f6949510e40f75e3dd2"},     // lei02.cat (X042 Lei retail sheet ref)
    {ArcId::kChrtwo, 125, 694112, "259ef60239cbc62935bcde7670a6ec989f2d7bae"},    // aya04.cat (X042 Lei retail sheet coeff)
    {ArcId::kChrtwo, 122, 6715392, "c5513f2a9e6ce0ea262b0559d289f8ac76953a67"},   // aya03.tpr (X042 Ayane retail sheet ref)
    {ArcId::kChrtwo, 123, 730448, "b29d7afe686119360b2951add892f4c5ded7bced"},    // aya03.cat (X042 Ayane retail sheet ref)
};
static_assert(std::size(kFixGameEntries) == 8);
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
static_assert(kCheckedDiscEntries.size() == 137 && kCheckedGameEntries.size() == 29);

constexpr T1Layout A = T1Layout::kA, B = T1Layout::kB;
constexpr NeckHead nN = NeckHead::kNone, nK = NeckHead::kKasAA, nA = NeckHead::kAyaAA;
constexpr HeadFit hN = HeadFit::kNone, hV = HeadFit::kVks, hC = HeadFit::kVcr;

// The per-suit fixes in picks order, one row per (design, colour), from doax2_work/oracle_058/flags.tsv (the flags of the
// Python builds that made the 0.4.0 oracle) plus the Stage 1 (X041) and Stage 2 (X042) flags. t1: layout B on the 16 suits
// whose forearm is already drawn 0x9120/0x9121 (fixes_w/wrist_twist_w.py:84-87; 10 of the first 34, ledger X040-E4, and the
// extra suits of Lisa and Lei). vls_cs_h's "36" builds the live tpr (ledger X040-R28). Columns: design, colour, t1, wrist_w,
// holder_palette_ref, neck, port_chains, chain_head_on_neck, head_fit, chain_rest_pull, hair_shapes, slim, soft_hem,
// skirt_k1, bust_cover, sarong_s2f, sarong_helena, retail_sheet_lei, retail_sheet_ayane.
constexpr SuitFix kSuitFixes[] = {
    {"vks_ch_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vks_cs_a", 0, A, false, false, nK, "", true, hV, false, false, true, false, false, false, false, false, false, false},
    {"vks_on_o", 0, A, false, false, nK, nullptr, false, hN, false, false, true, true, true, true, false, false, false, false},
    {"vks_hn_i", 0, A, false, false, nK, "", false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vay_cs_b", 0, B, false, false, nA, "36", false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vay_on_k", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vay_sk_d", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false, false, false, true},
    {"vht_cs_f", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vht_sp_h", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vht_on_e", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vks_wi_b", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vco_cs_i", 0, A, true, true, nN, "36", false, hN, true, false, true, false, false, false, false, false, false, false},
    {"vco_sk_c", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, true, true, false, false},
    {"vhe_on_c", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vco_ch_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_cm_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_on_d", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_sk_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_dl_l", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_cs_h", 0, B, false, false, nN, "36", false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_on_j", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_sp_a", 0, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vcr_cs_g", 0, A, false, false, nN, "36", false, hC, false, false, true, false, false, false, false, false, false, false},
    {"vcr_on_n", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vcr_ch_e", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vcr_cm_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vle_cs_c", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vle_on_i", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vle_sk_h", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, true, false},
    {"vle_dl_a", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vtn_cs_e", 0, A, false, false, nN, "0,1,38", false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vtn_ch_i", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vtn_sh_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_on_b", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vks_sp_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vks_ch_d", 1, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vle_hn_a", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vht_sh_g", 2, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vht_on_e", 3, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vco_sh_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_on_l", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vco_ch_f", 1, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vco_ch_f", 2, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_on_l", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_cm_a", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vhe_cs_d", 0, A, false, false, nN, "36", false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vay_wi_c", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_tk_a", 2, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vls_tk_a", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vcr_sp_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vcr_hn_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vtn_on_m", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vle_tk_c", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vle_sh_b", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vle_sh_b", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false},
    {"vtn_on_y", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vtn_sp_e", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
    {"vtn_tk_b", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false},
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
constexpr SuitFix kNoFix{"", 0, A, false, false, nN, nullptr, false, hN, false, false, false, false, false, false, false,
                         false, false, false};

}  // namespace

const EntryRef& LeiRefTpr() { return kFixGameEntries[3]; }
const EntryRef& LeiRefCat() { return kFixGameEntries[4]; }
const EntryRef& AyaCoeffCat() { return kFixGameEntries[5]; }
const EntryRef& AyaRefTpr() { return kFixGameEntries[6]; }
const EntryRef& AyaRefCat() { return kFixGameEntries[7]; }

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
