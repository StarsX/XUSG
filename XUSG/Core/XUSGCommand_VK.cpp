//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#include "XUSGCommand_VK.h"
#include "XUSGDescriptor_VK.h"
#include "XUSGResource_VK.h"
#include "XUSGEnum_VK.h"

using namespace std;
using namespace XUSG;

namespace
{
	constexpr uint32_t MaxViewportAndScissorCount = 16;
	constexpr uint32_t MaxVertexBufferSlotCount = 32;
	constexpr uint8_t PENDING_CLEAR_COLOR = 1;
	constexpr uint8_t PENDING_CLEAR_DEPTH = 2;
	constexpr uint8_t PENDING_CLEAR_STENCIL = 4;

	void DecodeSubresource(const Resource_VK* pResource, uint32_t subresource,
		uint32_t& mip, uint32_t& layer, uint32_t& depth, uint32_t& plane)
	{
		const auto mips = (max)(pResource->GetMipLevels(), 1u);
		if (pResource->Is3D())
		{
			plane = 0;
			mip = mips ? subresource % mips : 0;
			layer = 0;
			depth = (max)(pResource->GetDepthOrArray() >> mip, 1u);

			return;
		}

		// Match Texture::CalculateSubresource: mip + layer * mips + plane * mips * layers
		const auto layers = (max)(pResource->GetDepthOrArray(), 1u);
		const auto planeSize = mips * layers;
		plane = planeSize ? subresource / planeSize : 0;
		const auto planeLocal = planeSize ? subresource % planeSize : 0;
		mip = mips ? planeLocal % mips : 0;
		layer = planeLocal / mips;
		depth = 1;
	}

