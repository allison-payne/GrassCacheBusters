#pragma once

#include "Ba2TextureReader.h"

#include <RE/Bethesda/BSResourceNiBinaryStream.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include <d3d11.h>
#include <wrl/client.h>

namespace SGC::GrassMeshCache
{
	using Microsoft::WRL::ComPtr;

	struct MeshVertex
	{
		float pos[3];
		float uv[2];
	};

	struct GpuGrassMesh
	{
		bool                               valid = false;
		bool                               attempted = false;
		ComPtr<ID3D11Buffer>               vb;
		ComPtr<ID3D11Buffer>               ib;
		UINT                               indexCount = 0;
		ComPtr<ID3D11ShaderResourceView>   diffuseSRV;
		std::string                        diffusePath;
	};

	inline float HalfToFloat(std::uint16_t h) noexcept
	{
		const std::uint32_t sign = (h & 0x8000u) << 16;
		std::uint32_t exp = (h >> 10) & 0x1Fu;
		std::uint32_t mant = h & 0x03FFu;
		std::uint32_t bits = 0;
		if (exp == 0) {
			if (mant == 0) {
				bits = sign;
			} else {
				exp = 127 - 15 + 1;
				while ((mant & 0x0400u) == 0) {
					mant <<= 1;
					--exp;
				}
				mant &= 0x03FFu;
				bits = sign | (exp << 23) | (mant << 13);
			}
		} else if (exp == 31) {
			bits = sign | 0x7F800000u | (mant << 13);
		} else {
			bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
		}
		float out = 0.0f;
		std::memcpy(&out, &bits, sizeof(out));
		return out;
	}

	inline bool ReadVfsFile(const std::string& a_relPath, std::vector<std::uint8_t>& a_out)
	{
		a_out.clear();
		RE::BSResourceNiBinaryStream stream(a_relPath.c_str());
		if (!stream.good()) {
			return false;
		}
		std::uint8_t chunk[16384];
		for (;;) {
			const std::size_t got = stream.DoRead(chunk, sizeof(chunk));
			if (got == 0) {
				break;
			}
			a_out.insert(a_out.end(), chunk, chunk + got);
			if (a_out.size() > 64u * 1024u * 1024u) {
				return false;
			}
		}
		return !a_out.empty();
	}

	template <typename T>
	inline bool ReadPOD(const std::vector<std::uint8_t>& a_buf, std::size_t& a_pos, T& a_val) noexcept
	{
		if (a_pos + sizeof(T) > a_buf.size()) {
			return false;
		}
		std::memcpy(&a_val, a_buf.data() + a_pos, sizeof(T));
		a_pos += sizeof(T);
		return true;
	}

	inline bool ReadSizedString(const std::vector<std::uint8_t>& a_buf, std::size_t& a_pos, std::string& a_out)
	{
		std::uint32_t len = 0;
		if (!ReadPOD(a_buf, a_pos, len) || len > 4096 || a_pos + len > a_buf.size()) {
			return false;
		}
		a_out.assign(reinterpret_cast<const char*>(a_buf.data() + a_pos), len);
		a_pos += len;
		return true;
	}

