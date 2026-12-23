#pragma once

#include <lz4frame.h>
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <d3d11.h>
#include <wrl/client.h>

namespace SGC::Ba2Tex
{
	using Microsoft::WRL::ComPtr;

	struct ChunkDesc
	{
		std::uint64_t offset = 0;
		std::uint32_t packedSize = 0;
		std::uint32_t unpackedSize = 0;
		std::uint16_t startMip = 0;
		std::uint16_t endMip = 0;
	};

	struct TexEntry
	{
		std::filesystem::path   archivePath;
		std::uint16_t           width = 0;
		std::uint16_t           height = 0;
		std::uint8_t            numMips = 0;
		std::uint8_t            dxgiFormat = 0;
		std::vector<ChunkDesc>  chunks;
	};

	inline std::string NormalizeKey(std::string a_s)
	{
		for (auto& ch : a_s) {
			if (ch == '/') ch = '\\';
			else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
		}
		if (a_s.size() < 9 || a_s.compare(0, 9, "textures\\") != 0) {
			a_s = "textures\\" + a_s;
		}
		return a_s;
	}

	inline bool FormatBlockInfo(DXGI_FORMAT a_fmt, UINT& a_blockSize, bool& a_blockCompressed) noexcept
	{
		switch (a_fmt) {
		case DXGI_FORMAT_BC1_UNORM:
		case DXGI_FORMAT_BC1_UNORM_SRGB:
		case DXGI_FORMAT_BC4_UNORM:
			a_blockSize = 8; a_blockCompressed = true; return true;
		case DXGI_FORMAT_BC2_UNORM:
		case DXGI_FORMAT_BC2_UNORM_SRGB:
		case DXGI_FORMAT_BC3_UNORM:
		case DXGI_FORMAT_BC3_UNORM_SRGB:
		case DXGI_FORMAT_BC5_UNORM:
		case DXGI_FORMAT_BC7_UNORM:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			a_blockSize = 16; a_blockCompressed = true; return true;
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM:
			a_blockSize = 4; a_blockCompressed = false; return true;
		default:
			return false;
		}
	}

	class Index
	{
	public:
		void EnsureIndexed()
		{
			if (indexed_) {
				return;
			}
			indexed_ = true;
			const std::filesystem::path dataDir("Data");
			std::error_code ec;
			if (!std::filesystem::is_directory(dataDir, ec)) {
				return;
			}
			std::size_t archiveCount = 0;
			for (const auto& ent : std::filesystem::directory_iterator(dataDir, ec)) {
				if (!ent.is_regular_file(ec)) continue;
				const auto ext = ent.path().extension().string();
				if (_stricmp(ext.c_str(), ".ba2") != 0) continue;
				if (IndexArchive(ent.path())) {
					++archiveCount;
				}
			}
			REX::INFO("SGC [BA2Tex]: indexed {} DX10 texture archives ({} grass/landscape textures cached)"sv,
				archiveCount, entries_.size());
		}

