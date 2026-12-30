#include "wiResourceManager.h"
#include "wiRenderer.h"
#include "wiHelper.h"
#include "wiTextureHelper.h"
#include "wiUnorderedMap.h"
#include "wiBacklog.h"
#include "wiJobSystem.h"

#include "Utility/stb_image.h"
#include "Utility/dds.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#include <wrl/client.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")
#include <shlwapi.h>
#pragma comment(lib, "Shlwapi.lib")
#endif // _WIN32

#ifdef __APPLE__
#include <ImageIO/ImageIO.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
__asm__(".linker_option \"-framework\", \"ImageIO\"");
__asm__(".linker_option \"-framework\", \"CoreFoundation\"");
__asm__(".linker_option \"-framework\", \"CoreGraphics\"");
#endif // __APPLE__

using namespace wi::graphics;

//#define RESOURCE_LOGGING

#ifdef RESOURCE_LOGGING
#define resource_log(str,...) wilog(str, ## __VA_ARGS__)
#else
#define resource_log(str,...)
#endif // RESOURCE_LOGGING

namespace wi
{
	static std::mutex locker;

	struct StreamingTexture
	{
		struct StreamingSubresourceData
		{
			size_t data_offset = 0;
			uint32_t row_pitch = 0;
			uint32_t slice_pitch = 0;
		};
		StreamingSubresourceData streaming_data[16] = {};
		uint32_t mip_count = 0; // mip count of full resource
		float min_lod_clamp_absolute = 0; // relative to mip_count of full resource
	};
	//static constexpr size_t streaming_texture_min_size = 4096; // 4KB is the minimum texture memory alignment
	static constexpr size_t streaming_texture_min_size = 64 * 1024; // 64KB is the usual texture memory alignment, this allows higher base tex size than 4KB

	// Texture resolution limit
	static uint32_t max_texture_resolution = ~0u;

	struct ResourceInternal
	{
		resourcemanager::Flags flags = resourcemanager::Flags::NONE;
		wi::graphics::Texture texture;
		int srgb_subresource = -1;
		wi::audio::Sound sound;
		std::string script;
		size_t script_hash = 0;
		wi::video::Video video;
		wi::vector<uint8_t> filedata;
		int font_style = -1;

		// Original filename:
		std::string filename;

		// Container file is different from original filename when
		//	multiple resources are embedded inside one file:
		std::string container_filename;
		size_t container_filesize = ~0ull;
		size_t container_fileoffset = 0;
		uint64_t timestamp = 0;
		bool loading = false;

		// Streaming parameters:
		StreamingTexture streaming_texture;
		std::atomic<uint32_t> streaming_resolution{ 0 };
		uint32_t streaming_unload_delay = 0;

		// Virtual texture things:
		wi::graphics::GPUBuffer tile_pool;
		wi::graphics::Texture texture_feedback;
		wi::graphics::Texture texture_residency;
	};

