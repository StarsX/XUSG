//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#include "XUSG-EZ_Impl.h"

using namespace std;
using namespace XUSG;
using namespace XUSG::EZ;

void EZ::CalcSubresources(vector<uint32_t>& subresources, const Texture* pResource,
	uint8_t mipSlice, uint8_t planeSlice, uint8_t numPlanes)
{
	assert(numPlanes >= 1);
	const auto arraySize = pResource->GetArraySize();
	subresources.resize(static_cast<size_t>(arraySize) * numPlanes);

	auto i = 0u;
	for (uint8_t plane = planeSlice; plane < planeSlice + numPlanes; ++plane)
		for (uint16_t arraySlice = 0; arraySlice < arraySize; ++arraySlice)
			subresources[i++] = pResource->CalculateSubresource(mipSlice, arraySlice, plane);
}

ResourceView EZ::GetCBV(const ConstantBuffer* pResource, uint32_t index)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetCBV(index);
	resourceView.DstState = ResourceState::GENERIC_READ_RESOURCE;

	return resourceView;
}

ResourceView EZ::GetSRV(const Buffer* pResource, uint32_t index, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(index);
	resourceView.Subresources = { XUSG_BARRIER_ALL_SUBRESOURCES };
	resourceView.DstState = pResource->GetResourceState() == ResourceState::GENERIC_READ_RESOURCE ?
		ResourceState::GENERIC_READ_RESOURCE : dstState;

	return resourceView;
}

ResourceView EZ::GetSRV(const VertexBuffer* pResource, uint32_t index, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(index);
	resourceView.Subresources = { XUSG_BARRIER_ALL_SUBRESOURCES };
	resourceView.DstState = pResource->GetResourceState() == ResourceState::GENERIC_READ_RESOURCE ?
		ResourceState::GENERIC_READ_RESOURCE : dstState;

	return resourceView;
}

ResourceView EZ::GetSRV(const IndexBuffer* pResource, uint32_t index, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(index);
	resourceView.Subresources = { XUSG_BARRIER_ALL_SUBRESOURCES };
	resourceView.DstState = pResource->GetResourceState() == ResourceState::GENERIC_READ_RESOURCE ?
		ResourceState::GENERIC_READ_RESOURCE : dstState;

	return resourceView;
}

ResourceView EZ::GetSRV(const Texture* pResource, uint8_t firstLevel, bool singleLevel, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(firstLevel, singleLevel);
	resourceView.DstState = dstState;

	const auto numPlanes = Resource::GetFormatPlaneCount(pResource->GetFormat());
	if (singleLevel) CalcSubresources(resourceView.Subresources, pResource, firstLevel, 0, numPlanes);
	else
	{
		const auto numMips = pResource->GetNumMips();
		const auto arraySize = pResource->GetArraySize();
		resourceView.Subresources.resize((numMips - firstLevel) * arraySize * numPlanes);

		auto i = 0u;
		for (uint8_t plane = 0; plane < numPlanes; ++plane)
			for (uint16_t arraySlice = 0; arraySlice < arraySize; ++arraySlice)
				for (auto mipSlice = firstLevel; mipSlice < numMips; ++mipSlice)
					resourceView.Subresources[i++] = pResource->CalculateSubresource(mipSlice, arraySlice, plane);
	}

	return resourceView;
}

ResourceView EZ::GetSRV(const Texture3D* pResource, uint8_t firstLevel, bool singleLevel, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(firstLevel, singleLevel);
	resourceView.DstState = dstState;

	if (singleLevel) resourceView.Subresources = { pResource->CalculateSubresource(firstLevel) };
	else
	{
		const auto numMips = pResource->GetNumMips();
		resourceView.Subresources.resize(numMips - firstLevel);

		auto i = 0u;
		for (auto mipSlice = firstLevel; mipSlice < numMips; ++mipSlice)
			resourceView.Subresources[i++] = pResource->CalculateSubresource(mipSlice);
	}

	return resourceView;
}