		bool LoadTextureSRV(ID3D11Device* a_dev, const std::string& a_texPath, ComPtr<ID3D11ShaderResourceView>& a_outSRV)
		{
			EnsureIndexed();
			const std::string key = NormalizeKey(a_texPath);
			auto it = entries_.find(key);
			if (it == entries_.end()) {
				REX::WARN("SGC [BA2Tex]: key NOT in index: '{}'"sv, key);
				return false;
			}
			const auto& e = it->second;
			const auto fmt = static_cast<DXGI_FORMAT>(e.dxgiFormat);
			UINT blockSize = 0;
			bool blockCompressed = false;
			if (!FormatBlockInfo(fmt, blockSize, blockCompressed)) {
				REX::WARN("SGC [BA2Tex]: unsupported fmt={} for '{}'"sv, e.dxgiFormat, key);
				return false;
			}

			std::ifstream fh(e.archivePath, std::ios::binary);
			if (!fh.is_open()) {
				REX::WARN("SGC [BA2Tex]: open failed '{}'"sv, e.archivePath.string());
				return false;
			}

			// Inflate all chunks into a contiguous mip-chain buffer
			std::vector<std::uint8_t> mipData;
			for (const auto& c : e.chunks) {
				fh.seekg(static_cast<std::streamoff>(c.offset), std::ios::beg);
				const std::size_t readSz = c.packedSize ? c.packedSize : c.unpackedSize;
				std::vector<std::uint8_t> raw(readSz);
				if (!fh.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(readSz))) {
					REX::WARN("SGC [BA2Tex]: read chunk failed for '{}' off={} sz={}"sv, key, c.offset, readSz);
					return false;
				}
				const std::size_t oldSz = mipData.size();
				mipData.resize(oldSz + c.unpackedSize);
				if (c.packedSize) {
					const bool isLz4Frame = (raw.size() >= 4 &&
						raw[0] == 0x04 && raw[1] == 0x22 && raw[2] == 0x4D && raw[3] == 0x18);
					if (isLz4Frame) {
						LZ4F_dctx* dctx = nullptr;
						if (LZ4F_isError(LZ4F_createDecompressionContext(&dctx, LZ4F_VERSION)) || !dctx) {
							REX::WARN("SGC [BA2Tex]: LZ4F ctx create failed '{}'"sv, key);
							return false;
						}
						std::size_t srcPos = 0;
						std::size_t dstPos = 0;
						while (srcPos < raw.size() && dstPos < c.unpackedSize) {
							std::size_t dstCap = c.unpackedSize - dstPos;
							std::size_t srcLen = raw.size() - srcPos;
							const std::size_t ret = LZ4F_decompress(dctx, mipData.data() + oldSz + dstPos, &dstCap, raw.data() + srcPos, &srcLen, nullptr);
							if (LZ4F_isError(ret)) {
								REX::WARN("SGC [BA2Tex]: LZ4F failed '{}' err={}"sv, key, LZ4F_getErrorName(ret));
								LZ4F_freeDecompressionContext(dctx);
								return false;
							}
							srcPos += srcLen;
							dstPos += dstCap;
							if (ret == 0) {
								break;
							}
						}
						LZ4F_freeDecompressionContext(dctx);
						if (dstPos != c.unpackedSize) {
							REX::WARN("SGC [BA2Tex]: LZ4F short '{}' dst={} expect={}"sv, key, dstPos, c.unpackedSize);
							return false;
						}
					} else {
						uLongf destLen = c.unpackedSize;
						const int zrc = uncompress(mipData.data() + oldSz, &destLen, raw.data(), static_cast<uLong>(raw.size()));
						if (zrc != Z_OK || destLen != c.unpackedSize) {
							REX::WARN("SGC [BA2Tex]: zlib failed '{}' zrc={} dest={} expect={}"sv, key, zrc, destLen, c.unpackedSize);
							return false;
						}
					}
				} else {
					std::memcpy(mipData.data() + oldSz, raw.data(), readSz);
				}
			}

			const UINT mipCount = std::max<UINT>(1u, e.numMips);
			std::vector<D3D11_SUBRESOURCE_DATA> initData;
			initData.reserve(mipCount);
			std::size_t off = 0;
			UINT w = e.width, h = e.height;
			UINT validMips = 0;
			for (UINT m = 0; m < mipCount; ++m) {
				const UINT pitch = blockCompressed ? (std::max(1u, (w + 3u) / 4u) * blockSize) : (w * blockSize);
				const UINT rows = blockCompressed ? std::max(1u, (h + 3u) / 4u) : h;
				const std::size_t sz = static_cast<std::size_t>(pitch) * rows;
				if (off + sz > mipData.size()) {
					break;
				}
				initData.push_back({ mipData.data() + off, pitch, 0 });
				off += sz;
				w = std::max(1u, w >> 1);
				h = std::max(1u, h >> 1);
				++validMips;
			}
			if (validMips == 0) {
				return false;
			}

