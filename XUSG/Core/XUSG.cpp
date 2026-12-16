//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "XUSG_DX12.h"
#include "XUSGCommand_DX12.h"
#include "XUSGResource_DX12.h"
#include "XUSGDescriptor_DX12.h"
#include "XUSGReflector_DX12.h"
#include "XUSGShader_DX12.h"
#include "XUSGPipelineLayout_DX12.h"
#include "XUSGGraphicsState_DX12.h"
#include "XUSGComputeState_DX12.h"
#endif
#ifndef XUSG_NO_VULKAN
#include "XUSG_VK.h"
#include "XUSGCommand_VK.h"
#include "XUSGResource_VK.h"
#include "XUSGDescriptor_VK.h"
#include "XUSGReflector_VK.h"
#include "XUSGShader_VK.h"
#include "XUSGPipelineLayout_VK.h"
#include "XUSGGraphicsState_VK.h"
#include "XUSGComputeState_VK.h"
#endif

using namespace std;
using namespace XUSG;

#ifdef XUSG_NO_VULKAN
#define XUSG_IF_VK(...)
#else
#define XUSG_IF_VK(...) if (Device::GetApi() == API::VULKAN) { __VA_ARGS__ }
#endif

static bool g_apiLocked = false;
#ifdef _WIN32
static API g_api = API::DIRECTX_12;
#else
static API g_api = API::VULKAN;
#endif

void Device::LockApi()
{
	g_apiLocked = true;
}

void Device::UnlockApi()
{
	g_apiLocked = false;
}

void Device::SetApi(API api)
{
	assert(!g_apiLocked);
	if (g_apiLocked) return;
#ifdef XUSG_NO_VULKAN
	assert(api == API::DIRECTX_12 && "Vulkan is not available in this build");
	if (api != API::DIRECTX_12) return;
#endif
#ifndef _WIN32
	assert(api == API::VULKAN && "DirectX 12 is not available on this platform");
	if (api != API::VULKAN) return;
#endif

	g_api = api;
}

API Device::GetApi()
{
	LockApi();

	return g_api;
}

Device::uptr Device::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Device_VK>();)

#ifdef _WIN32
	return make_unique<Device_DX12>();
#else
	return nullptr;
#endif
}

Device::sptr Device::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Device_VK>();)

#ifdef _WIN32
	return make_shared<Device_DX12>();
#else
	return nullptr;
#endif
}

Fence::uptr Fence::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Fence_VK>();)

#ifdef _WIN32
	return make_unique<Fence_DX12>();
#else
	return nullptr;
#endif
}

Fence::sptr Fence::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Fence_VK>();)

#ifdef _WIN32
	return make_shared<Fence_DX12>();
#else
	return nullptr;
#endif
}

CommandLayout::uptr CommandLayout::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<CommandLayout_VK>();)

#ifdef _WIN32
	return make_unique<CommandLayout_DX12>();
#else
	return nullptr;
#endif
}

CommandLayout::sptr CommandLayout::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<CommandLayout_VK>();)

#ifdef _WIN32
	return make_shared<CommandLayout_DX12>();
#else
	return nullptr;
#endif
}

CommandAllocator::uptr CommandAllocator::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<CommandAllocator_VK>();)

#ifdef _WIN32
	return make_unique<CommandAllocator_DX12>();
#else
	return nullptr;
#endif
}

CommandAllocator::sptr CommandAllocator::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<CommandAllocator_VK>();)

#ifdef _WIN32
	return make_shared<CommandAllocator_DX12>();
#else
	return nullptr;
#endif
}

CommandList::uptr CommandList::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<CommandList_VK>();)

#ifdef _WIN32
	return make_unique<CommandList_DX12>();
#else
	return nullptr;
#endif
}

CommandList::sptr CommandList::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<CommandList_VK>();)

#ifdef _WIN32
	return make_shared<CommandList_DX12>();
#else
	return nullptr;
#endif
}

CommandQueue::uptr CommandQueue::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<CommandQueue_VK>();)

#ifdef _WIN32
	return make_unique<CommandQueue_DX12>();
#else
	return nullptr;
#endif
}

