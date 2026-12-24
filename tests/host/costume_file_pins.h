// The numbers of the ten costumes made with the art pack (assets/costume_art/christmas.d4art): which entries of the
// player's archive they are made from, and what the finished files must be. costume_art_host_test.cpp makes the ten and
// compares; colour_costumes_host_test.cpp checks that the slot table and the source table say the same. Sizes and
// SHA-1s only: no byte of a game file.

#pragma once

#include <cstddef>
#include <cstdint>

namespace costume_file_pins {

// Entries of the supported disc's chrthree.afs.
struct RealSource {
  uint32_t entry;
  size_t bytes;
  const char* sha1;
};
inline constexpr RealSource kRealSources[3] = {
    {22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209"},
    {30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a"},
    {34, 18741248, "2f8b20c08c23ec96635bbc10d042c77260e27062"},
};

// What the Python program that wrote the pack made of it and of those three.
struct RealCostume {
  const char* slot;
  size_t bytes;
  const char* sha1;
};
inline constexpr RealCostume kRealCostumes[10] = {
    {"spartan_santa", 19195904, "0d2cbd6916462f6fc2cd0ccdd4b5d7cd3dbb09ea"},
    {"spartan_tree", 19101696, "fa6d637d384392184df434dc6398d41c913f7ff0"},
    {"spartan_sweater", 18741248, "6092727b3385becaaa7fd9e451751acbde29201e"},
    {"spartan_nutcracker", 18741248, "f4a453b4ebab74f96d1f8f4677cef05c005d4422"},
    {"alpha_santa", 3897344, "4ab1dc121401472b86aa0741c2d10e9ea0600f60"},
    {"alpha_candy_cane", 3758080, "9fd5d50f58dfeeda5db0b1342f94454aa87af3c2"},
    {"alpha_evergreen", 3758080, "2f2f1ea2154dc7a2a3e70abb4e318ad1a36e6892"},
    {"alpha_snow_queen", 3758080, "12faf57f13a4e300b7624d645d0f4e36ff1a13cf"},
    {"alpha_tree_lights", 3758080, "751d9e3a4fe2e69a713742120f52295dc4db4f68"},
    {"alpha_rudolph", 4503552, "7e317fafffb39366989ec7a776f72d276fb54732"},
};

}  // namespace costume_file_pins