	const wi::vector<uint8_t>& Resource::GetFileData() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->filedata;
	}
	const wi::graphics::Texture& Resource::GetTexture() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->texture;
	}
	const wi::audio::Sound& Resource::GetSound() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->sound;
	}
	const std::string& Resource::GetScript() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->script;
	}
	size_t Resource::GetScriptHash() const
	{
		if (internal_state == nullptr)
			return 0;
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->script_hash;
	}
	const wi::video::Video& Resource::GetVideo() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->video;
	}
	uint32_t Resource::GetTextureFullMipCount() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		if (resourceinternal->streaming_texture.mip_count > 0)
			return resourceinternal->streaming_texture.mip_count;
		return resourceinternal->texture.GetDesc().mip_levels;
	}
	int Resource::GetTextureSRGBSubresource() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->srgb_subresource;
	}
	int Resource::GetFontStyle() const
	{
		const ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		return resourceinternal->font_style;
	}

	void Resource::SetFileData(const wi::vector<uint8_t>& data)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->filedata = data;
	}
	void Resource::SetFileData(wi::vector<uint8_t>&& data)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->filedata = std::move(data);
	}
	void Resource::SetTexture(const wi::graphics::Texture& texture, int srgb_subresource)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->texture = texture;
		resourceinternal->srgb_subresource = srgb_subresource;
	}
	void Resource::SetTextureVirtual(const GPUBuffer& tile_pool, const Texture& residency, const Texture& feedback)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->tile_pool = tile_pool;
		resourceinternal->texture_residency = residency;
		resourceinternal->texture_feedback = feedback;
	}
	void Resource::SetSound(const wi::audio::Sound& sound)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->sound = sound;
	}
	void Resource::SetScript(const std::string& script)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->script = script;
	}
	void Resource::SetVideo(const wi::video::Video& video)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->video = video;
	}

	void Resource::SetOutdated()
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		std::scoped_lock lck(locker);
		resourceinternal->timestamp = 0;
	}

	void Resource::StreamingRequestResolution(uint32_t resolution)
	{
		if (internal_state == nullptr)
		{
			internal_state = wi::allocator::make_shared<ResourceInternal>();
		}
		ResourceInternal* resourceinternal = (ResourceInternal*)internal_state.get();
		resourceinternal->streaming_resolution.fetch_or(resolution);
	}

	namespace resourcemanager
	{
		static wi::unordered_map<std::string, wi::allocator::weak_ptr<ResourceInternal>> resources;
		static Mode mode = Mode::NO_EMBEDDING;

		void SetMode(Mode param)
		{
			mode = param;
		}
		Mode GetMode()
		{
			return mode;
		}

		enum class DataType
		{
			IMAGE,
			SOUND,
			SCRIPT,
			VIDEO_MP4,
			VIDEO_H264_RAW,
			FONTSTYLE,
		};
		static const wi::unordered_map<std::string, DataType> types = {
			{"JPG", DataType::IMAGE},
			{"JPEG", DataType::IMAGE},
			{"PNG", DataType::IMAGE},
			{"BMP", DataType::IMAGE},
			{"DDS", DataType::IMAGE},
			{"TGA", DataType::IMAGE},
			{"HDR", DataType::IMAGE},
			{"HEIC", DataType::IMAGE},
			{"HEIF", DataType::IMAGE},
			{"WAV", DataType::SOUND},
			{"OGG", DataType::SOUND},
			{"LUA", DataType::SCRIPT},
			{"MP4", DataType::VIDEO_MP4},
			{"H264", DataType::VIDEO_H264_RAW},
			{"TTF", DataType::FONTSTYLE},
		};
		wi::vector<std::string> GetSupportedImageExtensions()
		{
			wi::vector<std::string> ret;
			for (auto& x : types)
			{
				if (x.second == DataType::IMAGE)
				{
					ret.push_back(x.first);
				}
			}
			return ret;
		}
		wi::vector<std::string> GetSupportedSoundExtensions()
		{
			wi::vector<std::string> ret;
			for (auto& x : types)
			{
				if (x.second == DataType::SOUND)
				{
					ret.push_back(x.first);
				}
			}
			return ret;
		}
		wi::vector<std::string> GetSupportedVideoExtensions()
		{
			wi::vector<std::string> ret;
			for (auto& x : types)
			{
				if (x.second == DataType::VIDEO_MP4 || x.second == DataType::VIDEO_H264_RAW)
				{
					ret.push_back(x.first);
				}
			}
			return ret;
		}
		wi::vector<std::string> GetSupportedScriptExtensions()
		{
			wi::vector<std::string> ret;
			for (auto& x : types)
			{
				if (x.second == DataType::SCRIPT)
				{
					ret.push_back(x.first);
				}
			}
			return ret;
		}
		wi::vector<std::string> GetSupportedFontStyleExtensions()
		{
			wi::vector<std::string> ret;
			for (auto& x : types)
			{
				if (x.second == DataType::FONTSTYLE)
				{
					ret.push_back(x.first);
				}
			}
			return ret;
		}

		bool LoadResourceDirectly(
			const std::string& name,
			Flags& flags, // flags is modified by this function!
			const uint8_t* filedata,
			size_t filesize,
			ResourceInternal* resource
		)
		{
			std::string ext = wi::helper::toUpper(wi::helper::GetExtensionFromFileName(name));
			DataType type;

			// dynamic type selection:
			{
				auto it = types.find(ext);
				if (it != types.end())
				{
					type = it->second;
				}
				else
				{
					return false;
				}
			}

			bool success = false;

			switch (type)
			{
			case DataType::IMAGE:
			{
				GraphicsDevice* device = wi::graphics::GetDevice();
				if (!ext.compare("DDS"))
				{
					dds::Header header = dds::read_header(filedata, filesize);
					if (header.is_valid())
					{
						TextureDesc desc;
						desc.array_size = 1;
						desc.bind_flags = BindFlag::SHADER_RESOURCE;
						desc.width = header.width();
						desc.height = header.height();
						desc.depth = header.depth();
						desc.mip_levels = header.mip_levels();
						desc.array_size = header.array_size();
						desc.format = Format::R8G8B8A8_UNORM;
						desc.layout = ResourceState::SHADER_RESOURCE;
						desc.misc_flags = ResourceMiscFlag::TYPED_FORMAT_CASTING;

						if (header.is_cubemap())
						{
							desc.misc_flags |= ResourceMiscFlag::TEXTURECUBE;
						}
						if (desc.mip_levels == 1 || desc.depth > 1 || desc.array_size > 1)
						{
							// don't allow streaming for single mip, array and 3D textures
							flags &= ~Flags::STREAMING;
						}

						auto ddsFormat = header.format();

						switch (ddsFormat)
						{
						case dds::DXGI_FORMAT_R32G32B32A32_FLOAT: desc.format = Format::R32G32B32A32_FLOAT; break;
						case dds::DXGI_FORMAT_R32G32B32A32_UINT: desc.format = Format::R32G32B32A32_UINT; break;
						case dds::DXGI_FORMAT_R32G32B32A32_SINT: desc.format = Format::R32G32B32A32_SINT; break;
						case dds::DXGI_FORMAT_R32G32B32_FLOAT: desc.format = Format::R32G32B32_FLOAT; break;
						case dds::DXGI_FORMAT_R32G32B32_UINT: desc.format = Format::R32G32B32_UINT; break;
						case dds::DXGI_FORMAT_R32G32B32_SINT: desc.format = Format::R32G32B32_SINT; break;
						case dds::DXGI_FORMAT_R16G16B16A16_FLOAT: desc.format = Format::R16G16B16A16_FLOAT; break;
						case dds::DXGI_FORMAT_R16G16B16A16_UNORM: desc.format = Format::R16G16B16A16_UNORM; break;
						case dds::DXGI_FORMAT_R16G16B16A16_UINT: desc.format = Format::R16G16B16A16_UINT; break;
						case dds::DXGI_FORMAT_R16G16B16A16_SNORM: desc.format = Format::R16G16B16A16_SNORM; break;
						case dds::DXGI_FORMAT_R16G16B16A16_SINT: desc.format = Format::R16G16B16A16_SINT; break;
						case dds::DXGI_FORMAT_R32G32_FLOAT: desc.format = Format::R32G32_FLOAT; break;
						case dds::DXGI_FORMAT_R32G32_UINT: desc.format = Format::R32G32_UINT; break;
						case dds::DXGI_FORMAT_R32G32_SINT: desc.format = Format::R32G32_SINT; break;
						case dds::DXGI_FORMAT_R10G10B10A2_UNORM: desc.format = Format::R10G10B10A2_UNORM; break;
						case dds::DXGI_FORMAT_R10G10B10A2_UINT: desc.format = Format::R10G10B10A2_UINT; break;
						case dds::DXGI_FORMAT_R11G11B10_FLOAT: desc.format = Format::R11G11B10_FLOAT; break;
						case dds::DXGI_FORMAT_R9G9B9E5_SHAREDEXP: desc.format = Format::R9G9B9E5_SHAREDEXP; break;
						case dds::DXGI_FORMAT_B8G8R8X8_UNORM: desc.format = Format::B8G8R8A8_UNORM; break;
						case dds::DXGI_FORMAT_B8G8R8A8_UNORM: desc.format = Format::B8G8R8A8_UNORM; break;
						case dds::DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: desc.format = Format::B8G8R8A8_UNORM_SRGB; break;
						case dds::DXGI_FORMAT_R8G8B8A8_UNORM: desc.format = Format::R8G8B8A8_UNORM; break;
						case dds::DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: desc.format = Format::R8G8B8A8_UNORM_SRGB; break;
						case dds::DXGI_FORMAT_R8G8B8A8_UINT: desc.format = Format::R8G8B8A8_UINT; break;
						case dds::DXGI_FORMAT_R8G8B8A8_SNORM: desc.format = Format::R8G8B8A8_SNORM; break;
						case dds::DXGI_FORMAT_R8G8B8A8_SINT: desc.format = Format::R8G8B8A8_SINT; break;
						case dds::DXGI_FORMAT_R16G16_FLOAT: desc.format = Format::R16G16_FLOAT; break;
						case dds::DXGI_FORMAT_R16G16_UNORM: desc.format = Format::R16G16_UNORM; break;
						case dds::DXGI_FORMAT_R16G16_UINT: desc.format = Format::R16G16_UINT; break;
						case dds::DXGI_FORMAT_R16G16_SNORM: desc.format = Format::R16G16_SNORM; break;
						case dds::DXGI_FORMAT_R16G16_SINT: desc.format = Format::R16G16_SINT; break;
						case dds::DXGI_FORMAT_D32_FLOAT: desc.format = Format::D32_FLOAT; break;
						case dds::DXGI_FORMAT_R32_FLOAT: desc.format = Format::R32_FLOAT; break;
						case dds::DXGI_FORMAT_R32_UINT: desc.format = Format::R32_UINT; break;
						case dds::DXGI_FORMAT_R32_SINT: desc.format = Format::R32_SINT; break;
						case dds::DXGI_FORMAT_R8G8_UNORM: desc.format = Format::R8G8_UNORM; break;
						case dds::DXGI_FORMAT_R8G8_UINT: desc.format = Format::R8G8_UINT; break;
						case dds::DXGI_FORMAT_R8G8_SNORM: desc.format = Format::R8G8_SNORM; break;
						case dds::DXGI_FORMAT_R8G8_SINT: desc.format = Format::R8G8_SINT; break;
						case dds::DXGI_FORMAT_R16_FLOAT: desc.format = Format::R16_FLOAT; break;
						case dds::DXGI_FORMAT_D16_UNORM: desc.format = Format::D16_UNORM; break;
						case dds::DXGI_FORMAT_R16_UNORM: desc.format = Format::R16_UNORM; break;
						case dds::DXGI_FORMAT_R16_UINT: desc.format = Format::R16_UINT; break;
						case dds::DXGI_FORMAT_R16_SNORM: desc.format = Format::R16_SNORM; break;
						case dds::DXGI_FORMAT_R16_SINT: desc.format = Format::R16_SINT; break;
						case dds::DXGI_FORMAT_R8_UNORM: desc.format = Format::R8_UNORM; break;
						case dds::DXGI_FORMAT_R8_UINT: desc.format = Format::R8_UINT; break;
						case dds::DXGI_FORMAT_R8_SNORM: desc.format = Format::R8_SNORM; break;
						case dds::DXGI_FORMAT_R8_SINT: desc.format = Format::R8_SINT; break;
						case dds::DXGI_FORMAT_BC1_UNORM: desc.format = Format::BC1_UNORM; break;
						case dds::DXGI_FORMAT_BC1_UNORM_SRGB: desc.format = Format::BC1_UNORM_SRGB; break;
						case dds::DXGI_FORMAT_BC2_UNORM: desc.format = Format::BC2_UNORM; break;
						case dds::DXGI_FORMAT_BC2_UNORM_SRGB: desc.format = Format::BC2_UNORM_SRGB; break;
						case dds::DXGI_FORMAT_BC3_UNORM: desc.format = Format::BC3_UNORM; break;
						case dds::DXGI_FORMAT_BC3_UNORM_SRGB: desc.format = Format::BC3_UNORM_SRGB; break;
						case dds::DXGI_FORMAT_BC4_UNORM: desc.format = Format::BC4_UNORM; break;
						case dds::DXGI_FORMAT_BC4_SNORM: desc.format = Format::BC4_SNORM; break;
						case dds::DXGI_FORMAT_BC5_UNORM: desc.format = Format::BC5_UNORM; break;
						case dds::DXGI_FORMAT_BC5_SNORM: desc.format = Format::BC5_SNORM; break;
						case dds::DXGI_FORMAT_BC6H_SF16: desc.format = Format::BC6H_SF16; break;
						case dds::DXGI_FORMAT_BC6H_UF16: desc.format = Format::BC6H_UF16; break;
						case dds::DXGI_FORMAT_BC7_UNORM: desc.format = Format::BC7_UNORM; break;
						case dds::DXGI_FORMAT_BC7_UNORM_SRGB: desc.format = Format::BC7_UNORM_SRGB; break;
						case dds::D3DFMT_R8G8B8: desc.format = Format::B8G8R8A8_UNORM; break; // needs converting!
						default:
							assert(0); // incoming format is not supported 
							break;
						}

						if (desc.format == Format::BC4_UNORM || desc.format == Format::BC4_SNORM)
						{
							desc.swizzle.r = ComponentSwizzle::R;
							desc.swizzle.g = ComponentSwizzle::R;
							desc.swizzle.b = ComponentSwizzle::R;
							desc.swizzle.a = ComponentSwizzle::ONE;
						}
						if (desc.format == Format::BC5_UNORM || desc.format == Format::BC5_SNORM)
						{
							desc.swizzle.r = ComponentSwizzle::R;
							desc.swizzle.g = ComponentSwizzle::G;
							desc.swizzle.b = ComponentSwizzle::ONE;
							desc.swizzle.a = ComponentSwizzle::ONE;
						}

						if (header.is_1d())
						{
							desc.type = TextureDesc::Type::TEXTURE_1D;
						}
						else if (header.is_3d())
						{
							desc.type = TextureDesc::Type::TEXTURE_3D;
						}

						if (IsFormatBlockCompressed(desc.format))
						{
							desc.width = align(desc.width, GetFormatBlockSize(desc.format));
							desc.height = align(desc.height, GetFormatBlockSize(desc.format));
						}

						wi::vector<SubresourceData> initdata_heap;
						SubresourceData initdata_stack[16] = {};
						SubresourceData* initdata = nullptr;

						// Determine if we need heap allocation for initdata, or it is small enough for stack:
						if (desc.array_size * desc.mip_levels < arraysize(initdata_stack))
						{
							initdata = initdata_stack;
						}
						else
						{
							initdata_heap.resize(desc.array_size * desc.mip_levels);
							initdata = initdata_heap.data();
						}

						const uint8_t* texturedata = filedata;
						wi::vector<uint8_t> converted_texturedata_D3DFMT_R8G8B8;

						if (ddsFormat == dds::D3DFMT_R8G8B8)
						{
							// Have to expand with alpha:
							struct RGBPixel
							{
								uint8_t r;
								uint8_t g;
								uint8_t b;
							};
							const RGBPixel* rgb_data = (RGBPixel*)(filedata + header.data_offset());
							const size_t rgb_datasize = header.data_size();
							const size_t pixelcount = rgb_datasize / sizeof(RGBPixel);
							dds::write_header(&header, dds::DXGI_FORMAT_B8G8R8A8_UNORM, header.width(), header.height(), header.mip_levels(), header.array_size(), header.is_cubemap(), header.depth());
							converted_texturedata_D3DFMT_R8G8B8.resize(sizeof(dds::Header) + sizeof(wi::Color) * pixelcount);
							texturedata = converted_texturedata_D3DFMT_R8G8B8.data();
							wi::Color* rgba_data = (wi::Color*)(converted_texturedata_D3DFMT_R8G8B8.data() + header.data_offset());
							for (size_t i = 0; i < pixelcount; ++i)
							{
								const RGBPixel& rgb = rgb_data[i];
								rgba_data[i] = wi::Color(rgb.r, rgb.g, rgb.b, 255);
							}
						}

						uint32_t subresource_index = 0;
						for (uint32_t slice = 0; slice < desc.array_size; ++slice)
						{
							for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
							{
								SubresourceData& subresourceData = initdata[subresource_index++];
								subresourceData.data_ptr = texturedata + header.mip_offset(mip, slice);
								subresourceData.row_pitch = header.row_pitch(mip);
								subresourceData.slice_pitch = header.slice_pitch(mip);
							}
						}


						int mip_offset = 0;

						// mipmap reduction for resolution limit:
						while (desc.width > max_texture_resolution && desc.height > max_texture_resolution && desc.mip_levels > 1)
						{
							desc.width = std::max(desc.width >> 1, 1u);
							desc.height = std::max(desc.height >> 1, 1u);
							desc.depth = std::max(desc.depth >> 1, 1u);
							desc.mip_levels -= 1;
							mip_offset++;
						}

						// mipmap reduction for streaming resources:
						if (has_flag(flags, Flags::STREAMING))
						{
							// Remember full mipcount for streaming:
							resource->streaming_texture.mip_count = desc.mip_levels;
							// For streaming, remember relative memory offsets for mip levels:
							for (uint32_t slice = 0; slice < desc.array_size; ++slice)
							{
								for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
								{
									auto& streaming_data = resource->streaming_texture.streaming_data[mip];
									streaming_data.data_offset = header.mip_offset(mip, slice);
									streaming_data.row_pitch = header.row_pitch(mip);
									streaming_data.slice_pitch = header.slice_pitch(mip);
								}
							}
							// Reduce mip map count that will be uploaded to GPU:
							while (desc.mip_levels > 1 && desc.depth == 1 && desc.array_size == 1 && ComputeTextureMemorySizeInBytes(desc) > streaming_texture_min_size)
							{
								desc.width = std::max(desc.width >> 1, 1u);
								desc.height = std::max(desc.height >> 1, 1u);
								desc.mip_levels -= 1;
								mip_offset++;
							}
							resource->streaming_texture.min_lod_clamp_absolute = (float)mip_offset;
						}

						success = device->CreateTexture(&desc, initdata + mip_offset, &resource->texture);
						device->SetName(&resource->texture, name.c_str());

						Format srgb_format = GetFormatSRGB(desc.format);
						if (srgb_format != Format::UNKNOWN && srgb_format != desc.format)
						{
							resource->srgb_subresource = device->CreateSubresource(
								&resource->texture,
								SubresourceType::SRV,
								0, -1,
								0, -1,
								&srgb_format
							);
						}
					}
					else assert(0); // failed to load DDS

				}
				else if (!ext.compare("HDR"))
				{
					flags &= ~Flags::STREAMING; // disable streaming
					int height, width, channels; // stb_image
					float* data = stbi_loadf_from_memory(filedata, (int)filesize, &width, &height, &channels, 0);
					static constexpr bool allow_packing = true; // we now always assume that we won't need full precision float textures, so pack them for memory saving

					if (data != nullptr)
					{
						TextureDesc desc;
						desc.width = (uint32_t)width;
						desc.height = (uint32_t)height;
						switch (channels)
						{
						default:
						case 4:
							if (allow_packing)
							{
								desc.format = Format::R16G16B16A16_FLOAT;
								const XMFLOAT4* data_full = (const XMFLOAT4*)data;
								XMHALF4* data_packed = (XMHALF4*)data;
								for (int i = 0; i < width * height; ++i)
								{
									XMStoreHalf4(data_packed + i, XMLoadFloat4(data_full + i));
								}
							}
							else
							{
								desc.format = Format::R32G32B32A32_FLOAT;
							}
							break;
						case 3:
							if (allow_packing)
							{
								desc.format = Format::R9G9B9E5_SHAREDEXP;
								const XMFLOAT3* data_full = (const XMFLOAT3*)data;
								XMFLOAT3SE* data_packed = (XMFLOAT3SE*)data;
								for (int i = 0; i < width * height; ++i)
								{
									XMStoreFloat3SE(data_packed + i, XMLoadFloat3(data_full + i));
								}
							}
							else
							{
								desc.format = Format::R32G32B32_FLOAT;
							}
							break;
						case 2:
							if (allow_packing)
							{
								desc.format = Format::R16G16_FLOAT;
								const XMFLOAT2* data_full = (const XMFLOAT2*)data;
								XMHALF2* data_packed = (XMHALF2*)data;
								for (int i = 0; i < width * height; ++i)
								{
									XMStoreHalf2(data_packed + i, XMLoadFloat2(data_full + i));
								}
							}
							else
							{
								desc.format = Format::R32G32_FLOAT;
							}
							break;
						case 1:
							if (allow_packing)
							{
								desc.format = Format::R16_FLOAT;
								HALF* data_packed = (HALF*)data;
								for (int i = 0; i < width * height; ++i)
								{
									data_packed[i] = XMConvertFloatToHalf(data[i]);
								}
							}
							else
							{
								desc.format = Format::R32_FLOAT;
							}
							break;
						}
						desc.bind_flags = BindFlag::SHADER_RESOURCE;
						desc.mip_levels = 1;
						SubresourceData InitData;
						InitData.data_ptr = data;
						InitData.row_pitch = width * GetFormatStride(desc.format);
						success = device->CreateTexture(&desc, &InitData, &resource->texture);
						device->SetName(&resource->texture, name.c_str());

						stbi_image_free(data);
					}
				}
				else
				{
					// png, tga, jpg, etc. loader:
					flags &= ~Flags::STREAMING; // disable streaming
					int height = 0, width = 0, channels = 0;
					bool is_16bit = false;
					Format format = Format::R8G8B8A8_UNORM;
					Format bc_format = Format::BC3_UNORM;
					Swizzle swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::B, ComponentSwizzle::A };

					void* rgba = nullptr;
					if (!ext.compare("HEIC") || !ext.compare("HEIF"))
					{
#ifdef _WIN32
						Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
						success = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
						assert(success);
						Microsoft::WRL::ComPtr<IStream> stream;
						stream.Attach(SHCreateMemStream(filedata, static_cast<UINT>(filesize)));
						assert(stream);
						Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
						success = SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
						assert(success);
						Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
						success = SUCCEEDED(decoder->GetFrame(0, &frame));
						assert(success);
						Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
						success = SUCCEEDED(factory->CreateFormatConverter(&converter));
						assert(success);
						success = SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
						assert(success);
						UINT uwidth = 0, uheight = 0;
						success = SUCCEEDED(converter->GetSize(&uwidth, &uheight)) && uwidth != 0 && uheight != 0;
						assert(success);
						const size_t stride = static_cast<size_t>(uwidth) * 4;
						const size_t buffer_size = stride * uheight;
						rgba = static_cast<unsigned char*>(malloc(buffer_size));
						success = SUCCEEDED(converter->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(buffer_size), (unsigned char*)rgba));
						assert(success);
						width = (int)uwidth;
						height = (int)uheight;
#elif defined __APPLE__
						CFDataRef data = CFDataCreate(kCFAllocatorDefault, static_cast<const UInt8*>(filedata), static_cast<CFIndex>(filesize));
						assert(data);
						CGImageSourceRef source = CGImageSourceCreateWithData(data, nullptr);
						CFRelease(data);
						assert(source);
						CFStringRef keys[] = { kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform };
						CFTypeRef values[] = { kCFBooleanTrue, kCFBooleanTrue };
						CFDictionaryRef options = CFDictionaryCreate(nullptr, (const void**)keys, (const void**)values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
						CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, options);
						CFRelease(options);
						CFRelease(source);
						assert(image);
						width  = (int)CGImageGetWidth(image);
						height = (int)CGImageGetHeight(image);
						assert(width != 0 && height != 0);
						const size_t stride = size_t(width * 4);
						const size_t buffer_size = stride * height;
						rgba = static_cast<unsigned char*>(malloc(buffer_size));
						assert(rgba);
						CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
						CGContextRef ctx = CGBitmapContextCreate(rgba, width, height, 8, stride, colorSpace, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
						CGColorSpaceRelease(colorSpace);
						assert(ctx);
						CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), image);
						CGContextRelease(ctx);
						CGImageRelease(image);
#endif // _WIN32
					}
					else if (!has_flag(flags, Flags::IMPORT_COLORGRADINGLUT) && stbi_is_16_bit_from_memory(filedata, (int)filesize))
					{
						is_16bit = true;
						rgba = stbi_load_16_from_memory(filedata, (int)filesize, &width, &height, &channels, 0);
						switch (channels)
						{
						case 1:
							format = Format::R16_UNORM;
							bc_format = Format::BC4_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::ONE };
							break;
						case 2:
							format = Format::R16G16_UNORM;
							bc_format = Format::BC5_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::G };
							break;
						case 3:
						{
							// Graphics API doesn't support 3 channel formats, so need to expand to RGBA:
							struct Color3
							{
								uint16_t r, g, b;
							};
							const Color3* color3 = (const Color3*)rgba;
							wi::Color16* color4 = (wi::Color16*)malloc(width * height * sizeof(wi::Color16));
							for (int i = 0; i < width * height; ++i)
							{
								color4[i].setR(color3[i].r);
								color4[i].setG(color3[i].g);
								color4[i].setB(color3[i].b);
								color4[i].setA(65535);
							}
							free(rgba);
							rgba = color4;
							format = Format::R16G16B16A16_UNORM;
							bc_format = Format::BC1_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::B, ComponentSwizzle::ONE };
						}
						break;
						case 4:
						default:
							format = Format::R16G16B16A16_UNORM;
							bc_format = Format::BC3_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::B, ComponentSwizzle::A };
							break;
						}
					}
					else
					{
						rgba = stbi_load_from_memory(filedata, (int)filesize, &width, &height, &channels, 0);
						switch (channels)
						{
						case 1:
							format = Format::R8_UNORM;
							bc_format = Format::BC4_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::ONE };
							break;
						case 2:
							format = Format::R8G8_UNORM;
							bc_format = Format::BC5_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::R, ComponentSwizzle::G };
							break;
						case 3:
						{
							// Graphics API doesn't support 3 channel formats, so need to expand to RGBA:
							struct Color3
							{
								uint8_t r, g, b;
							};
							const Color3* color3 = (const Color3*)rgba;
							wi::Color* color4 = (wi::Color*)malloc(width * height * sizeof(wi::Color));
							for (int i = 0; i < width * height; ++i)
							{
								color4[i].setR(color3[i].r);
								color4[i].setG(color3[i].g);
								color4[i].setB(color3[i].b);
								color4[i].setA(255);
							}
							free(rgba);
							rgba = color4;
							format = Format::R8G8B8A8_UNORM;
							bc_format = Format::BC1_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::B, ComponentSwizzle::ONE };
						}
						break;
						case 4:
						default:
							format = Format::R8G8B8A8_UNORM;
							bc_format = Format::BC3_UNORM;
							swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::B, ComponentSwizzle::A };
							break;
						}
					}

					if (rgba != nullptr)
					{
						TextureDesc desc;
						desc.height = uint32_t(height);
						desc.width = uint32_t(width);
						desc.layout = ResourceState::SHADER_RESOURCE;
						desc.format = format;
						desc.swizzle = swizzle;

						if (has_flag(flags, Flags::IMPORT_COLORGRADINGLUT))
						{
							if (desc.type != TextureDesc::Type::TEXTURE_2D ||
								desc.width != 256 ||
								desc.height != 16 ||
								format != Format::R8G8B8A8_UNORM)
							{
								wi::helper::messageBox("The Dimensions must be 256 x 16 for color grading LUT and format must be RGB or RGBA!", "Error");
							}
							else
							{
								uint32_t data[16 * 16 * 16];
								int pixel = 0;
								for (int z = 0; z < 16; ++z)
								{
									for (int y = 0; y < 16; ++y)
									{
										for (int x = 0; x < 16; ++x)
										{
											int coord = x + y * 256 + z * 16;
											data[pixel++] = ((uint32_t*)rgba)[coord];
										}
									}
								}

								desc.type = TextureDesc::Type::TEXTURE_3D;
								desc.width = 16;
								desc.height = 16;
								desc.depth = 16;
								desc.bind_flags = BindFlag::SHADER_RESOURCE;
								SubresourceData InitData;
								InitData.data_ptr = data;
								InitData.row_pitch = 16 * sizeof(uint32_t);
								InitData.slice_pitch = 16 * InitData.row_pitch;
								success = device->CreateTexture(&desc, &InitData, &resource->texture);
								device->SetName(&resource->texture, name.c_str());
							}
						}
						else
						{
							desc.bind_flags = BindFlag::SHADER_RESOURCE | BindFlag::UNORDERED_ACCESS;
							desc.mip_levels = GetMipCount(desc.width, desc.height);
							desc.usage = Usage::DEFAULT;
							desc.layout = ResourceState::SHADER_RESOURCE;
							desc.misc_flags = ResourceMiscFlag::TYPED_FORMAT_CASTING;

							uint32_t mipwidth = width;
							SubresourceData init_data[16];
							for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
							{
								init_data[mip].data_ptr = rgba; // attention! we don't fill the mips here correctly, just always point to the mip0 data by default. Mip levels will be created using compute shader when needed!
								init_data[mip].row_pitch = uint32_t(mipwidth * GetFormatStride(desc.format));
								mipwidth = std::max(1u, mipwidth / 2);
							}

							success = device->CreateTexture(&desc, init_data, &resource->texture);
							device->SetName(&resource->texture, name.c_str());
							device->CreateMipgenSubresources(resource->texture);

							// This part must be AFTER mip level subresource creation:
							Format srgb_format = GetFormatSRGB(desc.format);
							if (srgb_format != Format::UNKNOWN && srgb_format != desc.format)
							{
								resource->srgb_subresource = device->CreateSubresource(
									&resource->texture,
									SubresourceType::SRV,
									0, -1,
									0, -1,
									&srgb_format
								);
							}

							wi::renderer::AddDeferredMIPGen(resource->texture, true);

							if (has_flag(flags, Flags::IMPORT_BLOCK_COMPRESSED))
							{
								// Schedule additional task to compress into BC format and replace resource texture:
								Texture uncompressed_src = std::move(resource->texture);
								resource->srgb_subresource = -1;

								desc.format = bc_format;

								if (has_flag(flags, Flags::IMPORT_NORMALMAP))
								{
									desc.format = Format::BC5_UNORM;
									desc.swizzle = { ComponentSwizzle::R, ComponentSwizzle::G, ComponentSwizzle::ONE, ComponentSwizzle::ONE };
								}

								desc.bind_flags = BindFlag::SHADER_RESOURCE;

								const uint32_t block_size = GetFormatBlockSize(desc.format);
								desc.width = align(desc.width, block_size);
								desc.height = align(desc.height, block_size);
								desc.mip_levels = GetMipCount(desc.width, desc.height, 1, block_size);

								success = device->CreateTexture(&desc, nullptr, &resource->texture);
								device->SetName(&resource->texture, name.c_str());

								// This part must be AFTER mip level subresource creation:
								Format srgb_format = GetFormatSRGB(desc.format);
								if (srgb_format != Format::UNKNOWN && srgb_format != desc.format)
								{
									resource->srgb_subresource = device->CreateSubresource(
										&resource->texture,
										SubresourceType::SRV,
										0, -1,
										0, -1,
										&srgb_format
									);
								}

								wi::renderer::AddDeferredBlockCompression(uncompressed_src, resource->texture);
							}
						}
					}
					stbi_image_free(rgba);
				}
			}
			break;

			case DataType::SOUND:
			{
				success = wi::audio::CreateSound(filedata, filesize, &resource->sound);
			}
			break;

			case DataType::SCRIPT:
			{
				resource->script.resize(filesize);
				std::memcpy(resource->script.data(), filedata, filesize);
				resource->script_hash = wi::helper::string_hash(resource->script.c_str());
				success = true;
			}
			break;

			case DataType::VIDEO_MP4:
			{
				success = wi::video::CreateVideoMP4(filedata, filesize, &resource->video);
			}
			break;

			case DataType::VIDEO_H264_RAW:
			{
				success = wi::video::CreateVideoH264RAW(filedata, filesize, &resource->video);
			}
			break;

			case DataType::FONTSTYLE:
			{
				resource->font_style = wi::font::AddFontStyle(name, filedata, filesize, true);
				success = resource->font_style >= 0;
			}
			break;

			};

			if (!resource->filedata.empty() && !has_flag(flags, Flags::IMPORT_RETAIN_FILEDATA) && !has_flag(flags, Flags::IMPORT_DELAY))
			{
				// file data can be discarded:
				resource->filedata.clear();
				resource->filedata.shrink_to_fit();
			}

			return success;
		}

		Resource Load(
			const std::string& name,
			Flags flags,
			const uint8_t* filedata,
			size_t filesize,
			const std::string& container_filename,
			size_t container_fileoffset
		)
		{
			locker.lock();
			wi::allocator::shared_ptr<ResourceInternal> resource = resources[name].lock();

			uint64_t timestamp = 0;
			if (!container_filename.empty())
			{
				timestamp = wi::helper::FileTimestamp(container_filename);
			}
			else
			{
				timestamp = wi::helper::FileTimestamp(name);
			}

			if (resource != nullptr && resource->loading)
			{
				// Another thread is already creating it, work in progress resource is returned
				Resource retVal;
				retVal.internal_state = resource;
				locker.unlock();
				return retVal;
			}

			wi::allocator::shared_ptr<ResourceInternal> previous;
			bool replaced = false;

			if (resource == nullptr || resource->timestamp < timestamp)
			{
				previous = resource;
				resource = wi::allocator::make_shared<ResourceInternal>();
				resource->loading = true;
				resources[name] = resource;
				resource->filename = name;

				// Rememeber the streaming file parameters, which is either the resource filename,
				//	or it can be a specific filename and offset in the case when the file contained multiple resources
				if (container_filename.empty())
				{
					resource->container_filename = name;
				}
				else
				{
					resource->container_filename = container_filename;
				}
				resource->container_filesize = filesize;
				resource->container_fileoffset = container_fileoffset;

				if (filedata != nullptr && resource->filedata.empty() && (has_flag(flags, Flags::IMPORT_RETAIN_FILEDATA) || has_flag(flags, Flags::IMPORT_DELAY)))
				{
					// resource was loaded with external filedata, and we want to retain filedata
					//	this must also happen when using IMPORT_DELAY!
					resource->filedata.resize(filesize);
					std::memcpy(resource->filedata.data(), filedata, filesize);
				}
				replaced = true;
			}
			else if (!has_flag(flags, Flags::IMPORT_DELAY) && has_flag(resource->flags, Flags::IMPORT_DELAY))
			{
				// If this is not an IMPORT_DELAY load, but this resource load was incomplete, using IMPORT_DELAY,
				//	then continue loading it as normal from existing file data and remove IMPORT_DELAY flag from it
				resource->loading = true;
				resource->flags &= ~Flags::IMPORT_DELAY;
			}
			else
			{
				resource_log("\tResource reused: %s", name.c_str());
				Resource retVal;
				retVal.internal_state = resource;
				locker.unlock();
				return retVal;
			}
			locker.unlock();

			bool fileread_ok = true;
			if (filedata == nullptr || filesize == 0)
			{
				if (resource->filedata.empty())
				{
					if (!wi::helper::FileRead(resource->container_filename, resource->filedata, resource->container_filesize, resource->container_fileoffset))
					{
						fileread_ok = false;
					}
				}
				if (fileread_ok)
				{
					filedata = resource->filedata.data();
					filesize = resource->filedata.size();
				}
			}

			bool success = false;
			if (fileread_ok)
			{
				flags |= resource->flags;

				if (has_flag(flags, Flags::IMPORT_DELAY))
				{
					success = true;
				}
				else
				{
					resource_log("\tResource loading: %s", name.c_str());
					success = LoadResourceDirectly(name, flags, filedata, filesize, resource.get());
				}
			}

			if (success)
			{
				locker.lock();
				resource->flags = flags;
				resource->timestamp = timestamp;
				resource->loading = false;
				locker.unlock();

				Resource retVal;
				retVal.internal_state = resource;
				return retVal;
			}

			locker.lock();
			if (replaced)
			{
				auto it = resources.find(name);
				if (it != resources.end())
				{
					auto current = it->second.lock();
					if (current.get() == resource.get())
					{
						if (previous.IsValid())
							it->second = previous;
						else
							resources.erase(name);
					}
				}
			}
			else
			{
				// Continuation failed after IMPORT_DELAY was cleared. Put it back so a later Load retries.
				resource->flags |= Flags::IMPORT_DELAY;
			}
			resource->loading = false;
			locker.unlock();
			return Resource();
		}

		bool Contains(const std::string& name)
		{
			bool result = false;
			locker.lock();
			auto it = resources.find(name);
			if (it != resources.end())
			{
				auto resource = it->second.lock();
				result = resource != nullptr;
			}
			locker.unlock();
			return result;
		}

		void Clear()
		{
			locker.lock();
			resources.clear();
			locker.unlock();
		}

		wi::jobsystem::context streaming_ctx;
		wi::vector<wi::allocator::shared_ptr<ResourceInternal>> streaming_texture_jobs;
		struct StreamingTextureReplace
		{
			wi::allocator::shared_ptr<ResourceInternal> resource;
			Texture texture;
			int srgb_subresource = -1;
		};
		std::mutex streaming_replacement_mutex;
		wi::vector<StreamingTextureReplace> streaming_texture_replacements;
		float streaming_threshold = 0.8f;
		float streaming_fade_speed = 4;

		void SetStreamingMemoryThreshold(float value)
		{
			std::scoped_lock lck(locker);
			streaming_threshold = value;
		}

		float GetStreamingMemoryThreshold()
		{
			std::scoped_lock lck(locker);
			return streaming_threshold;
		}

		void UpdateStreamingResources(float dt)
		{
			// If any streaming replacement requests arrived, replace the resources here (main thread):
			streaming_replacement_mutex.lock(); // streaming_replacement_mutex is not a long lock, it can only be held by the single streaming thread, so we don't need to try_lock
			for (auto& replace : streaming_texture_replacements)
			{
				replace.resource->texture = replace.texture;
				replace.resource->srgb_subresource = replace.srgb_subresource;
			}
			streaming_texture_replacements.clear();
			streaming_replacement_mutex.unlock();

			// Update resource min lod clamps smoothly:
			GraphicsDevice* device = GetDevice();
			if (!locker.try_lock()) // Use try lock as this is on the main thread which shouldn't hitch on long locking!
				return; // Streaming is not that important, we can abandon it if some resource loading is holding the lock
			for (auto& x : resources)
			{
				wi::allocator::weak_ptr<ResourceInternal>& weak_resource = x.second;
				wi::allocator::shared_ptr<ResourceInternal> resource = weak_resource.lock();
				if (resource != nullptr && !resource->loading && resource->texture.IsValid() && has_flag(resource->flags, Flags::STREAMING) && resource->streaming_texture.mip_count > 1)
				{
					const TextureDesc& desc = resource->texture.desc;
					const float mip_offset = float(resource->streaming_texture.mip_count - desc.mip_levels);
					float min_lod_clamp_absolute_next = resource->streaming_texture.min_lod_clamp_absolute - dt * streaming_fade_speed;
					min_lod_clamp_absolute_next = std::max(mip_offset, min_lod_clamp_absolute_next);
					if (wi::math::float_equal(min_lod_clamp_absolute_next, resource->streaming_texture.min_lod_clamp_absolute))
						continue;
					resource->streaming_texture.min_lod_clamp_absolute = min_lod_clamp_absolute_next;

					const float min_lod_clamp_relative = min_lod_clamp_absolute_next - mip_offset;

					device->DeleteSubresources(&resource->texture);

					device->CreateSubresource(
						&resource->texture,
						SubresourceType::SRV,
						0, -1,
						0, -1,
						nullptr,
						nullptr,
						nullptr,
						min_lod_clamp_relative
					);
					resource->srgb_subresource = -1;

					Format srgb_format = GetFormatSRGB(desc.format);
					if (srgb_format != Format::UNKNOWN && srgb_format != desc.format)
					{
						resource->srgb_subresource = device->CreateSubresource(
							&resource->texture,
							SubresourceType::SRV,
							0, -1,
							0, -1,
							&srgb_format,
							nullptr,
							nullptr,
							min_lod_clamp_relative
						);
					}
				}
			}

			// If previous streaming jobs were not finished, we cancel this until next frame:
			if (wi::jobsystem::IsBusy(streaming_ctx))
			{
				locker.unlock();
				return;
			}

			streaming_texture_jobs.clear();

			// Gather the streaming jobs, unload lost resources:
			for (auto it = resources.begin(); it != resources.end(); )
			{
				if (it->second.expired())
				{
					resource_log("\tResource lost: %s", it->first.c_str());
					it = resources.erase(it);
					continue;
				}

				wi::allocator::shared_ptr<ResourceInternal> resource = it->second.lock();
				if (resource != nullptr && !resource->loading && resource->texture.IsValid() && resource->streaming_texture.mip_count > 1)
				{
					streaming_texture_jobs.push_back(resource);
				}
				++it;
			}
			locker.unlock();

			if (streaming_texture_jobs.empty())
				return;

			// One low priority thread will be responsible for streaming, to not cause any hitching while rendering:
			streaming_ctx.priority = wi::jobsystem::Priority::Streaming;
			wi::jobsystem::Execute(streaming_ctx, [](wi::jobsystem::JobArgs args) {
				for(auto& resource : streaming_texture_jobs)
				{
					TextureDesc desc = resource->texture.desc;
					uint32_t requested_resolution = resource->streaming_resolution.fetch_and(0); // set to zero while returning prev value
					if (requested_resolution > 0)
					{
						requested_resolution = 1u << (31u - firstbithigh(requested_resolution)); // largest power of two
					}
					GraphicsDevice* device = GetDevice();
					const GraphicsDevice::MemoryUsage memory_usage = device->GetMemoryUsage();
					const float memory_percent = float(double(memory_usage.usage) / double(memory_usage.budget));
					const bool memory_shortage = memory_percent > streaming_threshold;
					const bool stream_in = requested_resolution >= std::min(desc.width, desc.height);
					const uint32_t target_unload_delay = memory_shortage ? 4 : 255;

					int mip_offset = int(resource->streaming_texture.mip_count - desc.mip_levels);
					const int prev_mip_offset = mip_offset; // absolute mip index of the current texture's first mip
					if (stream_in)
					{
						resource->streaming_unload_delay = 0; // unloading will be immediately halted
						if (mip_offset == 0)
							continue; // There aren't any more mip levels, cancel
						// Mip level streaming IN:
						desc.width <<= 1;
						desc.height <<= 1;
						if (requested_resolution < std::min(desc.width, desc.height))
							continue; // Increased resolution would be too much, cancel
						desc.mip_levels++;
						mip_offset--;
					}
					else
					{
						resource->streaming_unload_delay++; // one more frame that this wants to unload
						if (resource->streaming_unload_delay < target_unload_delay)
							continue; // only unload mips if it's been wanting to unload for a couple frames, or there is memory shortage
						if (ComputeTextureMemorySizeInBytes(desc) <= streaming_texture_min_size)
							continue; // Don't reduce the texture below, because of min resource alignment, this would not reduce memory usage further
						// Mip level streaming OUT, fast decay:
						while (ComputeTextureMemorySizeInBytes(desc) > streaming_texture_min_size && desc.width > requested_resolution && desc.height > requested_resolution)
						{
							desc.width >>= 1;
							desc.height >>= 1;
							desc.mip_levels--;
							mip_offset++;
						}
					}
					if (desc.mip_levels <= resource->streaming_texture.mip_count)
					{
						const Texture prev_texture = resource->texture;
						const int file_mip_end = std::max(mip_offset, prev_mip_offset);
						const uint8_t* firstmipdata = nullptr;
						size_t mip_data_offset = 0;

						if (file_mip_end > mip_offset)
						{
							// memory offset of the first mip level in current streaming range:
							mip_data_offset = resource->streaming_texture.streaming_data[mip_offset].data_offset;
							firstmipdata = resource->filedata.data();

							static wi::vector<uint8_t> streaming_file; // make this static to not reallocate for each file loading
							if (firstmipdata == nullptr)
							{
								// If file data is not available, then open the file partially with the streaming file parameters:
								size_t filesize = resource->streaming_texture.streaming_data[file_mip_end].data_offset - mip_data_offset;
								size_t fileoffset = resource->container_fileoffset + mip_data_offset;
								if (!wi::helper::FileRead(
									resource->container_filename,
									streaming_file,
									filesize,
									fileoffset
								))
								{
									continue;
								}
								firstmipdata = streaming_file.data();
							}
							else
							{
								// If file data is available, we can use that for streaming:
								firstmipdata += mip_data_offset;
							}
						}

						// Convert relative to absolute GPU initialization data
						SubresourceData initdata[16] = {};
						TextureCopyCommand copies[16] = {};
						uint32_t copy_count = 0;
						for (uint32_t mip = 0; mip < desc.mip_levels; ++mip)
						{
							const int absolute_mip = mip_offset + int(mip);
							auto& streaming_data = resource->streaming_texture.streaming_data[absolute_mip];
							initdata[mip].row_pitch = streaming_data.row_pitch;
							initdata[mip].slice_pitch = streaming_data.slice_pitch;
							if (absolute_mip < file_mip_end)
							{
								initdata[mip].data_ptr = firstmipdata + streaming_data.data_offset - mip_data_offset;
							}
							else
							{
								TextureCopyCommand& copy = copies[copy_count++];
								copy.src = &prev_texture;
								copy.src_mip = uint32_t(absolute_mip - prev_mip_offset);
								copy.dst_mip = mip;
							}
						}

						// The replacement struct will store the newly created texture until replacement can be made later:
						StreamingTextureReplace replace;
						replace.resource = resource;
						replace.srgb_subresource = -1;
						bool success = device->CreateTexture(&desc, initdata, &replace.texture);
						assert(success);
						if (!success)
							continue;
						device->SetName(&replace.texture, resource->filename.c_str());

						if (copy_count > 0)
						{
							for (uint32_t i = 0; i < copy_count; ++i)
							{
								copies[i].dst = &replace.texture;
							}
							device->CopyTextureAsync(copies, copy_count, "Texture Streaming Copy");
						}

						Format srgb_format = GetFormatSRGB(desc.format);
						if (srgb_format != Format::UNKNOWN && srgb_format != desc.format)
						{
							replace.srgb_subresource = device->CreateSubresource(
								&replace.texture,
								SubresourceType::SRV,
								0, -1,
								0, -1,
								&srgb_format
							);
						}

						streaming_replacement_mutex.lock();
						streaming_texture_replacements.push_back(replace);
						streaming_replacement_mutex.unlock();
					}
				}
			});
		}

		bool CheckResourcesOutdated()
		{
			std::scoped_lock lck(locker);

			for (auto& x : resources)
			{
				const std::string& name = x.first;
				auto resourceinternal = x.second.lock();
				if (resourceinternal == nullptr)
					continue;

				uint64_t timestamp = wi::helper::FileTimestamp(resourceinternal->filename);
				if (resourceinternal->timestamp < timestamp)
					return true;
			}
			return false;
		}

		void ReloadOutdatedResources()
		{
			struct Item
			{
				wi::allocator::shared_ptr<ResourceInternal> resource;
				uint64_t timestamp = 0;
			};
			wi::vector<Item> items;
			bool wait_streaming = false;

			{
				std::scoped_lock lck(locker);
				for (auto& x : resources)
				{
					auto resourceinternal = x.second.lock();
					if (resourceinternal == nullptr || resourceinternal->loading)
						continue;

					uint64_t timestamp = wi::helper::FileTimestamp(resourceinternal->filename);
					if (resourceinternal->timestamp < timestamp)
					{
						resourceinternal->loading = true;
						if (resourceinternal->streaming_texture.mip_count > 1)
							wait_streaming = true;
						items.push_back({ resourceinternal, timestamp });
					}
				}
			}

			if (wait_streaming)
				wi::jobsystem::Wait(streaming_ctx);

			for (auto& item : items)
			{
				auto& resourceinternal = item.resource;
				wi::vector<uint8_t> filedata;
				bool success = false;
				if (wi::helper::FileRead(resourceinternal->filename, filedata))
				{
					if (resourceinternal->streaming_texture.mip_count > 1)
					{
						std::scoped_lock lck(streaming_replacement_mutex);
						for (size_t i = 0; i < streaming_texture_replacements.size();)
						{
							if (streaming_texture_replacements[i].resource.get() == resourceinternal.get())
								streaming_texture_replacements.erase(streaming_texture_replacements.begin() + i);
							else
								++i;
						}
					}
					if (LoadResourceDirectly(resourceinternal->filename, resourceinternal->flags, filedata.data(), filedata.size(), resourceinternal.get()))
					{
						{
							std::scoped_lock lck(locker);
							resourceinternal->timestamp = item.timestamp;
							resourceinternal->container_filename = resourceinternal->filename;
							resourceinternal->container_fileoffset = 0;
							resourceinternal->container_filesize = ~0ull;
							resourceinternal->loading = false;
						}
						wi::backlog::post("[resourcemanager] reload success: " + resourceinternal->filename);
						success = true;
					}
					else
					{
						wi::backlog::post("[resourcemanager] reload failure - LoadResourceDirectly returned false: " + resourceinternal->filename, wi::backlog::LogLevel::Error);
					}
				}
				else
				{
					wi::backlog::post("[resourcemanager] reload failure - file data could not be read: " + resourceinternal->filename, wi::backlog::LogLevel::Error);
				}

				if (!success)
				{
					std::scoped_lock lck(locker);
					resourceinternal->loading = false;
				}
			}
		}

		void CollectResources(wi::unordered_map<std::string, wi::Resource>& out_resources, ResourceType types)
		{
			std::scoped_lock lck(locker);
			for (auto& x : resources)
			{
				auto resourceinternal = x.second.lock();
				if (resourceinternal == nullptr)
					continue;

				bool valid = false;
				if (has_flag(types, ResourceType::TEXTURE) && resourceinternal->texture.IsValid())
				{
					valid = true;
				}
				else if (has_flag(types, ResourceType::VIDEO) && resourceinternal->video.IsValid())
				{
					valid = true;
				}
				else if (has_flag(types, ResourceType::SOUND) && resourceinternal->sound.IsValid())
				{
					valid = true;
				}
				else if (has_flag(types, ResourceType::SCRIPT) && resourceinternal->script_hash != 0)
				{
					valid = true;
				}
				else if (has_flag(types, ResourceType::FONT) && resourceinternal->font_style >= 0)
				{
					valid = true;
				}
				if (!valid)
					continue;
				out_resources[x.first].internal_state = resourceinternal;
			}
		}

		void SetTextureResolutionLimit(uint32_t resolution)
		{
			max_texture_resolution = resolution;
		}
		uint32_t GetTextureResolutionLimit()
		{
			return max_texture_resolution;
		}

		void Serialize_READ(wi::Archive& archive, ResourceSerializer& seri)
		{
			assert(archive.IsReadMode());
			wi::jobsystem::Wait(streaming_ctx); // stop streaming at this point

			size_t serializable_count = 0;
			archive >> serializable_count;

			struct TempResource
			{
				std::string name;
				const uint8_t* filedata = nullptr;
				size_t filesize = 0;
			};
			wi::vector<TempResource> temp_resources;
			temp_resources.resize(serializable_count);

			wi::jobsystem::context ctx;
			ctx.priority = wi::jobsystem::Priority::Low;

			for (size_t i = 0; i < serializable_count; ++i)
			{
				auto& resource = temp_resources[i];

				archive >> resource.name;
				uint32_t flags_temp;
				archive >> flags_temp;
				// Note: flags not applied here, but they must be read
				//	We don't apply the flags, because they will be requested later by for example materials
				//	If we would apply flags here, then flags from previous session would be applied, that maybe we no longer want (for example RETAIN_FILEDATA)

				// We don't read the file data from archive into a vector like usual, instead map the vector,
				//  this is much faster and we don't need to retain this data after archive lifetime
				archive.MapVector(resource.filedata, resource.filesize);

				size_t file_offset = archive.GetPos() - resource.filesize;
				
				resource.name = archive.GetSourceDirectory() + resource.name;

				if (Contains(resource.name))
					continue;

				resource_log("Resource read from archive: %s", resource.name.c_str());

				// "Loading" the resource can happen asynchronously to serialization of file data, to improve performance
				wi::jobsystem::Execute(ctx, [i, &temp_resources, &seri, &archive, file_offset](wi::jobsystem::JobArgs args) {
					auto& tmp_resource = temp_resources[i];
					Flags flags = Flags::IMPORT_DELAY;
					if (archive.IsCompressionEnabled())
					{
						// If compressed archive, cannot stream from it, retain file data in memory:
						flags |= Flags::IMPORT_RETAIN_FILEDATA;
					}
					auto res = Load(
						tmp_resource.name,
						flags,
						tmp_resource.filedata,
						tmp_resource.filesize,
						archive.GetSourceFileName(),
						file_offset
					);
					static std::mutex seri_locker;
					seri_locker.lock();
					seri.resources.push_back(res);
					seri_locker.unlock();
				});
			}
			wi::jobsystem::Wait(ctx);
		}
		void Serialize_WRITE(wi::Archive& archive, const wi::unordered_set<std::string>& resource_names, Mode embedding)
		{
			assert(!archive.IsReadMode());

			wi::jobsystem::Wait(streaming_ctx); // stop streaming at this point

			locker.lock();
			size_t serializable_count = 0;

			if (embedding == Mode::NO_EMBEDDING)
			{
				// Simply not serialize any embedded resources
				serializable_count = 0;
				archive << serializable_count;
			}
			else
			{
				// Count embedded resources:
				for (auto& name : resource_names)
				{
					auto it = resources.find(name);
					if (it == resources.end())
						continue;
					wi::allocator::shared_ptr<ResourceInternal> resource = it->second.lock();
					if (resource != nullptr)
					{
						serializable_count++;
					}
				}

				// Write all embedded resources:
				archive << serializable_count;
				for (auto& name : resource_names)
				{
					auto it = resources.find(name);
					if (it == resources.end())
						continue;
					wi::allocator::shared_ptr<ResourceInternal> resource = it->second.lock();

					if (resource != nullptr)
					{
						std::string name = it->first;
						wi::helper::MakePathRelative(archive.GetSourceDirectory(), name);

						if (resource->filedata.empty())
						{
							// Directly re-read the file part that is needed:
							wi::helper::FileRead(
								resource->container_filename,
								resource->filedata,
								resource->container_filesize,
								resource->container_fileoffset
							);
						}

						archive << name;
						archive << (uint32_t)resource->flags;
						archive << resource->filedata;

						resource_log("Resource written to archive: %s", name.c_str());

						if (!archive.GetSourceFileName().empty())
						{
							// Refresh the container file properties to the current file:
							//	The old file offsets could get stale otherwise if it's overwritten
							resource->container_filename = archive.GetSourceFileName();
							resource->container_fileoffset = archive.GetPos() - resource->filedata.size();
							resource->container_filesize = resource->filedata.size();
							if (archive.IsCompressionEnabled())
							{
								// Compressed archive: retain file data to keep resource streamable
								resource->flags |= Flags::IMPORT_RETAIN_FILEDATA;
							}
							if (!has_flag(resource->flags, Flags::IMPORT_RETAIN_FILEDATA))
							{
								resource->filedata.clear();
								resource->filedata.shrink_to_fit();
							}
						}
					}
				}
			}
			locker.unlock();
		}

	}

}