ResourceView EZ::GetUAV(const Buffer* pResource, uint32_t index)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetUAV(index);
	resourceView.Subresources = { XUSG_BARRIER_ALL_SUBRESOURCES };
	resourceView.DstState = ResourceState::UNORDERED_ACCESS;

	return resourceView;
}

ResourceView EZ::GetUAV(const Texture* pResource, uint8_t level, Format format)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetUAV(level, format);
	resourceView.DstState = ResourceState::UNORDERED_ACCESS;
	CalcSubresources(resourceView.Subresources, pResource, level);

	return resourceView;
}

ResourceView EZ::GetUAV(const Texture3D* pResource, uint8_t level, Format format)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetUAV(level, format);
	resourceView.Subresources = { pResource->CalculateSubresource(level) };
	resourceView.DstState = ResourceState::UNORDERED_ACCESS;

	return resourceView;
}

ResourceView EZ::GetUAV(const TypedBuffer* pResource, uint32_t index, Format format)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetUAV(index, format);
	resourceView.Subresources = { XUSG_BARRIER_ALL_SUBRESOURCES };
	resourceView.DstState = ResourceState::UNORDERED_ACCESS;

	return resourceView;
}

ResourceView EZ::GetRTV(const RenderTarget* pResource, uint16_t slice, uint8_t mipLevel)
{
	const bool isArray = slice == UINT16_MAX;

	ResourceView resourceView;
	resourceView.View = pResource->GetRTV(isArray ? 0 : slice, mipLevel);
	resourceView.DstState = ResourceState::RENDER_TARGET;

	if (isArray) CalcSubresources(resourceView.Subresources, pResource, mipLevel);
	else resourceView.Subresources = { pResource->CalculateSubresource(mipLevel, slice) };

	return resourceView;
}

ResourceView EZ::GetDSV(const DepthStencil* pResource, uint16_t slice, uint8_t mipLevel)
{
	const bool isArray = slice == UINT16_MAX;
	const auto numPlanes = Resource::GetFormatPlaneCount(pResource->GetFormat());

	ResourceView resourceView;
	resourceView.View = pResource->GetDSV(isArray ? 0 : slice, mipLevel);
	resourceView.DstState = ResourceState::DEPTH_WRITE;

	if (isArray) CalcSubresources(resourceView.Subresources, pResource, mipLevel, 0, numPlanes);
	else
	{
		resourceView.Subresources.resize(numPlanes);
		for (uint8_t plane = 0; plane < numPlanes; ++plane)
			resourceView.Subresources[plane] = pResource->CalculateSubresource(mipLevel, slice, plane);
	}

	return resourceView;
}

ResourceView EZ::GetReadOnlyDSV(const DepthStencil* pResource, uint16_t slice, uint8_t mipLevel, ResourceState dstSrvState)
{
	const bool isArray = slice == UINT16_MAX;
	const auto numPlanes = Resource::GetFormatPlaneCount(pResource->GetFormat());

	ResourceView resourceView;
	resourceView.View = pResource->GetDSV(isArray ? 0 : slice, mipLevel, true);
	resourceView.DstState = ResourceState::DEPTH_READ;
	resourceView.DstState |= pResource->GetSRV() ? dstSrvState : resourceView.DstState;

	if (isArray) CalcSubresources(resourceView.Subresources, pResource, mipLevel, 0, numPlanes);
	else
	{
		resourceView.Subresources.resize(numPlanes);
		for (uint8_t plane = 0; plane < numPlanes; ++plane)
			resourceView.Subresources[plane] = pResource->CalculateSubresource(mipLevel, slice, plane);
	}

	return resourceView;
}

ResourceView EZ::GetStencilSRV(const DepthStencil* pResource, ResourceState dstState)
{
	ResourceView resourceView;
	resourceView.View = pResource->GetSRV(0, true, true);
	// Barrier all planes so CopyResource(ALL) stays consistent with depth SRV/DSV.
	CalcSubresources(resourceView.Subresources, pResource, 0, 0, Resource::GetFormatPlaneCount(pResource->GetFormat()));
	resourceView.DstState = dstState;

	return resourceView;
}