	VkImageAspectFlags CopyAspect(VkFormat format)
	{
		const auto aspect = GetVKImageAspect(GetFormatFromVK(format));
		if ((aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) return VK_IMAGE_ASPECT_DEPTH_BIT;

		return aspect;
	}

	VkImageAspectFlags BarrierAspect(Format format, uint32_t plane, bool allSubresources)
	{
		const auto aspect = GetVKImageAspect(format);
		if (allSubresources || (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) == 0) return aspect;

		return plane ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
	}

	VkImageAspectFlags CopyPlaneAspect(VkFormat format, uint32_t plane)
	{
		const auto aspect = GetVKImageAspect(GetFormatFromVK(format));
		if ((aspect & VK_IMAGE_ASPECT_STENCIL_BIT) == 0) return aspect;

		return plane ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
	}

	bool HasRaytracingAS(ResourceState state)
	{
		return (state & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON;
	}

	bool SubmitsBarrier(const ResourceBarrier& barrier)
	{
		// DX12 split BEGIN has no VK layout. Same state is dropped, except UAV / AS sync.
		if ((barrier.Flags & BarrierFlag::BEGIN_ONLY) == BarrierFlag::BEGIN_ONLY) return false;
		if (barrier.StateBefore == barrier.StateAfter)
			return barrier.StateAfter == ResourceState::UNORDERED_ACCESS ||
				HasRaytracingAS(barrier.StateAfter);
		if (!barrier.pResource) return true;

		const auto pResource = AsVK(barrier.pResource);
		if (!pResource || !pResource->IsImage() || barrier.StateBefore != ResourceState::COMMON) return true;

		return pResource->ImageLayout(barrier.StateBefore) != pResource->ImageLayout(barrier.StateAfter);
	}

	void AddBufferBarrier(vector<VkBufferMemoryBarrier2>& buffers, const Resource_VK* pResource,
		VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
		VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
	{
		assert(pResource && !pResource->IsImage());

		VkBufferMemoryBarrier2 buffer = {};
		buffer.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
		buffer.srcStageMask = srcStage;
		buffer.srcAccessMask = srcAccess;
		buffer.dstStageMask = dstStage;
		buffer.dstAccessMask = dstAccess;
		buffer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		buffer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		buffer.buffer = pResource->GetBuffer();
		buffer.offset = 0;
		buffer.size = VK_WHOLE_SIZE;
		buffers.push_back(buffer);
	}

	VkExtent3D MipExtent(const Resource_VK* pResource, uint32_t mip, uint32_t depth)
	{
		VkExtent3D extent = {};
		extent.width = static_cast<uint32_t>((max)(pResource->GetWidth() >> mip, static_cast<uint64_t>(1)));
		extent.height = (max)(pResource->GetHeight() >> mip, 1u);
		extent.depth = depth;

		return extent;
	}

	const char* DebugLabel(const void* pData, uint32_t size, char* stack, uint32_t capacity)
	{
		if (!pData || !size || capacity < 2) return "";

		const auto text = static_cast<const char*>(pData);
		if (text[size - 1] == '\0') return text;

		const auto count = (min)(size, capacity - 1);
		memcpy(stack, text, count);
		stack[count] = '\0';

		return stack;
	}

	bool RangeOverlaps(uint32_t baseA, uint32_t countA, uint32_t baseB, uint32_t countB)
	{
		const auto endA = countA == VK_REMAINING_MIP_LEVELS ? UINT32_MAX : baseA + countA;
		const auto endB = countB == VK_REMAINING_MIP_LEVELS ? UINT32_MAX : baseB + countB;

		return baseA <= baseB ? endA > baseB : endB > baseA;
	}

	bool ImageBarrierOverlaps(const VkImageMemoryBarrier2& a, const VkImageMemoryBarrier2& b)
	{
		if (a.image != b.image) return false;
		if ((a.subresourceRange.aspectMask & b.subresourceRange.aspectMask) == 0) return false;

		const auto& left = a.subresourceRange;
		const auto& right = b.subresourceRange;

		return RangeOverlaps(left.baseMipLevel, left.levelCount, right.baseMipLevel, right.levelCount) &&
			RangeOverlaps(left.baseArrayLayer, left.layerCount, right.baseArrayLayer, right.layerCount);
	}

	void AddGlobalBarrier(VkMemoryBarrier2& memory, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
		VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
	{
		memory.srcStageMask |= srcStage;
		memory.srcAccessMask |= srcAccess;
		memory.dstStageMask |= dstStage;
		memory.dstAccessMask |= dstAccess;
	}

	void LegacyStages(VkPipelineStageFlags2 srcStage, VkPipelineStageFlags2 dstStage,
		VkPipelineStageFlags& source, VkPipelineStageFlags& dest)
	{
		source = srcStage ? static_cast<VkPipelineStageFlags>(srcStage) : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
		dest = dstStage ? static_cast<VkPipelineStageFlags>(dstStage) : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
	}

	bool IsStreamOutQuery(QueryType type)
	{
		return type >= QueryType::SO_STATISTICS_STREAM0 && type <= QueryType::SO_STATISTICS_STREAM3;
	}

	uint32_t StreamOutIndex(QueryType type)
	{
		return static_cast<uint32_t>(type) - static_cast<uint32_t>(QueryType::SO_STATISTICS_STREAM0);
	}
}

CommandAllocator_VK::CommandAllocator_VK() :
	m_pDevice(nullptr),
	m_pool(VK_NULL_HANDLE),
	m_family(0)
{
}

CommandAllocator_VK::~CommandAllocator_VK()
{
	if (m_pool != VK_NULL_HANDLE) vkDestroyCommandPool(m_pDevice->GetDevice(), m_pool, nullptr);
}

bool CommandAllocator_VK::Create(Device* pDevice, CommandListType type, const wchar_t* name)
{
	assert(type != CommandListType::VIDEO_DECODE && type != CommandListType::VIDEO_PROCESS && type != CommandListType::VIDEO_ENCODE);
	m_pDevice = AsVK(pDevice);
	assert(m_pDevice);
	const auto device = m_pDevice->GetDevice();
	m_family = m_pDevice->GetQueueFamily(type);
	if (m_pool != VK_NULL_HANDLE) vkDestroyCommandPool(device, m_pool, nullptr);

	VkCommandPoolCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	info.queueFamilyIndex = m_family;
	XUSG_VK_CHECK(vkCreateCommandPool(device, &info, nullptr, &m_pool), cerr, false);
	m_pDevice->SetDebugName(VK_OBJECT_TYPE_COMMAND_POOL, (uint64_t)m_pool, name);

	return true;
}

bool CommandAllocator_VK::Reset()
{
	XUSG_VK_CHECK(vkResetCommandPool(m_pDevice->GetDevice(), m_pool, 0), cerr, false);

	return true;
}

void CommandAllocator_VK::Create(uint64_t nativeHandle, Device* pDevice)
{
	m_pDevice = AsVK(pDevice);
	assert(m_pDevice);

	m_pool = (VkCommandPool)nativeHandle;
}

uint64_t CommandAllocator_VK::GetNativeHandle() const
{
	return (uint64_t)m_pool;
}

void* CommandAllocator_VK::GetDeviceNativeHandle() const
{
	return m_pDevice->GetDevice();
}

Device* CommandAllocator_VK::GetDevice() const
{
	return m_pDevice;
}

VkCommandPool CommandAllocator_VK::GetPool() const
{
	return m_pool;
}

uint32_t CommandAllocator_VK::GetFamily() const
{
	return m_family;
}

//--------------------------------------------------------------------------------------

CommandList_VK::State::~State()
{
	const auto device = m_pDevice ? m_pDevice->GetDevice() : VK_NULL_HANDLE;
	if (m_ownsCommandBuffer)
	{
		for (const auto& entry : m_poolBuffers)
			if (entry.Buffer != VK_NULL_HANDLE) vkFreeCommandBuffers(device, entry.Pool, 1, &entry.Buffer);
	}
	if (m_preprocessBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, m_preprocessBuffer, nullptr);
	if (m_preprocessMemory != VK_NULL_HANDLE) vkFreeMemory(device, m_preprocessMemory, nullptr);
	if (m_nullXfb != VK_NULL_HANDLE) vkDestroyBuffer(device, m_nullXfb, nullptr);
	if (m_nullXfbMemory != VK_NULL_HANDLE) vkFreeMemory(device, m_nullXfbMemory, nullptr);
}

CommandList_VK::CommandList_VK() :
	m_pDevice(nullptr),
	m_state(make_shared<State>())
{
}

CommandList_VK::~CommandList_VK()
{
}

bool CommandList_VK::Create(Device* pDevice, uint32_t nodeMask, CommandListType type, uint8_t numAllocators,
	CommandAllocator* const* ppAllocators, const Pipeline& pipeline, const wchar_t* name)
{
	(void)nodeMask;
	assert(type != CommandListType::VIDEO_DECODE && type != CommandListType::VIDEO_PROCESS && type != CommandListType::VIDEO_ENCODE);
	assert(numAllocators && ppAllocators);
	if (m_state.use_count() > 1) m_state = make_shared<State>();
	m_pDevice = AsVK(pDevice);
	m_state->m_pDevice = m_pDevice;
	assert(m_pDevice);
	const auto device = m_pDevice->GetDevice();
	m_state->m_type = type;
	m_state->m_beginRendering = m_pDevice->GetBeginRendering();
	m_state->m_endRendering = m_pDevice->GetEndRendering();
	m_state->m_setPrimitiveTopology = m_pDevice->GetSetPrimitiveTopology();
	m_state->m_bindVertexBuffers2 = m_pDevice->GetBindVertexBuffers2();
	m_state->m_bindIndexBuffer2 = reinterpret_cast<PFN_vkCmdBindIndexBuffer2>(vkGetDeviceProcAddr(device, "vkCmdBindIndexBuffer2KHR"));
	if (m_pDevice->HasDebugUtils())
	{
		const auto instance = m_pDevice->GetInstance();
		m_state->m_beginLabel = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(vkGetInstanceProcAddr(instance, "vkCmdBeginDebugUtilsLabelEXT"));
		m_state->m_endLabel = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(vkGetInstanceProcAddr(instance, "vkCmdEndDebugUtilsLabelEXT"));
		m_state->m_insertLabel = reinterpret_cast<PFN_vkCmdInsertDebugUtilsLabelEXT>(vkGetInstanceProcAddr(instance, "vkCmdInsertDebugUtilsLabelEXT"));
	}

	if (m_state->m_ownsCommandBuffer)
	{
		for (const auto& entry : m_state->m_poolBuffers)
			if (entry.Buffer != VK_NULL_HANDLE) vkFreeCommandBuffers(device, entry.Pool, 1, &entry.Buffer);
		m_state->m_poolBuffers.clear();
	}

	const auto level = type == CommandListType::BUNDLE ?
		VK_COMMAND_BUFFER_LEVEL_SECONDARY : VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	m_state->m_poolBuffers.resize(numAllocators);
	for (uint8_t i = 0; i < numAllocators; ++i)
	{
		assert(ppAllocators[i]);
		const auto pool = (VkCommandPool)ppAllocators[i]->GetNativeHandle();
		assert(pool != VK_NULL_HANDLE);

		VkCommandBufferAllocateInfo info = {};
		info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		info.commandPool = pool;
		info.level = level;
		info.commandBufferCount = 1;

		VkCommandBuffer buffer = VK_NULL_HANDLE;
		XUSG_VK_CHECK(vkAllocateCommandBuffers(device, &info, &buffer), cerr, false);
		m_state->m_poolBuffers[i] = { pool, buffer };
		m_pDevice->SetDebugName(VK_OBJECT_TYPE_COMMAND_BUFFER, reinterpret_cast<uintptr_t>(buffer), name);
	}
	m_state->m_ownsCommandBuffer = true;
	m_state->m_commandBuffer = m_state->m_poolBuffers[0].Buffer;

	VkCommandBufferBeginInfo begin = {};
	begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	XUSG_VK_CHECK(vkBeginCommandBuffer(m_state->m_commandBuffer, &begin), cerr, false);
	resetState();
	if (pipeline) SetPipelineState(pipeline);

	return true;
}

bool CommandList_VK::Close() const
{
	endRendering();
	flushDeferredClears();
	endPredication();
	XUSG_VK_CHECK(vkEndCommandBuffer(m_state->m_commandBuffer), cerr, false);

	return true;
}

bool CommandList_VK::Reset(uint8_t allocatorIndex, const Pipeline& initialState) const
{
	endRendering();
	m_state->m_deferredClears.clear();
	endPredication();

	// Like DX12, reset the allocator (vkResetCommandPool) each frame before this.
	// Pool reset already returns every buffer to the initial state, so a second
	// vkResetCommandBuffer here is redundant.
	assert(allocatorIndex < m_state->m_poolBuffers.size());
	m_state->m_commandBuffer = m_state->m_poolBuffers[allocatorIndex].Buffer;

	VkCommandBufferBeginInfo begin = {};
	begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	XUSG_VK_CHECK(vkBeginCommandBuffer(m_state->m_commandBuffer, &begin), cerr, false);
	resetState();
	if (initialState) SetPipelineState(initialState);

	return true;
}

void CommandList_VK::ClearState(const Pipeline& initialState) const
{
	endRendering();
	flushDeferredClears();
	resetState();
	if (initialState) SetPipelineState(initialState);
}

void CommandList_VK::Draw(uint32_t vertexCountPerInstance, uint32_t instanceCount,
	uint32_t startVertexLocation, uint32_t startInstanceLocation) const
{
	if (m_state->m_type == CommandListType::DIRECT) beginRendering();
	flushPush(true);
	ensureVertexBindingStride();
	vkCmdDraw(m_state->m_commandBuffer, vertexCountPerInstance, instanceCount, startVertexLocation, startInstanceLocation);
}

void CommandList_VK::DrawIndexed(uint32_t indexCountPerInstance, uint32_t instanceCount,
	uint32_t startIndexLocation, int32_t baseVertexLocation, uint32_t startInstanceLocation) const
{
	if (m_state->m_type == CommandListType::DIRECT) beginRendering();
	flushPush(true);
	ensureVertexBindingStride();
	vkCmdDrawIndexed(m_state->m_commandBuffer, indexCountPerInstance, instanceCount,
		startIndexLocation, baseVertexLocation, startInstanceLocation);
}

void CommandList_VK::Dispatch(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ) const
{
	recordOutside();
	flushPush(false);
	vkCmdDispatch(m_state->m_commandBuffer, threadGroupCountX, threadGroupCountY, threadGroupCountZ);
}

void CommandList_VK::CopyBufferRegion(Resource* pDstBuffer, uint64_t dstOffset,
	const Resource* pSrcBuffer, uint64_t srcOffset, uint64_t numBytes) const
{
	recordOutside();
	assert(pDstBuffer);
	assert(pSrcBuffer);
	VkBufferCopy region = {};
	region.srcOffset = srcOffset;
	region.dstOffset = dstOffset;
	region.size = numBytes;
	vkCmdCopyBuffer(m_state->m_commandBuffer, (VkBuffer)(pSrcBuffer->GetNativeHandle()), (VkBuffer)pDstBuffer->GetNativeHandle(), 1, &region);
}

void CommandList_VK::CopyTextureRegion(const TextureCopyLocation& dst, uint32_t dstX, uint32_t dstY, uint32_t dstZ,
	const TextureCopyLocation& src, const BoxRange* pSrcBox) const
{
	recordOutside();
	assert(dst.pResource);
	assert(src.pResource);
	const auto pDst = AsVK(dst.pResource);
	const auto pSrc = AsVK(src.pResource);

	uint32_t srcMip = 0, srcLayer = 0, srcDepth = 1, srcPlane = 0;
	uint32_t dstMip = 0, dstLayer = 0, dstDepth = 1, dstPlane = 0;
	DecodeSubresource(pSrc, src.SubresourceIndex, srcMip, srcLayer, srcDepth, srcPlane);
	DecodeSubresource(pDst, dst.SubresourceIndex, dstMip, dstLayer, dstDepth, dstPlane);
	const auto srcExtent = MipExtent(pSrc, srcMip, srcDepth);

	VkOffset3D srcOffset = {};
	VkExtent3D extent = srcExtent;
	if (pSrcBox)
	{
		srcOffset.x = static_cast<int32_t>(pSrcBox->Left);
		srcOffset.y = static_cast<int32_t>(pSrcBox->Top);
		srcOffset.z = static_cast<int32_t>(pSrcBox->Front);
		extent.width = pSrcBox->Right - pSrcBox->Left;
		extent.height = pSrcBox->Bottom - pSrcBox->Top;
		extent.depth = pSrcBox->Back - pSrcBox->Front;
	}

	if (pSrc->IsImage() && pDst->IsImage())
	{
		VkImageCopy region = {};
		region.srcSubresource.aspectMask = CopyPlaneAspect(pSrc->GetVkFormat(), srcPlane);
		region.srcSubresource.mipLevel = srcMip;
		region.srcSubresource.baseArrayLayer = srcLayer;
		region.srcSubresource.layerCount = 1;
		region.srcOffset = srcOffset;
		region.dstSubresource.aspectMask = CopyPlaneAspect(pDst->GetVkFormat(), dstPlane);
		region.dstSubresource.mipLevel = dstMip;
		region.dstSubresource.baseArrayLayer = dstLayer;
		region.dstSubresource.layerCount = 1;
		region.dstOffset = { static_cast<int32_t>(dstX), static_cast<int32_t>(dstY), static_cast<int32_t>(dstZ) };
		region.extent = extent;
		vkCmdCopyImage(m_state->m_commandBuffer, pSrc->GetImage(), pSrc->ImageLayout(ResourceState::COPY_SOURCE),
			pDst->GetImage(), pDst->ImageLayout(ResourceState::COPY_DEST), 1, &region);
	}
	else if (pSrc->IsImage())
	{
		VkBufferImageCopy region = {};
		region.bufferOffset = 0;
		region.imageSubresource.aspectMask = CopyPlaneAspect(pSrc->GetVkFormat(), srcPlane);
		region.imageSubresource.mipLevel = srcMip;
		region.imageSubresource.baseArrayLayer = srcLayer;
		region.imageSubresource.layerCount = 1;
		region.imageOffset = srcOffset;
		region.imageExtent = extent;
		vkCmdCopyImageToBuffer(m_state->m_commandBuffer, pSrc->GetImage(), pSrc->ImageLayout(ResourceState::COPY_SOURCE),
			pDst->GetBuffer(), 1, &region);
	}
	else if (pDst->IsImage())
	{
		VkBufferImageCopy region = {};
		region.bufferOffset = 0;
		region.imageSubresource.aspectMask = CopyPlaneAspect(pDst->GetVkFormat(), dstPlane);
		region.imageSubresource.mipLevel = dstMip;
		region.imageSubresource.baseArrayLayer = dstLayer;
		region.imageSubresource.layerCount = 1;
		region.imageOffset = { static_cast<int32_t>(dstX), static_cast<int32_t>(dstY), static_cast<int32_t>(dstZ) };
		region.imageExtent = extent;
		vkCmdCopyBufferToImage(m_state->m_commandBuffer, pSrc->GetBuffer(), pDst->GetImage(),
			pDst->ImageLayout(ResourceState::COPY_DEST), 1, &region);
	}
	else
	{
		VkBufferCopy region = {};
		region.size = static_cast<VkDeviceSize>(extent.width) * extent.height * extent.depth;
		vkCmdCopyBuffer(m_state->m_commandBuffer, pSrc->GetBuffer(), pDst->GetBuffer(), 1, &region);
	}
}

void CommandList_VK::CopyResource(Resource* pDstResource, Resource* pSrcResource) const
{
	recordOutside();
	assert(pDstResource);
	assert(pSrcResource);
	const auto pDst = AsVK(pDstResource);
	const auto pSrc = AsVK(pSrcResource);
	if (pSrc->IsImage() && pDst->IsImage())
	{
		const auto mips = (max)(pSrc->GetMipLevels(), 1u);
		const auto layers = pSrc->Is3D() ? 1u : (max)(pSrc->GetDepthOrArray(), 1u);
		if (m_state->m_imageCopies.size() < mips) m_state->m_imageCopies.resize(mips);
		for (auto mip = 0u; mip < mips; ++mip)
		{
			uint32_t mipLevel = 0, layer = 0, depth = 1, plane = 0;
			DecodeSubresource(pSrc, mip, mipLevel, layer, depth, plane);
			m_state->m_imageCopies[mip] = {};
			m_state->m_imageCopies[mip].srcSubresource.aspectMask = CopyAspect(pSrc->GetVkFormat());
			m_state->m_imageCopies[mip].srcSubresource.mipLevel = mipLevel;
			m_state->m_imageCopies[mip].srcSubresource.layerCount = layers;
			m_state->m_imageCopies[mip].dstSubresource = m_state->m_imageCopies[mip].srcSubresource;
			m_state->m_imageCopies[mip].dstSubresource.aspectMask = CopyAspect(pDst->GetVkFormat());
			m_state->m_imageCopies[mip].extent = MipExtent(pSrc, mipLevel, pSrc->Is3D() ? depth : 1u);
		}
		vkCmdCopyImage(m_state->m_commandBuffer, pSrc->GetImage(), pSrc->ImageLayout(ResourceState::COPY_SOURCE),
			pDst->GetImage(), pDst->ImageLayout(ResourceState::COPY_DEST), mips, m_state->m_imageCopies.data());
	}
	else
	{
		VkBufferCopy region = {};
		region.size = (min)(pSrc->GetByteSize(), pDst->GetByteSize());
		vkCmdCopyBuffer(m_state->m_commandBuffer, pSrc->GetBuffer(), pDst->GetBuffer(), 1, &region);
	}
}

void CommandList_VK::CopyTiles(Resource* pTiledResource, const TiledResourceCoord* pTileRegionStartCoord,
	const TileRegionSize& tileRegionSize, Resource* pBuffer, uint64_t bufferStartByteOffset,
	TileCopyFlag flags) const
{
	recordOutside();
	assert(pTiledResource);
	assert(pTileRegionStartCoord);
	assert(pBuffer);
	const auto pTiled = AsVK(pTiledResource);
	const auto pVkBuffer = AsVK(pBuffer);
	assert(pTiled && pTiled->IsSparse());
	assert(pVkBuffer && pVkBuffer->GetBuffer() != VK_NULL_HANDLE);
	if (!pTiled || !pVkBuffer || !pTiled->IsSparse() || pVkBuffer->GetBuffer() == VK_NULL_HANDLE || !tileRegionSize.NumTiles) return;
	if (pTiled->GetSampleCount() > 1)
	{
		assert(!"CopyTiles does not support multisample tiled resources");
		return;
	}

	const auto toImage = (flags & TileCopyFlag::LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE) ==
		TileCopyFlag::LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE;
	const auto toBuffer = (flags & TileCopyFlag::SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER) ==
		TileCopyFlag::SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER;
	assert(!(toImage && toBuffer));
	if (toImage && toBuffer) return;

	if (!pTiled->IsImage())
	{
		assert(!tileRegionSize.UseBox);
		VkDeviceSize tiledOffset = 0;
		VkDeviceSize size = 0;
		if (!pTiled->BufferTileCopy(pTileRegionStartCoord->X, tileRegionSize.NumTiles, tiledOffset, size))
		{
			assert(!"CopyTiles buffer range is outside the tiled resource");
			return;
		}

		VkBufferCopy region = {};
		region.size = size;
		if (toImage)
		{
			region.srcOffset = bufferStartByteOffset;
			region.dstOffset = tiledOffset;
			vkCmdCopyBuffer(m_state->m_commandBuffer, pVkBuffer->GetBuffer(), pTiled->GetBuffer(), 1, &region);
		}
		else
		{
			region.srcOffset = tiledOffset;
			region.dstOffset = bufferStartByteOffset;
			vkCmdCopyBuffer(m_state->m_commandBuffer, pTiled->GetBuffer(), pVkBuffer->GetBuffer(), 1, &region);
		}

		return;
	}

	if (m_state->m_tileCopies.size() < tileRegionSize.NumTiles) m_state->m_tileCopies.resize(tileRegionSize.NumTiles);
	for (auto i = 0u; i < tileRegionSize.NumTiles; ++i)
	{
		if (pTiled->ImageTileCopy(*pTileRegionStartCoord, tileRegionSize, i, bufferStartByteOffset, m_state->m_tileCopies[i])) continue;

		assert(!"CopyTiles packed mip tail is not a linear image copy");
		return;
	}

	if (toImage)
	{
		vkCmdCopyBufferToImage(m_state->m_commandBuffer, pVkBuffer->GetBuffer(), pTiled->GetImage(),
			pTiled->ImageLayout(ResourceState::COPY_DEST), tileRegionSize.NumTiles, m_state->m_tileCopies.data());
	}
	else
	{
		vkCmdCopyImageToBuffer(m_state->m_commandBuffer, pTiled->GetImage(), pTiled->ImageLayout(ResourceState::COPY_SOURCE),
			pVkBuffer->GetBuffer(), tileRegionSize.NumTiles, m_state->m_tileCopies.data());
	}
}

void CommandList_VK::ResolveSubresource(Resource* pDstResource, uint32_t dstSubresource,
	Resource* pSrcResource, uint32_t srcSubresource, Format format) const
{
	recordOutside();
	assert(pDstResource);
	assert(pSrcResource);
	const auto pDst = AsVK(pDstResource);
	const auto pSrc = AsVK(pSrcResource);
	uint32_t srcMip = 0, srcLayer = 0, srcDepth = 1, srcPlane = 0;
	uint32_t dstMip = 0, dstLayer = 0, dstDepth = 1, dstPlane = 0;
	DecodeSubresource(pSrc, srcSubresource, srcMip, srcLayer, srcDepth, srcPlane);
	DecodeSubresource(pDst, dstSubresource, dstMip, dstLayer, dstDepth, dstPlane);

	VkImageResolve region = {};
	region.srcSubresource.aspectMask = CopyPlaneAspect(GetVKFormat(format), srcPlane);
	region.srcSubresource.mipLevel = srcMip;
	region.srcSubresource.baseArrayLayer = srcLayer;
	region.srcSubresource.layerCount = 1;
	region.dstSubresource.aspectMask = CopyPlaneAspect(GetVKFormat(format), dstPlane);
	region.dstSubresource.mipLevel = dstMip;
	region.dstSubresource.baseArrayLayer = dstLayer;
	region.dstSubresource.layerCount = 1;
	region.extent = MipExtent(pSrc, srcMip, srcDepth);
	vkCmdResolveImage(m_state->m_commandBuffer, pSrc->GetImage(), pSrc->ImageLayout(ResourceState::RESOLVE_SOURCE),
		pDst->GetImage(), pDst->ImageLayout(ResourceState::RESOLVE_DEST), 1, &region);
}

void CommandList_VK::IASetPrimitiveTopology(PrimitiveTopology primitiveTopology) const
{
	assert(m_state->m_setPrimitiveTopology);
	m_state->m_setPrimitiveTopology(m_state->m_commandBuffer, GetVKPrimitiveTopology(primitiveTopology));
}

void CommandList_VK::RSSetViewports(uint32_t numViewports, const Viewport* pViewports) const
{
	assert(numViewports == 0 || pViewports);
	assert(numViewports <= MaxViewportAndScissorCount);

	VkViewport viewports[MaxViewportAndScissorCount];
	for (uint8_t i = 0; i < numViewports; ++i)
	{
		// SPIR-V is compiled with HLSL clip space (Y up). A negative viewport
		// height maps that onto the framebuffer without flipping every shader.
		viewports[i].x = pViewports[i].TopLeftX;
		viewports[i].y = pViewports[i].TopLeftY + pViewports[i].Height;
		viewports[i].width = pViewports[i].Width;
		viewports[i].height = -pViewports[i].Height;
		viewports[i].minDepth = pViewports[i].MinDepth;
		viewports[i].maxDepth = pViewports[i].MaxDepth;
		m_state->m_renderWidth = (max)(m_state->m_renderWidth, static_cast<uint32_t>(pViewports[i].TopLeftX + pViewports[i].Width));
		m_state->m_renderHeight = (max)(m_state->m_renderHeight, static_cast<uint32_t>(pViewports[i].TopLeftY + pViewports[i].Height));
	}

	if (numViewports) vkCmdSetViewport(m_state->m_commandBuffer, 0, numViewports, viewports);
}

void CommandList_VK::RSSetScissorRects(uint32_t numRects, const RectRange* pRects) const
{
	assert(numRects == 0 || pRects);
	assert(numRects <= MaxViewportAndScissorCount);

	VkRect2D scissors[MaxViewportAndScissorCount];
	for (uint8_t i = 0; i < numRects; ++i)
	{
		scissors[i].offset.x = static_cast<int32_t>(pRects[i].Left);
		scissors[i].offset.y = static_cast<int32_t>(pRects[i].Top);
		scissors[i].extent.width = static_cast<uint32_t>(pRects[i].Right - pRects[i].Left);
		scissors[i].extent.height = static_cast<uint32_t>(pRects[i].Bottom - pRects[i].Top);
	}

	if (numRects) vkCmdSetScissor(m_state->m_commandBuffer, 0, numRects, scissors);
}

void CommandList_VK::OMSetBlendFactor(const float blendFactor[4]) const
{
	vkCmdSetBlendConstants(m_state->m_commandBuffer, blendFactor);
}

void CommandList_VK::OMSetStencilRef(uint32_t stencilRef) const
{
	vkCmdSetStencilReference(m_state->m_commandBuffer, VK_STENCIL_FACE_FRONT_AND_BACK, stencilRef);
}

void CommandList_VK::SetPipelineState(const Pipeline& pipelineState) const
{
	const auto next = static_cast<const Pipeline_VK*>(pipelineState);
	if (m_state->m_pipeline == next) return;

	const auto resumePredication = m_state->m_predicationActive && m_state->m_renderingBegun &&
		(m_state->m_xfbActive || (next && next->XfbBuffers));
	if (m_state->m_xfbActive)
	{
		endPredication();
		endTransformFeedback();
	}
	else if (resumePredication) endPredication();

	m_state->m_pipeline = next;
	if (m_state->m_pipeline && m_state->m_pipeline->Handle != VK_NULL_HANDLE)
		vkCmdBindPipeline(m_state->m_commandBuffer, m_state->m_pipeline->BindPoint, m_state->m_pipeline->Handle);
	if (m_state->m_renderingBegun) beginTransformFeedback();
	if (resumePredication) beginPredication();
}

void CommandList_VK::Barrier(uint32_t numBarriers, const ResourceBarrier* pBarriers)
{
	if (!numBarriers) return;
	assert(pBarriers);

	// Nothing to submit: leave the current rendering pass open.
	auto active = false;
	for (auto i = 0u; i < numBarriers; ++i)
		active = active || SubmitsBarrier(pBarriers[i]);
	if (!active) return;

	prepareBarriersOutsidePass(numBarriers, pBarriers);

	// Null-resource / image UAV sync share a memory barrier. Buffer sync and
	// transitions use VkBufferMemoryBarrier2. Image layout transitions stay on
	// the image. Vulkan applies every barrier in one call at once, so an
	// overlapping layout change has to be submitted first.
	VkMemoryBarrier2 memory = {};
	memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	m_state->m_buffers.clear();
	m_state->m_images.clear();
	for (auto i = 0u; i < numBarriers; ++i)
	{
		const auto& barrier = pBarriers[i];
		if (!SubmitsBarrier(barrier)) continue;

		const auto isSame = barrier.StateBefore == barrier.StateAfter;
		const auto asSync = barrier.pResource ? isSame && HasRaytracingAS(barrier.StateAfter) :
			HasRaytracingAS(barrier.StateBefore);
		const auto uavSync = barrier.pResource ? isSame && barrier.StateAfter == ResourceState::UNORDERED_ACCESS :
			barrier.StateBefore == ResourceState::UNORDERED_ACCESS;
		if (asSync || uavSync)
		{
			const auto state = asSync ? ResourceState::RAYTRACING_ACCELERATION_STRUCTURE :
				ResourceState::UNORDERED_ACCESS;
			const auto stage = GetVKStage(m_pDevice, state);
			const auto access = GetVKAccess(m_pDevice, state);
			const auto pResource = barrier.pResource ? AsVK(barrier.pResource) : nullptr;
			if (pResource && !pResource->IsImage())
				AddBufferBarrier(m_state->m_buffers, pResource, stage, access, stage, access);
			else AddGlobalBarrier(memory, stage, access, stage, access);
			continue;
		}
		if (!barrier.pResource)
		{
			const auto pAfter = AsVK(barrier.pResourceAfter);
			const auto dstAccess = pAfter && pAfter->IsImage() ? VK_ACCESS_2_NONE :
				VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
			AddGlobalBarrier(memory, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
				VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, dstAccess);
			continue;
		}

		const auto pResource = AsVK(barrier.pResource);
		auto srcStage = GetVKStage(m_pDevice, barrier.StateBefore);
		auto dstStage = GetVKStage(m_pDevice, barrier.StateAfter);
		auto srcAccess = GetVKAccess(m_pDevice, barrier.StateBefore);
		auto dstAccess = GetVKAccess(m_pDevice, barrier.StateAfter);

		// PRESENT aliases COMMON. Narrow WSI transitions so the GPU is not
		// stalled on ALL_COMMANDS / MEMORY_* for every presentable barrier.
		if (pResource->IsPresentable() && barrier.StateBefore == ResourceState::COMMON)
		{
			srcStage = VK_PIPELINE_STAGE_2_NONE;
			srcAccess = VK_ACCESS_2_NONE;
		}
		if (pResource->IsPresentable() && barrier.StateAfter == ResourceState::COMMON)
		{
			// Match vkd3d WSI -> PRESENT_SRC: no dst stage/access (not BOTTOM_OF_PIPE).
			dstStage = VK_PIPELINE_STAGE_2_NONE;
			dstAccess = VK_ACCESS_2_NONE;
		}
		if (!pResource->IsImage())
		{
			AddBufferBarrier(m_state->m_buffers, pResource, srcStage, srcAccess, dstStage, dstAccess);
			continue;
		}

		VkImageMemoryBarrier2 image = {};
		image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
		image.srcStageMask = srcStage;
		image.srcAccessMask = srcAccess;
		image.dstStageMask = dstStage;
		image.dstAccessMask = dstAccess;
		image.oldLayout = pResource->ImageLayout(barrier.StateBefore);
		image.newLayout = pResource->ImageLayout(barrier.StateAfter);
		image.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		image.image = pResource->GetImage();
		const auto format = GetFormatFromVK(pResource->GetVkFormat());
		if (barrier.Subresource == XUSG_BARRIER_ALL_SUBRESOURCES)
		{
			image.subresourceRange.aspectMask = BarrierAspect(format, 0, true);
			image.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
			image.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
		}
		else
		{
			uint32_t mip = 0, layer = 0, depth = 1, plane = 0;
			DecodeSubresource(pResource, barrier.Subresource, mip, layer, depth, plane);
			image.subresourceRange.aspectMask = BarrierAspect(format, plane, false);
			image.subresourceRange.baseMipLevel = mip;
			image.subresourceRange.levelCount = 1;
			image.subresourceRange.baseArrayLayer = layer;
			image.subresourceRange.layerCount = 1;
		}

		// vkd3d common-layout promotion: COMMON -> compatible read layout needs no transition.
		// An image still at UNDEFINED must take that first transition even when the
		// tracked states share one Vulkan layout.
		const auto undefined = barrier.Subresource == XUSG_BARRIER_ALL_SUBRESOURCES ?
			pResource->HasUndefinedLayout() : pResource->IsUndefinedLayout(barrier.Subresource);
		if (image.oldLayout == image.newLayout && barrier.StateBefore == ResourceState::COMMON && !undefined)
			continue;
		if (image.oldLayout != image.newLayout)
		{
			for (const auto& queued : m_state->m_images)
			{
				if (ImageBarrierOverlaps(image, queued) && queued.oldLayout != queued.newLayout)
				{
					submitBarrierBatch(memory, m_state->m_buffers, m_state->m_images);
					break;
				}
			}
		}
		pResource->AppendImageBarrier(image, m_state->m_images);
	}

	submitBarrierBatch(memory, m_state->m_buffers, m_state->m_images);
}

void CommandList_VK::ExecuteBundle(CommandList* pCommandList) const
{
	endRendering();
	flushDeferredClears();
	endPredication();
	assert(pCommandList);
	const auto buffer = static_cast<VkCommandBuffer>(pCommandList->GetNativeHandle());
	vkCmdExecuteCommands(m_state->m_commandBuffer, 1, &buffer);
}

void CommandList_VK::SetDescriptorHeaps(uint32_t numDescriptorHeaps, const DescriptorHeap* pDescriptorHeaps)
{
	assert(numDescriptorHeaps == 0 || pDescriptorHeaps);
	for (auto i = 0u; i < numDescriptorHeaps; ++i)
		bindHeap(pDescriptorHeaps[i]);
}

void CommandList_VK::SetComputePipelineLayout(const PipelineLayout& pipelineLayout) const
{
	const auto layout = static_cast<const PipelineLayoutObject*>(pipelineLayout);
	if (layout == m_state->m_computeLayout) return;
	m_state->m_computeLayout = layout;
	m_state->m_computePushDirty = 0;
	m_state->m_computePushResync = true;
}

void CommandList_VK::SetGraphicsPipelineLayout(const PipelineLayout& pipelineLayout) const
{
	const auto layout = static_cast<const PipelineLayoutObject*>(pipelineLayout);
	if (layout == m_state->m_graphicsLayout) return;
	m_state->m_graphicsLayout = layout;
	m_state->m_graphicsPushDirty = 0;
	m_state->m_graphicsPushResync = true;
}

void CommandList_VK::SetComputeDescriptorTable(uint32_t index, const DescriptorTable& descriptorTable) const
{
	const auto& table = reinterpret_cast<const DescriptorTableProperty_VK&>(descriptorTable);
	setDescriptorTable(m_state->m_computeLayout, index, table.DescriptorIndex);
}

void CommandList_VK::SetGraphicsDescriptorTable(uint32_t index, const DescriptorTable& descriptorTable) const
{
	const auto& table = reinterpret_cast<const DescriptorTableProperty_VK&>(descriptorTable);
	setDescriptorTable(m_state->m_graphicsLayout, index, table.DescriptorIndex);
}

void CommandList_VK::SetComputeDescriptorTable(uint32_t index, const DescriptorHeap& descriptorHeap, int32_t offset) const
{
	const auto heap = static_cast<const DescriptorHeap_VK*>(descriptorHeap);
	const auto stride = heap ? heap->GetStride() : 1u;
	setDescriptorTable(m_state->m_computeLayout, index, static_cast<uint32_t>(offset / stride));
}

void CommandList_VK::SetGraphicsDescriptorTable(uint32_t index, const DescriptorHeap& descriptorHeap, int32_t offset) const
{
	const auto heap = static_cast<const DescriptorHeap_VK*>(descriptorHeap);
	const auto stride = heap ? heap->GetStride() : 1u;
	setDescriptorTable(m_state->m_graphicsLayout, index, static_cast<uint32_t>(offset / stride));
}

void CommandList_VK::SetCompute32BitConstant(uint32_t index, uint32_t srcData, uint32_t destOffsetIn32BitValues) const
{
	setConstants(m_state->m_computeLayout, index, 1, &srcData, destOffsetIn32BitValues);
}

void CommandList_VK::SetGraphics32BitConstant(uint32_t index, uint32_t srcData, uint32_t destOffsetIn32BitValues) const
{
	setConstants(m_state->m_graphicsLayout, index, 1, &srcData, destOffsetIn32BitValues);
}

void CommandList_VK::SetCompute32BitConstants(uint32_t index, uint32_t num32BitValuesToSet,
	const void* pSrcData, uint32_t destOffsetIn32BitValues) const
{
	setConstants(m_state->m_computeLayout, index, num32BitValuesToSet, pSrcData, destOffsetIn32BitValues);
}

void CommandList_VK::SetGraphics32BitConstants(uint32_t index, uint32_t num32BitValuesToSet,
	const void* pSrcData, uint32_t destOffsetIn32BitValues) const
{
	setConstants(m_state->m_graphicsLayout, index, num32BitValuesToSet, pSrcData, destOffsetIn32BitValues);
}

void CommandList_VK::SetComputeRootConstantBufferView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_computeLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetGraphicsRootConstantBufferView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_graphicsLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetComputeRootShaderResourceView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_computeLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetGraphicsRootShaderResourceView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_graphicsLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetComputeRootUnorderedAccessView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_computeLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetGraphicsRootUnorderedAccessView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	assert(pResource);
	setRootAddress(m_state->m_graphicsLayout, index, pResource->GetVirtualAddress(offset));
}

void CommandList_VK::SetComputeRootConstantBufferView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_computeLayout, index, address);
}

void CommandList_VK::SetGraphicsRootConstantBufferView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_graphicsLayout, index, address);
}

