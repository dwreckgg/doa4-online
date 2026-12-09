// Included inside doa4::suitconv's anonymous namespace in doa4_suitconv_recipe.cpp.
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