CommandQueue::sptr CommandQueue::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<CommandQueue_VK>();)

#ifdef _WIN32
	return make_shared<CommandQueue_DX12>();
#else
	return nullptr;
#endif
}

SwapChain::uptr SwapChain::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<SwapChain_VK>();)

#ifdef _WIN32
	return make_unique<SwapChain_DX12>();
#else
	return nullptr;
#endif
}

SwapChain::sptr SwapChain::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<SwapChain_VK>();)

#ifdef _WIN32
	return make_shared<SwapChain_DX12>();
#else
	return nullptr;
#endif
}

Heap::uptr Heap::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Heap_VK>();)

#ifdef _WIN32
	return make_unique<Heap_DX12>();
#else
	return nullptr;
#endif
}

Heap::sptr Heap::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Heap_VK>();)

#ifdef _WIN32
	return make_shared<Heap_DX12>();
#else
	return nullptr;
#endif
}

Resource::uptr Resource::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Resource_VK>();)

#ifdef _WIN32
	return make_unique<Resource_DX12>();
#else
	return nullptr;
#endif
}

Resource::sptr Resource::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Resource_VK>();)

#ifdef _WIN32
	return make_shared<Resource_DX12>();
#else
	return nullptr;
#endif
}

BarrierLayout Resource::GetBarrierLayout(ResourceState resourceState)
{
	auto bufferState = ResourceState::VERTEX_AND_CONSTANT_BUFFER;
	bufferState |= ResourceState::INDEX_BUFFER;
	bufferState |= ResourceState::STREAM_OUT;
	bufferState |= ResourceState::INDIRECT_ARGUMENT;
	bufferState |= ResourceState::RAYTRACING_ACCELERATION_STRUCTURE;
	assert((resourceState & bufferState) == ResourceState::COMMON);

	switch (resourceState)
	{
	case ResourceState::COMMON:
		return BarrierLayout::COMMON;
	case ResourceState::RENDER_TARGET:
		return BarrierLayout::RENDER_TARGET;
	case ResourceState::UNORDERED_ACCESS:
		return BarrierLayout::UNORDERED_ACCESS;
	case ResourceState::DEPTH_WRITE:
		return BarrierLayout::DEPTH_STENCIL_WRITE;
	case ResourceState::DEPTH_READ:
		return BarrierLayout::DEPTH_STENCIL_READ;
	case ResourceState::NON_PIXEL_SHADER_RESOURCE:
	case ResourceState::PIXEL_SHADER_RESOURCE:
	case ResourceState::ALL_SHADER_RESOURCE:
		return BarrierLayout::SHADER_RESOURCE;
	case ResourceState::COPY_DEST:
		return BarrierLayout::COPY_DEST;
	case ResourceState::COPY_SOURCE:
		return BarrierLayout::COPY_SOURCE;
	case ResourceState::RESOLVE_DEST:
		return BarrierLayout::RESOLVE_DEST;
	case ResourceState::RESOLVE_SOURCE:
		return BarrierLayout::RESOLVE_SOURCE;
	case ResourceState::SHADING_RATE_SOURCE:
		return BarrierLayout::SHADING_RATE_SOURCE;
	}

	if ((resourceState & (ResourceState::DEPTH_READ | ResourceState::RESOLVE_SOURCE)) != ResourceState::COMMON)
		return BarrierLayout::DIRECT_QUEUE_GENERIC_READ;
	else if ((resourceState & (ResourceState::ALL_SHADER_RESOURCE | ResourceState::COPY_SOURCE)) != ResourceState::COMMON)
		return BarrierLayout::GENERIC_READ_RESOURCE;

	return BarrierLayout::UNDEFINED;
}

uint8_t Resource::GetFormatPlaneCount(Format format)
{
	switch (format)
	{
	case Format::D24_UNORM_S8_UINT:
	case Format::D32_FLOAT_S8X24_UINT:
	case Format::R24G8_TYPELESS:
	case Format::R32G8X24_TYPELESS:
		return 2;
	default:
		return 1;
	}
}

ConstantBuffer::uptr ConstantBuffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<ConstantBuffer_VK>();)

#ifdef _WIN32
	return make_unique<ConstantBuffer_DX12>();