void CommandList_VK::SetComputeRootShaderResourceView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_computeLayout, index, address);
}

void CommandList_VK::SetGraphicsRootShaderResourceView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_graphicsLayout, index, address);
}

void CommandList_VK::SetComputeRootUnorderedAccessView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_computeLayout, index, address);
}

void CommandList_VK::SetGraphicsRootUnorderedAccessView(uint32_t index, uint64_t address) const
{
	setRootAddress(m_state->m_graphicsLayout, index, address);
}

void CommandList_VK::IASetIndexBuffer(const IndexBufferView& view) const
{
	const auto buffer = view.pResource ? (VkBuffer)view.pResource->GetNativeHandle() : VK_NULL_HANDLE;
	assert(buffer != VK_NULL_HANDLE);

	const auto size = view.ByteSize ? static_cast<VkDeviceSize>(view.ByteSize) : VK_WHOLE_SIZE;
	if (m_state->m_bindIndexBuffer2)
		m_state->m_bindIndexBuffer2(m_state->m_commandBuffer, buffer, view.ByteOffset, size, GetVKIndexType(view.Format));
	else vkCmdBindIndexBuffer(m_state->m_commandBuffer, buffer, view.ByteOffset, GetVKIndexType(view.Format));
}

void CommandList_VK::IASetVertexBuffers(uint32_t startSlot, uint32_t numViews, const VertexBufferView* pViews) const
{
	assert(numViews <= MaxVertexBufferSlotCount);
	if (!numViews) return;

	VkBuffer buffers[MaxVertexBufferSlotCount];
	VkDeviceSize offsets[MaxVertexBufferSlotCount];
	VkDeviceSize sizes[MaxVertexBufferSlotCount];
	VkDeviceSize strides[MaxVertexBufferSlotCount];
	if (!pViews)
	{
		for (auto i = 0u; i < numViews; ++i)
		{
			buffers[i] = VK_NULL_HANDLE;
			offsets[i] = 0;
			sizes[i] = 0;
			strides[i] = 0;
		}
	}
	else
	{
		for (auto i = 0u; i < numViews; ++i)
		{
			const auto& view = pViews[i];
			buffers[i] = view.pResource ? (VkBuffer)view.pResource->GetNativeHandle() : VK_NULL_HANDLE;
			assert(buffers[i] != VK_NULL_HANDLE);
			offsets[i] = view.ByteOffset;
			sizes[i] = view.ByteSize;
			strides[i] = view.ByteStride;
		}
	}

	const auto dynamicStride = m_state->m_bindVertexBuffers2 && (!m_state->m_pipeline ||
		m_state->m_pipeline->BindPoint != VK_PIPELINE_BIND_POINT_GRAPHICS || m_state->m_pipeline->DynamicVertexStride);
	if (dynamicStride)
	{
		m_state->m_bindVertexBuffers2(m_state->m_commandBuffer, startSlot, numViews, buffers, offsets, sizes, strides);
		m_state->m_vertexStrideBound = true;
	}
	else vkCmdBindVertexBuffers(m_state->m_commandBuffer, startSlot, numViews, buffers, offsets);
}

void CommandList_VK::SOSetTargets(uint32_t startSlot, uint32_t numViews, const StreamOutBufferView* pViews) const
{
	assert(numViews == 0 || pViews);
	assert(startSlot <= MaxStreamOutCount && startSlot + numViews <= MaxStreamOutCount);
	const auto transformFeedback = m_pDevice && m_pDevice->HasTransformFeedback();
	assert(transformFeedback);
	if (!transformFeedback) return;

	const auto resumePredication = m_state->m_xfbActive && m_state->m_predicationActive;
	if (m_state->m_xfbActive)
	{
		endPredication();
		endTransformFeedback();
	}

	for (auto i = 0u; i < numViews; ++i)
	{
		const auto slot = startSlot + i;
		const auto& view = pViews[i];
		const auto resource = AsVK(view.pResource);
		if (!resource || !view.ByteSize)
		{
			m_state->m_soBuffers[slot] = VK_NULL_HANDLE;
			m_state->m_soOffsets[slot] = 0;
			m_state->m_soSizes[slot] = 0;
			m_state->m_soCounters[slot] = VK_NULL_HANDLE;
			m_state->m_soCounterOffsets[slot] = 0;
			continue;
		}

		assert(resource->GetBuffer() != VK_NULL_HANDLE);
		assert((view.ByteOffset & 3) == 0);
		const auto counter = AsVK(view.pBufferFilledSize);
		assert(counter && counter->GetBuffer() != VK_NULL_HANDLE);
		assert((view.BufferFilledSizeByteOffset & 3) == 0);
		if (resource->GetBuffer() == VK_NULL_HANDLE || !counter || counter->GetBuffer() == VK_NULL_HANDLE)
		{
			m_state->m_soBuffers[slot] = VK_NULL_HANDLE;
			m_state->m_soOffsets[slot] = 0;
			m_state->m_soSizes[slot] = 0;
			m_state->m_soCounters[slot] = VK_NULL_HANDLE;
			m_state->m_soCounterOffsets[slot] = 0;
			continue;
		}
		m_state->m_soBuffers[slot] = resource->GetBuffer();
		m_state->m_soOffsets[slot] = view.ByteOffset;
		m_state->m_soSizes[slot] = view.ByteSize;
		m_state->m_soCounters[slot] = counter ? counter->GetBuffer() : VK_NULL_HANDLE;
		m_state->m_soCounterOffsets[slot] = view.BufferFilledSizeByteOffset;
	}

	if (m_state->m_renderingBegun) beginTransformFeedback();
	if (resumePredication) beginPredication();
}

void CommandList_VK::OMSetRenderTargets(uint32_t numRenderTargetDescriptors,
	const Descriptor* pRenderTargetViews, const Descriptor* pDepthStencilView) const
{
	assert(numRenderTargetDescriptors <= MaxRenderTargetCount);
	assert(numRenderTargetDescriptors == 0 || pRenderTargetViews);
	if (sameRenderTargets(numRenderTargetDescriptors, pRenderTargetViews, pDepthStencilView)) return;

	if (!m_state->m_renderingBegun && hasPendingClear())
	{
		beginRendering();
		endRendering();
	}
	else endRendering();

	m_state->m_colorCount = numRenderTargetDescriptors;
	m_state->m_hasDepth = false;
	for (auto i = 0u; i < numRenderTargetDescriptors; ++i)
	{
		const auto pView = static_cast<const ResourceView_VK*>(pRenderTargetViews[i]);
		assert(pView && pView->Type == ResourceViewType::RTV);
		loadAttachment(m_state->m_colors[i], pView);
		m_state->m_renderWidth = (max)(m_state->m_renderWidth, m_state->m_colors[i].Width);
		m_state->m_renderHeight = (max)(m_state->m_renderHeight, m_state->m_colors[i].Height);
	}

	if (pDepthStencilView && *pDepthStencilView)
	{
		const auto pView = static_cast<const ResourceView_VK*>(*pDepthStencilView);
		assert(pView->Type == ResourceViewType::DSV);
		m_state->m_hasDepth = true;
		loadAttachment(m_state->m_depth, pView);
		m_state->m_renderWidth = (max)(m_state->m_renderWidth, m_state->m_depth.Width);
		m_state->m_renderHeight = (max)(m_state->m_renderHeight, m_state->m_depth.Height);
	}
}