	// Minimal Fallout 4 DDS loader (DXT1/BC1, DXT3/BC2, DXT5/BC3, DX10 BC7/BC1-3, uncompressed RGBA8).
	inline bool CreateTextureFromDDS(ID3D11Device* a_dev, const std::vector<std::uint8_t>& a_dds, ComPtr<ID3D11ShaderResourceView>& a_outSRV)
	{
		if (!a_dev || a_dds.size() < 128) {
			return false;
		}
		if (std::memcmp(a_dds.data(), "DDS ", 4) != 0) {
			return false;
		}
		std::uint32_t height = 0, width = 0, mipCount = 0;
		std::memcpy(&height, a_dds.data() + 12, 4);
		std::memcpy(&width, a_dds.data() + 16, 4);
		std::memcpy(&mipCount, a_dds.data() + 28, 4);
		if (width == 0 || height == 0) {
			return false;
		}
		if (mipCount == 0) {
			mipCount = 1;
		}

		std::uint32_t pfFlags = 0, fourCC = 0, rgbBits = 0;
		std::memcpy(&pfFlags, a_dds.data() + 80, 4);
		std::memcpy(&fourCC, a_dds.data() + 84, 4);
		std::memcpy(&rgbBits, a_dds.data() + 88, 4);

		DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
		std::size_t dataOffset = 128;

		constexpr std::uint32_t kFourCC_DXT1 = 0x31545844u;
		constexpr std::uint32_t kFourCC_DXT3 = 0x33545844u;
		constexpr std::uint32_t kFourCC_DXT5 = 0x35545844u;
		constexpr std::uint32_t kFourCC_DX10 = 0x30315844u;

		if (pfFlags & 0x4u) {  // DDPF_FOURCC
			if (fourCC == kFourCC_DXT1) fmt = DXGI_FORMAT_BC1_UNORM;
			else if (fourCC == kFourCC_DXT3) fmt = DXGI_FORMAT_BC2_UNORM;
			else if (fourCC == kFourCC_DXT5) fmt = DXGI_FORMAT_BC3_UNORM;
			else if (fourCC == kFourCC_DX10 && a_dds.size() >= 148) {
				std::uint32_t dxgi = 0;
				std::memcpy(&dxgi, a_dds.data() + 128, 4);
				fmt = static_cast<DXGI_FORMAT>(dxgi);
				dataOffset = 148;
			}
		} else if (rgbBits == 32) {
			fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
		}

		UINT blockSize = 0;
		bool blockCompressed = false;
		switch (fmt) {
		case DXGI_FORMAT_BC1_UNORM:
		case DXGI_FORMAT_BC1_UNORM_SRGB:
		case DXGI_FORMAT_BC4_UNORM:
			blockSize = 8; blockCompressed = true; break;
		case DXGI_FORMAT_BC2_UNORM:
		case DXGI_FORMAT_BC2_UNORM_SRGB:
		case DXGI_FORMAT_BC3_UNORM:
		case DXGI_FORMAT_BC3_UNORM_SRGB:
		case DXGI_FORMAT_BC5_UNORM:
		case DXGI_FORMAT_BC7_UNORM:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			blockSize = 16; blockCompressed = true; break;
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM:
			blockSize = 4; blockCompressed = false; break;
		default:
			return false;
		}

		std::vector<D3D11_SUBRESOURCE_DATA> initData;
		initData.reserve(mipCount);
		std::size_t off = dataOffset;
		UINT w = width, h = height;
		UINT validMips = 0;
		for (UINT m = 0; m < mipCount; ++m) {
			const UINT pitch = blockCompressed ? (std::max(1u, (w + 3u) / 4u) * blockSize) : (w * blockSize);
			const UINT rows = blockCompressed ? std::max(1u, (h + 3u) / 4u) : h;
			const std::size_t sz = static_cast<std::size_t>(pitch) * rows;
			if (off + sz > a_dds.size()) {
				break;
			}
			initData.push_back({ a_dds.data() + off, pitch, 0 });
			off += sz;
			w = std::max(1u, w >> 1);
			h = std::max(1u, h >> 1);
			++validMips;
		}
		if (validMips == 0) {
			return false;
		}

		D3D11_TEXTURE2D_DESC td{};
		td.Width = width;
		td.Height = height;
		td.MipLevels = validMips;
		td.ArraySize = 1;
		td.Format = fmt;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_IMMUTABLE;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		ComPtr<ID3D11Texture2D> tex;
		if (FAILED(a_dev->CreateTexture2D(&td, initData.data(), &tex))) {
			return false;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
		srvd.Format = fmt;
		srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvd.Texture2D.MipLevels = validMips;
		return SUCCEEDED(a_dev->CreateShaderResourceView(tex.Get(), &srvd, &a_outSRV));
	}

	// Minimal parser for Fallout 4 binary .BGSM material files to grab the diffuse .DDS path.
	inline bool ParseBgsmDiffuse(const std::vector<std::uint8_t>& a_buf, std::string& a_outDiffuse)
	{
		a_outDiffuse.clear();
		if (a_buf.size() < 40 || std::memcmp(a_buf.data(), "BGSM", 4) != 0) {
			return false;
		}
		// Header: "BGSM"(4) + version(4) + tileFlags(4) + tileU(4) + tileV(4) + offU(4) + offV(4) + alpha(4) ...
		// Scan safely for the first length-prefixed string containing ".dds" (robust across BGSM versions).
		const std::size_t maxScan = std::min<std::size_t>(a_buf.size(), 512);
		for (std::size_t i = 20; i + 8 < maxScan; ++i) {
			std::uint32_t len = 0;
			std::memcpy(&len, a_buf.data() + i, 4);
			if (len < 6 || len > 260 || i + 4 + len > a_buf.size()) {
				continue;
			}
			const char* s = reinterpret_cast<const char*>(a_buf.data() + i + 4);
			bool ok = true;
			for (std::uint32_t k = 0; k < len; ++k) {
				const unsigned char c = static_cast<unsigned char>(s[k]);
				if (c == 0) {
					ok = (k == len - 1);
					break;
				}
				if (c < 32 || c > 126) {
					ok = false;
					break;
				}
			}
			if (!ok) {
				continue;
			}
			std::string cand(s, strnlen(s, len));
			std::string low = cand;
			std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			if (low.find(".dds") != std::string::npos) {
				a_outDiffuse = std::move(cand);
				return true;
			}
		}
		return false;
	}

	// Clean-room parser for simple Fallout 4 BSTriShape grass NIFs.
	inline bool ParseGrassNif(
		const std::vector<std::uint8_t>& a_buf,
		std::vector<MeshVertex>&         a_outVerts,
		std::vector<std::uint16_t>&      a_outInds,
		std::string&                     a_outDiffusePath)
	{
		a_outVerts.clear();
		a_outInds.clear();
		a_outDiffusePath.clear();

		// Header ends with newline after "Gamebryo File Format, Version 20.2.0.7"
		std::size_t nl = 0;
		while (nl < std::min<std::size_t>(a_buf.size(), 128) && a_buf[nl] != '\n') {
			++nl;
		}
		if (nl >= a_buf.size()) {
			return false;
		}
		std::size_t pos = nl + 1;

		std::uint32_t ver = 0, userVer = 0, numBlocks = 0, bsVer = 0;
		std::uint8_t endian = 0;
		if (!ReadPOD(a_buf, pos, ver) || !ReadPOD(a_buf, pos, endian) ||
			!ReadPOD(a_buf, pos, userVer) || !ReadPOD(a_buf, pos, numBlocks) ||
			!ReadPOD(a_buf, pos, bsVer)) {
			return false;
		}
		if (bsVer < 100 || numBlocks == 0 || numBlocks > 512) {
			return false;
		}

		// Skip export info short strings (3 bytes-length-prefixed strings: author, process, export)
		for (int i = 0; i < 3; ++i) {
			std::uint8_t sl = 0;
			if (!ReadPOD(a_buf, pos, sl) || pos + sl > a_buf.size()) {
				return false;
			}
			pos += sl;
		}
		// Max file path / extra string in FO4 stream >= 130
		if (bsVer >= 130) {
			std::uint8_t sl = 0;
			if (ReadPOD(a_buf, pos, sl) && pos + sl <= a_buf.size()) {
				pos += sl;
			}
		}

		std::uint16_t numBlockTypes = 0;
		if (!ReadPOD(a_buf, pos, numBlockTypes) || numBlockTypes > 256) {
			return false;
		}
		std::vector<std::string> blockTypes(numBlockTypes);
		for (auto& bt : blockTypes) {
			if (!ReadSizedString(a_buf, pos, bt)) {
				return false;
			}
		}
		std::vector<std::uint16_t> blockTypeIdx(numBlocks);
		for (auto& idx : blockTypeIdx) {
			if (!ReadPOD(a_buf, pos, idx) || idx >= numBlockTypes) {
				return false;
			}
		}
		std::vector<std::uint32_t> blockSizes(numBlocks);
		for (auto& sz : blockSizes) {
			if (!ReadPOD(a_buf, pos, sz)) {
				return false;
			}
		}

		std::uint32_t numStrings = 0, maxStrLen = 0;
		if (!ReadPOD(a_buf, pos, numStrings) || !ReadPOD(a_buf, pos, maxStrLen)) {
			return false;
		}
		std::vector<std::string> strings;
		strings.reserve(numStrings);
		for (std::uint32_t i = 0; i < numStrings; ++i) {
			std::string s;
			if (!ReadSizedString(a_buf, pos, s)) {
				return false;
			}
			strings.push_back(std::move(s));
		}
		// Find any .bgsm material reference in the NIF string table
		std::string bgsmPath;
		for (const auto& s : strings) {
			std::string low = s;
			std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			if (low.find(".bgsm") != std::string::npos) {
				bgsmPath = s;
				break;
			}
		}
		if (!bgsmPath.empty()) {
			std::string fullMat = bgsmPath;
			if (fullMat.size() < 10 || _strnicmp(fullMat.c_str(), "materials\\", 10) != 0) {
				fullMat = "Materials\\" + fullMat;
			}
			std::vector<std::uint8_t> matBytes;
			if (ReadVfsFile(fullMat, matBytes)) {
				ParseBgsmDiffuse(matBytes, a_outDiffusePath);
			}
		}
		std::uint32_t numGroups = 0;
		if (!ReadPOD(a_buf, pos, numGroups)) {
			return false;
		}
		pos += static_cast<std::size_t>(numGroups) * 4;

		std::size_t blockCursor = pos;
		for (std::uint32_t b = 0; b < numBlocks; ++b) {
			const std::string& type = blockTypes[blockTypeIdx[b]];
			const std::size_t bStart = blockCursor;
			const std::size_t bSize = blockSizes[b];
			if (bStart + bSize > a_buf.size()) {
				return false;
			}

			if (type == "BSShaderTextureSet" && a_outDiffusePath.empty()) {
				std::size_t p = bStart;
				std::uint32_t numTex = 0;
				if (ReadPOD(a_buf, p, numTex) && numTex >= 1 && numTex <= 16) {
					std::string tex;
					if (ReadSizedString(a_buf, p, tex) && !tex.empty()) {
						a_outDiffusePath = tex;
					}
				}
			} else if (type == "BSTriShape" && a_outVerts.empty()) {
				// Heuristic scan inside BSTriShape block for FO4 vertexDesc + dataSize + numVerts + numTris
				// Standard FO4 BSTriShape tail layout:
				//   uint64 vertexDesc, uint32 numTris, uint16 numVerts, uint32 dataSize, [vertData], [triIndices]
				const std::size_t bEnd = bStart + bSize;
				for (std::size_t scan = bStart + 64; scan + 18 <= bEnd; ++scan) {
					std::uint64_t vdesc = 0;
					std::uint32_t numTris = 0;
					std::uint16_t numVerts = 0;
					std::uint32_t dataSize = 0;
					std::memcpy(&vdesc, a_buf.data() + scan, 8);
					std::memcpy(&numTris, a_buf.data() + scan + 8, 4);
					std::memcpy(&numVerts, a_buf.data() + scan + 12, 2);
					std::memcpy(&dataSize, a_buf.data() + scan + 14, 4);

					const std::size_t vStride = static_cast<std::size_t>((vdesc & 0x0Fu) * 4u);
					const bool hasVerts = (vdesc & (1ull << 44)) != 0;  // VF_VERTEX
					const bool hasUV = (vdesc & (1ull << 45)) != 0;     // VF_UV
					const bool fullPrec = (vdesc & (1ull << 54)) != 0;  // VF_FULLPREC
					if (!hasVerts || !hasUV || vStride < 12 || vStride > 64) {
						continue;
					}
					if (numVerts == 0 || numVerts > 16384 || numTris == 0 || numTris > 32768) {
						continue;
					}
					const std::size_t expectedData = static_cast<std::size_t>(numVerts) * vStride + static_cast<std::size_t>(numTris) * 6u;
					if (dataSize != expectedData || scan + 18 + dataSize > bEnd) {
						continue;
					}

					const std::size_t vBase = scan + 18;
					const std::size_t iBase = vBase + static_cast<std::size_t>(numVerts) * vStride;
					const std::size_t uvOffset = static_cast<std::size_t>(((vdesc >> 8) & 0x0Fu) * 4u);

					a_outVerts.reserve(numVerts);
					for (std::uint16_t vi = 0; vi < numVerts; ++vi) {
						const std::uint8_t* vp = a_buf.data() + vBase + static_cast<std::size_t>(vi) * vStride;
						MeshVertex mv{};
						if (fullPrec) {
							std::memcpy(mv.pos, vp, 12);
						} else {
							std::uint16_t hx = 0, hy = 0, hz = 0;
							std::memcpy(&hx, vp + 0, 2);
							std::memcpy(&hy, vp + 2, 2);
							std::memcpy(&hz, vp + 4, 2);
							mv.pos[0] = HalfToFloat(hx);
							mv.pos[1] = HalfToFloat(hy);
							mv.pos[2] = HalfToFloat(hz);
						}
						if (uvOffset + 4 <= vStride) {
							std::uint16_t hu = 0, hv = 0;
							std::memcpy(&hu, vp + uvOffset, 2);
							std::memcpy(&hv, vp + uvOffset + 2, 2);
							mv.uv[0] = HalfToFloat(hu);
							mv.uv[1] = HalfToFloat(hv);
						}
						a_outVerts.push_back(mv);
					}
					a_outInds.resize(static_cast<std::size_t>(numTris) * 3u);
					std::memcpy(a_outInds.data(), a_buf.data() + iBase, a_outInds.size() * sizeof(std::uint16_t));
					break;
				}
			}

			blockCursor += bSize;
		}
		return !a_outVerts.empty() && !a_outInds.empty();
	}

	class Cache
	{
	public:
		const GpuGrassMesh* GetOrLoad(ID3D11Device* a_dev, const std::string& a_nifPath)
		{
			auto it = cache_.find(a_nifPath);
			if (it != cache_.end()) {
				return &it->second;
			}
			GpuGrassMesh mesh;
			mesh.attempted = true;

			std::string fullNif = a_nifPath;
			if (fullNif.size() < 7 || _strnicmp(fullNif.c_str(), "meshes\\", 7) != 0) {
				fullNif = "Meshes\\" + fullNif;
			}

			std::vector<std::uint8_t> nifBytes;
			std::vector<MeshVertex> verts;
			std::vector<std::uint16_t> inds;
			std::string diffuse;
			if (!ReadVfsFile(fullNif, nifBytes) || !ParseGrassNif(nifBytes, verts, inds, diffuse)) {
				REX::WARN("SGC [MeshCache]: failed to load NIF '{}', using fallback tuft"sv, fullNif);
				return &cache_.emplace(a_nifPath, std::move(mesh)).first->second;
			}

			D3D11_BUFFER_DESC vbd{};
			vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(MeshVertex));
			vbd.Usage = D3D11_USAGE_IMMUTABLE;
			vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			D3D11_SUBRESOURCE_DATA vsd{ verts.data(), 0, 0 };
			if (FAILED(a_dev->CreateBuffer(&vbd, &vsd, &mesh.vb))) {
				return &cache_.emplace(a_nifPath, std::move(mesh)).first->second;
			}

			D3D11_BUFFER_DESC ibd{};
			ibd.ByteWidth = static_cast<UINT>(inds.size() * sizeof(std::uint16_t));
			ibd.Usage = D3D11_USAGE_IMMUTABLE;
			ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
			D3D11_SUBRESOURCE_DATA isd{ inds.data(), 0, 0 };
			if (FAILED(a_dev->CreateBuffer(&ibd, &isd, &mesh.ib))) {
				return &cache_.emplace(a_nifPath, std::move(mesh)).first->second;
			}
			mesh.indexCount = static_cast<UINT>(inds.size());
			mesh.diffusePath = diffuse;

			if (!diffuse.empty()) {
				std::string texPath = diffuse;
				for (auto& ch : texPath) {
					if (ch == '/') {
						ch = '\\';
					}
				}
				if (texPath.size() < 9 || _strnicmp(texPath.c_str(), "textures\\", 9) != 0) {
					texPath = "Textures\\" + texPath;
				}
				std::vector<std::uint8_t> ddsBytes;
				const bool readOk = ReadVfsFile(texPath, ddsBytes);
				bool texOk = readOk && CreateTextureFromDDS(a_dev, ddsBytes, mesh.diffuseSRV);
				if (!texOk) {
					texOk = ba2Tex_.LoadTextureSRV(a_dev, texPath, mesh.diffuseSRV);
				}
				if (!texOk) {
					REX::WARN("SGC [MeshCache]: tex fail '{}' (VFS readOk={} bytes={}, BA2 miss)"sv, texPath, readOk, ddsBytes.size());
				}
			}

			mesh.valid = true;
			REX::INFO("SGC [MeshCache]: loaded '{}' ({} verts, {} tris, diffuse='{}', srv={})"sv,
				fullNif, verts.size(), inds.size() / 3, mesh.diffusePath.empty() ? "none" : mesh.diffusePath, mesh.diffuseSRV != nullptr);
			return &cache_.emplace(a_nifPath, std::move(mesh)).first->second;
		}

		void Clear()
		{
			cache_.clear();
		}

	private:
		std::unordered_map<std::string, GpuGrassMesh> cache_;
		Ba2Tex::Index ba2Tex_;
	};
}