EZ::VertexBufferView EZ::GetVBV(VertexBuffer* pResource, uint32_t index, ResourceState dstSrvState)
{
	VertexBufferView resourceView;
	resourceView.pResource = pResource;
	resourceView.pView = &pResource->GetVBV(index);
	resourceView.DstState = ResourceState::VERTEX_AND_CONSTANT_BUFFER;
	resourceView.DstState |= pResource->GetSRV() ? dstSrvState : resourceView.DstState;

	return resourceView;
}

EZ::IndexBufferView EZ::GetIBV(IndexBuffer* pResource, uint32_t index, ResourceState dstSrvState)
{
	IndexBufferView resourceView;
	resourceView.pResource = pResource;
	resourceView.pView = &pResource->GetIBV(index);
	resourceView.DstState = ResourceState::INDEX_BUFFER;
	resourceView.DstState |= pResource->GetSRV() ? dstSrvState : resourceView.DstState;

	return resourceView;
}

EZ::CommandList::uptr EZ::CommandList::MakeUnique()
{
	Device::LockApi();
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN) return make_unique<CommandList_VK>();
#endif

#ifdef _WIN32
	return make_unique<CommandList_DX12>();
#else
	return nullptr;
#endif
}

EZ::CommandList::sptr EZ::CommandList::MakeShared()
{
	Device::LockApi();
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN) return make_shared<CommandList_VK>();
#endif

#ifdef _WIN32
	return make_shared<CommandList_DX12>();
#else
	return nullptr;
#endif
}

EZ::CommandList::uptr EZ::CommandList::MakeUnique(XUSG::CommandList* pCommandList,
	uint32_t samplerHeapSize, uint32_t cbvSrvUavHeapSize,
	const uint32_t samplerStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxSamplers[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxCbvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxSrvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxUavsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t cbvStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxCbvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t srvStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxSrvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t uavStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxUavSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t max32BitConstants[Shader::Stage::NUM_STAGE],
	const uint32_t constantSlots[Shader::Stage::NUM_STAGE],
	const uint32_t constantSpaces[Shader::Stage::NUM_STAGE],
	uint32_t slotExt, uint32_t spaceExt)
{
	Device::LockApi();
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return make_unique<CommandList_VK>(pCommandList, samplerHeapSize, cbvSrvUavHeapSize,
			samplerStartSpaces, maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
			cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
			max32BitConstants,
			constantSlots, constantSpaces, slotExt, spaceExt);
#endif

#ifdef _WIN32
	return make_unique<CommandList_DX12>(pCommandList, samplerHeapSize, cbvSrvUavHeapSize,
		samplerStartSpaces, maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
		cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
		max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt);
#else
	return nullptr;
#endif
}

EZ::CommandList::sptr EZ::CommandList::MakeShared(XUSG::CommandList* pCommandList,
	uint32_t samplerHeapSize, uint32_t cbvSrvUavHeapSize,
	const uint32_t samplerStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxSamplers[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxCbvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxSrvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxUavsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t cbvStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxCbvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t srvStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxSrvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t uavStartSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxUavSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t max32BitConstants[Shader::Stage::NUM_STAGE],
	const uint32_t constantSlots[Shader::Stage::NUM_STAGE],
	const uint32_t constantSpaces[Shader::Stage::NUM_STAGE],
	uint32_t slotExt, uint32_t spaceExt)
{
	Device::LockApi();
#ifndef XUSG_NO_VULKAN
	if (Device::GetApi() == API::VULKAN)
		return make_shared<CommandList_VK>(pCommandList, samplerHeapSize, cbvSrvUavHeapSize,
			samplerStartSpaces, maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
			cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
			max32BitConstants,
			constantSlots, constantSpaces, slotExt, spaceExt);
#endif

#ifdef _WIN32
	return make_shared<CommandList_DX12>(pCommandList, samplerHeapSize, cbvSrvUavHeapSize,
		samplerStartSpaces, maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
		cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
		max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt);
#else
	return nullptr;
#endif
}