void CommandList_VK::ClearDepthStencilView(ClearFlag clearFlags, float depth, uint8_t stencil,
	uint32_t numRects, const RectRange* pRects)
{
	if (!m_state->m_hasDepth) return;

	if (!numRects && !m_state->m_renderingBegun && m_state->m_predicateBuffer == VK_NULL_HANDLE)
	{
		if ((clearFlags & ClearFlag::DEPTH) != ClearFlag::NONE)
		{
			m_state->m_depth.PendingClear |= PENDING_CLEAR_DEPTH;
			m_state->m_depth.Rendering.clearValue.depthStencil.depth = depth;
		}
		if ((clearFlags & ClearFlag::STENCIL) != ClearFlag::NONE)
		{
			m_state->m_depth.PendingClear |= PENDING_CLEAR_STENCIL;
			m_state->m_depth.Rendering.clearValue.depthStencil.stencil = stencil;
		}

		return;
	}

	if (m_state->m_type == CommandListType::DIRECT) beginRendering();
	assert(m_state->m_renderingBegun);
	clearDepth(m_state->m_depth, clearFlags, depth, stencil, numRects, pRects);
}

void CommandList_VK::ClearDepthStencilView(const Descriptor& depthStencilView, ClearFlag clearFlags, float depth,
	uint8_t stencil, uint32_t numRects, const RectRange* pRects)
{
	if (!depthStencilView)
	{
		ClearDepthStencilView(clearFlags, depth, stencil, numRects, pRects);

		return;
	}

	const auto pView = static_cast<const ResourceView_VK*>(depthStencilView);
	if (m_state->m_hasDepth && pView->Target.Rendering.imageView == m_state->m_depth.Rendering.imageView)
	{
		ClearDepthStencilView(clearFlags, depth, stencil, numRects, pRects);

		return;
	}

	RenderAttachment attachment = {};
	loadAttachment(attachment, pView);

	const auto image = attachment.Resource ? attachment.Resource->GetImage() : VK_NULL_HANDLE;
	if (!numRects && !imageBound(image))
	{
		DeferredClear clear = {};
		clear.Attachment = attachment;
		clear.Depth = true;
		clear.Flags = clearFlags;
		clear.DepthValue = depth;
		clear.Stencil = stencil;
		m_state->m_deferredClears.push_back(clear);

		return;
	}

	const auto resumePass = m_state->m_renderingBegun;
	endRendering();
	beginPredication();
	clearOutside(attachment, true, clearFlags, depth, stencil, nullptr, numRects, pRects);
	if (resumePass) beginRendering();
}

void CommandList_VK::ClearRenderTargetView(const float colorRGBA[4], uint8_t renderTargetViewIndex,
	uint32_t numRects, const RectRange* pRects)
{
	if (renderTargetViewIndex >= m_state->m_colorCount) return;

	if (!numRects && !m_state->m_renderingBegun && m_state->m_predicateBuffer == VK_NULL_HANDLE)
	{
		auto& attachment = m_state->m_colors[renderTargetViewIndex];
		attachment.PendingClear |= PENDING_CLEAR_COLOR;
		memcpy(attachment.Rendering.clearValue.color.float32, colorRGBA, sizeof(float) * 4);

		return;
	}

	if (m_state->m_type == CommandListType::DIRECT) beginRendering();
	assert(m_state->m_renderingBegun);
	clearColor(renderTargetViewIndex, colorRGBA, numRects, pRects);
}

void CommandList_VK::ClearRenderTargetView(const Descriptor& renderTargetView, const float colorRGBA[4],
	uint32_t numRects, const RectRange* pRects)
{
	assert(renderTargetView);
	const auto pView = static_cast<const ResourceView_VK*>(renderTargetView);
	for (auto i = 0u; i < m_state->m_colorCount; ++i)
	{
		if (m_state->m_colors[i].Rendering.imageView == pView->Target.Rendering.imageView)
		{
			ClearRenderTargetView(colorRGBA, static_cast<uint8_t>(i), numRects, pRects);

			return;
		}
	}

	RenderAttachment attachment = {};
	loadAttachment(attachment, pView);

	const auto image = attachment.Resource ? attachment.Resource->GetImage() : VK_NULL_HANDLE;
	if (!numRects && !imageBound(image))
	{
		DeferredClear clear = {};
		clear.Attachment = attachment;
		clear.Depth = false;
		memcpy(clear.Color, colorRGBA, sizeof(float) * 4);
		m_state->m_deferredClears.push_back(clear);

		return;
	}

	const auto resumePass = m_state->m_renderingBegun;
	endRendering();
	beginPredication();
	clearOutside(attachment, false, ClearFlag::NONE, 0.0f, 0, colorRGBA, numRects, pRects);
	if (resumePass) beginRendering();
}

void CommandList_VK::ClearUnorderedAccessViewUint(const DescriptorTable& descriptorTable, const Descriptor& descriptor,
	const uint32_t values[4], uint32_t numRects, const RectRange* pRects)
{
	(void)descriptorTable;
	(void)pRects;
	VkClearColorValue color = {};
	memcpy(color.uint32, values, sizeof(uint32_t) * 4);
	clearUnorderedAccessView(descriptor, color, numRects);
}

void CommandList_VK::ClearUnorderedAccessViewFloat(const DescriptorTable& descriptorTable, const Descriptor& descriptor,
	const float values[4], uint32_t numRects, const RectRange* pRects)
{
	(void)descriptorTable;
	(void)pRects;
	VkClearColorValue color = {};
	memcpy(color.float32, values, sizeof(float) * 4);
	clearUnorderedAccessView(descriptor, color, numRects);
}

void CommandList_VK::DiscardResource(Resource* pResource, uint32_t numRects, const RectRange* pRects,
	uint32_t firstSubresource, uint32_t numSubresources)
{
	assert(pResource);
	assert(numRects == 0 && "DiscardResource rectangles are not supported on Vulkan");
	(void)pRects;
	auto pVkResource = AsVK(pResource);
	assert(pVkResource);
	assert(pVkResource->IsImage() && "DiscardResource buffers are not supported on Vulkan");
	pVkResource->Discard(firstSubresource, numSubresources);
	if (imageBound(pVkResource->GetImage()))
	{
		// End the pass so the next Barrier/OMSet can apply UNDEFINED/DONT_CARE.
		// Do not beginRendering here - that would restart the previous attachments.
		endRendering();
	}

	for (auto i = 0u; i < m_state->m_colorCount; ++i)
		if (m_state->m_colors[i].Resource == pVkResource) m_state->m_colors[i].PendingClear = 0;
	if (m_state->m_depth.Resource == pVkResource) m_state->m_depth.PendingClear = 0;
}

void CommandList_VK::BeginQuery(const QueryHeap& queryHeap, QueryType type, uint32_t index) const
{
	if (type == QueryType::TIMESTAMP) return;

	if (IsStreamOutQuery(type))
	{
		assert(m_pDevice && m_pDevice->HasTransformFeedback());
		const auto stream = StreamOutIndex(type);
		const auto geometryStreams = m_pDevice->HasGeometryStreams();
		if (stream && !geometryStreams)
		{
			assert(geometryStreams);

			return;
		}
		const auto begin = m_pDevice->GetExtProcs().BeginQueryIndexed;
		assert(begin);
		if (!begin) return;
		begin(m_state->m_commandBuffer, (VkQueryPool)queryHeap, index, 0, stream);

		return;
	}

	const auto flags = type == QueryType::OCCLUSION ? VK_QUERY_CONTROL_PRECISE_BIT : 0u;
	vkCmdBeginQuery(m_state->m_commandBuffer, (VkQueryPool)queryHeap, index, flags);
}

void CommandList_VK::EndQuery(const QueryHeap& queryHeap, QueryType type, uint32_t index) const
{
	if (type == QueryType::TIMESTAMP)
	{
		vkCmdWriteTimestamp2(m_state->m_commandBuffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, (VkQueryPool)queryHeap, index);

		return;
	}

	if (IsStreamOutQuery(type))
	{
		const auto end = m_pDevice->GetExtProcs().EndQueryIndexed;
		assert(end);
		if (!end) return;
		end(m_state->m_commandBuffer, (VkQueryPool)queryHeap, index, StreamOutIndex(type));

		return;
	}

	vkCmdEndQuery(m_state->m_commandBuffer, (VkQueryPool)queryHeap, index);
}

