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
    // Wave 1 deduplicated raw suit entries (221 unique new pairs; 7 owner rows reuse existing cross-girl disc entries).
    {ArcId::kWertwo, 30, 7211008, "0c475f81bce3d81f1ca979134cbf84331d6109df"},  // vks_ch_d c2
    {ArcId::kWertwo, 31, 328004, "a048e3814fec7bcbbe53e6b63945c94ba0dfe6c2"},
    {ArcId::kWertwo, 32, 8062976, "1af59c584e2b0ad456ac964f313fbfc65ee06a31"},  // vks_cm_b c0
    {ArcId::kWertwo, 33, 376476, "5217cdfb78da3eca9e84fa4504939c843261e8f8"},
    {ArcId::kWertwo, 34, 8071168, "c0ce8421ce963134aec7b9e818ee02fdcd105772"},  // vks_cm_b c1
    {ArcId::kWertwo, 35, 376476, "5217cdfb78da3eca9e84fa4504939c843261e8f8"},
    {ArcId::kWertwo, 36, 8062976, "ba42dd012c1925e4238bebe456a9e8750d0122dc"},  // vks_cm_b c2
    {ArcId::kWertwo, 37, 376476, "5217cdfb78da3eca9e84fa4504939c843261e8f8"},
    {ArcId::kWertwo, 38, 8095744, "ab5b90447d17f9739f714c750a589ffad6d82d5d"},  // vks_cm_b c3
    {ArcId::kWertwo, 39, 376476, "5217cdfb78da3eca9e84fa4504939c843261e8f8"},
    {ArcId::kWertwo, 42, 7067648, "cc2c849fac31f90434659bc298781f1470c17d5d"},  // vks_dl_e c0
    {ArcId::kWertwo, 43, 400636, "524c30006ff257483f325f8ceec23b72ccf265b7"},
    {ArcId::kWertwo, 44, 7297024, "7a6be8dee2d7756338c335b9ad47f8e7aaa999f6"},  // vks_dl_e c1
    {ArcId::kWertwo, 45, 400636, "524c30006ff257483f325f8ceec23b72ccf265b7"},
    {ArcId::kWertwo, 46, 7305216, "04fa01e553d75bf0e82748e968f2cac388dfab8c"},  // vks_dl_e c2
    {ArcId::kWertwo, 47, 400636, "524c30006ff257483f325f8ceec23b72ccf265b7"},
    {ArcId::kWertwo, 48, 6518784, "70399981b48a9091a752f170ea7b5fdddd819b89"},  // vks_dl_e c3
    {ArcId::kWertwo, 49, 400636, "524c30006ff257483f325f8ceec23b72ccf265b7"},
    {ArcId::kWertwo, 50, 6649856, "f81b3eb329c9dd032140f714649342ef25d65602"},  // vks_dl_m c0
    {ArcId::kWertwo, 51, 400516, "15080d6da27f2079bdadf110a86bc07b91716d4c"},
    {ArcId::kWertwo, 52, 6715392, "6e12bc0ce092890eac8b0b75d4aa0019640901a6"},  // vks_dl_m c1
    {ArcId::kWertwo, 53, 411956, "dfd2df65c708919627c789a1d124a563da396f7a"},
    {ArcId::kWertwo, 54, 6793216, "2442e5d81a6a0b5dabb15cf13c83528d4622e44d"},  // vks_dl_m c2
    {ArcId::kWertwo, 55, 411956, "dfd2df65c708919627c789a1d124a563da396f7a"},
    {ArcId::kWertwo, 56, 6707200, "7dbf503fe3d278b79d3233fd882e9e7f5cdbeca5"},  // vks_dl_m c3
    {ArcId::kWertwo, 57, 411956, "dfd2df65c708919627c789a1d124a563da396f7a"},
    {ArcId::kWertwo, 66, 1878016, "890db06c09f04fd04e535770c2638dda712f6397"},  // vks_hn_i c1
    {ArcId::kWertwo, 67, 75428, "053d36c88bd4f580caa73b955307de46d13e52cd"},
    {ArcId::kWertwo, 68, 1878016, "50116778f598f1a70d1bc26e5393dd69830b6b21"},  // vks_hn_i c2
    {ArcId::kWertwo, 69, 75428, "053d36c88bd4f580caa73b955307de46d13e52cd"},
    {ArcId::kWertwo, 72, 8009728, "dbf082118babfa939e824f621b38c88281ae56e3"},  // vks_on_o c1
    {ArcId::kWertwo, 73, 343184, "6f2630b609fed1983add8429450f5e1ee996da40"},
    {ArcId::kWertwo, 74, 8210432, "bbe628de9b65ae55205ab8510f8b49dbca4d7191"},  // vks_on_o c2
    {ArcId::kWertwo, 75, 343184, "a31f2557c8c78085be4636fb7e0947b7d0e40add"},
    {ArcId::kWertwo, 76, 8235008, "23b11606c3749745315a25d1c1b2ada125d3880a"},  // vks_on_o c3
    {ArcId::kWertwo, 77, 343184, "abc0596b50276776562042b23c2ab5953ab6fb7b"},
    {ArcId::kWertwo, 78, 8210432, "14c7578b4053319708dafc8918ffec6760613e46"},  // vks_on_o c4
    {ArcId::kWertwo, 79, 343184, "0465ebb3e0590c1ed60fc88999ba57156ae4d021"},
    {ArcId::kWertwo, 102, 7821312, "804f9690b6ecbcf432a1c85279a735c82bab96dd"},  // vks_sp_d c1
    {ArcId::kWertwo, 103, 328084, "0612417ea67494d63b8da4abf992cfb21d68ccd2"},
    {ArcId::kWertwo, 104, 8206336, "7e82f1a6c5af4159dfb5d3f568f8b132335e0479"},  // vks_sp_d c2
    {ArcId::kWertwo, 105, 328084, "0612417ea67494d63b8da4abf992cfb21d68ccd2"},
    {ArcId::kWertwo, 108, 7094272, "1e24fcbba3c8bb3e4ad0080591e95c1d1e55a97d"},  // vks_wi_b c1
    {ArcId::kWertwo, 109, 328108, "2b9fd1a8e15038cd2a959aff201c39ba473838a3"},
    {ArcId::kWertwo, 110, 8019968, "94472e355d8beaf87906ed389fea12213d816f6d"},  // vks_wi_b c2
    {ArcId::kWertwo, 111, 328108, "2b9fd1a8e15038cd2a959aff201c39ba473838a3"},
    {ArcId::kWertwo, 112, 7593984, "6a00e29ffa85a71fbd1cf9bd335d88e40834e673"},  // vks_wi_b c3
    {ArcId::kWertwo, 113, 328500, "ed281504b5fe18a95d24b517db3571e306393553"},
    {ArcId::kWerone, 2, 8001536, "d04d5111250fcc7d4ab18d3a3f9b71fd9d561b51"},  // vay_ch_g c0
    {ArcId::kWerone, 3, 380280, "c5be029794855bf00fac4d3f3c2ef0b6f2a2e046"},
    {ArcId::kWerone, 4, 8054784, "f4dba5b432e61fef596d886252eb04043eb50fb6"},  // vay_ch_g c1
    {ArcId::kWerone, 5, 380280, "000196f39223007615cff8e45b982700d7fdad7b"},
    {ArcId::kWerone, 6, 7997440, "2f54a6704ea5af6dfcd165028ec480a5e4900f7a"},  // vay_ch_g c2
    {ArcId::kWerone, 7, 380280, "000196f39223007615cff8e45b982700d7fdad7b"},
    {ArcId::kWerone, 8, 6645760, "c257e22e4f39610a2750988f5e7f900cb25986c1"},  // vay_ch_k c0
    {ArcId::kWerone, 9, 462316, "aa145bbd868f310249e972ece445517934a67fe5"},
    {ArcId::kWerone, 10, 6404096, "55e9da88d4932fa54ede0e29701a1a2a0e310215"},  // vay_ch_k c1
    {ArcId::kWerone, 11, 462316, "95330b92bc9a8626da42a3bac77bda0ab9b0950b"},
    {ArcId::kWerone, 12, 6350848, "e5b5fb0e7696fadd000bf75545602c4a5d84d6f1"},  // vay_ch_k c2
    {ArcId::kWerone, 13, 462316, "3f897c27457e9a69a29f2f467cf5e352a3187175"},
    {ArcId::kWerone, 16, 6027264, "20ecb1cc147415e561f7a0d22944b0f5de2c7d3a"},  // vay_dl_d c0
    {ArcId::kWerone, 17, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 18, 5769216, "b69b4583b2f7c4165afeaf624be4d002f4c7c512"},  // vay_dl_d c1
    {ArcId::kWerone, 19, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 20, 5908480, "e9bb11c7edfcf4d1b5c661964d0f215f93fd9c4d"},  // vay_dl_d c2
    {ArcId::kWerone, 21, 470276, "18793f0f2704ba063d899fa9fee5701b70bd61e7"},
    {ArcId::kWerone, 22, 5769216, "dd33e28786e7c363ed69f4ebfca9e559b52fa781"},  // vay_dl_d c3
    {ArcId::kWerone, 23, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 24, 5769216, "408b2e624629c31324bdcccb11297bf5e3b03062"},  // vay_dl_d c4
    {ArcId::kWerone, 25, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 26, 5769216, "12e1ee33bea2eb8b18813b72837e57722cdb4c90"},  // vay_dl_d c5
    {ArcId::kWerone, 27, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 28, 5769216, "7839f0762337e22acaa5d587a38c3c5ea9d44af2"},  // vay_dl_d c6
    {ArcId::kWerone, 29, 447324, "c775f0a718f95f99dc22426376dc32dcd9f9de05"},
    {ArcId::kWerone, 30, 7649280, "a3f8f608965879d5f31234d54fd85c17e7a38ea1"},  // vay_dl_f c0
    {ArcId::kWerone, 31, 424796, "8535a95668a3d390cf3b30a45c4116cf742964d1"},
    {ArcId::kWerone, 32, 7452672, "826055e70aa3faceee47d78187ba44cb4173ef8a"},  // vay_dl_f c1
    {ArcId::kWerone, 33, 424540, "b329ac8a57ee75d637de25af633efcf89b3d35a2"},
    {ArcId::kWerone, 34, 7673856, "f2933da94b555681c69b47bb4a2b0c5cd18ce23b"},  // vay_dl_f c2
    {ArcId::kWerone, 35, 424540, "b329ac8a57ee75d637de25af633efcf89b3d35a2"},
    {ArcId::kWerone, 36, 7723008, "17d977a6731871bd1c0e37e4808991a3e2a675a4"},  // vay_dl_f c3
    {ArcId::kWerone, 37, 424540, "b329ac8a57ee75d637de25af633efcf89b3d35a2"},
    {ArcId::kWerone, 38, 7321600, "db3c28c72ec5baca656c9a27857a024447ef1e59"},  // vay_dl_f c4
    {ArcId::kWerone, 39, 424540, "b329ac8a57ee75d637de25af633efcf89b3d35a2"},
    {ArcId::kWerone, 40, 4962304, "ed916f2b78a89864066255818ddc75860cb3b3f8"},  // vay_dl_i c0
    {ArcId::kWerone, 41, 447028, "06b3deca69e01a3da06d677c55756dc9e10f72b5"},
    {ArcId::kWerone, 42, 4962304, "50d0ea280c8a0201d11f3b66eeb09578d73cfa17"},  // vay_dl_i c1
    {ArcId::kWerone, 43, 447028, "06b3deca69e01a3da06d677c55756dc9e10f72b5"},
    {ArcId::kWerone, 44, 4962304, "fc827682d0a190312ce2bee077e9b0cffa1e8c0f"},  // vay_dl_i c2
    {ArcId::kWerone, 45, 447028, "06b3deca69e01a3da06d677c55756dc9e10f72b5"},
    {ArcId::kWerone, 46, 4962304, "c08750fdd98c82d5db4b8fa77b0427722a96feff"},  // vay_dl_i c3
    {ArcId::kWerone, 47, 447028, "06b3deca69e01a3da06d677c55756dc9e10f72b5"},
    {ArcId::kWerone, 48, 4962304, "642317ae1aa53a9a48575efb6039fbbb498b9d48"},  // vay_dl_i c4
    {ArcId::kWerone, 49, 447028, "06b3deca69e01a3da06d677c55756dc9e10f72b5"},
    {ArcId::kWerone, 52, 6240256, "57e1125160d05e0cd998c13bcab0dc55e126b3a8"},  // vay_on_k c1
    {ArcId::kWerone, 53, 328076, "793a29c2c5ed1d1fa050fe741aff9c2c3c1214e1"},
    {ArcId::kWerone, 54, 6236160, "7c11e986dcfee26c49239be846707a703d97bb2a"},  // vay_on_k c2
    {ArcId::kWerone, 55, 328076, "793a29c2c5ed1d1fa050fe741aff9c2c3c1214e1"},
    {ArcId::kWerone, 58, 5789696, "7d54dd8e46586d41686942e132d72919add597a6"},  // vay_sk_d c1
    {ArcId::kWerone, 59, 337716, "a0aefd5689d2a8f663ee6957b43fad515c6a4201"},
    {ArcId::kWerone, 60, 7325696, "0a19220302b3ec0c418a891c757bfa910d5121d2"},  // vay_sk_d c2
    {ArcId::kWerone, 61, 352824, "b019657fb1469e56ff8d6ff09c218e17cdc8e571"},
    {ArcId::kWerone, 62, 5662720, "9d752fc64c0e2d3315b077843a077562aea3c00f"},  // vay_sk_d c3
    {ArcId::kWerone, 63, 337716, "a0aefd5689d2a8f663ee6957b43fad515c6a4201"},
    {ArcId::kWerone, 64, 7333888, "f88595332d1d69ec02cb9dd72a080255c39ee490"},  // vay_sk_d c4
    {ArcId::kWerone, 65, 352824, "f0afce664aa615bcad16b54d2cb507a119735f8c"},
    {ArcId::kWerone, 66, 5670912, "76fc377bcc9161dd5f3e4f74a901a4545a9c1c72"},  // vay_sk_d c5
    {ArcId::kWerone, 67, 337716, "a0aefd5689d2a8f663ee6957b43fad515c6a4201"},
    {ArcId::kWerone, 68, 7145472, "49172f5366170bc13d15efa9a52640bfaa1f919e"},  // vay_sp_f c0
    {ArcId::kWerone, 69, 464468, "182af97649291c3788cb2f55cd6628bab877f9d3"},
    {ArcId::kWerone, 70, 7145472, "a53bf29daafe3840e2c8350f0d1df3816be19364"},  // vay_sp_f c1
    {ArcId::kWerone, 71, 464468, "182af97649291c3788cb2f55cd6628bab877f9d3"},
    {ArcId::kWerone, 72, 6948864, "b957681a200dc05c60bc0ab75532201f89572da5"},  // vay_sp_f c2
    {ArcId::kWerone, 73, 464468, "182af97649291c3788cb2f55cd6628bab877f9d3"},
    {ArcId::kWerone, 74, 7559168, "ced9656109e26552eb59c835970a819858a56e7a"},  // vay_wi_c c0
    {ArcId::kWerone, 75, 327956, "d7cd27b2db2df159c93b917a51d6f5146d04f7d9"},
    {ArcId::kWerone, 78, 7559168, "c2ccc4a8e307495aacabced314da31b14889aa64"},  // vay_wi_c c2
    {ArcId::kWerone, 79, 327956, "d7cd27b2db2df159c93b917a51d6f5146d04f7d9"},
    {ArcId::kWerone, 80, 7559168, "04c240c73f25a66b55ce2520290cc223207c1d61"},  // vay_wi_c c3
    {ArcId::kWerone, 81, 327956, "d7cd27b2db2df159c93b917a51d6f5146d04f7d9"},
    {ArcId::kWerone, 82, 7567360, "c71c6b9df8796ac908961384931689a66b68e675"},  // vay_wi_c c4
    {ArcId::kWerone, 83, 327956, "d7cd27b2db2df159c93b917a51d6f5146d04f7d9"},
    {ArcId::kWerone, 294, 8009728, "0b90e8ef784ca6f87366c856a6f74d7f914a47aa"},  // vht_ch_a c0
    {ArcId::kWerone, 295, 566268, "c469aef8f34e167eacadfb4f97c8eddaa1d33d4c"},
    {ArcId::kWerone, 296, 7854080, "16784aa3778a2fa071e27ea87d4664c08707b3fb"},  // vht_ch_a c1
    {ArcId::kWerone, 297, 566268, "295d750e8083ed2ba9ac99d42860e498863e2221"},
    {ArcId::kWerone, 298, 7854080, "55143b020a0f7af34504473285628304d360d4c8"},  // vht_ch_a c2
    {ArcId::kWerone, 299, 566332, "a4d29a7308207ced078c32893d8b7a2ee4ef0cf6"},
    {ArcId::kWerone, 308, 5928960, "fac8dbbb0867a0744520fbddecd2c1d184e5c517"},  // vht_hn_g c0
    {ArcId::kWerone, 309, 508628, "3cebac29e5bb6c0cca71f908855d6535c70d6264"},
    {ArcId::kWerone, 310, 5928960, "9bf587636f6f1f80afa5240daad08a4b6255cb38"},  // vht_hn_g c1
    {ArcId::kWerone, 311, 508628, "3cebac29e5bb6c0cca71f908855d6535c70d6264"},
    {ArcId::kWerone, 312, 5928960, "db8b02547d98c4e264ff5f7cfc276bcaf180b3b4"},  // vht_hn_g c2
    {ArcId::kWerone, 313, 508628, "3cebac29e5bb6c0cca71f908855d6535c70d6264"},
    {ArcId::kWerone, 316, 7940096, "67e03fe5c6ef51f7709da417f3b7b63cebbbba97"},  // vht_on_e c1
    {ArcId::kWerone, 317, 328076, "8479dbd22810ca5e420f13676625eb084a554866"},
    {ArcId::kWerone, 318, 7940096, "3fa3e85329184a9a3b0dc0bbf1ba53d889a24ec7"},  // vht_on_e c2
    {ArcId::kWerone, 319, 328076, "8479dbd22810ca5e420f13676625eb084a554866"},
    {ArcId::kWerone, 322, 8171520, "965be542ecd1ec944096b2d050b882a4ad67afcb"},  // vht_sh_d c0
    {ArcId::kWerone, 323, 447372, "a9e24d2917597cf64275e118334c267ab760057a"},
    {ArcId::kWerone, 324, 8073216, "5b49efc92e28593c29d31effea6839682b5d86c9"},  // vht_sh_d c1
    {ArcId::kWerone, 325, 447372, "a9e24d2917597cf64275e118334c267ab760057a"},
    {ArcId::kWerone, 326, 8073216, "613bc4f709be5692d3d92533b1daaa4200a8512e"},  // vht_sh_d c2
    {ArcId::kWerone, 327, 447372, "a9e24d2917597cf64275e118334c267ab760057a"},
    {ArcId::kWerone, 328, 8146944, "2afae1bfd1c3effbb795c5d1f2932b9c9e7152bc"},  // vht_sh_d c3
    {ArcId::kWerone, 329, 447372, "a9e24d2917597cf64275e118334c267ab760057a"},
    {ArcId::kWerone, 330, 7419904, "259562c544f7e9e5b65c966ba1c22fa9d18b92b8"},  // vht_sh_g c0
    {ArcId::kWerone, 331, 328068, "20a072adadd11ad2615566ad86f4e2ea71ba9de0"},
    {ArcId::kWerone, 332, 7415808, "dfb59e11c4c4d12bc197a4ff9cfb6b7316284408"},  // vht_sh_g c1
    {ArcId::kWerone, 333, 328068, "20a072adadd11ad2615566ad86f4e2ea71ba9de0"},
    {ArcId::kWertwo, 22, 5713920, "dd98495dcd4323e813de63f04c2cbaa34b417a19"},  // vht_sp_h c1
    {ArcId::kWertwo, 23, 387988, "d49d4b08986c8daa6677df9760788dfe3c039915"},
    {ArcId::kWertwo, 24, 6184960, "085c0d8eb4a3561b531f17be3f3deddf0767b77b"},  // vht_sp_h c2
    {ArcId::kWertwo, 25, 387988, "d49d4b08986c8daa6677df9760788dfe3c039915"},
    {ArcId::kWerone, 84, 7432192, "e35694121ef6c4ce6f3652dad3d52937883f9a56"},  // vco_ch_b c0
    {ArcId::kWerone, 85, 328012, "24cc8a6eba87ffa235f3d81423a0a1724394c224"},
    {ArcId::kWerone, 86, 7235584, "ca5d56936f95180fa5cbdbb8346d28a0ba610152"},  // vco_ch_b c1
    {ArcId::kWerone, 87, 328012, "24cc8a6eba87ffa235f3d81423a0a1724394c224"},
    {ArcId::kWerone, 88, 7133184, "58859ef6a01afc120114dc51e8b3ead1571ca369"},  // vco_ch_b c2
    {ArcId::kWerone, 89, 328012, "24cc8a6eba87ffa235f3d81423a0a1724394c224"},
    {ArcId::kWerone, 90, 8271872, "84f38c054841934c4756dcc4269ba880b97a8b74"},  // vco_ch_c c0
    {ArcId::kWerone, 91, 376636, "ef9036d87bc2bd98e2de4db460105ecbd25928c1"},
    {ArcId::kWerone, 92, 8271872, "fcdd3c770c0d72df5879b338f938fb20a8fe721b"},  // vco_ch_c c1
    {ArcId::kWerone, 93, 376636, "ef9036d87bc2bd98e2de4db460105ecbd25928c1"},
    {ArcId::kWerone, 94, 8271872, "b6300ae0a1ba3212f00ee56dcb8fb912054d0e17"},  // vco_ch_c c2
    {ArcId::kWerone, 95, 376636, "ef9036d87bc2bd98e2de4db460105ecbd25928c1"},
    {ArcId::kWerone, 96, 8206336, "5c68ebb5b50c4082fce4c41c90925516f8f06fdf"},  // vco_ch_c c3
    {ArcId::kWerone, 97, 376636, "6321fe6301e2c49ab9c3ce76b3da97c97eaad3d9"},
    {ArcId::kWerone, 110, 5388288, "9e435774abf964c66bb3e7755bc232accd1835d1"},  // vco_dl_g c0
    {ArcId::kWerone, 111, 565924, "8da13d9d17c13743b58a89a04f34003d48c229f4"},
    {ArcId::kWerone, 112, 5728256, "0d1feaaa81d814333e21fd7106e0285144c43cfa"},  // vco_dl_g c1
    {ArcId::kWerone, 113, 565924, "8da13d9d17c13743b58a89a04f34003d48c229f4"},
    {ArcId::kWerone, 114, 5728256, "487f4f37571c3e77244dc5530394e2667c0f6b11"},  // vco_dl_g c2
    {ArcId::kWerone, 115, 565924, "8da13d9d17c13743b58a89a04f34003d48c229f4"},
    {ArcId::kWerone, 116, 5724160, "cec4bfaa5d408a7861c3537037f46ca0ce4dafaa"},  // vco_dl_g c3
    {ArcId::kWerone, 117, 565924, "ad2bb7ba992cff99651c7652ae600f8b98c3188f"},
    {ArcId::kWerone, 118, 5724160, "2e9c753dfd20450ca1aa7d9dd7acbe55ae385062"},  // vco_dl_g c4
    {ArcId::kWerone, 119, 565924, "ad2bb7ba992cff99651c7652ae600f8b98c3188f"},
    {ArcId::kWerone, 120, 5830656, "b8d989bc916a139f8952b088b0d1555cb23cc245"},  // vco_dl_h c0
    {ArcId::kWerone, 121, 565476, "2382460b82d701cbd646709f15f530da271c868e"},
    {ArcId::kWerone, 122, 6080512, "70029441f208b3936d5f5dfd11468c1dafc9e3f7"},  // vco_dl_h c1
    {ArcId::kWerone, 123, 565476, "2382460b82d701cbd646709f15f530da271c868e"},
    {ArcId::kWerone, 124, 5830656, "f5d13c3616dd3fffaeafb83148381bab52b437e0"},  // vco_dl_h c2
    {ArcId::kWerone, 125, 565476, "2382460b82d701cbd646709f15f530da271c868e"},
    {ArcId::kWerone, 126, 6084608, "2f8d347bbf534fe12cf1550e7cd006d1426a610d"},  // vco_dl_h c3
    {ArcId::kWerone, 127, 565476, "2382460b82d701cbd646709f15f530da271c868e"},
    {ArcId::kWerone, 128, 6084608, "0dbf5ed3cfb82f3da92cf2f21c0dfd9b7c71b173"},  // vco_dl_h c4
    {ArcId::kWerone, 129, 565476, "2382460b82d701cbd646709f15f530da271c868e"},
    {ArcId::kWerone, 130, 6115328, "858379cd3f35a8397fba60db432c9ab013987770"},  // vco_sh_e c0
    {ArcId::kWerone, 131, 356940, "8a8a5a8c6fd61adec25779c07afb95732808380a"},
    {ArcId::kWerone, 132, 6115328, "93e39f0f527c2d9cdc8cd37af33ad01db1e8dd82"},  // vco_sh_e c1
    {ArcId::kWerone, 133, 356492, "7e139e7e84853f11207d446a0dc0d5b312fd6a11"},
    {ArcId::kWerone, 134, 6107136, "705f8f801136e9a4c94da0918078fba2dbe3aef7"},  // vco_sh_e c2
    {ArcId::kWerone, 135, 356492, "7e139e7e84853f11207d446a0dc0d5b312fd6a11"},
    {ArcId::kWerone, 136, 6377472, "66ce04f95487715924470e2d26e1ad64480ba6f6"},  // vco_sh_e c3
    {ArcId::kWerone, 137, 356492, "7e139e7e84853f11207d446a0dc0d5b312fd6a11"},
    {ArcId::kWerone, 138, 6377472, "7b4b2cbe2755f2857abeff9c1ab985e3e68a8cc2"},  // vco_sh_e c4
    {ArcId::kWerone, 139, 356492, "7e139e7e84853f11207d446a0dc0d5b312fd6a11"},
    {ArcId::kWerone, 140, 6369280, "f9f724ef0a31ab90ba316f14c75d7de1de891fb6"},  // vco_sh_e c5
    {ArcId::kWerone, 141, 356492, "7e139e7e84853f11207d446a0dc0d5b312fd6a11"},
    {ArcId::kWerone, 144, 7886848, "2e884e1b8772349ae01ef38d571d0fb701b1faa6"},  // vco_sh_f c1
    {ArcId::kWerone, 145, 328172, "ff9ba9a3db4999bf8bda79de380c23f7859430b9"},
    {ArcId::kWerone, 146, 7874560, "bceb51873523fb8429705a322c41939c8266d08a"},  // vco_sh_f c2
    {ArcId::kWerone, 147, 328172, "ff9ba9a3db4999bf8bda79de380c23f7859430b9"},
    {ArcId::kWerone, 150, 5904384, "c6b1a26c7dfe042c23183954f13443d6eb03567f"},  // vco_sk_c c1
    {ArcId::kWerone, 151, 328132, "64d747f0c8a623720bef8494ad343f2c00b6d0a0"},
    {ArcId::kWerone, 152, 8175616, "427462d3b0d18c0d9e0e48749f2df25012378d2c"},  // vco_sk_c c2
    {ArcId::kWerone, 153, 951616, "1d30a9b7b2f7c10473b6837b4d612fb357de1b01"},
    {ArcId::kWerone, 154, 5953536, "2b18548b451b0fb49412340ebd051f0a5327b6f2"},  // vco_sk_c c3
    {ArcId::kWerone, 155, 328132, "64d747f0c8a623720bef8494ad343f2c00b6d0a0"},
    {ArcId::kWerone, 156, 8175616, "2f0a295b6e725d94faaaf67f78992c52b015ed1e"},  // vco_sk_c c4
    {ArcId::kWerone, 157, 951616, "1d30a9b7b2f7c10473b6837b4d612fb357de1b01"},
    {ArcId::kWerone, 158, 5953536, "bf975fc7a4cae751cded453f7ba8fc374c272694"},  // vco_sk_c c5
    {ArcId::kWerone, 159, 328132, "64d747f0c8a623720bef8494ad343f2c00b6d0a0"},
    {ArcId::kWerone, 160, 8288256, "19684ae739b62c9bf77b1efe6307d7e8f5fdb9d8"},  // vco_sk_c c6
    {ArcId::kWerone, 161, 951616, "e8a9247471ab1ba30aaf72e524287aefb34bc5f5"},
    {ArcId::kWerone, 162, 6027264, "b8923e5936f0c2451ccd64a3905ff5a51cd844a5"},  // vco_sk_c c7
    {ArcId::kWerone, 163, 328132, "64d747f0c8a623720bef8494ad343f2c00b6d0a0"},
    {ArcId::kWerone, 164, 7505920, "332c83be0df2a5f92b67884a475e7ead63b5e5e0"},  // vco_sp_b c0
    {ArcId::kWerone, 165, 387836, "0c3d881b87c3e0f9589847a4fb7e01b14266fdae"},
    {ArcId::kWerone, 166, 7636992, "ca4adc35f2b68ada65a44ea5a6ff8157947a4b2e"},  // vco_sp_b c1
    {ArcId::kWerone, 167, 387836, "dad1a5d71146d561b8fcbe3479bb10bb3290eca0"},
    {ArcId::kWerone, 168, 7501824, "09b5608c978a1006c67dbad31d269757ca30c976"},  // vco_sp_b c2
    {ArcId::kWerone, 169, 387836, "dad1a5d71146d561b8fcbe3479bb10bb3290eca0"},
    {ArcId::kWerone, 170, 7501824, "8e262eab817152f5c542006809649b374bc41082"},  // vco_sp_b c3
    {ArcId::kWerone, 171, 387836, "dad1a5d71146d561b8fcbe3479bb10bb3290eca0"},
    {ArcId::kWerone, 234, 6137856, "9c4287ab5dcd2b6fb72aa5bbc82cbadfde2d2aa4"},  // vhe_cm_a c2
    {ArcId::kWerone, 235, 328076, "2de8664b67bbb9b9f9676c337a78537d44f31fe2"},
    {ArcId::kWerone, 238, 5126144, "eb9b79f9e66cc3ee71bed2a42fbee6600b9c9edb"},  // vhe_dl_k c0
    {ArcId::kWerone, 239, 327996, "15c31ef00d26d448fc13b616331004f130612b96"},
    {ArcId::kWerone, 240, 5126144, "6846c273620e0d91dd3db85c282813d14ffc3f09"},  // vhe_dl_k c1
    {ArcId::kWerone, 241, 327996, "15c31ef00d26d448fc13b616331004f130612b96"},
    {ArcId::kWerone, 242, 5126144, "765c6503cc5eece7081398e6b559511deae8623c"},  // vhe_dl_k c2
    {ArcId::kWerone, 243, 327996, "15c31ef00d26d448fc13b616331004f130612b96"},
    {ArcId::kWerone, 246, 7563264, "69188f7a875db89ea13f99ef77b3e1d263519fec"},  // vhe_dl_l c1
    {ArcId::kWerone, 247, 491720, "f6a545496baea76c861107f4c506a1d1114b65a7"},
    {ArcId::kWerone, 248, 7657472, "7e744228980691f8118438f191eafdbda117683a"},  // vhe_dl_l c2
    {ArcId::kWerone, 249, 491720, "a8fe22c37ad1a296beb57f6e4ce9df026898823f"},
    {ArcId::kWerone, 250, 5457920, "33ee504308b31d388024d501da24a08f62157467"},  // vhe_hn_b c0
    {ArcId::kWerone, 251, 409804, "417654a5bc9ae5046cc4b37aef520440d2842f06"},
    {ArcId::kWerone, 252, 5425152, "4a65c5ef03bc6fd8136f2ad11671ef772d20ba38"},  // vhe_hn_b c1
    {ArcId::kWerone, 253, 409804, "417654a5bc9ae5046cc4b37aef520440d2842f06"},
    {ArcId::kWerone, 254, 5425152, "d7b04a70f4c5bf406ff60a0f7234669012ea7db4"},  // vhe_hn_b c2
    {ArcId::kWerone, 255, 409932, "5654fab3badd61ed749c2f330cbcaa8686bdf7f1"},
    {ArcId::kWerone, 258, 7581696, "b0fbccdcae0abcd670f50ccb96e7c24377a310f7"},  // vhe_on_c c1
    {ArcId::kWerone, 259, 399196, "0ce6471df51a13586d4678661cb9eeb36ad0ba59"},
    {ArcId::kWerone, 260, 7589888, "b4090be0c39e0bb6b7289686835e434a2f9a9645"},  // vhe_on_c c2
    {ArcId::kWerone, 261, 399388, "b640ccaac90c07b88c5ff60bcfa3b8fe4f9858a9"},
    {ArcId::kWerone, 262, 7589888, "8143d981595412236ba080f004f38b02df8c7650"},  // vhe_on_c c3
    {ArcId::kWerone, 263, 399196, "9d8f89417bb72ad3e61d4368fb94a7a6cd79efaa"},
    {ArcId::kWerone, 266, 7387136, "0910fe35abc264ff2b843ac900c7736b2e33b579"},  // vhe_on_d c1
    {ArcId::kWerone, 267, 327996, "bae355dceadd33e35236717cc4c848741825b124"},
    {ArcId::kWerone, 268, 6207488, "92d5937db9213682306203b8396f73ab0c339105"},  // vhe_on_d c2
    {ArcId::kWerone, 269, 327996, "bae355dceadd33e35236717cc4c848741825b124"},
    {ArcId::kWerone, 272, 8144896, "d07d8022bc7e097f510f2009dba611378826742c"},  // vhe_on_l c1
    {ArcId::kWerone, 273, 328036, "ede8af6fe06fcd9a91337be8fe90cc08791da8f2"},
    {ArcId::kWerone, 284, 4372480, "28761624ba679b824862af08d360a9b671b5e586"},  // vhe_sk_a c1
    {ArcId::kWerone, 285, 328004, "c724d0f0135c00fbe4748307a074376443626621"},
    {ArcId::kWerone, 286, 6821888, "e4ad0aa1278aaf6717acc5f2252e53aee1273878"},  // vhe_sk_a c2
    {ArcId::kWerone, 287, 951312, "82579cc1f63aea646a38dbf4e74e304fe367dc17"},
    {ArcId::kWerone, 288, 4372480, "7aaa585cd89117335f85cf0fccb08937e9bff09a"},  // vhe_sk_a c3
    {ArcId::kWerone, 289, 328004, "c724d0f0135c00fbe4748307a074376443626621"},
    {ArcId::kWerone, 290, 6502400, "c4e0280c28ff3e7b278c351af946eb39c674c97b"},  // vhe_sk_a c4
    {ArcId::kWerone, 291, 951312, "3e72583a2644dd21e60d2e54660f69220b1d395c"},
    {ArcId::kWerone, 292, 4372480, "e4bd0d830afdf4d69b3c3eccc920d95dd15aa9e5"},  // vhe_sk_a c5
    {ArcId::kWerone, 293, 328004, "c724d0f0135c00fbe4748307a074376443626621"},
    {ArcId::kWertwo, 222, 7086080, "53d2a6c992925764fc0e76a6e16d27c1fb1f4b5f"},  // vls_dl_b c0
    {ArcId::kWertwo, 223, 385364, "b1691e0dce33a2b8cabf4821a22b3a997c99b98a"},
    {ArcId::kWertwo, 224, 7086080, "9261c0f83caf63e2020e93ff68e152ee97a89258"},  // vls_dl_b c1
    {ArcId::kWertwo, 225, 385700, "1a7dec658c54deb33a7ef8f3d48efd91d2fa8d23"},
    {ArcId::kWertwo, 226, 7118848, "83b765e27754aa17a8efe8a512054cbf33f8f098"},  // vls_dl_b c2
    {ArcId::kWertwo, 227, 385364, "b1691e0dce33a2b8cabf4821a22b3a997c99b98a"},
    {ArcId::kWertwo, 228, 6084608, "7f5ea697306a01c30d12e745fb5b8c3b680a6e2e"},  // vls_dl_j c0
    {ArcId::kWertwo, 229, 447132, "a6dbc5ad6cf416fdf6561b893ea61e6a03dc4c2a"},
    {ArcId::kWertwo, 230, 6068224, "3092b481201a09b5f4336f233416e9da9f70e87b"},  // vls_dl_j c1
    {ArcId::kWertwo, 231, 447132, "a6dbc5ad6cf416fdf6561b893ea61e6a03dc4c2a"},
    {ArcId::kWertwo, 232, 6068224, "acd2f7c5b0d0913dc422a03c078deea4ca3ffa9b"},  // vls_dl_j c2
    {ArcId::kWertwo, 233, 447132, "a6dbc5ad6cf416fdf6561b893ea61e6a03dc4c2a"},
    {ArcId::kWertwo, 234, 6322176, "887a9f7533db301cecc4268330eddd7611c766b1"},  // vls_dl_n c0
    {ArcId::kWertwo, 235, 644816, "ed5c46455347245fd4cea08017da191769f5f62f"},
    {ArcId::kWertwo, 236, 7182336, "c957ef639c32802ff68711736b98a8b4f0ebf86c"},  // vls_dl_n c1
    {ArcId::kWertwo, 237, 644944, "980b6764ddf3087c10a3512a44fac2fee18d0a42"},
    {ArcId::kWertwo, 238, 7321600, "ebeb3d8571d25b16ac557fb9d27156b8aa5421bf"},  // vls_dl_n c2
    {ArcId::kWertwo, 239, 644944, "c06ca2bd7d28fe671f2be3b54bba6a439434d05f"},
    {ArcId::kWertwo, 240, 6608896, "63e4d968bb50b0d055e756526e84ea276b939cf5"},  // vls_on_b c0
    {ArcId::kWertwo, 241, 348816, "599e42b42a9fe2bd4d1b35b21e41709772dc309c"},
    {ArcId::kWertwo, 244, 6338560, "2063fd4be4e8f192c6e0adcb1d3f8d8a360ace56"},  // vls_on_b c2
    {ArcId::kWertwo, 245, 348752, "5d47c3020f5daf0e13170d1798b6ce56512b802d"},
    {ArcId::kWertwo, 246, 8075264, "79e71d1291547496a7c4ef6b7fa4e61f8b01b1bb"},  // vls_on_h c0
    {ArcId::kWertwo, 247, 328108, "c89a455d7e8c88bab0e806717304d62daf0dee3b"},
    {ArcId::kWertwo, 248, 8075264, "60b2179bcf7b8942c2a49694938a08dcbc30addd"},  // vls_on_h c1
    {ArcId::kWertwo, 249, 328108, "c89a455d7e8c88bab0e806717304d62daf0dee3b"},
    {ArcId::kWertwo, 250, 8075264, "4b9ceab251e1a77c023ae9505e9526cb64fbbf13"},  // vls_on_h c2
    {ArcId::kWertwo, 251, 328108, "c89a455d7e8c88bab0e806717304d62daf0dee3b"},
    {ArcId::kWertwo, 252, 3725312, "0eb273e018e81b1f508fec45503d941373e0d416"},  // vls_on_j c0
    {ArcId::kWertwo, 253, 328164, "cfff0921e373b79cd94f5efa96d6a52b55934495"},
    {ArcId::kWertwo, 256, 3725312, "f3836960628bf6fc04bfa864e8c8edba694ca621"},  // vls_on_j c2
    {ArcId::kWertwo, 257, 328028, "e7cbfd8fee37fe5803116706643b60c1ad33672f"},
    {ArcId::kWertwo, 260, 7809024, "afd458cc1a73e429daa3e1981852e3a949e9a034"},  // vls_sp_a c1
    {ArcId::kWertwo, 261, 328052, "07708004f8476016e2d29a6dbd939de72133009f"},
    {ArcId::kWertwo, 262, 7809024, "9b13efb072c161012b6cf4774c70e040682e1941"},  // vls_sp_a c2
    {ArcId::kWertwo, 263, 328052, "07708004f8476016e2d29a6dbd939de72133009f"},
    {ArcId::kWertwo, 264, 6739968, "a5ae73be27de4e20852a7da2dd544c47e11be768"},  // vls_tk_a c0
    {ArcId::kWertwo, 265, 327996, "9b9548457c370c95d2a102345afcf8b8c80f7d96"},
    {ArcId::kWertwo, 270, 7268352, "ac489950b43a75a5b3447932b747a22fd54f140e"},  // vls_vs_a c0
    {ArcId::kWertwo, 271, 367920, "6387a5a01baa12d4f528939c0ab90577dba48885"},
    {ArcId::kWertwo, 274, 5793792, "f54c4c156274dc886ae24b6746e7bebfd4742ff6"},  // vls_vs_c c0
    {ArcId::kWertwo, 275, 444468, "5359d41c43d9f97a663aa06800bf8f7e1b3d391d"},
    {ArcId::kWerone, 174, 5744640, "460bf324ff828ca2b8abd8fae590b4541e3af16a"},  // vcr_ch_e c1
    {ArcId::kWerone, 175, 327908, "f253e57cd401b658628ed6f91526526547fffc72"},
    {ArcId::kWerone, 176, 5875712, "3ad3a766593f3660c873b90169a2a7eb446f12e3"},  // vcr_ch_e c2
    {ArcId::kWerone, 177, 327908, "f253e57cd401b658628ed6f91526526547fffc72"},
    {ArcId::kWerone, 180, 6187008, "a141ba79d9ecc8699bd537f06a92b847d51f254a"},  // vcr_cm_c c1
    {ArcId::kWerone, 181, 687936, "e43d2e14fa3dd40d20ee0c0e7f36762815402190"},
    {ArcId::kWerone, 182, 6187008, "d6e4db93bd17db2e3a01868bbf31b11c54ed5440"},  // vcr_cm_c c2
    {ArcId::kWerone, 183, 687936, "c0b390e777b686862ff4359b4de3fc1360a14624"},
    {ArcId::kWerone, 188, 6678528, "f3b84f4381577d0ee38bea5a0df72ab56836656e"},  // vcr_hn_c c1
    {ArcId::kWerone, 189, 328116, "7674f839870694479208f02497d94b0a685d1f9f"},
    {ArcId::kWerone, 190, 7895040, "e0c53f370e521f5de22067fce27b1522a29a6371"},  // vcr_hn_c c2
    {ArcId::kWerone, 191, 328116, "7674f839870694479208f02497d94b0a685d1f9f"},
    {ArcId::kWerone, 192, 6584320, "1349125ebbad50a23b27f5632bf0cfd783e78c8e"},  // vcr_hn_c c3
    {ArcId::kWerone, 193, 328116, "7674f839870694479208f02497d94b0a685d1f9f"},
    {ArcId::kWerone, 194, 5552128, "a17675e9ae591a37f4a53c4303a96d5f9f489dc8"},  // vcr_hn_h c0
    {ArcId::kWerone, 195, 399244, "0bca9a32dfc1617222b344bab2df2ad5a8ed8140"},
    {ArcId::kWerone, 196, 5457920, "11fb4a673ea3c1419ac800df5151feb778498281"},  // vcr_hn_h c1
    {ArcId::kWerone, 197, 387804, "5bdd6c3e8d35c1647867cde4e3b1ee7dec80676e"},
    {ArcId::kWerone, 198, 5494784, "5b9efd0684d9f88337ef074517fbf6c3bcea6b2d"},  // vcr_hn_h c2
    {ArcId::kWerone, 199, 387804, "070b79ef2b8e0d67b806b1d0c63067358ae72f26"},
    {ArcId::kWerone, 200, 6529024, "210afff3516c2e482b188780b0e72db006e6279b"},  // vcr_on_g c0
    {ArcId::kWerone, 201, 387756, "0ea5153965e6553e7c408f26af78d8b69c29e1d2"},
    {ArcId::kWerone, 202, 6529024, "a5c89c0adb9d18f998313bae33cc0b3884f78c7e"},  // vcr_on_g c1
    {ArcId::kWerone, 203, 387756, "0ea5153965e6553e7c408f26af78d8b69c29e1d2"},
    {ArcId::kWerone, 204, 6529024, "5a96ede2f534fbe519a33a57c63f8799ac1f958b"},  // vcr_on_g c2
    {ArcId::kWerone, 205, 387756, "0ea5153965e6553e7c408f26af78d8b69c29e1d2"},
    {ArcId::kWerone, 208, 5048320, "6746065de6a1a956092c5cc9a70ecec5722f093f"},  // vcr_on_n c1
    {ArcId::kWerone, 209, 328060, "5da8b2f74aa734c9bdae9bdb5d2d5964ef473b1b"},
    {ArcId::kWerone, 210, 5048320, "a6bae284492c110c6f4641987b74579d3c2b5462"},  // vcr_on_n c2
    {ArcId::kWerone, 211, 328060, "5da8b2f74aa734c9bdae9bdb5d2d5964ef473b1b"},
    {ArcId::kWerone, 214, 7006208, "c8c49da3ba8bf7900ee84e00df03350915debf93"},  // vcr_sp_c c1
    {ArcId::kWerone, 215, 328028, "d199149801d5fb22007bb56b2a2463af6c231687"},
    {ArcId::kWerone, 216, 7141376, "4c652f51b54b57138c5b90989507f825a3dfa1b4"},  // vcr_sp_c c2
    {ArcId::kWerone, 217, 328028, "d199149801d5fb22007bb56b2a2463af6c231687"},
    {ArcId::kWerone, 218, 6260736, "475fccc9e7b5c540bcbd7f592e729dbd658fc7fe"},  // vcr_tk_f c0
    {ArcId::kWerone, 219, 338476, "df79e9aea8eb66ea6488e1fda07584b311fe3d91"},
    {ArcId::kWerone, 220, 6260736, "64ebe8fd8c7c0d3d7e7b7f41ff1a3ff752eff5f1"},  // vcr_tk_f c1
    {ArcId::kWerone, 221, 338476, "df79e9aea8eb66ea6488e1fda07584b311fe3d91"},
    {ArcId::kWerone, 222, 7120896, "0151f8ad101c2f7bc1414343c72b85916673720b"},  // vcr_tk_f c2
    {ArcId::kWerone, 223, 338476, "cd806611c2f966d7686e8afcb390e4b9576e47cd"},
    {ArcId::kWertwo, 272, 7485440, "f2d0ccb8e6de657cd0de263583530a6ddc36164f"},  // vcr_vs_b c0
    {ArcId::kWertwo, 273, 365480, "88270c28a905f65131fdeebfe270a5366fcd4dcc"},
    {ArcId::kWerone, 224, 7305216, "f1e59a0edb5cf309e9417881fea95fb98e5e56f9"},  // vcr_wi_a c0
    {ArcId::kWerone, 225, 476360, "53524cde4e4aa9396d4a6ee114b0975c402f0d50"},
    {ArcId::kWerone, 226, 7305216, "aaab26635b406a3c78c1b77660d8eeaff440d190"},  // vcr_wi_a c1
    {ArcId::kWerone, 227, 476616, "07cb62accb24022c7c47c193dba4de8684b971d6"},
    {ArcId::kWerone, 228, 7305216, "b2ba6d9c14274e191f29b4c507636a2ed9a0dd3d"},  // vcr_wi_a c2
    {ArcId::kWerone, 229, 476360, "53524cde4e4aa9396d4a6ee114b0975c402f0d50"},
    {ArcId::kWertwo, 114, 5732352, "22fb8d44419aaac312829a8ea8045fa170ec9edb"},  // vle_ch_j c0
    {ArcId::kWertwo, 115, 400692, "75cf0badb7e4dffe10b5de709de692c23c20be80"},
    {ArcId::kWertwo, 116, 5879808, "0374e5207921f85e05ab235f4e81714a6fe29226"},  // vle_ch_j c1
    {ArcId::kWertwo, 117, 400692, "75cf0badb7e4dffe10b5de709de692c23c20be80"},
    {ArcId::kWertwo, 118, 6064128, "e4841b2769e216cdb14060e9b85b8d82543e4a4a"},  // vle_ch_j c2
    {ArcId::kWertwo, 119, 400692, "ddce422b9a7237aec81101fdeb474c7d37fc6e14"},
    {ArcId::kWertwo, 124, 7317504, "d1f132f9292679d214ccdaab01eb4331d82144cc"},  // vle_dl_a c1
    {ArcId::kWertwo, 125, 641236, "dd93a20e19321cae4ccddef6522cb489b8e5a177"},
    {ArcId::kWertwo, 126, 7317504, "6998447d0bc46fc3731ae5a499af50c41f940444"},  // vle_dl_a c2
    {ArcId::kWertwo, 127, 641236, "dd93a20e19321cae4ccddef6522cb489b8e5a177"},
    {ArcId::kWertwo, 130, 7862272, "17c10fbb586dc94c527d8addde1dbef39a475a13"},  // vle_hn_a c1
    {ArcId::kWertwo, 131, 447612, "7015ed9cb08df9fdcd84a9b93a9ae8e00301d0ed"},
    {ArcId::kWertwo, 132, 7862272, "b7485d5b5b60934b0406e62ce52972682ff69c23"},  // vle_hn_a c2
    {ArcId::kWertwo, 133, 447612, "df8495820d01b0d9d6166e48eade7c71936aef51"},
    {ArcId::kWertwo, 148, 3864576, "73c2b234953bb99f72ea9ffdde67a41cca6de548"},  // vle_on_i c0
    {ArcId::kWertwo, 149, 201600, "e760bea6846fad0f3de6515289641779d11c91ec"},
    {ArcId::kWertwo, 158, 3864576, "73d1e25c2fe39c77720609ef9a57b85b0dbb83af"},  // vle_on_i c1
    {ArcId::kWertwo, 159, 201600, "0c5010c9ee3302fb7ff3ba3ab52297e5daf71079"},
    {ArcId::kWertwo, 178, 3373056, "8ee8e8bd2daebe50b04301e83bca849e33a8761e"},  // vle_on_i c3
    {ArcId::kWertwo, 179, 201600, "e760bea6846fad0f3de6515289641779d11c91ec"},
    {ArcId::kWertwo, 188, 7436288, "2c3ecb90ade6623479e9ba0df0ed3e3eb962affc"},  // vle_on_i c4
    {ArcId::kWertwo, 189, 201600, "e760bea6846fad0f3de6515289641779d11c91ec"},
    {ArcId::kWertwo, 196, 8179712, "648148c2d3ec12935b354ba647c433597f942c8b"},  // vle_sh_b c0
    {ArcId::kWertwo, 197, 328004, "9bdedd3633a3978d41ddc4a91e7ad801f7860b61"},
    {ArcId::kWertwo, 204, 8241152, "e29abda0064c51df53972813b5db7520f38c6465"},  // vle_sk_h c1
    {ArcId::kWertwo, 205, 381904, "8e4bc74bf6f2f52e018ec91c85d1971d60a3b291"},
    {ArcId::kWertwo, 206, 8241152, "366acc89d3afaa1fa89e7f7f9e2825f322e5c357"},  // vle_sk_h c2
    {ArcId::kWertwo, 207, 381904, "8e4bc74bf6f2f52e018ec91c85d1971d60a3b291"},
    {ArcId::kWertwo, 208, 7696384, "32070af795c2143be9e601a16259d3205ed8f4df"},  // vle_tk_c c0
    {ArcId::kWertwo, 209, 451980, "c90e379706b5b8f6198a589ae0d2bf782b551910"},
    {ArcId::kWertwo, 212, 7704576, "311d0723c526936768e691ffd3a8c43760df20de"},  // vle_tk_c c2
    {ArcId::kWertwo, 213, 451980, "c90e379706b5b8f6198a589ae0d2bf782b551910"},
    {ArcId::kWertwo, 276, 4634624, "257e655ce5fe63ce846cc1d4e9c7cf612a7f33b1"},  // vtn_ch_h c0
    {ArcId::kWertwo, 277, 353732, "e36b0e4ea23c9e785cde6c0431d012d1b1f00b4f"},
    {ArcId::kWertwo, 278, 4286464, "1b86844dd86a9b775082661dfd25a588816d2dcc"},  // vtn_ch_h c1
    {ArcId::kWertwo, 279, 352372, "d28a4c05c35308d7632fb653e477bb20b227d45e"},
    {ArcId::kWertwo, 280, 4270080, "5ced82d2779b935db92842a2880fd8d5b01a8ac8"},  // vtn_ch_h c2
    {ArcId::kWertwo, 281, 352372, "d28a4c05c35308d7632fb653e477bb20b227d45e"},
    {ArcId::kWertwo, 282, 4270080, "ebc65d79c77241e78df4a4aa8b492532f3d5cd78"},  // vtn_ch_h c3
    {ArcId::kWertwo, 283, 352372, "d28a4c05c35308d7632fb653e477bb20b227d45e"},
    {ArcId::kWertwo, 286, 5564416, "6855ac0bece99ba21ea2cdad815474e8df370f86"},  // vtn_ch_i c1
    {ArcId::kWertwo, 287, 400708, "2e2265edb5eb2cf5000f9ac3e9dbf7c29e0dd4f8"},
    {ArcId::kWertwo, 288, 5564416, "5b55fb8217de4b0c6d61b380d087c73700507bf7"},  // vtn_ch_i c2
    {ArcId::kWertwo, 289, 400708, "2e2265edb5eb2cf5000f9ac3e9dbf7c29e0dd4f8"},
    {ArcId::kWertwo, 292, 5244928, "fd22003e3aa2bbab39d3a13b0958dc24e5293d78"},  // vtn_dl_c c0
    {ArcId::kWertwo, 293, 387724, "38e52fe90dd448135b5867d230c034ef5ced4010"},
    {ArcId::kWertwo, 294, 5253120, "6e55e55ac515410096c9c3a3dbaf64befa3fd9d7"},  // vtn_dl_c c1
    {ArcId::kWertwo, 295, 387724, "38e52fe90dd448135b5867d230c034ef5ced4010"},
    {ArcId::kWertwo, 296, 4999168, "243160e68b5e3918b59d05ec9b7f885462e0f126"},  // vtn_dl_c c2
    {ArcId::kWertwo, 297, 387724, "38e52fe90dd448135b5867d230c034ef5ced4010"},
    {ArcId::kWertwo, 298, 6793216, "7f769c66440d62e6a915a53d90b4d9748b1340dc"},  // vtn_on_a c0
    {ArcId::kWertwo, 299, 388108, "5a9ec4be2690dcc88a6ac6edfbc7c492043d1f3d"},
    {ArcId::kWertwo, 300, 6662144, "efa8bffabef0a96d74b70c3c0856b0d97b209535"},  // vtn_on_a c1
    {ArcId::kWertwo, 301, 387772, "b9e2547b4f36e8631768c90ec0cacc53435b738b"},
    {ArcId::kWertwo, 302, 6809600, "047d2e2bfd01d114953c8e61d21d33f60d2aac65"},  // vtn_on_a c2
    {ArcId::kWertwo, 303, 387772, "3d9d64606e6d28fc5a43a0faa5c8e2674ca4a7df"},
    {ArcId::kWertwo, 304, 7088128, "533f3387d68a079255f59b8af4c1a66cc5497e81"},  // vtn_on_m c0
    {ArcId::kWertwo, 305, 354472, "c8cfb94ef64738b89c0395d1094350b21a6a0dfc"},
    {ArcId::kWertwo, 308, 7088128, "85786068c8d7ce816b8a1731e5cb4478902d8a5c"},  // vtn_on_m c2
    {ArcId::kWertwo, 309, 354472, "78eb952d425cb6f8c192c8635cb7793056fba252"},
    {ArcId::kWertwo, 310, 7088128, "4b5477f64fd2c122d9f3d54b25b0b6a85ce498e0"},  // vtn_on_m c3
    {ArcId::kWertwo, 311, 354472, "c8cfb94ef64738b89c0395d1094350b21a6a0dfc"},
    {ArcId::kWertwo, 312, 7088128, "fb5f0fb7220968bfaee0a01b338b485d10dbe231"},  // vtn_on_m c4
    {ArcId::kWertwo, 313, 354472, "d2802049d2ddebd500b43251ffef1dc5f8d57c08"},
    {ArcId::kWertwo, 316, 7948288, "9939d398a3fc309e18f740a160b662a71c04c353"},  // vtn_on_y c1
    {ArcId::kWertwo, 317, 327980, "e7059e5cd1f5a62b171a6575ba418f36a76b32b4"},
    {ArcId::kWertwo, 318, 7948288, "75081f70285169caf83aa5d0313e75d721098e17"},  // vtn_on_y c2
    {ArcId::kWertwo, 319, 327980, "e7059e5cd1f5a62b171a6575ba418f36a76b32b4"},
    {ArcId::kWertwo, 322, 7997440, "9028767e654eac4b60432b438407b1b95083e156"},  // vtn_sh_c c1
    {ArcId::kWertwo, 323, 730208, "e11f1e3bc4365cec1631ab2300a9d7d763bd9525"},
    {ArcId::kWertwo, 324, 7997440, "9f0e090e96f2d4793b316098fe4b2b859bf55b1c"},  // vtn_sh_c c2
    {ArcId::kWertwo, 325, 730208, "9ec8cc25f44d44dda6ef969685dd888af5d176a0"},
    {ArcId::kWertwo, 326, 7395328, "5c54f415ca85c375671febeec25f9dab6450bffb"},  // vtn_sp_e c0
    {ArcId::kWertwo, 327, 328116, "bda299d0f7ccada87308234588dd0295cff456b8"},
    {ArcId::kWertwo, 328, 7387136, "ffd8de859c39c25b6ffc97749bf34c5793251e63"},  // vtn_sp_e c1
    {ArcId::kWertwo, 329, 328116, "bda299d0f7ccada87308234588dd0295cff456b8"},
    {ArcId::kWertwo, 332, 7649280, "6582fb8e6f501034c6b8e36443d48797b5ab669a"},  // vtn_tk_b c0
    {ArcId::kWertwo, 333, 455748, "8bf4a83e0ef9720d5a63125f1b8f40e14f894622"},
    {ArcId::kWertwo, 336, 7649280, "54c175ceecde8c35a29266d63a07eec180ef9acb"},  // vtn_tk_b c2
    {ArcId::kWertwo, 337, 455748, "8bf4a83e0ef9720d5a63125f1b8f40e14f894622"},
    {ArcId::kWertwo, 338, 7911424, "c2e97bc3398c4de765bebc3f66fa40efc930b0b2"},  // vtn_tk_e c0
    {ArcId::kWertwo, 339, 376228, "042b1857c8251696d37fbf5206d84164f332549e"},
    {ArcId::kWertwo, 340, 7911424, "4cdea1bf7ebdd38b44761ca769316d32e2a36aa4"},  // vtn_tk_e c1
    {ArcId::kWertwo, 341, 376228, "042b1857c8251696d37fbf5206d84164f332549e"},
    {ArcId::kWertwo, 342, 7911424, "31bb877daedbb4ed845528c5cc1148afeee0e944"},  // vtn_tk_e c2
    {ArcId::kWertwo, 343, 376228, "042b1857c8251696d37fbf5206d84164f332549e"},
    // Wave 2 deduplicated raw suit entries (41 unique new pairs across 13 authored-cloth designs).
    {ArcId::kWertwo, 146, 3831808, "fce0bc98955b43a9034e273cd4e3c3e5d0450ca1"},  // vks_on_p c0
    {ArcId::kWertwo, 147, 201840, "bad6e27771fe4bc54b33291522076b0ec7654210"},
    {ArcId::kWertwo, 156, 3835904, "2159cc6d208738597fdd2ac97b5d8ced2da29727"},  // vks_on_p c1
    {ArcId::kWertwo, 157, 201840, "4ee6ed41c55f27df14d7264b79898685cbf5a139"},
    {ArcId::kWertwo, 166, 3737600, "8a6dbd6a864d75e1d338cd6b4cba8ab502d49c2c"},  // vks_on_p c2
    {ArcId::kWertwo, 167, 201840, "a9feb7d44760a52bef7e718fc59dcd6d518103ff"},
    {ArcId::kWertwo, 176, 3344384, "9a7f0ac53f61a4ec34d74ba9c237e8df05c7f268"},  // vks_on_p c3
    {ArcId::kWertwo, 177, 201840, "a9feb7d44760a52bef7e718fc59dcd6d518103ff"},
    {ArcId::kWertwo, 186, 7407616, "16aad6adaef5a01eb2e8988b255ea1ab1346e939"},  // vks_on_p c4
    {ArcId::kWertwo, 187, 201840, "a9feb7d44760a52bef7e718fc59dcd6d518103ff"},
    {ArcId::kWertwo, 80, 2557952, "fd362e685eb853f7d72e7e674e7fbe314a15b3f8"},  // vks_sk_f c0
    {ArcId::kWertwo, 81, 137312, "a4d48c201e7bdf3d55857ea77d49dabcfcea4f65"},
    {ArcId::kWertwo, 90, 2557952, "f80a5dfa12dbb27a8e36470b8fadd0b43780188e"},  // vks_sk_f c1
    {ArcId::kWertwo, 91, 137312, "f2cc63dd0ce46609f5d2bf87a81684860c9c7afc"},
    {ArcId::kWertwo, 82, 2562048, "e2fd77c770829befe45bd65030f2fdbd597e014d"},  // vht_sk_k c0
    {ArcId::kWertwo, 83, 137424, "02d009d7e3abc3fc608cd9961518b0062a81f3d5"},
    {ArcId::kWertwo, 92, 2562048, "fd71fa51b30608fd1ca2f765f23b4a880f4ee39c"},  // vht_sk_k c1
    {ArcId::kWertwo, 93, 137424, "e436662b116e62022284568e15e294cb0de978aa"},
    {ArcId::kWertwo, 14, 6043648, "b993810cba0be0e9e088e6eb0fd0697e8c6fda59"},  // vht_sp_g c0
    {ArcId::kWertwo, 15, 518304, "f1b2617a48c1fa509d073ec17ec0ac8af38dc0ec"},
    {ArcId::kWertwo, 16, 5445632, "aa6f77267cd847a50825fc7dc348eb37668cea10"},  // vht_sp_g c1
    {ArcId::kWertwo, 17, 518304, "99edec2be10652cbc9053a352361f37d9c65a989"},
    {ArcId::kWertwo, 18, 5273600, "acd99321c188e84b910d367858e23fbb2fc7f978"},  // vht_sp_g c2
    {ArcId::kWertwo, 19, 518304, "99edec2be10652cbc9053a352361f37d9c65a989"},
    {ArcId::kWerone, 106, 6574080, "12cbad1345eeea07bb437a0371c195a8d6f0a440"},  // vco_cs_j c0
    {ArcId::kWerone, 107, 177328, "1bd8d4cd3e71d4b54d251d543e17f7b530ffcad1"},
    {ArcId::kWerone, 108, 6930432, "638bc03bf73107733077d3c41270c95a140fe210"},  // vco_cs_j c1
    {ArcId::kWerone, 109, 177328, "41cecaec27fa328ddf849d3f2057588015795d21"},
    {ArcId::kWertwo, 150, 3872768, "2f3172c81e93f0f64998182bfd09005c0314ab1f"},  // vhe_on_r c0
    {ArcId::kWertwo, 151, 201568, "7207e3602f9582c7c257825b759b866909ed64f0"},
    {ArcId::kWertwo, 160, 3872768, "b7aa63019055bcbbc4a5232414dcc55e4f2df4a6"},  // vhe_on_r c1
    {ArcId::kWertwo, 161, 201568, "3dc1f6079d301c5ac7f62a0159563cceb6239ce1"},
    {ArcId::kWertwo, 170, 3774464, "16daab8125742c09a78ea6ff9d21b46c7aad6ac3"},  // vhe_on_r c2
    {ArcId::kWertwo, 171, 201568, "a78efb76d432dabaf125b4f1827dca5fc6c4c3af"},
    {ArcId::kWertwo, 180, 3381248, "d80ea90cd8a81483470a7a199ca9dbdde9ec7824"},  // vhe_on_r c3
    {ArcId::kWertwo, 181, 201568, "a78efb76d432dabaf125b4f1827dca5fc6c4c3af"},
    {ArcId::kWertwo, 190, 7444480, "410931ee14c1f7a86fa3f9f15b65dea2c3d9232e"},  // vhe_on_r c4
    {ArcId::kWertwo, 191, 201568, "a78efb76d432dabaf125b4f1827dca5fc6c4c3af"},
    {ArcId::kWerone, 276, 7272448, "436c2d162671d4bd769c13140db88fe58e940ca0"},  // vhe_sh_a c0
    {ArcId::kWerone, 277, 730256, "1cd2e77b42ac3bffd084fe1933271f3ee3771368"},
    {ArcId::kWerone, 278, 8013824, "43a1c2cedffe121d7414c01779312473b8263a1c"},  // vhe_sh_a c1
    {ArcId::kWerone, 279, 730256, "fb9dddc9ba0b5cc9e4dbfe4ccb5ddcb5b240a702"},
    {ArcId::kWerone, 280, 7407616, "044b89a3d9e98517dc8cd1412ac28c3be697cd2f"},  // vhe_sh_a c2
    {ArcId::kWerone, 281, 730256, "388711fb4becefd056e549388189e57cab787df2"},
    {ArcId::kWertwo, 84, 2557952, "bd5ad23c8816983934a4b9a271b5538b374b8f3c"},  // vhe_sk_i c0
    {ArcId::kWertwo, 85, 137296, "faae91e61e2938380a7a74c1cf045379408a3fef"},
    {ArcId::kWertwo, 94, 2557952, "472bcf9f64274439d572a7521800f996275203a3"},  // vhe_sk_i c1
    {ArcId::kWertwo, 95, 137296, "d3c870d43e70fb31eafa554fdb6dbcb6702d5f4a"},
    {ArcId::kWertwo, 154, 3864576, "a89ec034583cc8a7da1cbeccc4648b434337eae1"},  // vcr_on_u c0
    {ArcId::kWertwo, 155, 201456, "d1f36fbd28ec42bf892943a0861a39bdb43c5c3d"},
    {ArcId::kWertwo, 164, 3864576, "62ed330e567ce6e9ed964c53987ad801b2548254"},  // vcr_on_u c1
    {ArcId::kWertwo, 165, 201456, "99939eb9b6b490f0464342cc8f760bfc7d0b0711"},
    {ArcId::kWertwo, 174, 3766272, "6dfa1e14a8bfee5ce038934979d6346d43cb24aa"},  // vcr_on_u c2
    {ArcId::kWertwo, 175, 201456, "b1246cf3edbe77b933df2c7a695ef9a292d44faf"},
    {ArcId::kWertwo, 184, 3373056, "defd50dfda83a5126d2eab9f5afd119cbb8f6a28"},  // vcr_on_u c3
    {ArcId::kWertwo, 185, 201456, "b1246cf3edbe77b933df2c7a695ef9a292d44faf"},
    {ArcId::kWertwo, 194, 7436288, "771d964d718053b8a9a1b983e23ceb776cf64c4b"},  // vcr_on_u c4
    {ArcId::kWertwo, 195, 201456, "b1246cf3edbe77b933df2c7a695ef9a292d44faf"},
    {ArcId::kWertwo, 88, 2533376, "a6296efd91d1bd53c445f0c125a8fa4f97c9190a"},  // vcr_sk_l c0
    {ArcId::kWertwo, 89, 133712, "e00a9aed29e4b53965255cc31af9d07955ab34f0"},
    {ArcId::kWertwo, 98, 2533376, "aef5bf035b073e0a5316d8c2c06b39fa1198ff2f"},  // vcr_sk_l c1
    {ArcId::kWertwo, 99, 133712, "8670f3d4e64ad81f50a719523e953101c0349479"},
    {ArcId::kWertwo, 214, 5933056, "c3240464c34ad39bed2f122bf866f4e7429edcb0"},  // vle_tk_d c0
    {ArcId::kWertwo, 215, 830048, "07ba828b5c657ac0f32441643ca882ae4b3a6564"},
    {ArcId::kWertwo, 216, 6223872, "c241e8fb2fe2e71ea21bd01bf65d4fb128233c09"},  // vle_tk_d c1
    {ArcId::kWertwo, 217, 807088, "aa3877b2fbcf003b6f1f0c334ef387c2f4018b55"},
    {ArcId::kWertwo, 218, 6449152, "e38961dfd42f8cb7d5e3da53d3b3819976ea821f"},  // vle_tk_d c2
    {ArcId::kWertwo, 219, 807088, "05d7b2771d0ad91094f5dad78ec87413b3981483"},
    {ArcId::kWertwo, 152, 3893248, "ad1e0e20725e7fbca1d10872d608a15847bfb203"},  // vtn_on_s c0
    {ArcId::kWertwo, 153, 201568, "353e531c25532b93a949359fcf0c364603587c90"},
    {ArcId::kWertwo, 162, 3893248, "3df73aad7604cd0af3e8f33cac5f5fb5c7ed35e9"},  // vtn_on_s c1
    {ArcId::kWertwo, 163, 201568, "af41318ce09adc84efe5b5f9c8dd93e5e6e58d61"},
    {ArcId::kWertwo, 172, 3794944, "c67ea6dae3b966473fe1420c1da15e4eed40dc85"},  // vtn_on_s c2
    {ArcId::kWertwo, 173, 201568, "aa7d7232c041f7c85b1919e8e8eaee65778f0c59"},
    {ArcId::kWertwo, 182, 3401728, "599c32aa3546bb6b1304e18f0106510785d616be"},  // vtn_on_s c3
    {ArcId::kWertwo, 183, 201568, "353e531c25532b93a949359fcf0c364603587c90"},
    {ArcId::kWertwo, 192, 7464960, "867f355ef68539371081037fc53a05feaeb551b6"},  // vtn_on_s c4
    {ArcId::kWertwo, 193, 201568, "353e531c25532b93a949359fcf0c364603587c90"},
    {ArcId::kWertwo, 86, 2529280, "bc712c353798eb37ccb5d43ad2481c55f515232e"},  // vtn_sk_j c0
    {ArcId::kWertwo, 87, 137632, "559ed5f5d3619a8524d7f281e7781803fea120fe"},
    {ArcId::kWertwo, 96, 2529280, "60ab14e422524f918e92615b82afb0f015cb41e1"},  // vtn_sk_j c1
    {ArcId::kWertwo, 97, 137632, "559ed5f5d3619a8524d7f281e7781803fea120fe"},
    // Wave 3 deduplicated raw suit entries (19 unique new pairs across final 6 designs).
    {ArcId::kWertwo, 58, 7915520, "f8234e3fcec240923bfc1135a215ddbc6cc87068"},  // vks_hn_d c0
    {ArcId::kWertwo, 59, 357008, "11ee6d03597dd8e81ba73cee5ac86da8ccd1d55a"},
    {ArcId::kWertwo, 60, 7915520, "0097aadc660af7cbee320047d854647567d6c38c"},  // vks_hn_d c1
    {ArcId::kWertwo, 61, 357008, "0f806171b3d8e58c3a3dc9d8deacf7a366faef13"},
    {ArcId::kWertwo, 62, 7915520, "667d237c0f27ece60959055c51a72827cee9fd3d"},  // vks_hn_d c2
    {ArcId::kWertwo, 63, 357008, "0f806171b3d8e58c3a3dc9d8deacf7a366faef13"},
    {ArcId::kWerone, 302, 6940672, "53815b4ac0d5d32efb9cb7d8746c0d0292f1914d"},  // vht_hn_e c0
    {ArcId::kWerone, 303, 387852, "20086ee57a8c6fc3ee8740227b5212a44b1f95ef"},
    {ArcId::kWerone, 304, 6604800, "c4038061d38dbf7a2b5e85b6a45c650f8c82e281"},  // vht_hn_e c1
    {ArcId::kWerone, 305, 387852, "20086ee57a8c6fc3ee8740227b5212a44b1f95ef"},
    {ArcId::kWerone, 306, 6494208, "27f9c1a3af372e021b7758e75dc4c6fedd205d4d"},  // vht_hn_e c2
    {ArcId::kWerone, 307, 387852, "20086ee57a8c6fc3ee8740227b5212a44b1f95ef"},
    {ArcId::kWertwo, 0, 7921664, "a095d0ae280dc400ebd95a6d8ddab5730267b9cc"},  // vht_sk_b c0
    {ArcId::kWertwo, 1, 343800, "7d9ed7fd9c6d1bd345dddf3fcdf01343996b275c"},
    {ArcId::kWertwo, 2, 7921664, "8771d9054e0c3f71e3a66e917fe33e0cc488edd0"},  // vht_sk_b c1
    {ArcId::kWertwo, 3, 343800, "cc348214a637a02fb151de329d53ee63be43e125"},
    {ArcId::kWertwo, 4, 7921664, "acb579811e828c3f2e81390224f5a5054782a754"},  // vht_sk_b c2
    {ArcId::kWertwo, 5, 343800, "67f705bae26c9aff9f9bf550da9d22251e795b90"},
    {ArcId::kWertwo, 6, 8239104, "93642b82d521343f43d94c1a3aa55bd4afe6494b"},  // vht_sk_g c0
    {ArcId::kWertwo, 7, 536520, "bb17743eb010421728eaea3accd2f1f84abc6fac"},
    {ArcId::kWertwo, 8, 8304640, "e92d5cc1f28e9740fb7ee85420591d19118c36c6"},  // vht_sk_g c1
    {ArcId::kWertwo, 9, 536520, "23da5974a1fc242e1f44461ec4e514185f6c0dcf"},
    {ArcId::kWertwo, 10, 8304640, "f4e4a801b469ce071e3dc961ec11fa8191358e69"},  // vht_sk_g c2
    {ArcId::kWertwo, 11, 536520, "c3dd95706bfef268ee190e89e1ef961d1c16cae3"},
    {ArcId::kWertwo, 12, 8304640, "2ebf59411621971d6c59e551097a86a28f458c5a"},  // vht_sk_g c3
    {ArcId::kWertwo, 13, 536520, "121c1e88798391a8f167f4e6887978a0f9f686ec"},
    {ArcId::kWertwo, 134, 6154240, "5f7a6c393c6a0442d1cef81654e1ae1cb9156de3"},  // vle_hn_f c0
    {ArcId::kWertwo, 135, 328084, "a4c0ac619c7be04808604013faf70f74d61002ca"},
    {ArcId::kWertwo, 136, 6154240, "d83559db9631081eec8b4cd7867035f7773ea766"},  // vle_hn_f c1
    {ArcId::kWertwo, 137, 328084, "a4c0ac619c7be04808604013faf70f74d61002ca"},
    {ArcId::kWertwo, 138, 6154240, "9c22bfe8e21d28671808a8c6c8862f0dc7979ac4"},  // vle_hn_f c2
    {ArcId::kWertwo, 139, 328084, "a4c0ac619c7be04808604013faf70f74d61002ca"},
    {ArcId::kWertwo, 140, 6959104, "5dcb2ce08cba801a3c89269ec012c71327c1c314"},  // vle_on_f c0
    {ArcId::kWertwo, 141, 356528, "a27e601726cf4fc7de0beae1ef2fd7160409f7c1"},
    {ArcId::kWertwo, 142, 6893568, "3096b4b2f2c29e0cdd78cf49a356512ea64ae457"},  // vle_on_f c1
    {ArcId::kWertwo, 143, 356528, "2d67a07cdc0cd00ab5c88d1f56fa7ab7f881d602"},
    {ArcId::kWertwo, 144, 6959104, "f1348b1e3f68cbe301d6b418b21c087965913d6a"},  // vle_on_f c2
    {ArcId::kWertwo, 145, 356528, "2d67a07cdc0cd00ab5c88d1f56fa7ab7f881d602"},
};
static_assert(std::size(kDiscEntries) == 696);