#else
	return nullptr;
#endif
}

ConstantBuffer::sptr ConstantBuffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<ConstantBuffer_VK>();)

#ifdef _WIN32
	return make_shared<ConstantBuffer_DX12>();
#else
	return nullptr;
#endif
}

void ConstantBuffer::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	size_t byteWidth, uint64_t requiredAlignment)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return ConstantBuffer_VK::GetAllocationInfo(byteSize, alignment, pDevice, byteWidth, requiredAlignment);
#endif

#ifdef _WIN32
	ConstantBuffer_DX12::GetAllocationInfo(byteSize, alignment, pDevice, byteWidth, requiredAlignment);
#endif
}

size_t ConstantBuffer::AlignCBV(Device* pDevice, size_t byteSize)
{
	XUSG_IF_VK(return ConstantBuffer_VK::AlignCBV(pDevice, byteSize);)

#ifdef _WIN32
	return ConstantBuffer_DX12::AlignCBV(pDevice, byteSize);
#else
	return 0;
#endif
}

ShaderResource::uptr ShaderResource::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<ShaderResource_VK>();)

#ifdef _WIN32
	return make_unique<ShaderResource_DX12>();
#else
	return nullptr;
#endif
}

ShaderResource::sptr ShaderResource::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<ShaderResource_VK>();)

#ifdef _WIN32
	return make_shared<ShaderResource_DX12>();
#else
	return nullptr;
#endif
}

Texture::uptr Texture::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Texture_VK>();)

#ifdef _WIN32
	return make_unique<Texture_DX12>();
#else
	return nullptr;
#endif
}

Texture::sptr Texture::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Texture_VK>();)

#ifdef _WIN32
	return make_shared<Texture_DX12>();
#else
	return nullptr;
#endif
}

void Texture::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return Texture_VK::GetAllocationInfo(byteSize, alignment, pDevice, width, height, format,
			arraySize, resourceFlags, numMips, sampleCount, textureLayout, requiredAlignment);
#endif

#ifdef _WIN32
	Texture_DX12::GetAllocationInfo(byteSize, alignment, pDevice, width, height, format,
		arraySize, resourceFlags, numMips, sampleCount, textureLayout, requiredAlignment);
#endif
}

uint8_t Texture::CalculateMipLevels(uint32_t width, uint32_t height, uint32_t depth)
{
	const auto texSize = (max)((max)(width, height), depth);

	return Log2(texSize) + 1;
}

RenderTarget::uptr RenderTarget::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<RenderTarget_VK>();)

#ifdef _WIN32
	return make_unique<RenderTarget_DX12>();
#else
	return nullptr;
#endif
}

RenderTarget::sptr RenderTarget::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<RenderTarget_VK>();)

#ifdef _WIN32
	return make_shared<RenderTarget_DX12>();
#else
	return nullptr;
#endif
}

void RenderTarget::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
	Texture::GetAllocationInfo(byteSize, alignment, pDevice, width, height,
		format, arraySize, ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags,
		numMips, sampleCount, textureLayout, requiredAlignment);
}

DepthStencil::uptr DepthStencil::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<DepthStencil_VK>();)

#ifdef _WIN32
	return make_unique<DepthStencil_DX12>();
#else
	return nullptr;
#endif
}

DepthStencil::sptr DepthStencil::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<DepthStencil_VK>();)

#ifdef _WIN32
	return make_shared<DepthStencil_DX12>();
#else
	return nullptr;
#endif
}

void DepthStencil::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
	Texture::GetAllocationInfo(byteSize, alignment, pDevice, width, height,
		format, arraySize, ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags,
		numMips, sampleCount, textureLayout, requiredAlignment);
}

Texture3D::uptr Texture3D::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Texture3D_VK>();)

#ifdef _WIN32
	return make_unique<Texture3D_DX12>();
#else
	return nullptr;
#endif
}

Texture3D::sptr Texture3D::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Texture3D_VK>();)

#ifdef _WIN32
	return make_shared<Texture3D_DX12>();
#else
	return nullptr;
#endif
}

