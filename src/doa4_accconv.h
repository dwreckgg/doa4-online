// DOAX2 accessory converter & 2x texture downscaler for DOA4 runtime splicing.
// Converts a DOAX2 itm.afs (.tpr, .cat) pair into a deterministic self-contained
// "D4AC" chunk: prunes Zack-only (slot 9) objects, retains girl (slots 0..8)
// geometry/Hie/cat transforms, promotes stored mip-1 or 2x-downscales textures
// >64px (converting 8_8_8_8 to DXT5), and emits DOA4 TX2D/VBUF/IBUF descriptors.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "doa4_acc_recipe.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::acc {

struct AccChunk {
  std::vector<uint8_t> bytes;
};

struct AccGirlAttach {
  uint8_t girl_slot = 0;   // DOAX2 body slot 0..8 (= GirlRecipe::body_index / 2)
  uint32_t obj_index = 0;  // Kept ObjGeo/ObjInfo index (0..geos.size()-1)
  uint32_t bone_id = 0;    // Attachment bone ID from DOAX2 .cat type 11
  std::array<float, 16> matrix{};
};

struct AccChunkData {
  Category category = Category::kHead;
  bool knockoff_eligible = false;
  std::vector<suitconv::tpr::Res> textures;     // DOA4 TX2D descriptors (bases in tex_data)
  std::vector<uint8_t> tex_data;                // 0x1000-aligned tiled pixel buffers
  std::vector<uint8_t> geo_data;                // 16-byte-aligned vertex & index buffers
  std::vector<suitconv::tpr::ObjGeo> geos;      // Kept ObjGeo blocks (node indices remapped)
  std::vector<suitconv::tpr::ObjInfo> infos;    // Kept ObjInfo blocks (node indices remapped)
  std::vector<uint32_t> attach_bones;           // Attachment bone ID per kept ObjGeo
  std::vector<suitconv::tpr::Res> vbufs;        // DOA4 VBUF descriptors (offsets in geo_data)
  std::vector<suitconv::tpr::Res> ibufs;        // DOA4 IBUF descriptors (offsets in geo_data)
  std::vector<suitconv::tpr::Node> hie_nodes;   // Kept Hie nodes (ids remapped 0..n-1)
  std::vector<AccGirlAttach> girl_attaches;     // Per-girl attachment records from .cat type 11
};

// Converts a DOAX2 accessory (.tpr, .cat) pair into a deterministic "D4AC" chunk.
// Throws suitconv::ConvertError on malformed or inconsistent inputs.
AccChunk ConvertAccessory(std::span<const uint8_t> doax2_tpr,
                          std::span<const uint8_t> doax2_cat,
                          const AccessoryRecipe& recipe);

// Parses and validates a serialized "D4AC" chunk back into structured data.
// Throws suitconv::ConvertError on invalid header, truncated payload, or bad invariants.
AccChunkData ParseAccChunk(std::span<const uint8_t> chunk_bytes);

// Downscales a single-level Xbox 360 tiled texture by 2x when width > 64 or height > 64.
// Supports gpu_format 6 (8_8_8_8), 18 (DXT1), 19 (DXT3), and 20 (DXT5).
// Textures <= 64x64 are returned unchanged. Throws suitconv::ConvertError on invalid inputs.
std::vector<uint8_t> DownscaleTiledDxt2x(std::span<const uint8_t> tiled_bytes,
                                         uint32_t width,
                                         uint32_t height,
                                         uint32_t gpu_format,
                                         uint32_t* out_width,
                                         uint32_t* out_height);

}  // namespace doa4::acc