void CommandList_VK::ResolveQueryData(const QueryHeap& queryHeap, QueryType type, uint32_t startIndex,
	uint32_t numQueries, const Resource* pDstBuffer, uint64_t alignedDstBufferOffset) const
{
	assert(pDstBuffer);
	recordOutside();
	const auto stride = IsStreamOutQuery(type) ? sizeof(uint64_t) * 2 : sizeof(uint64_t);
	vkCmdCopyQueryPoolResults(m_state->m_commandBuffer, (VkQueryPool)queryHeap, startIndex, numQueries,
		(VkBuffer)pDstBuffer->GetNativeHandle(), alignedDstBufferOffset, stride,
		VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
}

void CommandList_VK::SetPredication(const Resource* pBuffer, uint64_t alignedBufferOffset, bool opEqualZero) const
{
	endPredication();
	m_state->m_predicateBuffer = VK_NULL_HANDLE;
	if (!pBuffer) return;

	const auto conditionalRendering = m_pDevice && m_pDevice->HasConditionalRendering();
	assert(conditionalRendering);
	if (!conditionalRendering) return;
	assert((alignedBufferOffset % 4) == 0);
	const auto buffer = pBuffer ? (VkBuffer)pBuffer->GetNativeHandle() : VK_NULL_HANDLE;
	assert(buffer != VK_NULL_HANDLE);
	m_state->m_predicateBuffer = buffer;
	m_state->m_predicateOffset = alignedBufferOffset;
	m_state->m_predicateEqualZero = opEqualZero;
	beginPredication();
}

void CommandList_VK::SetMarker(uint32_t metaData, const void* pData, uint32_t size) const
{
	(void)metaData;
	if (!m_state->m_insertLabel) return;

	char stack[256];
	VkDebugUtilsLabelEXT label = {};
	label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
	label.pLabelName = DebugLabel(pData, size, stack, static_cast<uint32_t>(sizeof(stack)));
	m_state->m_insertLabel(m_state->m_commandBuffer, &label);
}

void CommandList_VK::BeginEvent(uint32_t metaData, const void* pData, uint32_t size) const
{
	(void)metaData;
	if (!m_state->m_beginLabel) return;

	char stack[256];
	VkDebugUtilsLabelEXT label = {};
	label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
	label.pLabelName = DebugLabel(pData, size, stack, static_cast<uint32_t>(sizeof(stack)));
	m_state->m_beginLabel(m_state->m_commandBuffer, &label);
}

void CommandList_VK::EndEvent() const
{
	if (m_state->m_endLabel) m_state->m_endLabel(m_state->m_commandBuffer);
}

void CommandList_VK::ExecuteIndirect(CommandLayout* pCommandlayout, uint32_t maxCommandCount,
	const Resource* pArgumentBuffer, uint64_t argumentBufferOffset,
	const Resource* pCountBuffer, uint64_t countBufferOffset) const
{
	assert(m_pDevice);
	assert(pArgumentBuffer);
	if (!m_pDevice) return;
	const auto& ext = m_pDevice->GetExtProcs();
	const auto deviceGeneratedCommands = m_pDevice->HasDeviceGeneratedCommands();
	const auto layout = AsVK(pCommandlayout);
	assert(layout);
	if (!layout->IsTraceRaysOnly())
	{
		assert(deviceGeneratedCommands);
		if (!deviceGeneratedCommands) return;
	}
	if (!maxCommandCount) return;
	if (layout->IsDispatch() || layout->IsTraceRays())
	{
		recordOutside();
		flushPush(false);
	}
	else
	{
		if (m_state->m_type == CommandListType::DIRECT) beginRendering();
		flushPush(true);
	}

	if (layout->IsTraceRays())
	{
		const auto traceRaysIndirect2 = m_pDevice->HasRayTracingPipelineTraceRaysIndirect2();
		assert(traceRaysIndirect2);
		assert(m_state->m_pipeline && m_state->m_pipeline->BindPoint == VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR);
		if (!traceRaysIndirect2 || !m_state->m_pipeline ||
			m_state->m_pipeline->BindPoint != VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR)
			return;

		// vkd3d-proton emits one vkCmdTraceRaysIndirect2KHR when the signature has no state changes.
		// Repeat it for MaxCommandCount. A count buffer still needs the DGC sequence count.
		if (layout->IsTraceRaysOnly() && !pCountBuffer)
		{
			const auto trace = ext.TraceRaysIndirect2;
			assert(trace);
			if (!trace) return;
			auto address = pArgumentBuffer->GetVirtualAddress(static_cast<int>(argumentBufferOffset));
			const auto stride = static_cast<VkDeviceAddress>((max)(layout->GetByteStride(), 1u));
			for (auto i = 0u; i < maxCommandCount; ++i)
			{
				trace(m_state->m_commandBuffer, address);
				address += stride;
			}

			return;
		}

		if (layout->GetLayout() == VK_NULL_HANDLE)
		{
			assert(!"Indirect ray dispatch with a count buffer needs device generated command ray stages");
			return;
		}
	}
	const auto pipeline = m_state->m_pipeline ? m_state->m_pipeline->Handle : VK_NULL_HANDLE;
	const auto commandsLayout = layout->GetLayout();
	auto bytes = m_state->m_preprocessRequired;
	if (m_state->m_preprocessLayout != commandsLayout || m_state->m_preprocessPipeline != pipeline || m_state->m_preprocessSequences != maxCommandCount)
	{
		VkGeneratedCommandsPipelineInfoEXT pipelineInfo = {};
		pipelineInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT;
		pipelineInfo.pipeline = pipeline;
		VkGeneratedCommandsMemoryRequirementsInfoEXT requirementsInfo = {};
		requirementsInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_MEMORY_REQUIREMENTS_INFO_EXT;
		requirementsInfo.pNext = pipeline ? &pipelineInfo : nullptr;
		requirementsInfo.indirectCommandsLayout = commandsLayout;
		requirementsInfo.maxSequenceCount = maxCommandCount;
		VkMemoryRequirements2 requirements = {};
		requirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
		ext.GetGeneratedCommandsMemoryRequirements(m_pDevice->GetDevice(), &requirementsInfo, &requirements);
		m_state->m_preprocessLayout = commandsLayout;
		m_state->m_preprocessPipeline = pipeline;
		m_state->m_preprocessSequences = maxCommandCount;
		m_state->m_preprocessRequired = requirements.memoryRequirements.size;
		bytes = m_state->m_preprocessRequired;
	}
	if (bytes) ensurePreprocess(bytes);

	VkGeneratedCommandsPipelineInfoEXT pipelineInfo = {};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT;
	pipelineInfo.pipeline = m_state->m_pipeline ? m_state->m_pipeline->Handle : VK_NULL_HANDLE;

	VkGeneratedCommandsInfoEXT info = {};
	info.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_INFO_EXT;
	info.pNext = pipelineInfo.pipeline ? &pipelineInfo : nullptr;
	info.shaderStages = layout->GetShaderStages();
	info.indirectCommandsLayout = layout->GetLayout();
	info.indirectAddress = pArgumentBuffer->GetVirtualAddress(static_cast<int>(argumentBufferOffset));
	info.indirectAddressSize = static_cast<VkDeviceSize>(maxCommandCount) * (max)(layout->GetByteStride(), 1u);
	info.preprocessAddress = bytes ? m_state->m_preprocessAddress : 0;
	info.preprocessSize = bytes ? m_state->m_preprocessSize : 0;
	info.maxSequenceCount = maxCommandCount;
	if (pCountBuffer) info.sequenceCountAddress = pCountBuffer->GetVirtualAddress(static_cast<int>(countBufferOffset));
	info.maxDrawCount = maxCommandCount;
	ext.PreprocessGeneratedCommands(m_state->m_commandBuffer, &info, m_state->m_commandBuffer);
	ext.ExecuteGeneratedCommands(m_state->m_commandBuffer, VK_TRUE, &info);
}

void CommandList_VK::Create(void* pNativeHandle, Device* pDevice)
{
	if (m_state.use_count() > 1) m_state = make_shared<State>();
	else if (m_state->m_ownsCommandBuffer && m_pDevice)
	{
		const auto device = m_pDevice->GetDevice();
		for (const auto& entry : m_state->m_poolBuffers)
			if (entry.Buffer != VK_NULL_HANDLE) vkFreeCommandBuffers(device, entry.Pool, 1, &entry.Buffer);
		m_state->m_poolBuffers.clear();
	}
	m_pDevice = AsVK(pDevice);
	m_state->m_pDevice = m_pDevice;
	assert(m_pDevice);

	m_state->m_commandBuffer = static_cast<VkCommandBuffer>(pNativeHandle);
	m_state->m_ownsCommandBuffer = false;
}

void CommandList_VK::Attach(const CommandList_VK& source)
{
	if (this == &source) return;

	m_state = source.m_state;
	m_pDevice = source.m_pDevice;
}

void* CommandList_VK::GetNativeHandle()
{
	return m_state->m_commandBuffer;
}

void* CommandList_VK::GetDeviceNativeHandle() const
{
	return m_pDevice->GetDevice();
}

void* CommandList_VK::GetBackend()
{
	return this;
}

void* CommandList_VK::GetUltimateBackend()
{
	return nullptr;
}

Device* CommandList_VK::GetDevice() const
{
	return m_pDevice;
}

VkCommandBuffer CommandList_VK::GetCommandBuffer() const
{
	return m_state->m_commandBuffer;
}

void CommandList_VK::CopyBufferToImage(Resource* pDst, uint32_t dstSubresource, Resource* pSrc,
	uint64_t srcOffset, uint32_t bufferRowLength, uint32_t bufferImageHeight) const
{
	recordOutside();
	const auto pDstResource = AsVK(pDst);
	const auto pSrcResource = AsVK(pSrc);
	uint32_t mip = 0, layer = 0, depth = 1, plane = 0;
	DecodeSubresource(pDstResource, dstSubresource, mip, layer, depth, plane);

	VkBufferImageCopy region = {};
	region.bufferOffset = srcOffset;
	region.bufferRowLength = bufferRowLength;
	region.bufferImageHeight = bufferImageHeight;
	region.imageSubresource.aspectMask = CopyPlaneAspect(pDstResource->GetVkFormat(), plane);
	region.imageSubresource.mipLevel = mip;
	region.imageSubresource.baseArrayLayer = layer;
	region.imageSubresource.layerCount = 1;
	region.imageExtent = MipExtent(pDstResource, mip, depth);
	vkCmdCopyBufferToImage(m_state->m_commandBuffer, pSrcResource->GetBuffer(), pDstResource->GetImage(),
		pDstResource->ImageLayout(ResourceState::COPY_DEST), 1, &region);
}

void CommandList_VK::CopyImageToBuffer(Resource* pSrc, uint32_t mipLevel, uint32_t arrayLayer, Resource* pDst,
	uint64_t dstOffset, uint32_t bufferRowLength, uint32_t bufferImageHeight, VkImageAspectFlags aspect) const
{
	recordOutside();
	const auto pSrcResource = AsVK(pSrc);
	const auto pDstResource = AsVK(pDst);
	const auto depth = pSrcResource->Is3D() ? (max)(pSrcResource->GetDepthOrArray() >> mipLevel, 1u) : 1u;

	VkBufferImageCopy region = {};
	region.bufferOffset = dstOffset;
	region.bufferRowLength = bufferRowLength;
	region.bufferImageHeight = bufferImageHeight;
	region.imageSubresource.aspectMask = aspect;
	region.imageSubresource.mipLevel = mipLevel;
	region.imageSubresource.baseArrayLayer = arrayLayer;
	region.imageSubresource.layerCount = 1;
	region.imageExtent = MipExtent(pSrcResource, mipLevel, depth);
	vkCmdCopyImageToBuffer(m_state->m_commandBuffer, pSrcResource->GetImage(), pSrcResource->ImageLayout(ResourceState::COPY_SOURCE),
		pDstResource->GetBuffer(), 1, &region);
}

void CommandList_VK::resetState() const
{
	m_state->m_predicateBuffer = VK_NULL_HANDLE;
	m_state->m_predicateOffset = 0;
	m_state->m_predicateEqualZero = false;
	m_state->m_predicationActive = false;
	m_state->m_renderingBegun = false;
	m_state->m_vertexStrideBound = false;
	m_state->m_hasDepth = false;
	m_state->m_colorCount = 0;
	m_state->m_depth = {};
	m_state->m_graphicsLayout = nullptr;
	m_state->m_computeLayout = nullptr;
	m_state->m_pipeline = nullptr;
	m_state->m_resourceHeap = nullptr;
	m_state->m_samplerHeap = nullptr;
	m_state->m_graphicsPushDirty = 0;
	m_state->m_computePushDirty = 0;
	m_state->m_graphicsPushResync = true;
	m_state->m_computePushResync = true;
	memset(m_state->m_graphicsPushData, 0, sizeof(m_state->m_graphicsPushData));
	memset(m_state->m_computePushData, 0, sizeof(m_state->m_computePushData));
	m_state->m_renderWidth = 1;
	m_state->m_renderHeight = 1;
	m_state->m_deferredClears.clear();
	m_state->m_xfbActive = 0;
	for (auto i = 0u; i < MaxStreamOutCount; ++i)
	{
		m_state->m_soBuffers[i] = VK_NULL_HANDLE;
		m_state->m_soOffsets[i] = 0;
		m_state->m_soSizes[i] = 0;
		m_state->m_soCounters[i] = VK_NULL_HANDLE;
		m_state->m_soCounterOffsets[i] = 0;
	}
	if ((m_state->m_type == CommandListType::DIRECT || m_state->m_type == CommandListType::BUNDLE) &&
		m_pDevice && m_pDevice->HasSampleLocations())
		m_pDevice->GetExtProcs().SetSampleLocationsEnable(m_state->m_commandBuffer, VK_FALSE);
}

void CommandList_VK::endPredication() const
{
	if (!m_state->m_predicationActive) return;

	const auto end = m_pDevice->GetExtProcs().EndConditionalRendering;
	assert(end);
	end(m_state->m_commandBuffer);
	m_state->m_predicationActive = false;
}

void CommandList_VK::beginPredication() const
{
	if (m_state->m_predicateBuffer == VK_NULL_HANDLE || m_state->m_predicationActive) return;

	const auto begin = m_pDevice->GetExtProcs().BeginConditionalRendering;
	assert(begin);
	VkConditionalRenderingBeginInfoEXT info = {};
	info.sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT;
	info.buffer = m_state->m_predicateBuffer;
	info.offset = m_state->m_predicateOffset;
	info.flags = m_state->m_predicateEqualZero ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0;
	begin(m_state->m_commandBuffer, &info);
	m_state->m_predicationActive = true;
}

void CommandList_VK::endRendering() const
{
	if (!m_state->m_renderingBegun) return;

	// Conditional rendering must sit entirely inside or entirely outside the pass.
	// Leave it off here. The next draw or copy turns it back on, so a barrier or
	// render-target rebind does not open an extra predication segment.
	endPredication();
	endTransformFeedback();
	assert(m_state->m_endRendering);
	m_state->m_endRendering(m_state->m_commandBuffer);
	m_state->m_renderingBegun = false;
}

bool CommandList_VK::sameRenderTargets(uint32_t numRenderTargetDescriptors, const Descriptor* pRenderTargetViews,
	const Descriptor* pDepthStencilView) const
{
	if (m_state->m_colorCount != numRenderTargetDescriptors) return false;

	for (auto i = 0u; i < numRenderTargetDescriptors; ++i)
	{
		const auto pView = static_cast<const ResourceView_VK*>(pRenderTargetViews[i]);
		if (!pView || m_state->m_colors[i].Rendering.imageView != pView->Target.Rendering.imageView) return false;
	}

	const auto pDepth = pDepthStencilView && *pDepthStencilView ?
		static_cast<const ResourceView_VK*>(*pDepthStencilView) : nullptr;
	if (!pDepth) return !m_state->m_hasDepth;

	return m_state->m_hasDepth && m_state->m_depth.Rendering.imageView == pDepth->Target.Rendering.imageView;
}

bool CommandList_VK::hasPendingClear() const
{
	for (auto i = 0u; i < m_state->m_colorCount; ++i)
		if (m_state->m_colors[i].PendingClear) return true;

	return m_state->m_hasDepth && m_state->m_depth.PendingClear;
}

void CommandList_VK::ensureVertexBindingStride() const
{
	if (!m_state->m_bindVertexBuffers2 || m_state->m_vertexStrideBound || !m_state->m_pipeline || !m_state->m_pipeline->DynamicVertexStride) return;

	VkBuffer buffer = VK_NULL_HANDLE;
	VkDeviceSize zero = 0;
	m_state->m_bindVertexBuffers2(m_state->m_commandBuffer, 0, 1, &buffer, &zero, &zero, &zero);
	m_state->m_vertexStrideBound = true;
}

void CommandList_VK::transitionUndefinedAttachment(const RenderAttachment& attachment, bool depth) const
{
	const auto resource = attachment.Resource;
	if (!resource || !attachment.Rendering.imageView || !resource->IsUndefinedLayout(attachment.Subresource)) return;

	VkImageMemoryBarrier2 image = {};
	image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
	image.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
	image.srcAccessMask = VK_ACCESS_2_NONE;
	image.dstStageMask = depth ?
		(VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT) :
		VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
	image.dstAccessMask = depth ?
		(VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT) :
		(VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
	image.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	image.newLayout = attachment.Rendering.imageLayout;
	image.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	image.image = resource->GetImage();
	image.subresourceRange.aspectMask = GetVKImageAspect(GetFormatFromVK(resource->GetVkFormat()));
	image.subresourceRange.baseMipLevel = attachment.BaseMip;
	image.subresourceRange.levelCount = attachment.MipCount ? attachment.MipCount : 1u;
	image.subresourceRange.baseArrayLayer = attachment.BaseLayer;
	image.subresourceRange.layerCount = attachment.Layers ? attachment.Layers : 1u;

	vector<VkImageMemoryBarrier2> images;
	resource->AppendImageBarrier(image, images);
	if (images.empty()) return;

	VkMemoryBarrier2 memory = {};
	memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	vector<VkBufferMemoryBarrier2> buffers;
	submitBarrierBatch(memory, buffers, images);
}

void CommandList_VK::beginRendering() const
{
	if (m_state->m_renderingBegun) return;

	for (auto i = 0u; i < m_state->m_colorCount; ++i) transitionUndefinedAttachment(m_state->m_colors[i], false);
	if (m_state->m_hasDepth) transitionUndefinedAttachment(m_state->m_depth, true);

	DeferredClear matched[MaxRenderTargetCount + 1];
	auto matchedCount = 0u;
	auto pending = 0u;
	for (auto i = 0u; i < m_state->m_deferredClears.size(); ++i)
	{
		const auto& clear = m_state->m_deferredClears[i];
		auto hit = false;
		if (!clear.Depth)
		{
			for (auto color = 0u; color < m_state->m_colorCount; ++color)
				hit = hit || m_state->m_colors[color].Rendering.imageView == clear.Attachment.Rendering.imageView;
		}
		else hit = m_state->m_hasDepth && m_state->m_depth.Rendering.imageView == clear.Attachment.Rendering.imageView;

		if (hit && matchedCount < MaxRenderTargetCount + 1) matched[matchedCount++] = clear;
		else m_state->m_deferredClears[pending++] = clear;
	}
	m_state->m_deferredClears.resize(pending);
	flushDeferredClears();

	endPredication();

	VkRenderingAttachmentInfo colors[MaxRenderTargetCount];
	for (auto i = 0u; i < m_state->m_colorCount; ++i)
	{
		colors[i] = m_state->m_colors[i].Rendering;
		colors[i].loadOp = attachmentLoadOp(m_state->m_colors[i]);
		if (m_state->m_colors[i].PendingClear)
		{
			colors[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			colors[i].clearValue = m_state->m_colors[i].Rendering.clearValue;
			m_state->m_colors[i].PendingClear = 0;
		}
	}

	VkRenderingAttachmentInfo depth = m_state->m_depth.Rendering;
	VkRenderingAttachmentInfo stencil = m_state->m_depth.Rendering;
	depth.loadOp = m_state->m_hasDepth ? attachmentLoadOp(m_state->m_depth) : VK_ATTACHMENT_LOAD_OP_LOAD;
	stencil.loadOp = depth.loadOp;
	if (m_state->m_hasDepth && (m_state->m_depth.PendingClear & PENDING_CLEAR_DEPTH))
		depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	if (m_state->m_hasDepth && (m_state->m_depth.PendingClear & PENDING_CLEAR_STENCIL))
		stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;

	// Read-only DSV: keep LOAD for tests, skip STORE (avoids pointless depth write traffic).
	if (m_state->m_hasDepth && m_state->m_depth.ReadOnly)
	{
		depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
		stencil.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
	}
	if (m_state->m_hasDepth) m_state->m_depth.PendingClear = 0;
	const auto splitStencil = m_state->m_hasDepth && m_state->m_depth.HasStencil && depth.loadOp != stencil.loadOp;

	auto width = m_state->m_renderWidth;
	auto height = m_state->m_renderHeight;
	auto layers = 1u;
	if (m_state->m_colorCount)
	{
		width = m_state->m_colors[0].Width;
		height = m_state->m_colors[0].Height;
		layers = m_state->m_colors[0].Layers;
	}
	else if (m_state->m_hasDepth)
	{
		width = m_state->m_depth.Width;
		height = m_state->m_depth.Height;
		layers = m_state->m_depth.Layers;
	}

	VkRenderingInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	info.renderArea.extent = { width ? width : 1u, height ? height : 1u };
	info.layerCount = layers ? layers : 1u;
	info.colorAttachmentCount = m_state->m_colorCount;
	info.pColorAttachments = m_state->m_colorCount ? colors : nullptr;
	info.pNext = renderingPNext();
	info.pDepthAttachment = m_state->m_hasDepth ? &depth : nullptr;
	info.pStencilAttachment = !m_state->m_hasDepth || !m_state->m_depth.HasStencil ? nullptr : splitStencil ? &stencil : &depth;
	assert(m_state->m_beginRendering);
	m_state->m_beginRendering(m_state->m_commandBuffer, &info);
	m_state->m_renderingBegun = true;
	beginTransformFeedback();
	beginPredication();
	for (auto i = 0u; i < matchedCount; ++i)
	{
		if (matched[i].Depth)
			clearDepth(m_state->m_depth, matched[i].Flags, matched[i].DepthValue, matched[i].Stencil, 0, nullptr);
		else
		{
			for (auto color = 0u; color < m_state->m_colorCount; ++color)
				if (m_state->m_colors[color].Rendering.imageView == matched[i].Attachment.Rendering.imageView)
					clearColor(color, matched[i].Color, 0, nullptr);
		}
	}
}

void CommandList_VK::beginTransformFeedback() const
{
	if (m_state->m_xfbActive || !m_state->m_renderingBegun || !m_state->m_pipeline || !m_state->m_pipeline->XfbBuffers) return;
	const auto transformFeedback = m_pDevice && m_pDevice->HasTransformFeedback();
	assert(transformFeedback);
	if (!transformFeedback) return;

	const auto count = (min)(m_state->m_pipeline->XfbBuffers, MaxStreamOutCount);
	VkBuffer buffers[MaxStreamOutCount];
	VkDeviceSize offsets[MaxStreamOutCount];
	VkDeviceSize sizes[MaxStreamOutCount];
	for (auto i = 0u; i < count; ++i)
	{
		if (m_state->m_soBuffers[i])
		{
			buffers[i] = m_state->m_soBuffers[i];
			offsets[i] = m_state->m_soOffsets[i];
			sizes[i] = m_state->m_soSizes[i];
		}
		else
		{
			if (!ensureNullTransformFeedback()) return;
			buffers[i] = m_state->m_nullXfb;
			offsets[i] = 0;
			sizes[i] = 4;
		}
	}

	const auto& ext = m_pDevice->GetExtProcs();
	ext.BindTransformFeedbackBuffers(m_state->m_commandBuffer, 0, count, buffers, offsets, sizes);
	ext.BeginTransformFeedback(m_state->m_commandBuffer, 0, count, m_state->m_soCounters, m_state->m_soCounterOffsets);
	m_state->m_xfbActive = count;
}

void CommandList_VK::endTransformFeedback() const
{
	if (!m_state->m_xfbActive) return;

	const auto count = m_state->m_xfbActive;
	m_state->m_xfbActive = 0;
	const auto& ext = m_pDevice->GetExtProcs();
	ext.EndTransformFeedback(m_state->m_commandBuffer, 0, count, m_state->m_soCounters, m_state->m_soCounterOffsets);

	VkMemoryBarrier2 barrier = {};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFORM_FEEDBACK_BIT_EXT;
	barrier.srcAccessMask = VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT;
	barrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFORM_FEEDBACK_BIT_EXT;
	barrier.dstAccessMask = VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT;
	VkDependencyInfo dependency = {};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	pipelineBarrier(dependency);
}

bool CommandList_VK::ensureNullTransformFeedback() const
{
	if (m_state->m_nullXfb != VK_NULL_HANDLE) return true;

	VkBufferCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	info.size = 4;
	info.usage = VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
	m_state->m_nullXfb = VK_NULL_HANDLE;
	const auto device = m_pDevice->GetDevice();
	const auto created = vkCreateBuffer(device, &info, nullptr, &m_state->m_nullXfb);
	if (created < 0)
	{
		cerr << "VkResult " << created << endl;
		m_state->m_nullXfb = VK_NULL_HANDLE;
		assert(created >= 0);

		return false;
	}

	VkMemoryRequirements requirements = {};
	vkGetBufferMemoryRequirements(device, m_state->m_nullXfb, &requirements);
	auto memoryType = m_pDevice->FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (memoryType == UINT32_MAX)
		memoryType = m_pDevice->FindMemoryType(requirements.memoryTypeBits, 0);
	if (memoryType == UINT32_MAX)
	{
		vkDestroyBuffer(device, m_state->m_nullXfb, nullptr);
		m_state->m_nullXfb = VK_NULL_HANDLE;
		assert(!"No memory type for a null transform-feedback buffer");

		return false;
	}

	VkMemoryAllocateInfo alloc = {};
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = requirements.size;
	alloc.memoryTypeIndex = memoryType;
	const auto allocated = vkAllocateMemory(device, &alloc, nullptr, &m_state->m_nullXfbMemory);
	if (allocated < 0)
	{
		cerr << "VkResult " << allocated << endl;
		vkDestroyBuffer(device, m_state->m_nullXfb, nullptr);
		m_state->m_nullXfb = VK_NULL_HANDLE;
		assert(allocated >= 0);

		return false;
	}

	const auto bound = vkBindBufferMemory(device, m_state->m_nullXfb, m_state->m_nullXfbMemory, 0);
	if (bound < 0)
	{
		cerr << "VkResult " << bound << endl;
		vkDestroyBuffer(device, m_state->m_nullXfb, nullptr);
		vkFreeMemory(device, m_state->m_nullXfbMemory, nullptr);
		m_state->m_nullXfb = VK_NULL_HANDLE;
		m_state->m_nullXfbMemory = VK_NULL_HANDLE;
		assert(bound >= 0);

		return false;
	}

	return true;
}

void CommandList_VK::recordOutside() const
{
	endRendering();
	flushDeferredClears();
	beginPredication();
}

const void* CommandList_VK::renderingPNext() const
{
	return nullptr;
}

void CommandList_VK::bindHeap(DescriptorHeap heap) const
{
	const auto pHeap = static_cast<DescriptorHeap_VK*>(heap);
	if (!pHeap) return;

	VkBindHeapInfoEXT info = {};
	info.sType = VK_STRUCTURE_TYPE_BIND_HEAP_INFO_EXT;
	info.heapRange.address = pHeap->GetAddress();
	info.heapRange.size = pHeap->GetSize();
	info.reservedRangeSize = pHeap->GetReservedSize();
	const auto& ext = m_pDevice->GetExtProcs();
	if (pHeap->GetType() == SAMPLER_HEAP)
	{
		ext.BindSamplerHeap(m_state->m_commandBuffer, &info);
		m_state->m_samplerHeap = heap;
	}
	else
	{
		ext.BindResourceHeap(m_state->m_commandBuffer, &info);
		m_state->m_resourceHeap = heap;
	}
}

void CommandList_VK::pushData(uint32_t offset, const void* pData, uint32_t size) const
{
	VkPushDataInfoEXT info = {};
	info.sType = VK_STRUCTURE_TYPE_PUSH_DATA_INFO_EXT;
	info.offset = offset;
	info.data.address = pData;
	info.data.size = size;
	m_pDevice->GetExtProcs().PushData(m_state->m_commandBuffer, &info);
}

void CommandList_VK::writePush(bool graphics, uint32_t rootIndex, uint32_t offset, const void* pData, uint32_t size) const
{
	assert(pData && size);
	assert(rootIndex < MaxRootParameters);
	assert(offset + size <= MaxPushDataBytes);
	auto* buffer = graphics ? m_state->m_graphicsPushData : m_state->m_computePushData;
	auto& dirty = graphics ? m_state->m_graphicsPushDirty : m_state->m_computePushDirty;
	const auto resync = graphics ? m_state->m_graphicsPushResync : m_state->m_computePushResync;

	// Skip unchanged data only when the current layout still owns the GPU push state.
	if (!resync && memcmp(buffer + offset, pData, size) == 0) return;
	memcpy(buffer + offset, pData, size);
	dirty |= 1ull << rootIndex;
}

void CommandList_VK::flushPush(bool graphics) const
{
	auto& dirty = graphics ? m_state->m_graphicsPushDirty : m_state->m_computePushDirty;
	auto& resync = graphics ? m_state->m_graphicsPushResync : m_state->m_computePushResync;
	if (!dirty) return;

	const auto* layout = graphics ? m_state->m_graphicsLayout : m_state->m_computeLayout;
	if (!layout)
	{
		dirty = 0;

		return;
	}

	const auto* buffer = graphics ? m_state->m_graphicsPushData : m_state->m_computePushData;
	const auto& roots = layout->RootParameters;
	const auto count = static_cast<uint32_t>(roots.size());
	assert(count <= MaxRootParameters);

	auto hasRange = false;
	auto rangeBegin = 0u;
	auto rangeEnd = 0u;
	for (auto i = 0u; i < count; ++i)
	{
		if ((dirty & (1ull << i)) == 0) continue;

		const auto begin = roots[i].PushByteOffset;
		const auto end = begin + roots[i].SizeInBytes;
		if (!hasRange)
		{
			rangeBegin = begin;
			rangeEnd = end;
			hasRange = true;
		}
		else if (begin <= rangeEnd)
		{
			rangeEnd = (max)(rangeEnd, end);
		}
		else
		{
			const auto alignedBegin = rangeBegin & ~3u;
			const auto alignedEnd = (rangeEnd + 3u) & ~3u;
			pushData(alignedBegin, buffer + alignedBegin, alignedEnd - alignedBegin);
			rangeBegin = begin;
			rangeEnd = end;
		}
	}
	if (hasRange)
	{
		const auto alignedBegin = rangeBegin & ~3u;
		const auto alignedEnd = (rangeEnd + 3u) & ~3u;
		pushData(alignedBegin, buffer + alignedBegin, alignedEnd - alignedBegin);
	}
	dirty = 0;
	resync = false;
}

void CommandList_VK::setDescriptorTable(const PipelineLayoutObject* pLayout, uint32_t index, uint32_t descriptorIndex) const
{
	assert(pLayout);
	assert(index < pLayout->RootParameters.size());
	const auto value = descriptorIndex;
	const auto graphics = pLayout == m_state->m_graphicsLayout;
	writePush(graphics, index, pLayout->RootParameters[index].PushByteOffset, &value, sizeof(value));
}

void CommandList_VK::setConstants(const PipelineLayoutObject* pLayout, uint32_t index, uint32_t num32BitValues,
	const void* pData, uint32_t destOffsetIn32BitValues) const
{
	assert(pLayout);
	assert(index < pLayout->RootParameters.size());
	const auto offset = pLayout->RootParameters[index].PushByteOffset + destOffsetIn32BitValues * static_cast<uint32_t>(sizeof(uint32_t));
	const auto graphics = pLayout == m_state->m_graphicsLayout;
	writePush(graphics, index, offset, pData, num32BitValues * static_cast<uint32_t>(sizeof(uint32_t)));
}

void CommandList_VK::setRootAddress(const PipelineLayoutObject* pLayout, uint32_t index, uint64_t address) const
{
	assert(pLayout);
	assert(index < pLayout->RootParameters.size());
	const auto graphics = pLayout == m_state->m_graphicsLayout;
	writePush(graphics, index, pLayout->RootParameters[index].PushByteOffset, &address, sizeof(address));
}

bool CommandList_VK::ensurePreprocess(VkDeviceSize size) const
{
	if (!size || (m_state->m_preprocessBuffer != VK_NULL_HANDLE && m_state->m_preprocessSize >= size)) return true;

	const auto device = m_pDevice->GetDevice();
	const auto allocate = m_state->m_preprocessSize ? (max)(size, m_state->m_preprocessSize * 2) : size;
	if (m_state->m_preprocessBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, m_state->m_preprocessBuffer, nullptr);
	if (m_state->m_preprocessMemory != VK_NULL_HANDLE) vkFreeMemory(device, m_state->m_preprocessMemory, nullptr);
	m_state->m_preprocessBuffer = VK_NULL_HANDLE;
	m_state->m_preprocessMemory = VK_NULL_HANDLE;

	VkBufferUsageFlags2CreateInfo usage = {};
	usage.sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO;
	usage.usage = VK_BUFFER_USAGE_2_PREPROCESS_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

	VkBufferCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	info.pNext = &usage;
	info.size = allocate;
	XUSG_VK_CHECK(vkCreateBuffer(device, &info, nullptr, &m_state->m_preprocessBuffer), cerr, false);

	VkMemoryRequirements requirements = {};
	vkGetBufferMemoryRequirements(device, m_state->m_preprocessBuffer, &requirements);
	VkMemoryAllocateFlagsInfo flags = {};
	flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
	flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
	VkMemoryAllocateInfo alloc = {};
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.pNext = &flags;
	alloc.allocationSize = requirements.size;
	alloc.memoryTypeIndex = m_pDevice->FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	XUSG_VK_CHECK(vkAllocateMemory(device, &alloc, nullptr, &m_state->m_preprocessMemory), cerr, false);
	XUSG_VK_CHECK(vkBindBufferMemory(device, m_state->m_preprocessBuffer, m_state->m_preprocessMemory, 0), cerr, false);

	VkBufferDeviceAddressInfo address = {};
	address.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	address.buffer = m_state->m_preprocessBuffer;
	m_state->m_preprocessAddress = vkGetBufferDeviceAddress(device, &address);
	m_state->m_preprocessSize = allocate;

	return true;
}

void CommandList_VK::clearColor(uint32_t attachment, const float color[4], uint32_t numRects, const RectRange* pRects) const
{
	VkClearAttachment clear = {};
	clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	clear.colorAttachment = attachment;
	memcpy(clear.clearValue.color.float32, color, sizeof(float) * 4);

	const auto rectCount = numRects ? numRects : 1u;
	if (m_state->m_clearRects.size() < rectCount) m_state->m_clearRects.resize(rectCount);
	if (!numRects)
	{
		m_state->m_clearRects[0].rect.offset = {};
		m_state->m_clearRects[0].rect.extent = { m_state->m_colors[attachment].Width, m_state->m_colors[attachment].Height };
		m_state->m_clearRects[0].baseArrayLayer = 0;
		m_state->m_clearRects[0].layerCount = m_state->m_colors[attachment].Layers;
	}
	else
	{
		for (auto i = 0u; i < numRects; ++i)
		{
			m_state->m_clearRects[i].rect.offset = { static_cast<int32_t>(pRects[i].Left), static_cast<int32_t>(pRects[i].Top) };
			m_state->m_clearRects[i].rect.extent.width = static_cast<uint32_t>(pRects[i].Right - pRects[i].Left);
			m_state->m_clearRects[i].rect.extent.height = static_cast<uint32_t>(pRects[i].Bottom - pRects[i].Top);
			m_state->m_clearRects[i].baseArrayLayer = 0;
			m_state->m_clearRects[i].layerCount = m_state->m_colors[attachment].Layers;
		}
	}

	vkCmdClearAttachments(m_state->m_commandBuffer, 1, &clear, rectCount, m_state->m_clearRects.data());
}

void CommandList_VK::clearOutside(const RenderAttachment& attachment, bool depth, ClearFlag flags, float depthValue,
	uint8_t stencil, const float color[4], uint32_t numRects, const RectRange* pRects) const
{
	assert(!m_state->m_renderingBegun);
	const auto restart = m_state->m_predicationActive;
	endPredication();

	VkRenderingAttachmentInfo renderingAttachment = attachment.Rendering;
	renderingAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	renderingAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

	VkRenderingInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	info.renderArea.extent = { attachment.Width ? attachment.Width : 1u, attachment.Height ? attachment.Height : 1u };
	info.layerCount = attachment.Layers ? attachment.Layers : 1u;
	if (!depth)
	{
		info.colorAttachmentCount = 1;
		info.pColorAttachments = &renderingAttachment;
	}
	else
	{
		info.pDepthAttachment = (flags & ClearFlag::DEPTH) != ClearFlag::NONE ? &renderingAttachment : nullptr;
		info.pStencilAttachment = attachment.HasStencil && (flags & ClearFlag::STENCIL) != ClearFlag::NONE ? &renderingAttachment : nullptr;
	}

	assert(m_state->m_beginRendering && m_state->m_endRendering);
	m_state->m_beginRendering(m_state->m_commandBuffer, &info);
	if (restart) beginPredication();
	if (depth) clearDepth(attachment, flags, depthValue, stencil, numRects, pRects);
	else
	{
		VkClearAttachment clear = {};
		clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		if (color) memcpy(clear.clearValue.color.float32, color, sizeof(float) * 4);
		const auto rectCount = numRects ? numRects : 1u;
		if (m_state->m_clearRects.size() < rectCount) m_state->m_clearRects.resize(rectCount);
		if (!numRects)
		{
			m_state->m_clearRects[0].rect.offset = {};
			m_state->m_clearRects[0].rect.extent = { attachment.Width, attachment.Height };
			m_state->m_clearRects[0].baseArrayLayer = 0;
			m_state->m_clearRects[0].layerCount = attachment.Layers ? attachment.Layers : 1u;
		}
		else
		{
			for (auto i = 0u; i < numRects; ++i)
			{
				m_state->m_clearRects[i].rect.offset = { static_cast<int32_t>(pRects[i].Left), static_cast<int32_t>(pRects[i].Top) };
				m_state->m_clearRects[i].rect.extent.width = static_cast<uint32_t>(pRects[i].Right - pRects[i].Left);
				m_state->m_clearRects[i].rect.extent.height = static_cast<uint32_t>(pRects[i].Bottom - pRects[i].Top);
				m_state->m_clearRects[i].baseArrayLayer = 0;
				m_state->m_clearRects[i].layerCount = attachment.Layers ? attachment.Layers : 1u;
			}
		}
		vkCmdClearAttachments(m_state->m_commandBuffer, 1, &clear, rectCount, m_state->m_clearRects.data());
	}
	if (restart) endPredication();
	m_state->m_endRendering(m_state->m_commandBuffer);
	if (restart) beginPredication();
}

void CommandList_VK::flushDeferredClears() const
{
	if (m_state->m_deferredClears.empty() || m_state->m_renderingBegun) return;

	const auto clears = m_state->m_deferredClears;
	m_state->m_deferredClears.clear();
	beginPredication();
	for (const auto& clear : clears)
		clearOutside(clear.Attachment, clear.Depth, clear.Flags, clear.DepthValue, clear.Stencil, clear.Color, 0, nullptr);
	endPredication();
}

bool CommandList_VK::imageBound(VkImage image) const
{
	if (!m_state->m_renderingBegun || image == VK_NULL_HANDLE) return false;

	for (auto i = 0u; i < m_state->m_colorCount; ++i)
		if (m_state->m_colors[i].Resource && m_state->m_colors[i].Resource->GetImage() == image) return true;

	return m_state->m_hasDepth && m_state->m_depth.Resource && m_state->m_depth.Resource->GetImage() == image;
}

void CommandList_VK::prepareBarriersOutsidePass(uint32_t numBarriers, const ResourceBarrier* pBarriers) const
{
	(void)numBarriers;
	(void)pBarriers;

	// Without dynamicRenderingLocalRead / shader_tile_image, vkCmdPipelineBarrier2
	// (including image layout transitions) is illegal inside vkCmdBeginRendering.
	if (m_state->m_renderingBegun) endRendering();
	flushDeferredClears();
	endPredication();
}

void CommandList_VK::clearDepth(const RenderAttachment& attachment, ClearFlag clearFlags, float depth, uint8_t stencil,
	uint32_t numRects, const RectRange* pRects) const
{
	VkClearAttachment clear = {};
	if ((clearFlags & ClearFlag::DEPTH) != ClearFlag::NONE) clear.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
	if ((clearFlags & ClearFlag::STENCIL) != ClearFlag::NONE) clear.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
	clear.clearValue.depthStencil.depth = depth;
	clear.clearValue.depthStencil.stencil = stencil;
	if (!clear.aspectMask) return;

	const auto rectCount = numRects ? numRects : 1u;
	if (m_state->m_clearRects.size() < rectCount) m_state->m_clearRects.resize(rectCount);
	if (!numRects)
	{
		m_state->m_clearRects[0].rect.offset = {};
		m_state->m_clearRects[0].rect.extent = { attachment.Width, attachment.Height };
		m_state->m_clearRects[0].baseArrayLayer = 0;
		m_state->m_clearRects[0].layerCount = attachment.Layers;
	}
	else
	{
		for (auto i = 0u; i < numRects; ++i)
		{
			m_state->m_clearRects[i].rect.offset = { static_cast<int32_t>(pRects[i].Left), static_cast<int32_t>(pRects[i].Top) };
			m_state->m_clearRects[i].rect.extent.width = static_cast<uint32_t>(pRects[i].Right - pRects[i].Left);
			m_state->m_clearRects[i].rect.extent.height = static_cast<uint32_t>(pRects[i].Bottom - pRects[i].Top);
			m_state->m_clearRects[i].baseArrayLayer = 0;
			m_state->m_clearRects[i].layerCount = attachment.Layers;
		}
	}

	vkCmdClearAttachments(m_state->m_commandBuffer, 1, &clear, rectCount, m_state->m_clearRects.data());
}

void CommandList_VK::clearUnorderedAccessView(const Descriptor& descriptor, const VkClearColorValue& color, uint32_t numRects) const
{
	recordOutside();
	assert(numRects == 0 && "ClearUnorderedAccessView rects are not implemented on Vulkan");
	assert(descriptor);
	const auto pView = static_cast<const ResourceView_VK*>(descriptor);
	assert(pView->Type == ResourceViewType::UAV);
	auto pResource = AsVK(pView->pResource);
	assert(pResource);

	auto regionCount = 1u;
	if (m_state->m_clearRegions.empty()) m_state->m_clearRegions.resize(1);
	if (!pView->IsImage) m_state->m_clearRegions[0] = { 0, ResourceState::COMMON };
	else if (pResource->Is3D())
	{
		if (m_state->m_clearRegions.empty()) m_state->m_clearRegions.resize(1);
		m_state->m_clearRegions[0] = { pView->ViewInfo.subresourceRange.baseMipLevel, ResourceState::COMMON };
	}
	else
	{
		const auto mips = (max)(pResource->GetMipLevels(), 1u);
		const auto& range = pView->ViewInfo.subresourceRange;
		const auto levels = range.levelCount ? range.levelCount : 1u;
		const auto layers = range.layerCount ? range.layerCount : 1u;
		regionCount = levels * layers;
		if (m_state->m_clearRegions.size() < regionCount) m_state->m_clearRegions.resize(regionCount);
		auto index = 0u;
		for (auto layer = 0u; layer < layers; ++layer)
			for (auto level = 0u; level < levels; ++level)
				m_state->m_clearRegions[index++] = { range.baseMipLevel + level + (range.baseArrayLayer + layer) * mips, ResourceState::COMMON };
	}

	for (auto i = 0u; i < regionCount; ++i)
		m_state->m_clearRegions[i].State = pResource->GetResourceState(m_state->m_clearRegions[i].Subresource);
	auto sameState = true;
	for (auto i = 1u; i < regionCount; ++i)
		sameState = sameState && m_state->m_clearRegions[i].State == m_state->m_clearRegions[0].State;

	const auto state = m_state->m_clearRegions[0].State;
	const auto layout = pView->IsImage ? pResource->ImageLayout(state) : VK_IMAGE_LAYOUT_UNDEFINED;
	const auto clearInPlace = sameState && (!pView->IsImage || layout == VK_IMAGE_LAYOUT_GENERAL ||
		layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
	if (clearInPlace)
	{
		const auto srcStage = GetVKStage(m_pDevice, state);
		const auto srcAccess = GetVKAccess(m_pDevice, state);
		VkDependencyInfo dependency = {};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		VkImageMemoryBarrier2 image = {};
		VkBufferMemoryBarrier2 buffer = {};
		if (pView->IsImage)
		{
			auto range = pView->ViewInfo.subresourceRange;
			if (!range.levelCount) range.levelCount = 1;
			if (!range.layerCount) range.layerCount = 1;
			image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
			image.srcStageMask = srcStage;
			image.srcAccessMask = srcAccess;
			image.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			image.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			image.oldLayout = layout;
			image.newLayout = layout;
			image.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			image.image = pResource->GetImage();
			image.subresourceRange = range;
			dependency.imageMemoryBarrierCount = 1;
			dependency.pImageMemoryBarriers = &image;
			pipelineBarrier(dependency);
			vkCmdClearColorImage(m_state->m_commandBuffer, pResource->GetImage(), layout, &color, 1, &range);
			image.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			image.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			image.dstStageMask = srcStage;
			image.dstAccessMask = srcAccess;
			pipelineBarrier(dependency);
		}
		else
		{
			const auto base = pResource->GetVirtualAddress();
			assert(pView->Address >= base);
			const auto offset = pView->Address - base;
			buffer.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
			buffer.srcStageMask = srcStage;
			buffer.srcAccessMask = srcAccess;
			buffer.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			buffer.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			buffer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			buffer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			buffer.buffer = pResource->GetBuffer();
			buffer.offset = offset;
			buffer.size = pView->Range;
			dependency.bufferMemoryBarrierCount = 1;
			dependency.pBufferMemoryBarriers = &buffer;
			pipelineBarrier(dependency);
			const auto stride = pView->Stride ? pView->Stride : 4u;
			assert(pView->Range && (offset % 4) == 0 && (pView->Range % 4) == 0 && (stride % 4) == 0);
			assert(offset + pView->Range <= pResource->GetByteSize());
			if (pView->IsTexelBuffer)
				assert((pView->ViewInfo.format == VK_FORMAT_R32_UINT || pView->ViewInfo.format == VK_FORMAT_R32_SINT ||
					pView->ViewInfo.format == VK_FORMAT_R32_SFLOAT) &&
					"ClearUnorderedAccessView typed buffer format is not implemented on Vulkan");
			const auto components = (min)(stride / 4, 4u);
			for (auto i = 1u; i < components; ++i)
				assert(color.uint32[i] == color.uint32[0] && "ClearUnorderedAccessView buffer pattern is wider than 4 bytes");
			vkCmdFillBuffer(m_state->m_commandBuffer, pResource->GetBuffer(), offset, pView->Range, color.uint32[0]);
			buffer.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
			buffer.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			buffer.dstStageMask = srcStage;
			buffer.dstAccessMask = srcAccess;
			pipelineBarrier(dependency);
		}

		return;
	}

	for (auto i = 0u; i < regionCount; ++i)
	{
		ResourceBarrier barrier;
		pResource->SetBarrier(&barrier, ResourceState::COPY_DEST, 0, m_state->m_clearRegions[i].Subresource);
	}
	submitClearBarrier(pResource, regionCount, true);

	if (pView->IsImage)
	{
		auto range = pView->ViewInfo.subresourceRange;
		if (!range.levelCount) range.levelCount = 1;
		if (!range.layerCount) range.layerCount = 1;
		vkCmdClearColorImage(m_state->m_commandBuffer, pResource->GetImage(),
			pResource->ImageLayout(ResourceState::COPY_DEST), &color, 1, &range);
	}
	else
	{
		const auto base = pResource->GetVirtualAddress();
		assert(pView->Address >= base);
		const auto offset = pView->Address - base;
		const auto stride = pView->Stride ? pView->Stride : 4u;
		assert(pView->Range && (offset % 4) == 0 && (pView->Range % 4) == 0 && (stride % 4) == 0);
		assert(offset + pView->Range <= pResource->GetByteSize());
		if (pView->IsTexelBuffer)
			assert((pView->ViewInfo.format == VK_FORMAT_R32_UINT || pView->ViewInfo.format == VK_FORMAT_R32_SINT ||
				pView->ViewInfo.format == VK_FORMAT_R32_SFLOAT) &&
				"ClearUnorderedAccessView typed buffer format is not implemented on Vulkan");
		const auto components = (min)(stride / 4, 4u);
		for (auto i = 1u; i < components; ++i)
			assert(color.uint32[i] == color.uint32[0] && "ClearUnorderedAccessView buffer pattern is wider than 4 bytes");
		vkCmdFillBuffer(m_state->m_commandBuffer, pResource->GetBuffer(), offset, pView->Range, color.uint32[0]);
	}

	for (auto i = 0u; i < regionCount; ++i)
	{
		ResourceBarrier barrier;
		pResource->SetBarrier(&barrier, m_state->m_clearRegions[i].State, 0, m_state->m_clearRegions[i].Subresource);
	}
	submitClearBarrier(pResource, regionCount, false);
}

void CommandList_VK::loadAttachment(RenderAttachment& attachment, const ResourceView_VK* pView) const
{
	const auto& target = pView->Target;
	attachment.Rendering = target.Rendering;
	attachment.Resource = AsVK(pView->pResource);
	attachment.Width = target.Width;
	attachment.Height = target.Height;
	attachment.BaseMip = target.BaseMip;
	attachment.MipCount = target.MipCount;
	attachment.BaseLayer = target.BaseLayer;
	attachment.Layers = target.Layers;
	attachment.Subresource = target.Subresource;
	attachment.SingleSubresource = target.SingleSubresource;
	attachment.HasStencil = target.HasStencil;
	attachment.ReadOnly = target.ReadOnly;
	attachment.PendingClear = 0;
}

VkAttachmentLoadOp CommandList_VK::attachmentLoadOp(const RenderAttachment& attachment) const
{
	const auto resource = attachment.Resource;
	if (!resource || !resource->HasPendingDiscard()) return attachment.Rendering.loadOp;

	return attachment.SingleSubresource ? resource->ConsumeDiscardLoadOp(attachment.Subresource) :
		resource->ConsumeDiscardLoadOp(attachment.BaseMip, attachment.MipCount, attachment.BaseLayer, attachment.Layers);
}

void CommandList_VK::submitClearBarrier(Resource_VK* pResource, uint32_t regionCount, bool toCopy) const
{
	m_state->m_buffers.clear();
	m_state->m_images.clear();
	for (auto i = 0u; i < regionCount; ++i)
	{
		const auto& region = m_state->m_clearRegions[i];
		const auto src = toCopy ? region.State : ResourceState::COPY_DEST;
		const auto dst = toCopy ? ResourceState::COPY_DEST : region.State;
		const auto undefined = pResource->IsImage() && pResource->IsUndefinedLayout(region.Subresource);
		if (!undefined && src == dst) continue;

		if (pResource->IsImage())
		{
			VkImageMemoryBarrier2 image = {};
			image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
			image.srcStageMask = GetVKStage(m_pDevice, src);
			image.srcAccessMask = GetVKAccess(m_pDevice, src);
			image.dstStageMask = GetVKStage(m_pDevice, dst);
			image.dstAccessMask = GetVKAccess(m_pDevice, dst);
			image.oldLayout = undefined ? VK_IMAGE_LAYOUT_UNDEFINED : pResource->ImageLayout(src);
			if (undefined) image.srcAccessMask = VK_ACCESS_2_NONE;
			image.newLayout = pResource->ImageLayout(dst);
			image.image = pResource->GetImage();
			uint32_t mip = 0, layer = 0, depth = 1, plane = 0;
			DecodeSubresource(pResource, region.Subresource, mip, layer, depth, plane);
			image.subresourceRange.aspectMask = BarrierAspect(GetFormatFromVK(pResource->GetVkFormat()), plane, false);
			image.subresourceRange.baseMipLevel = mip;
			image.subresourceRange.levelCount = 1;
			image.subresourceRange.baseArrayLayer = layer;
			image.subresourceRange.layerCount = 1;
			pResource->AppendImageBarrier(image, m_state->m_images);
		}
		else
		{
			VkBufferMemoryBarrier2 buffer = {};
			buffer.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
			buffer.srcStageMask = GetVKStage(m_pDevice, src);
			buffer.srcAccessMask = GetVKAccess(m_pDevice, src);
			buffer.dstStageMask = GetVKStage(m_pDevice, dst);
			buffer.dstAccessMask = GetVKAccess(m_pDevice, dst);
			buffer.buffer = pResource->GetBuffer();
			buffer.size = VK_WHOLE_SIZE;
			m_state->m_buffers.push_back(buffer);
		}
	}

	if (m_state->m_buffers.empty() && m_state->m_images.empty()) return;

	if (m_state->m_renderingBegun) endRendering();
	VkDependencyInfo dependency = {};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.bufferMemoryBarrierCount = static_cast<uint32_t>(m_state->m_buffers.size());
	dependency.pBufferMemoryBarriers = m_state->m_buffers.empty() ? nullptr : m_state->m_buffers.data();
	dependency.imageMemoryBarrierCount = static_cast<uint32_t>(m_state->m_images.size());
	dependency.pImageMemoryBarriers = m_state->m_images.empty() ? nullptr : m_state->m_images.data();
	pipelineBarrier(dependency);
}

void CommandList_VK::submitBarrierBatch(VkMemoryBarrier2& memory, vector<VkBufferMemoryBarrier2>& buffers,
	vector<VkImageMemoryBarrier2>& images) const
{
	if (!memory.srcStageMask && !memory.dstStageMask && buffers.empty() && images.empty()) return;

	VkDependencyInfo dependency = {};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	if (memory.srcStageMask || memory.dstStageMask)
	{
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &memory;
	}
	dependency.bufferMemoryBarrierCount = static_cast<uint32_t>(buffers.size());
	dependency.pBufferMemoryBarriers = buffers.empty() ? nullptr : buffers.data();
	dependency.imageMemoryBarrierCount = static_cast<uint32_t>(images.size());
	dependency.pImageMemoryBarriers = images.empty() ? nullptr : images.data();
	pipelineBarrier(dependency);
	memory.srcStageMask = 0;
	memory.srcAccessMask = 0;
	memory.dstStageMask = 0;
	memory.dstAccessMask = 0;
	buffers.clear();
	images.clear();
}

void CommandList_VK::pipelineBarrier(const VkDependencyInfo& dependency) const
{
	const auto memoryCount = dependency.memoryBarrierCount;
	const auto bufferCount = dependency.bufferMemoryBarrierCount;
	const auto imageCount = dependency.imageMemoryBarrierCount;
	if (!memoryCount && !bufferCount && !imageCount) return;
	if (m_pDevice && m_pDevice->HasSynchronization2())
	{
		vkCmdPipelineBarrier2(m_state->m_commandBuffer, &dependency);

		return;
	}

	m_state->m_legacySrcStages.clear();
	m_state->m_legacyDstStages.clear();
	for (auto i = 0u; i < memoryCount; ++i)
	{
		VkPipelineStageFlags source = 0;
		VkPipelineStageFlags dest = 0;
		LegacyStages(dependency.pMemoryBarriers[i].srcStageMask, dependency.pMemoryBarriers[i].dstStageMask, source, dest);
		auto found = false;
		for (auto group = 0u; group < m_state->m_legacySrcStages.size(); ++group)
			found = found || (m_state->m_legacySrcStages[group] == source && m_state->m_legacyDstStages[group] == dest);
		if (found) continue;
		m_state->m_legacySrcStages.push_back(source);
		m_state->m_legacyDstStages.push_back(dest);
	}
	for (auto i = 0u; i < bufferCount; ++i)
	{
		VkPipelineStageFlags source = 0;
		VkPipelineStageFlags dest = 0;
		LegacyStages(dependency.pBufferMemoryBarriers[i].srcStageMask, dependency.pBufferMemoryBarriers[i].dstStageMask, source, dest);
		auto found = false;
		for (auto group = 0u; group < m_state->m_legacySrcStages.size(); ++group)
			found = found || (m_state->m_legacySrcStages[group] == source && m_state->m_legacyDstStages[group] == dest);
		if (found) continue;
		m_state->m_legacySrcStages.push_back(source);
		m_state->m_legacyDstStages.push_back(dest);
	}
	for (auto i = 0u; i < imageCount; ++i)
	{
		VkPipelineStageFlags source = 0;
		VkPipelineStageFlags dest = 0;
		LegacyStages(dependency.pImageMemoryBarriers[i].srcStageMask, dependency.pImageMemoryBarriers[i].dstStageMask, source, dest);
		auto found = false;
		for (auto group = 0u; group < m_state->m_legacySrcStages.size(); ++group)
			found = found || (m_state->m_legacySrcStages[group] == source && m_state->m_legacyDstStages[group] == dest);
		if (found) continue;
		m_state->m_legacySrcStages.push_back(source);
		m_state->m_legacyDstStages.push_back(dest);
	}

	for (auto group = 0u; group < m_state->m_legacySrcStages.size(); ++group)
	{
		const auto source = m_state->m_legacySrcStages[group];
		const auto dest = m_state->m_legacyDstStages[group];
		m_state->m_legacyMemories.clear();
		m_state->m_legacyBuffers.clear();
		m_state->m_legacyImages.clear();
		for (auto i = 0u; i < memoryCount; ++i)
		{
			const auto& barrier = dependency.pMemoryBarriers[i];
			VkPipelineStageFlags barrierSource = 0;
			VkPipelineStageFlags barrierDest = 0;
			LegacyStages(barrier.srcStageMask, barrier.dstStageMask, barrierSource, barrierDest);
			if (barrierSource != source || barrierDest != dest) continue;

			VkMemoryBarrier memory = {};
			memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			memory.srcAccessMask = static_cast<VkAccessFlags>(barrier.srcAccessMask);
			memory.dstAccessMask = static_cast<VkAccessFlags>(barrier.dstAccessMask);
			m_state->m_legacyMemories.push_back(memory);
		}
		for (auto i = 0u; i < bufferCount; ++i)
		{
			const auto& barrier = dependency.pBufferMemoryBarriers[i];
			VkPipelineStageFlags barrierSource = 0;
			VkPipelineStageFlags barrierDest = 0;
			LegacyStages(barrier.srcStageMask, barrier.dstStageMask, barrierSource, barrierDest);
			if (barrierSource != source || barrierDest != dest) continue;

			VkBufferMemoryBarrier buffer = {};
			buffer.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
			buffer.srcAccessMask = static_cast<VkAccessFlags>(barrier.srcAccessMask);
			buffer.dstAccessMask = static_cast<VkAccessFlags>(barrier.dstAccessMask);
			buffer.srcQueueFamilyIndex = barrier.srcQueueFamilyIndex;
			buffer.dstQueueFamilyIndex = barrier.dstQueueFamilyIndex;
			buffer.buffer = barrier.buffer;
			buffer.offset = barrier.offset;
			buffer.size = barrier.size;
			m_state->m_legacyBuffers.push_back(buffer);
		}
		for (auto i = 0u; i < imageCount; ++i)
		{
			const auto& barrier = dependency.pImageMemoryBarriers[i];
			VkPipelineStageFlags barrierSource = 0;
			VkPipelineStageFlags barrierDest = 0;
			LegacyStages(barrier.srcStageMask, barrier.dstStageMask, barrierSource, barrierDest);
			if (barrierSource != source || barrierDest != dest) continue;

			VkImageMemoryBarrier image = {};
			image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			image.srcAccessMask = static_cast<VkAccessFlags>(barrier.srcAccessMask);
			image.dstAccessMask = static_cast<VkAccessFlags>(barrier.dstAccessMask);
			image.oldLayout = barrier.oldLayout;
			image.newLayout = barrier.newLayout;
			image.srcQueueFamilyIndex = barrier.srcQueueFamilyIndex;
			image.dstQueueFamilyIndex = barrier.dstQueueFamilyIndex;
			image.image = barrier.image;
			image.subresourceRange = barrier.subresourceRange;
			m_state->m_legacyImages.push_back(image);
		}

		vkCmdPipelineBarrier(m_state->m_commandBuffer, source, dest, 0,
			static_cast<uint32_t>(m_state->m_legacyMemories.size()), m_state->m_legacyMemories.empty() ? nullptr : m_state->m_legacyMemories.data(),
			static_cast<uint32_t>(m_state->m_legacyBuffers.size()), m_state->m_legacyBuffers.empty() ? nullptr : m_state->m_legacyBuffers.data(),
			static_cast<uint32_t>(m_state->m_legacyImages.size()), m_state->m_legacyImages.empty() ? nullptr : m_state->m_legacyImages.data());
	}
}

//--------------------------------------------------------------------------------------

CommandQueue_VK::CommandQueue_VK() :
	m_pDevice(nullptr),
	m_queue(VK_NULL_HANDLE),
	m_family(0),
	m_queueIndex(0),
	m_registered(false),
	m_ownsSlot(false),
	m_sparseQueue(false),
	m_sparseWaited(0)
{
}

CommandQueue_VK::~CommandQueue_VK()
{
	if (m_registered) UnregisterQueue(m_queue);
	if (m_ownsSlot && m_pDevice) m_pDevice->ReleaseQueue(m_family, m_queueIndex);
}

bool CommandQueue_VK::Create(Device* pDevice, CommandListType type, CommandQueueFlag flags,
	int32_t priority, uint32_t nodeMask, const wchar_t* name)
{
	assert(type != CommandListType::VIDEO_DECODE && type != CommandListType::VIDEO_PROCESS && type != CommandListType::VIDEO_ENCODE);
	(void)flags;
	(void)priority;
	(void)nodeMask;
	if (m_ownsSlot)
	{
		if (m_pDevice) m_pDevice->ReleaseQueue(m_family, m_queueIndex);
		m_ownsSlot = false;
	}
	if (m_registered) UnregisterQueue(m_queue);

	m_pDevice = AsVK(pDevice);
	assert(m_pDevice);
	const auto device = m_pDevice->GetDevice();
	XUSG_N_RETURN(m_pDevice->AcquireQueue(type, m_family, m_queueIndex), false);
	m_ownsSlot = true;
	vkGetDeviceQueue(device, m_family, m_queueIndex, &m_queue);
	m_sparseQueue = false;
	m_sparseWaited = 0;
	uint32_t familyCount = 0;
	const auto physicalDevice = m_pDevice->GetPhysicalDevice();
	vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, nullptr);
	if (m_family < familyCount)
	{
		vector<VkQueueFamilyProperties> families(familyCount);
		vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &familyCount, families.data());
		m_sparseQueue = (families[m_family].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;
	}

	QueueNative native = {};
	native.Queue = m_queue;
	native.Device = m_pDevice;
	native.Family = m_family;
	RegisterQueue(native);
	m_registered = true;
	m_pDevice->SetDebugName(VK_OBJECT_TYPE_QUEUE, reinterpret_cast<uintptr_t>(m_queue), name);

	return true;
}

bool CommandQueue_VK::SubmitCommandLists(uint32_t numCommandLists, CommandList* const* ppCommandLists,
	const Semaphore* pWaits, uint32_t numWaits, const Semaphore* pSignals, uint32_t numSignals)
{
	// Explicit submit: fold deferred Execute first. Pending Present stays on the
	// worker / queue mutex - do not sync-flush it here (avoids vk5-style gaps).
	if (!m_deferredLists.empty())
		XUSG_N_RETURN(flushDeferred(nullptr, 0, nullptr, 0), false);

	return submit(numCommandLists, ppCommandLists, pWaits, numWaits, pSignals, numSignals);
}

bool CommandQueue_VK::SubmitCommandList(CommandList* pCommandList,
	const Semaphore* pWaits, uint32_t numWaits, const Semaphore* pSignals, uint32_t numSignals)
{
	if (!m_deferredLists.empty())
		XUSG_N_RETURN(flushDeferred(nullptr, 0, nullptr, 0), false);

	return submit(1, &pCommandList, pWaits, numWaits, pSignals, numSignals);
}

bool CommandQueue_VK::Wait(Fence* pFence, uint64_t value)
{
	assert(pFence);
	VkSemaphoreSubmitInfo waits[2] = {};
	waits[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
	waits[0].semaphore = (VkSemaphore)pFence->GetNativeHandle();
	waits[0].value = value;
	waits[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	auto waitCount = 1u;
	if (consumeSparseWait(waits[1])) ++waitCount;

	VkSubmitInfo2 info = {};
	info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
	info.waitSemaphoreInfoCount = waitCount;
	info.pWaitSemaphoreInfos = waits;
	VkSemaphore waitSemaphores[2];
	VkPipelineStageFlags waitStages[2];
	uint64_t waitValues[2];

	assert(m_pDevice);
	XUSG_N_RETURN(m_pDevice->SubmitQueue(m_queue, info, VK_NULL_HANDLE,
		waitSemaphores, waitStages, waitValues, nullptr, nullptr, nullptr), false);

	return true;
}

bool CommandQueue_VK::Signal(Fence* pFence, uint64_t value)
{
	assert(pFence);
	const Semaphore signal = { pFence, value };

	// Submit deferred lists, then flush pending PresentKHR.
	XUSG_N_RETURN(flushDeferred(nullptr, 0, &signal, 1), false);
	XUSG_N_RETURN(FlushQueuePendingPresent(m_queue), false);

	return true;
}

void CommandQueue_VK::ExecuteCommandLists(uint32_t numCommandLists, CommandList* const* ppCommandLists)
{
	assert(ppCommandLists);
	for (auto i = 0u; i < numCommandLists; ++i)
		m_deferredLists.push_back(ppCommandLists[i]);
}

void CommandQueue_VK::ExecuteCommandList(CommandList* pCommandList)
{
	assert(pCommandList);
	m_deferredLists.push_back(pCommandList);
}

bool CommandQueue_VK::flushDeferred(const Semaphore* pWaits, uint32_t numWaits,
	const Semaphore* pSignals, uint32_t numSignals)
{
	if (m_deferredLists.empty() && numSignals == 0 && numWaits == 0 && !HasQueuePendingPresent(m_queue))
		return true;

	const auto numLists = static_cast<uint32_t>(m_deferredLists.size());
	CommandList* const* ppLists = numLists ? m_deferredLists.data() : nullptr;
	const auto result = submit(numLists, ppLists, pWaits, numWaits, pSignals, numSignals);
	m_deferredLists.clear();

	return result;
}

void CommandQueue_VK::UpdateTileMappings(Resource* pResource, uint32_t numResourceRegions,
	const TiledResourceCoord* pResourceRegionStartCoords, const TileRegionSize* pResourceRegionSizes,
	Heap* pHeap, uint32_t numHeapRanges, const TileRangeFlag* pHeapRangeFlags,
	const uint32_t* pHeapRangeStartOffsets, const uint32_t* pHeapRangeTileCounts, TileMappingFlag flags)
{
	(void)flags;
	assert(pResource);
	assert(!numResourceRegions || pResourceRegionStartCoords);
	assert(!numResourceRegions || pResourceRegionSizes);
	assert(!numHeapRanges || pHeapRangeFlags);
	const auto pVkResource = AsVK(pResource);
	const auto queue = sparseQueue();
	if (!pVkResource || queue == VK_NULL_HANDLE) return;

	pVkResource->BindTileMappings(queue, numResourceRegions, pResourceRegionStartCoords, pResourceRegionSizes,
		pHeap, numHeapRanges, pHeapRangeFlags, pHeapRangeStartOffsets, pHeapRangeTileCounts);
}

void CommandQueue_VK::CopyTileMappings(Resource* pDstResource, const TiledResourceCoord* pDstRegionStartCoord,
	Resource* pSrcResource, const TiledResourceCoord* pSrcRegionStartCoordinate,
	const TileRegionSize& regionSize, TileMappingFlag flags) const
{
	(void)flags;
	assert(pDstResource);
	assert(pDstRegionStartCoord);
	assert(pSrcResource);
	assert(pSrcRegionStartCoordinate);
	const auto pDst = AsVK(pDstResource);
	const auto pSrc = AsVK(pSrcResource);
	const auto queue = sparseQueue();
	if (!pDst || !pSrc || queue == VK_NULL_HANDLE) return;

	pDst->CopyBoundTiles(queue, *pDstRegionStartCoord, pSrc, *pSrcRegionStartCoordinate, regionSize);
}

void CommandQueue_VK::Create(void* pNativeHandle, Device* pDevice)
{
	if (m_ownsSlot)
	{
		if (m_pDevice) m_pDevice->ReleaseQueue(m_family, m_queueIndex);
		m_ownsSlot = false;
	}
	if (m_registered) UnregisterQueue(m_queue);
	m_pDevice = AsVK(pDevice);
	assert(m_pDevice);

	m_queue = static_cast<VkQueue>(pNativeHandle);
	m_registered = false;
}

void* CommandQueue_VK::GetNativeHandle() const
{
	return m_queue;
}

void* CommandQueue_VK::GetDeviceNativeHandle() const
{
	return m_pDevice->GetDevice();
}

Device* CommandQueue_VK::GetDevice() const
{
	return m_pDevice;
}

bool CommandQueue_VK::submit(uint32_t numCommandLists, CommandList* const* ppCommandLists,
	const Semaphore* pWaits, uint32_t numWaits, const Semaphore* pSignals, uint32_t numSignals)
{
	if (m_commandInfos.size() < numCommandLists) m_commandInfos.resize(numCommandLists);
	for (auto i = 0u; i < numCommandLists; ++i)
	{
		m_commandInfos[i] = {};
		m_commandInfos[i].sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
		m_commandInfos[i].commandBuffer = static_cast<VkCommandBuffer>(ppCommandLists[i]->GetNativeHandle());
	}

	if (m_waitInfos.size() < numWaits) m_waitInfos.resize(numWaits);
	for (auto i = 0u; i < numWaits; ++i)
	{
		m_waitInfos[i] = {};
		m_waitInfos[i].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		assert(pWaits[i].Fence);
		m_waitInfos[i].semaphore = (VkSemaphore)pWaits[i].Fence->GetNativeHandle();
		m_waitInfos[i].value = pWaits[i].Value;
		m_waitInfos[i].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	}
	VkSemaphore acquireSemaphore = VK_NULL_HANDLE;
	VkFence acquireFence = VK_NULL_HANDLE;
	VkSemaphore presentSignal = VK_NULL_HANDLE;
	if (TakeQueueAcquireWait(m_queue, acquireSemaphore, acquireFence, presentSignal))
	{
		VkSemaphoreSubmitInfo wait = {};
		wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		wait.semaphore = acquireSemaphore;
		wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;
		if (m_waitInfos.size() < numWaits + 1) m_waitInfos.resize(numWaits + 1);
		m_waitInfos[numWaits] = wait;
		++numWaits;
	}
	VkSemaphoreSubmitInfo sparseWait = {};
	if (consumeSparseWait(sparseWait))
	{
		if (m_waitInfos.size() < numWaits + 1) m_waitInfos.resize(numWaits + 1);
		m_waitInfos[numWaits] = sparseWait;
		++numWaits;
	}

	if (m_signalInfos.size() < numSignals) m_signalInfos.resize(numSignals);
	for (auto i = 0u; i < numSignals; ++i)
	{
		m_signalInfos[i] = {};
		m_signalInfos[i].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		assert(pSignals[i].Fence);
		m_signalInfos[i].semaphore = (VkSemaphore)pSignals[i].Fence->GetNativeHandle();
		m_signalInfos[i].value = pSignals[i].Value;
		m_signalInfos[i].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	}
	if (presentSignal != VK_NULL_HANDLE)
	{
		VkSemaphoreSubmitInfo signal = {};
		signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
		signal.semaphore = presentSignal;
		signal.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;
		if (m_signalInfos.size() < numSignals + 1) m_signalInfos.resize(numSignals + 1);
		m_signalInfos[numSignals] = signal;
		++numSignals;
	}

	VkSubmitInfo2 info = {};
	info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
	info.waitSemaphoreInfoCount = numWaits;
	info.pWaitSemaphoreInfos = numWaits ? m_waitInfos.data() : nullptr;
	info.commandBufferInfoCount = numCommandLists;
	info.pCommandBufferInfos = numCommandLists ? m_commandInfos.data() : nullptr;
	info.signalSemaphoreInfoCount = numSignals;
	info.pSignalSemaphoreInfos = numSignals ? m_signalInfos.data() : nullptr;
	if (m_waitSemaphores.size() < numWaits) m_waitSemaphores.resize(numWaits);
	if (m_waitStages.size() < numWaits) m_waitStages.resize(numWaits);
	if (m_waitValues.size() < numWaits) m_waitValues.resize(numWaits);
	if (m_submitBuffers.size() < numCommandLists) m_submitBuffers.resize(numCommandLists);
	if (m_signalSemaphores.size() < numSignals) m_signalSemaphores.resize(numSignals);
	if (m_signalValues.size() < numSignals) m_signalValues.resize(numSignals);

	assert(m_pDevice);
	XUSG_N_RETURN(m_pDevice->SubmitQueue(m_queue, info, acquireFence,
		numWaits ? m_waitSemaphores.data() : nullptr, numWaits ? m_waitStages.data() : nullptr,
		numWaits ? m_waitValues.data() : nullptr, numCommandLists ? m_submitBuffers.data() : nullptr,
		numSignals ? m_signalSemaphores.data() : nullptr, numSignals ? m_signalValues.data() : nullptr), false);

	return true;
}

bool CommandQueue_VK::consumeSparseWait(VkSemaphoreSubmitInfo& wait)
{
	if (!m_pDevice) return false;

	VkSemaphore semaphore = VK_NULL_HANDLE;
	uint64_t value = 0;
	m_pDevice->ReadSparseTimeline(semaphore, value);
	if (semaphore == VK_NULL_HANDLE || value <= m_sparseWaited) return false;

	wait = {};
	wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
	wait.semaphore = semaphore;
	wait.value = value;
	wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	m_sparseWaited = value;

	return true;
}

VkQueue CommandQueue_VK::sparseQueue() const
{
	if (m_sparseQueue) return m_queue;

	VkQueue queue = VK_NULL_HANDLE;
	if (m_pDevice && m_pDevice->GetSparseQueue(queue)) return queue;

	assert(!"No queue supports sparse binding");

	return VK_NULL_HANDLE;
}

CommandList_VK* XUSG::AsVK(CommandList* p)
{
	assert(!p || p->GetBackend());
	return static_cast<CommandList_VK*>(p ? p->GetBackend() : nullptr);
}