void Texture3D::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, uint16_t depth, Format format, ResourceFlag resourceFlags,
	uint8_t numMips, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return Texture3D_VK::GetAllocationInfo(byteSize, alignment, pDevice, width, height, depth,
			format, resourceFlags, numMips, textureLayout, requiredAlignment);
#endif

#ifdef _WIN32
	Texture3D_DX12::GetAllocationInfo(byteSize, alignment, pDevice, width, height, depth,
		format, resourceFlags, numMips, textureLayout, requiredAlignment);
#endif
}

Buffer::uptr Buffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Buffer_VK>();)

#ifdef _WIN32
	return make_unique<Buffer_DX12>();
#else
	return nullptr;
#endif
}

Buffer::sptr Buffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Buffer_VK>();)

#ifdef _WIN32
	return make_shared<Buffer_DX12>();
#else
	return nullptr;
#endif
}

void Buffer::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	size_t byteWidth, ResourceFlag resourceFlags, uint64_t requiredAlignment)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return Buffer_VK::GetAllocationInfo(byteSize, alignment, pDevice, byteWidth, resourceFlags, requiredAlignment);
#endif

#ifdef _WIN32
	Buffer_DX12::GetAllocationInfo(byteSize, alignment, pDevice, byteWidth, resourceFlags, requiredAlignment);
#endif
}

size_t Buffer::AlignRawView(size_t byteSize)
{
	XUSG_IF_VK(return Buffer_VK::AlignRawView(byteSize);)

#ifdef _WIN32
	return Buffer_DX12::AlignRawView(byteSize);
#else
	return 0;
#endif
}

size_t Buffer::AlignCounter(size_t byteSize)
{
	XUSG_IF_VK(return Buffer_VK::AlignCounter(byteSize);)

#ifdef _WIN32
	return Buffer_DX12::AlignCounter(byteSize);
#else
	return 0;
#endif
}

StructuredBuffer::uptr StructuredBuffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<StructuredBuffer_VK>();)

#ifdef _WIN32
	return make_unique<StructuredBuffer_DX12>();
#else
	return nullptr;
#endif
}

StructuredBuffer::sptr StructuredBuffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<StructuredBuffer_VK>();)

#ifdef _WIN32
	return make_shared<StructuredBuffer_DX12>();
#else
	return nullptr;
#endif
}

TypedBuffer::uptr TypedBuffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<TypedBuffer_VK>();)

#ifdef _WIN32
	return make_unique<TypedBuffer_DX12>();
#else
	return nullptr;
#endif
}

TypedBuffer::sptr TypedBuffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<TypedBuffer_VK>();)

#ifdef _WIN32
	return make_shared<TypedBuffer_DX12>();
#else
	return nullptr;
#endif
}

VertexBuffer::uptr VertexBuffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<VertexBuffer_VK>();)

#ifdef _WIN32
	return make_unique<VertexBuffer_DX12>();
#else
	return nullptr;
#endif
}

VertexBuffer::sptr VertexBuffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<VertexBuffer_VK>();)

#ifdef _WIN32
	return make_shared<VertexBuffer_DX12>();
#else
	return nullptr;
#endif
}

IndexBuffer::uptr IndexBuffer::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<IndexBuffer_VK>();)

#ifdef _WIN32
	return make_unique<IndexBuffer_DX12>();
#else
	return nullptr;
#endif
}

IndexBuffer::sptr IndexBuffer::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<IndexBuffer_VK>();)

#ifdef _WIN32
	return make_shared<IndexBuffer_DX12>();
#else
	return nullptr;
#endif
}

Util::DescriptorTable::uptr Util::DescriptorTable::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<DescriptorTable_VK>();)

#ifdef _WIN32
	return make_unique<DescriptorTable_DX12>();
#else
	return nullptr;
#endif
}

Util::DescriptorTable::sptr Util::DescriptorTable::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<DescriptorTable_VK>();)

#ifdef _WIN32
	return make_shared<DescriptorTable_DX12>();
#else
	return nullptr;
#endif
}

DescriptorTableLib::uptr DescriptorTableLib::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<DescriptorTableLib_VK>();)

#ifdef _WIN32
	return make_unique<DescriptorTableLib_DX12>();
#else
	return nullptr;
#endif
}

