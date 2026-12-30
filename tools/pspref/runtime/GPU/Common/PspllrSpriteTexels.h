// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Which texels of the current texture a 2D draw can show, for PspllrSpriteEdges.h.
#pragma once
#include "Core/MemMap.h"
#include "GPU/Common/GPUDebugInterface.h"
#include "GPU/Common/PspllrSpriteEdges.h"
#include "GPU/Common/TextureDecoder.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUState.h"

namespace PspllrSpriteEdges {
class Texels {
	const uint8_t *data_ = nullptr;
	bool everything_ = true;  // The draw shows every texel, whatever its alpha.
	bool clamp_[2];
	int size_[2], bits_ = 0, pitch_ = 0;
	GETextureFormat format_;
	GPUDebugBuffer clut_;

	static Seen Level(uint32_t alpha, uint32_t full) { return alpha == 0 ? Seen::Nothing : alpha == full ? Seen::Solid : Seen::Some; }
	static Seen AlphaOf(GEPaletteFormat format, const uint8_t *entry) {
		uint32_t value = 0;
		memcpy(&value, entry, format == GE_CMODE_32BIT_ABGR8888 ? 4 : 2);
		switch (format) {
		case GE_CMODE_16BIT_BGR5650: return Seen::Solid;
		case GE_CMODE_16BIT_ABGR5551: return Level(value >> 15 & 1, 1);
		case GE_CMODE_16BIT_ABGR4444: return Level(value >> 12 & 15, 15);
		default: return Level(value >> 24, 255);
		}
	}

public:
	Texels() {
		// A texel without alpha is invisible when alpha weighs the source and leaves the picture behind it.
		const bool behind = gstate.getBlendFuncB() == GE_DSTBLEND_INVSRCALPHA ||
			(gstate.getBlendFuncB() == GE_DSTBLEND_FIXB && gstate.getFixB() == 0xFFFFFF);
		const bool weighed = gstate.isAlphaBlendEnabled() && gstate.getBlendEq() == GE_BLENDMODE_MUL_AND_ADD &&
			gstate.getBlendFuncA() == GE_SRCBLEND_SRCALPHA && behind;
		if (!weighed || !gstate.isTextureAlphaUsed() || gstate.getTextureFunction() == GE_TEXFUNC_DECAL ||
				gstate.getTextureFunction() == GE_TEXFUNC_BLEND) return;
		everything_ = false;
		format_ = gstate.getTextureFormat();
		clamp_[0] = gstate.isTexCoordClampedS();
		clamp_[1] = gstate.isTexCoordClampedT();
		size_[0] = gstate.getTextureWidth(0);
		size_[1] = gstate.getTextureHeight(0);
		const uint32_t address = gstate.getTextureAddress(0);
		if (format_ > GE_TFMT_DXT5) return;
		bits_ = textureBitsPerPixel[format_];
		pitch_ = GetTextureBufw(0, address, format_) * bits_ / 8;
		const uint32_t bytes = uint32_t(pitch_) * ((size_[1] + 7) & ~7);
		if (!pitch_ || !Memory::IsValidRange(address, bytes)) return;
		if (gstate.isTextureFormatIndexed() && !(gpu && gpu->GetCurrentClut(clut_))) return;
		data_ = Memory::GetPointerUnchecked(address);
	}
	// What of texel (x, y) can be seen where a sprite's edge blends it in. One the title's memory does
	// not tell about counts as nothing: the edge then stays as it always was.
	Seen operator()(int x, int y) const {
		if (everything_) return Seen::Solid;
		if (!data_) return Seen::Nothing;
		int at[2] = {x, y};
		for (int axis = 0; axis < 2; axis++) {
			if (at[axis] >= 0 && at[axis] < size_[axis]) continue;
			if (clamp_[axis]) return Seen::Nothing;  // The edge's own texel once more.
			at[axis] &= size_[axis] - 1;
		}
		x = at[0]; y = at[1];
		if (format_ >= GE_TFMT_DXT1) {
			// pitch_ is that of one line, a block has four.
			const uint8_t *block = data_ + size_t(y / 4) * pitch_ * 4 + size_t(x / 4) * (format_ == GE_TFMT_DXT1 ? 8 : 16);
			const uint32_t texel = format_ == GE_TFMT_DXT1 ? GetDXT1Texel((const DXT1Block *)block, x & 3, y & 3)
				: format_ == GE_TFMT_DXT3 ? GetDXT3Texel((const DXT3Block *)block, x & 3, y & 3)
				: GetDXT5Texel((const DXT5Block *)block, x & 3, y & 3);
			return Level(texel >> 24, 255);
		}
		const int across = x * bits_ / 8;
		const uint8_t *texel = data_ + (gstate.isTextureSwizzled()
			? size_t(y / 8) * pitch_ * 8 + size_t(across / 16) * 128 + (y & 7) * 16 + (across & 15)
			: size_t(y) * pitch_ + across);
		uint32_t index = 0;
		switch (format_) {
		case GE_TFMT_CLUT4: index = x & 1 ? *texel >> 4 : *texel & 15; break;
		case GE_TFMT_CLUT8: index = *texel; break;
		case GE_TFMT_CLUT16: memcpy(&index, texel, 2); break;
		case GE_TFMT_CLUT32: memcpy(&index, texel, 4); break;
		default: return AlphaOf(GEPaletteFormat(format_), texel);
		}
		const GEPaletteFormat palette = gstate.getClutPaletteFormat();
		const uint32_t bytes = palette == GE_CMODE_32BIT_ABGR8888 ? 4 : 2;
		return AlphaOf(palette, clut_.GetData() + (gstate.transformClutIndex(index) * bytes & 1023));
	}
};
}  // namespace PspllrSpriteEdges