			D3D11_TEXTURE2D_DESC td{};
			td.Width = e.width;
			td.Height = e.height;
			td.MipLevels = validMips;
			td.ArraySize = 1;
			td.Format = fmt;
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_IMMUTABLE;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

			ComPtr<ID3D11Texture2D> tex;
			if (FAILED(a_dev->CreateTexture2D(&td, initData.data(), &tex))) {
				REX::WARN("SGC [BA2Tex]: CreateTexture2D failed '{}' {}x{} mips={} fmt={}"sv, key, e.width, e.height, validMips, static_cast<int>(fmt));
				return false;
			}
			D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
			srvd.Format = fmt;
			srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srvd.Texture2D.MipLevels = validMips;
			return SUCCEEDED(a_dev->CreateShaderResourceView(tex.Get(), &srvd, &a_outSRV));
		}

	private:
		bool IndexArchive(const std::filesystem::path& a_path)
		{
			std::ifstream fh(a_path, std::ios::binary);
			if (!fh.is_open()) return false;

			std::uint8_t hdr[24]{};
			if (!fh.read(reinterpret_cast<char*>(hdr), 24)) return false;
			if (std::memcmp(hdr, "BTDX", 4) != 0) return false;
			if (std::memcmp(hdr + 8, "DX10", 4) != 0) return false;

			std::uint32_t ver = 0, numFiles = 0;
			std::uint64_t nameOff = 0;
			std::memcpy(&ver, hdr + 4, 4);
			std::memcpy(&numFiles, hdr + 12, 4);
			std::memcpy(&nameOff, hdr + 16, 8);
			if (numFiles == 0 || numFiles > 200000 || nameOff == 0) return false;

			std::vector<TexEntry> list(numFiles);
			for (std::uint32_t i = 0; i < numFiles; ++i) {
				std::uint8_t ebuf[24]{};
				if (!fh.read(reinterpret_cast<char*>(ebuf), 24)) return false;
				// DX10 entry (24B): nameHash(0..3), ext(4..7), dirHash(8..11), unk0c(12),
				//   numChunks(13), chunkHdrSize(14..15), height(16..17), width(18..19),
				//   numMips(20), dxgiFormat(21), isCubemap(22), tileMode(23)
				const std::uint8_t numChunks = ebuf[13];
				std::uint16_t height = 0, width = 0;
				std::memcpy(&height, ebuf + 16, 2);
				std::memcpy(&width, ebuf + 18, 2);
				auto& te = list[i];
				te.archivePath = a_path;
				te.height = height;
				te.width = width;
				te.numMips = ebuf[20];
				te.dxgiFormat = ebuf[21];
				te.chunks.resize(numChunks);
				for (std::uint8_t ci = 0; ci < numChunks; ++ci) {
					std::uint8_t cbuf[24]{};
					if (!fh.read(reinterpret_cast<char*>(cbuf), 24)) return false;
					auto& cd = te.chunks[ci];
					std::memcpy(&cd.offset, cbuf + 0, 8);
					std::memcpy(&cd.packedSize, cbuf + 8, 4);
					std::memcpy(&cd.unpackedSize, cbuf + 12, 4);
					std::memcpy(&cd.startMip, cbuf + 16, 2);
					std::memcpy(&cd.endMip, cbuf + 18, 2);
				}
			}

			fh.seekg(static_cast<std::streamoff>(nameOff), std::ios::beg);
			for (std::uint32_t i = 0; i < numFiles; ++i) {
				std::uint16_t len = 0;
				if (!fh.read(reinterpret_cast<char*>(&len), 2) || len > 1024) return false;
				std::string name(len, '\0');
				if (!fh.read(name.data(), len)) return false;
				// Only retain grass/foliage textures to keep index RAM negligible
				std::string key = NormalizeKey(name);
				if (key.find("grass") != std::string::npos || key.find("weed") != std::string::npos || key.find("fern") != std::string::npos) {
					entries_[std::move(key)] = std::move(list[i]);
				}
			}
			return true;
		}

		bool indexed_ = false;
		std::unordered_map<std::string, TexEntry> entries_;
	};
}