DescriptorTableLib::sptr DescriptorTableLib::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<DescriptorTableLib_VK>();)

#ifdef _WIN32
	return make_shared<DescriptorTableLib_DX12>();
#else
	return nullptr;
#endif
}

DescriptorTableLib::uptr DescriptorTableLib::MakeUnique(Device* pDevice, const wchar_t* name)
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<DescriptorTableLib_VK>(pDevice, name);)

#ifdef _WIN32
	return make_unique<DescriptorTableLib_DX12>(pDevice, name);
#else
	return nullptr;
#endif
}

DescriptorTableLib::sptr DescriptorTableLib::MakeShared(Device* pDevice, const wchar_t* name)
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<DescriptorTableLib_VK>(pDevice, name);)

#ifdef _WIN32
	return make_shared<DescriptorTableLib_DX12>(pDevice, name);
#else
	return nullptr;
#endif
}

uint32_t Reflector::ReflectBinding(const char* name, uint32_t defaultVal, uint32_t expectedSpace) const
{
	assert(IsValid());
	const auto binding = GetResourceBindingPointByName(name);
	if (binding == UINT32_MAX) return defaultVal;

	assert(GetResourceSpaceByName(name) == expectedSpace);

	return binding;
}

Reflector::uptr Reflector::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<Reflector_VK>();)

#ifdef _WIN32
	return make_unique<Reflector_DX12>();
#else
	return nullptr;
#endif
}

Reflector::sptr Reflector::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<Reflector_VK>();)

#ifdef _WIN32
	return make_shared<Reflector_DX12>();
#else
	return nullptr;
#endif
}

bool ShaderLib::CreateShader(Shader::Stage stage, uint32_t index,
	const void* pDxbc, size_t dxbcSize, const void* pSpirv, size_t spirvSize)
{
	const auto vulkan = Device::GetApi() == API::VULKAN;

	return CreateShader(stage, index, vulkan ? pSpirv : pDxbc, vulkan ? spirvSize : dxbcSize) != nullptr;
}

ShaderLib::uptr ShaderLib::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<ShaderLib_VK>();)

#ifdef _WIN32
	return make_unique<ShaderLib_DX12>();
#else
	return nullptr;
#endif
}

ShaderLib::sptr ShaderLib::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<ShaderLib_VK>();)

#ifdef _WIN32
	return make_shared<ShaderLib_DX12>();
#else
	return nullptr;
#endif
}

Util::PipelineLayout::uptr Util::PipelineLayout::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLayout_VK>();)

#ifdef _WIN32
	return make_unique<PipelineLayout_DX12>();
#else
	return nullptr;
#endif
}

Util::PipelineLayout::sptr Util::PipelineLayout::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLayout_VK>();)

#ifdef _WIN32
	return make_shared<PipelineLayout_DX12>();
#else
	return nullptr;
#endif
}

Util::PipelineLayout::uptr Util::PipelineLayout::CloneUnique(PipelineLayout* pSrc)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
	{
		auto dst = make_unique<PipelineLayout_VK>();
		const auto p = AsVK(pSrc);
		assert(p);
		*dst = *p;

		return dst;
	}
#endif

#ifdef _WIN32
	auto dst = make_unique<PipelineLayout_DX12>();
	const auto p = AsDX12(pSrc);
	assert(p);
	*dst = *p;

	return dst;
#else
	return nullptr;
#endif
}

Util::PipelineLayout::sptr Util::PipelineLayout::CloneShared(PipelineLayout* pSrc)
{
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
	{
		auto dst = make_shared<PipelineLayout_VK>();
		const auto p = AsVK(pSrc);
		assert(p);
		*dst = *p;

		return dst;
	}
#endif

#ifdef _WIN32
	auto dst = make_shared<PipelineLayout_DX12>();
	const auto p = AsDX12(pSrc);
	assert(p);
	*dst = *p;

	return dst;
#else
	return nullptr;
#endif
}

PipelineLayoutLib::uptr PipelineLayoutLib::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLayoutLib_VK>();)

#ifdef _WIN32
	return make_unique<PipelineLayoutLib_DX12>();
#else
	return nullptr;
#endif
}

PipelineLayoutLib::sptr PipelineLayoutLib::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLayoutLib_VK>();)

#ifdef _WIN32
	return make_shared<PipelineLayoutLib_DX12>();
#else
	return nullptr;
#endif
}

PipelineLayoutLib::uptr PipelineLayoutLib::MakeUnique(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLayoutLib_VK>(pDevice);)

#ifdef _WIN32
	return make_unique<PipelineLayoutLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

PipelineLayoutLib::sptr PipelineLayoutLib::MakeShared(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLayoutLib_VK>(pDevice);)

#ifdef _WIN32
	return make_shared<PipelineLayoutLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

Graphics::State::uptr Graphics::State::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<State_VK>();)

#ifdef _WIN32
	return make_unique<State_DX12>();
#else
	return nullptr;
#endif
}

Graphics::State::sptr Graphics::State::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<State_VK>();)

#ifdef _WIN32
	return make_shared<State_DX12>();
#else
	return nullptr;
#endif
}

Graphics::PipelineLib::uptr Graphics::PipelineLib::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLib_VK>();)

#ifdef _WIN32
	return make_unique<PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

Graphics::PipelineLib::sptr Graphics::PipelineLib::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLib_VK>();)

#ifdef _WIN32
	return make_shared<PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

Graphics::PipelineLib::uptr Graphics::PipelineLib::MakeUnique(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_unique<PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

Graphics::PipelineLib::sptr Graphics::PipelineLib::MakeShared(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_shared<PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

Compute::State::uptr Compute::State::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<State_VK>();)

#ifdef _WIN32
	return make_unique<State_DX12>();
#else
	return nullptr;
#endif
}

Compute::State::sptr Compute::State::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<State_VK>();)

#ifdef _WIN32
	return make_shared<State_DX12>();
#else
	return nullptr;
#endif
}

Compute::PipelineLib::uptr Compute::PipelineLib::MakeUnique()
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLib_VK>();)

#ifdef _WIN32
	return make_unique<PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

Compute::PipelineLib::sptr Compute::PipelineLib::MakeShared()
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLib_VK>();)

#ifdef _WIN32
	return make_shared<PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

Compute::PipelineLib::uptr Compute::PipelineLib::MakeUnique(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_unique<PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_unique<PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

Compute::PipelineLib::sptr Compute::PipelineLib::MakeShared(Device* pDevice)
{
	Device::LockApi();
	XUSG_IF_VK(return make_shared<PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_shared<PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

void XUSG::GetPipelineCacheData(Pipeline pipeline, const void** ppData, size_t* pSize)
{
	const auto blob = GetPipelineCache(pipeline);

	return GetBlobData(blob, ppData, pSize);
}

void XUSG::GetBlobData(const Blob& blob, const void** ppData, size_t* pSize)
{
	XUSG_IF_VK(return GetVKBlobData(blob, ppData, pSize);)

#ifdef _WIN32
	return GetDX12BlobData(blob, ppData, pSize);
#else
	return;
#endif
}

Blob XUSG::GetPipelineCache(Pipeline pipeline)
{
	XUSG_IF_VK(return GetVKPipelineCache(pipeline);)

#ifdef _WIN32
	return GetDX12PipelineCache(pipeline);
#else
	return {};
#endif
}

size_t XUSG::Align(size_t size, size_t alignment)
{
	return (size + (alignment - 1)) & ~(alignment - 1);
}

TextureLayoutGuid XUSG::ToTextureLayoutGuid(const void* pGuidBytes16)
{
	TextureLayoutGuid out = {};
	if (pGuidBytes16) memcpy(&out, pGuidBytes16, sizeof(out));

	return out;
}

uint8_t XUSG::Log2(uint32_t value)
{
#if defined(WIN32) || (_WIN32)
	unsigned long mssb; // most significant set bit

	if (BitScanReverse(&mssb, value) > 0)
		return static_cast<uint8_t>(mssb);
	else return 0;
#else
	return static_cast<uint8_t>(log2(value));
#endif
}

uint32_t XUSG::DivideAndRoundUp(uint32_t x, uint32_t n)
{
	return XUSG_DIV_UP(x, n);
}
