//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "Core/XUSGCommand_DX12.h"
#include "Core/XUSGPipelineLayout_DX12.h"
#include "Core/XUSGResource_DX12.h"
#include "Ultimate/XUSGUltimate_DX12.h"
#endif
#ifndef XUSG_NO_VULKAN
#include "Core/XUSGCommand_VK.h"
#include "Ultimate/XUSGUltimate_VK.h"
#endif
#include "XUSG-EZ_Impl.h"
#include "XUSGUltimate-EZ_Impl.h"

using namespace std;
using namespace XUSG;
using namespace XUSG::Ultimate;

template<typename CoreList, typename UltimateList>
XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CommandList_Impl() :
	CoreList(),
	XUSG::EZ::CommandList_Impl<CoreList>(),
	m_meshShaderPipelineLib(nullptr),
	m_meshShaderState(nullptr),
	m_workGraphState(nullptr),
	m_computeGraphState(nullptr),
	m_pipelineLayout(nullptr),
	m_meshPipeline(nullptr),
	m_workGraphPipeline(nullptr),
	m_computeGraphPipeline(nullptr),
	m_program(nullptr),
	m_workGraphProperty(nullptr),
	m_isWGStateDirty(false),
	m_isCGStateDirty(false),
	m_isMeshDirty(false),
	m_hasBoundDepthStencil(false),
	m_meshShaderConstantParamIndices()
{
}

template<typename CoreList, typename UltimateList>
XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CommandList_Impl(Ultimate::CommandList* pCommandList,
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
	uint32_t slotExt, uint32_t spaceExt) :
	CommandList_Impl()
{
	Create(pCommandList, samplerHeapSize, cbvSrvUavHeapSize, samplerStartSpaces, maxSamplers,
		pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
		cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
		max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt);
}

template<typename CoreList, typename UltimateList>
XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::~CommandList_Impl()
{
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::Create(Ultimate::CommandList* pCommandList,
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
	XUSG_N_RETURN(init(pCommandList, samplerHeapSize, cbvSrvUavHeapSize), false);
	recordSpaceStarts(cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces,
		uavStartSpaces, maxUavSpaces, samplerStartSpaces);

	// Create common pipeline layouts
	XUSG_N_RETURN(createGraphicsPipelineLayouts(maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace,
		pMaxUavsEachSpace, maxCbvSpaces, maxSrvSpaces, maxUavSpaces, max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt), false);

	const auto cMaxCbvSpaces = maxCbvSpaces ? maxCbvSpaces[Shader::Stage::CS] : 1;
	XUSG_N_RETURN(createComputePipelineLayouts(maxSamplers ? maxSamplers[Shader::Stage::CS] : 16,
		pMaxCbvsEachSpace ? pMaxCbvsEachSpace[Shader::Stage::CS] : nullptr,
		pMaxSrvsEachSpace ? pMaxSrvsEachSpace[Shader::Stage::CS] : nullptr,
		pMaxUavsEachSpace ? pMaxUavsEachSpace[Shader::Stage::CS] : nullptr,
		cMaxCbvSpaces,
		maxSrvSpaces ? maxSrvSpaces[Shader::Stage::CS] : 1,
		maxUavSpaces ? maxUavSpaces[Shader::Stage::CS] : 1,
		max32BitConstants ? max32BitConstants[Shader::Stage::CS] : 0,
		constantSlots ? constantSlots[Shader::Stage::CS] : 0,
		constantSpaces ? constantSpaces[Shader::Stage::CS] :
		spaceStart(Shader::Stage::CS, DescriptorType::CBV) + cMaxCbvSpaces - 1,
		slotExt, spaceExt), false);

	XUSG_N_RETURN(createMeshShaderPipelineLayouts(maxSamplers, pMaxCbvsEachSpace, pMaxSrvsEachSpace,
		pMaxUavsEachSpace, maxCbvSpaces, maxSrvSpaces, maxUavSpaces, max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt), false);

	return true;
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::Create(Device* pDevice, void* pNativeHandle,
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
	CoreList::Create(pNativeHandle, pDevice);

	return Create(this, samplerHeapSize, cbvSrvUavHeapSize, samplerStartSpaces, maxSamplers,
		pMaxCbvsEachSpace, pMaxSrvsEachSpace, pMaxUavsEachSpace,
		cbvStartSpaces, maxCbvSpaces, srvStartSpaces, maxSrvSpaces, uavStartSpaces, maxUavSpaces,
		max32BitConstants,
		constantSlots, constantSpaces, slotExt, spaceExt);
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::Reset(uint8_t allocatorIndex, const Pipeline& initialState)
{
	m_program = nullptr;

	return XUSG::EZ::CommandList_Impl<CoreList>::Reset(allocatorIndex, initialState);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::SetSamplePositions(uint8_t numSamplesPerPixel, uint8_t numPixels, SamplePosition* pPositions) const
{
	UltimateList::SetSamplePositions(numSamplesPerPixel, numPixels, pPositions);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ResolveSubresourceRegion(Resource* pDstResource, uint32_t dstSubresource,
	uint32_t dstX, uint32_t dstY, Resource* pSrcResource, uint32_t srcSubresource,
	const RectRange& srcRect, Format format, ResolveMode resolveMode)
{
	assert(pDstResource);
	assert(pSrcResource);

	// Generate barriers for each resource
	XUSG::ResourceBarrier barriers[2];
	auto numBarriers = pDstResource->SetBarrier(barriers, ResourceState::RESOLVE_DEST, 0, dstSubresource);
	numBarriers = pSrcResource->SetBarrier(barriers, ResourceState::RESOLVE_SOURCE, numBarriers, srcSubresource);
	CoreList::Barrier(numBarriers, barriers);

	UltimateList::ResolveSubresourceRegion(pDstResource, dstSubresource,
		dstX, dstY, pSrcResource, srcSubresource, srcRect, format, resolveMode);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CopyBufferRegions(uint32_t numRegions,
	Resource* const* ppDestBuffers, const uint64_t* pDestOffsets, Resource* const* ppSourceBuffers,
	const uint64_t* pSourceOffsets, const uint64_t* pSizes)
{
	assert(numRegions);
	assert(ppDestBuffers);
	assert(ppSourceBuffers);

	vector<XUSG::ResourceBarrier> barriers;
	for (auto i = 0u; i < numRegions; ++i)
	{
		queueResourceBarrier(barriers, ppDestBuffers[i], ResourceState::COPY_DEST);
		queueResourceBarrier(barriers, ppSourceBuffers[i], ResourceState::COPY_SOURCE);
	}
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::CopyBufferRegions(numRegions, ppDestBuffers, pDestOffsets, ppSourceBuffers, pSourceOffsets, pSizes);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CopyTextureRegions(uint32_t numCopyDescs,
	const TextureCopyDesc* pCopyDescs)
{
	assert(numCopyDescs);
	assert(pCopyDescs);

	vector<XUSG::ResourceBarrier> barriers;
	for (auto i = 0u; i < numCopyDescs; ++i)
	{
		const auto& desc = pCopyDescs[i];
		if (desc.Type == TextureCopyDescType::TEXTURE_TO_TEXTURE)
		{
			queueResourceBarrier(barriers, desc.TextureTextureCopy.pDest, ResourceState::COPY_DEST,
				desc.TextureTextureCopy.DestSubresourceIndex);
			queueResourceBarrier(barriers, desc.TextureTextureCopy.pSource, ResourceState::COPY_SOURCE,
				desc.TextureTextureCopy.SourceSubresourceIndex);
		}
		else if (desc.Type == TextureCopyDescType::BUFFER_TO_TEXTURE)
		{
			queueResourceBarrier(barriers, desc.BufferTextureCopy.pBuffer, ResourceState::COPY_SOURCE);
			queueResourceBarrier(barriers, desc.BufferTextureCopy.pTexture, ResourceState::COPY_DEST,
				desc.BufferTextureCopy.SubresourceIndex);
		}
		else
		{
			queueResourceBarrier(barriers, desc.BufferTextureCopy.pTexture, ResourceState::COPY_SOURCE,
				desc.BufferTextureCopy.SubresourceIndex);
			queueResourceBarrier(barriers, desc.BufferTextureCopy.pBuffer, ResourceState::COPY_DEST);
		}
	}
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::CopyTextureRegions(numCopyDescs, pCopyDescs);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CopyResources(uint32_t numSourceDestPairs,
	Resource* const* ppDestResources, Resource* const* ppSourceResources)
{
	assert(numSourceDestPairs);
	assert(ppDestResources);
	assert(ppSourceResources);

	vector<XUSG::ResourceBarrier> barriers;
	for (auto i = 0u; i < numSourceDestPairs; ++i)
	{
		queueResourceBarrier(barriers, ppDestResources[i], ResourceState::COPY_DEST);
		queueResourceBarrier(barriers, ppSourceResources[i], ResourceState::COPY_SOURCE);
	}
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::CopyResources(numSourceDestPairs, ppDestResources, ppSourceResources);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CopyTilesAsync(Resource* pTiledResource,
	const TiledResourceCoord* pTileRegionStartCoord, const TileRegionSize& tileRegionSize,
	Resource* pBuffer, uint64_t bufferOffset, TileCopyFlag flags)
{
	const auto tiledIsSource = (flags & TileCopyFlag::SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER) ==
		TileCopyFlag::SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER;

	vector<XUSG::ResourceBarrier> barriers;
	queueResourceBarrier(barriers, pTiledResource, tiledIsSource ? ResourceState::COPY_SOURCE : ResourceState::COPY_DEST);
	queueResourceBarrier(barriers, pBuffer, tiledIsSource ? ResourceState::COPY_DEST : ResourceState::COPY_SOURCE);
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::CopyTilesAsync(pTiledResource, pTileRegionStartCoord, tileRegionSize, pBuffer, bufferOffset, flags);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ResolveSubresourceRegionAsync(Resource* pDstResource,
	uint32_t dstSubresource, uint32_t dstX, uint32_t dstY, Resource* pSrcResource, uint32_t srcSubresource,
	const RectRange* pSrcRect, Format format, ResolveMode resolveMode)
{
	assert(pDstResource);
	assert(pSrcResource);

	vector<XUSG::ResourceBarrier> barriers;
	queueResourceBarrier(barriers, pDstResource, ResourceState::RESOLVE_DEST, dstSubresource);
	queueResourceBarrier(barriers, pSrcResource, ResourceState::RESOLVE_SOURCE, srcSubresource);
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::ResolveSubresourceRegionAsync(pDstResource, dstSubresource, dstX, dstY,
		pSrcResource, srcSubresource, pSrcRect, format, resolveMode);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ResolveQueryDataAsync(const QueryHeap& queryHeap,
	QueryType type, uint32_t startIndex, uint32_t numQueries, Resource* pDestBuffer, uint64_t destOffset)
{
	vector<XUSG::ResourceBarrier> barriers;
	queueResourceBarrier(barriers, pDestBuffer, ResourceState::COPY_DEST);
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::ResolveQueryDataAsync(queryHeap, type, startIndex, numQueries, pDestBuffer, destOffset);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ClearBoundDepthStencilView(ClearFlag clearFlags,
	float depth, uint8_t stencil, uint32_t numRegions, const BoxRange* pRegions)
{
	if (m_hasBoundDepthStencil) setBarriers(1, &m_boundDepthStencil);
	CoreList::Barrier(static_cast<uint32_t>(m_barriers.size()), m_barriers.data());
	m_barriers.clear();

	UltimateList::ClearBoundDepthStencilView(clearFlags, depth, stencil, numRegions, pRegions);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ClearBoundRenderTargetViews(uint32_t renderTargetMask,
	const ClearData* pClearValues, const uint32_t* pNumRegions, const BoxRange* const* ppRegions)
{
	for (auto i = 0u; i < m_boundRenderTargets.size(); ++i)
		if (renderTargetMask & (1u << i)) setBarriers(1, &m_boundRenderTargets[i]);
	CoreList::Barrier(static_cast<uint32_t>(m_barriers.size()), m_barriers.data());
	m_barriers.clear();

	UltimateList::ClearBoundRenderTargetViews(renderTargetMask, pClearValues, pNumRegions, ppRegions);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::ClearTextureSubresources(uint32_t numClearDescs,
	const ClearTextureDesc* pClearDescs)
{
	assert(numClearDescs == 0 || pClearDescs);

	vector<XUSG::ResourceBarrier> barriers;
	for (auto i = 0u; i < numClearDescs; ++i)
		queueResourceBarrier(barriers, pClearDescs[i].pTexture, ResourceState::COPY_DEST, pClearDescs[i].SubresourceIndex);
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::ClearTextureSubresources(numClearDescs, pClearDescs);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::FillBuffers(uint32_t numFillDescs,
	const FillBufferDesc* pFillDescs)
{
	assert(numFillDescs == 0 || pFillDescs);

	vector<XUSG::ResourceBarrier> barriers;
	for (auto i = 0u; i < numFillDescs; ++i)
		queueResourceBarrier(barriers, pFillDescs[i].pBuffer, ResourceState::COPY_DEST);
	CoreList::Barrier(static_cast<uint32_t>(barriers.size()), barriers.data());

	UltimateList::FillBuffers(numFillDescs, pFillDescs);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::RSSetShadingRate(ShadingRate baseShadingRate, const ShadingRateCombiner* pCombiners) const
{
	UltimateList::RSSetShadingRate(baseShadingRate, pCombiners);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::RSSetShadingRateImage(Resource* pShadingRateImage)
{
	// Set a barrier
	if (pShadingRateImage)
	{
		const auto numBarriersEst = 1u;
		const auto startIdx = m_barriers.size();
		m_barriers.resize(startIdx + numBarriersEst);
		const auto numBarriers = pShadingRateImage->SetBarrier(&m_barriers[startIdx], ResourceState::SHADING_RATE_SOURCE);

		// Shrink the size of barrier list
		if (numBarriers < numBarriersEst) m_barriers.resize(startIdx + numBarriers);
	}

	// Set the shading-rate image
	UltimateList::RSSetShadingRateImage(pShadingRateImage);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::SetGraphicsPipelineState(const Pipeline& pipelineState, State* pState)
{
	assert(pipelineState || pState);
	Pipeline pipeline;

	if (pState)
	{
		pipeline = pState->GetPipeline(m_meshShaderPipelineLib.get());
		if (pipelineState && pipeline != pipelineState)
		{
			pipeline = pipelineState;
			m_meshShaderPipelineLib->SetPipeline(pState, pipeline);
		}
	}
	else pipeline = pipelineState;

	if (pipeline)
	{
		m_meshPipeline = pipeline;
		if (m_pipeline != m_meshPipeline)
		{
			CoreList::SetGraphicsPipelineLayout(m_pipelineLayout);
			setGraphicsDescriptorsDirty();
			CoreList::SetPipelineState(m_meshPipeline);
			m_pipeline = m_meshPipeline;
		}
		m_isMeshDirty = false;
	}
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::OMSetBlendState(const Graphics::Blend* pBlend, uint32_t sampleMask)
{
	assert(m_meshShaderState);
	m_meshShaderState->OMSetBlendState(pBlend, sampleMask);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::OMSetBlendState(pBlend, sampleMask);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::OMSetBlendState(Graphics::BlendPreset preset, uint8_t numColorRTs, uint32_t sampleMask)
{
	assert(m_meshShaderState);
	m_meshShaderState->OMSetBlendState(preset, m_meshShaderPipelineLib.get(), numColorRTs, sampleMask);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::OMSetBlendState(preset, numColorRTs, sampleMask);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::OMSetSample(uint8_t count, uint8_t quality)
{
	assert(m_meshShaderState);
	m_meshShaderState->OMSetSample(count, quality);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::OMSetSample(count, quality);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::RSSetState(const Graphics::Rasterizer* pRasterizer)
{
	assert(m_meshShaderState);
	m_meshShaderState->RSSetState(pRasterizer);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::RSSetState(pRasterizer);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::RSSetState(Graphics::RasterizerPreset preset)
{
	assert(m_meshShaderState);
	m_meshShaderState->RSSetState(preset, m_meshShaderPipelineLib.get());
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::RSSetState(preset);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DSSetState(const Graphics::DepthStencil* pDepthStencil)
{
	assert(m_meshShaderState);
	m_meshShaderState->DSSetState(pDepthStencil);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::DSSetState(pDepthStencil);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DSSetState(Graphics::DepthStencilPreset preset)
{
	assert(m_meshShaderState);
	m_meshShaderState->DSSetState(preset, m_meshShaderPipelineLib.get());
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::DSSetState(preset);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::SetGraphicsShader(Shader::Stage stage, const Blob& shader)
{
	if (stage == Shader::Stage::MS || stage == Shader::Stage::AS)
	{
		assert(m_meshShaderState);
		m_meshShaderState->SetShader(stage, shader);
		m_isGraphicsDirty = true;
		m_isMeshDirty = true;
	}
	else if (stage == Shader::Stage::PS)
	{
		assert(m_meshShaderState);
		m_meshShaderState->SetShader(stage, shader);
		m_isMeshDirty = true;
		XUSG::EZ::CommandList_Impl<CoreList>::SetGraphicsShader(stage, shader);
	}
	else XUSG::EZ::CommandList_Impl<CoreList>::SetGraphicsShader(stage, shader);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::MSSetGraphicsShader(Shader::Stage stage, const Blob& shader)
{
	assert(m_meshShaderState);
	assert(stage == Shader::Stage::PS || stage == Shader::Stage::MS || stage == Shader::Stage::AS);
	m_meshShaderState->SetShader(stage, shader);
	m_isGraphicsDirty = true;
	m_isMeshDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::SetGraphicsNodeMask(uint32_t nodeMask)
{
	assert(m_meshShaderState);
	m_meshShaderState->SetNodeMask(nodeMask);
	m_isMeshDirty = true;
	XUSG::EZ::CommandList_Impl<CoreList>::SetGraphicsNodeMask(nodeMask);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DispatchMesh(uint32_t ThreadGroupCountX, uint32_t ThreadGroupCountY, uint32_t ThreadGroupCountZ)
{
	predispatchMesh();
	UltimateList::DispatchMesh(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DispatchMeshIndirect(CommandLayout* pCommandlayout, uint32_t maxCommandCount,
	Resource* pArgumentBuffer, uint64_t argumentBufferOffset, Resource* pCountBuffer, uint64_t countBufferOffset)
{
	preexecuteIndirect(pArgumentBuffer, pCountBuffer);
	predispatchMesh();

	CoreList::ExecuteIndirect(pCommandlayout, maxCommandCount,
		pArgumentBuffer, argumentBufferOffset, pCountBuffer, countBufferOffset);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::OMSetRenderTargets(uint32_t numRenderTargets,
	const XUSG::EZ::ResourceView* pRenderTargetViews,
	const XUSG::EZ::ResourceView* pDepthStencilView)
{
	// Set RTV barriers
	setBarriers(numRenderTargets, pRenderTargetViews);
	m_boundRenderTargets.assign(pRenderTargetViews, pRenderTargetViews + numRenderTargets);

	// Set DSV barriers
	m_hasBoundDepthStencil = pDepthStencilView != nullptr;
	if (pDepthStencilView)
	{
		m_boundDepthStencil = *pDepthStencilView;
		setBarriers(1, pDepthStencilView);
		const auto format = dynamic_cast<const Texture*>(pDepthStencilView->View->pResource)->GetFormat();
		m_graphicsState->OMSetDSVFormat(format);
		m_meshShaderState->OMSetDSVFormat(format);
	}
	else
	{
		m_graphicsState->OMSetDSVFormat(Format::UNKNOWN);
		m_meshShaderState->OMSetDSVFormat(Format::UNKNOWN);
	}

	m_graphicsState->OMSetNumRenderTargets(numRenderTargets);
	m_meshShaderState->OMSetNumRenderTargets(numRenderTargets);

	Descriptor pRTVs[8];
	for (auto i = 0u; i < numRenderTargets; ++i)
	{
		pRTVs[i] = pRenderTargetViews[i].View;
		const auto format = dynamic_cast<const Texture*>(pRTVs[i]->pResource)->GetFormat();
		m_graphicsState->OMSetRTVFormat(i, format);
		m_meshShaderState->OMSetRTVFormat(i, format);
	}

	for (auto i = numRenderTargets; i < 8; ++i)
	{
		m_graphicsState->OMSetRTVFormat(i, Format::UNKNOWN);
		m_meshShaderState->OMSetRTVFormat(i, Format::UNKNOWN);
	}

	m_isGraphicsDirty = true;
	m_isMeshDirty = true;

	CoreList::OMSetRenderTargets(numRenderTargets, pRTVs,
		pDepthStencilView ? &pDepthStencilView->View : nullptr);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGSetShaderLibrary(uint32_t index, const Blob& shaderLib, uint32_t numShaders, const wchar_t** pShaderNames)
{
	assert(m_workGraphState);
	m_workGraphState->SetShaderLibrary(index, shaderLib, numShaders, pShaderNames);
	m_isWGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGSetProgramName(const wchar_t* name)
{
	assert(m_workGraphState);
	m_workGraphState->SetProgramName(name);
	m_workGraphName = name;
	m_isWGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGOverrideDispatchGrid(const wchar_t* shaderName, uint32_t x, uint32_t y, uint32_t z, WorkGraph::BoolOverride isEntry)
{
	assert(m_workGraphState);
	m_workGraphState->OverrideDispatchGrid(shaderName, x, y, z, isEntry);
	m_isWGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGOverrideMaxDispatchGrid(const wchar_t* shaderName, uint32_t x, uint32_t y, uint32_t z, WorkGraph::BoolOverride isEntry)
{
	assert(m_workGraphState);
	m_workGraphState->OverrideMaxDispatchGrid(shaderName, x, y, z, isEntry);
	m_isWGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CGSetProgramName(const wchar_t* name)
{
	assert(m_computeGraphState);
	m_computeGraphState->SetProgramName(name);
	m_isCGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CGSetBytecode(const void* pBytecode, size_t bytecodeByteSize)
{
	assert(m_computeGraphState);
	m_computeGraphState->SetBytecode(pBytecode, bytecodeByteSize);
	m_isCGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::CGSetNodeMask(uint32_t nodeMask)
{
	assert(m_computeGraphState);
	m_computeGraphState->SetNodeMask(nodeMask);
	m_isCGStateDirty = true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DispatchGraph(uint32_t numNodeInputs, const NodeCPUInput* pNodeInputs, uint64_t nodeInputByteStride)
{
	predispatchGraph();
	UltimateList::DispatchGraph(numNodeInputs, pNodeInputs, nodeInputByteStride);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DispatchGraph(uint64_t nodeGPUInputAddress, bool isMultiNodes)
{
	predispatchGraph();
	UltimateList::DispatchGraph(nodeGPUInputAddress, isMultiNodes);
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::DispatchGraph(uint32_t numBindings, const ProgramBinding* pBindings)
{
	if (predispatchComputeGraph()) UltimateList::DispatchGraph(numBindings, pBindings);
}

template<typename CoreList, typename UltimateList>
const XUSG::PipelineLayout& XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::GetMSPipelineLayout() const
{
	return m_pipelineLayout;
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::GetMSConstantParamIndex(Shader::Stage stage) const
{
	return m_meshShaderConstantParamIndices[getShaderStageIndex(stage)];
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetIndex()
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return UINT32_MAX;

	return m_workGraphProperty->Index;
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetNumNodes()
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return 0;

	return static_cast<uint32_t>(m_workGraphProperty->NodeIDs.size());
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetNodeIndex(const WorkGraph::NodeID& nodeID)
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return UINT32_MAX;

	const auto it = m_workGraphProperty->NodeIndices.find(nodeID.Name);
	if (it == m_workGraphProperty->NodeIndices.cend()) return UINT32_MAX;

	return nodeID.ArrayIndex < it->second.size() ? it->second[nodeID.ArrayIndex] : UINT32_MAX;
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetNumEntrypoints()
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return 0;

	return static_cast<uint32_t>(m_workGraphProperty->EntrypointIDs.size());
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetEntrypointIndex(const WorkGraph::NodeID& nodeID)
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return UINT32_MAX;

	const auto it = m_workGraphProperty->EntryPointIndices.find(nodeID.Name);
	if (it == m_workGraphProperty->EntryPointIndices.cend()) return UINT32_MAX;

	return nodeID.ArrayIndex < it->second.size() ? it->second[nodeID.ArrayIndex] : UINT32_MAX;
}

template<typename CoreList, typename UltimateList>
uint32_t XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetEntrypointRecordSizeInBytes(uint32_t entryPointIndex)
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return 0;

	return entryPointIndex < m_workGraphProperty->RecordByteSizes.size() ?
		m_workGraphProperty->RecordByteSizes[entryPointIndex] : 0;
}

template<typename CoreList, typename UltimateList>
XUSG::WorkGraph::NodeID XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetNodeID(uint32_t nodeIndex)
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return WorkGraph::NodeID();

	return nodeIndex < m_workGraphProperty->NodeIDs.size() ?
		m_workGraphProperty->NodeIDs[nodeIndex] : WorkGraph::NodeID();
}

template<typename CoreList, typename UltimateList>
XUSG::WorkGraph::NodeID XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::WGGetEntrypointID(uint32_t entryPointIndex)
{
	getWorkGraphPipeline();
	if (!m_workGraphProperty) return WorkGraph::NodeID();

	return entryPointIndex < m_workGraphProperty->EntrypointIDs.size() ?
		m_workGraphProperty->EntrypointIDs[entryPointIndex] : WorkGraph::NodeID();
}

template<typename CoreList, typename UltimateList>
Ultimate::CommandList* XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::AsUltimateCommandList()
{
	return static_cast<Ultimate::CommandList*>(static_cast<UltimateList*>(this));
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::init(Ultimate::CommandList* pCommandList, uint32_t samplerHeapSize, uint32_t cbvSrvUavHeapSize)
{
	XUSG_N_RETURN(XUSG::EZ::CommandList_Impl<CoreList>::init(pCommandList, samplerHeapSize, cbvSrvUavHeapSize), false);
	XUSG_N_RETURN(adoptUltimate(pCommandList), false);

	if (hasMeshShader())
	{
		m_meshShaderPipelineLib = PipelineLib::MakeUnique(m_pDevice);
		m_meshShaderState = State::MakeUnique();
	}

	if (hasWorkGraph())
	{
		m_workGraphPipelineLib = WorkGraph::PipelineLib::MakeUnique(m_pDevice);
		m_workGraphState = WorkGraph::State::MakeUnique();
	}

	if (hasComputeGraph())
	{
		m_computeGraphPipelineLib = ComputeGraph::PipelineLib::MakeUnique(m_pDevice);
		m_computeGraphState = ComputeGraph::State::MakeUnique();
	}

	return true;
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::createMeshShaderPipelineLayouts(
	const uint32_t maxSamplers[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxCbvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxSrvsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t* pMaxUavsEachSpace[Shader::Stage::NUM_STAGE],
	const uint32_t maxCbvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxSrvSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t maxUavSpaces[Shader::Stage::NUM_STAGE],
	const uint32_t max32BitConstants[Shader::Stage::NUM_STAGE],
	const uint32_t constantSlots[Shader::Stage::NUM_STAGE],
	const uint32_t constantSpaces[Shader::Stage::NUM_STAGE],
	uint32_t slotExt, uint32_t spaceExt)
{
	// Create common mesh-shader pipeline layout
	auto paramIndex = 0u;
	const auto pipelineLayout = Util::PipelineLayout::MakeUnique();

	for (uint8_t i = 0; i < NUM_STAGE; ++i)
	{
		const auto& stage = getShaderStage(i);
		const auto stageMaxSamplers = maxSamplers ? maxSamplers[stage] : (i == PS ? 16 : 0);

		if (stageMaxSamplers > 0)
		{
			pipelineLayout->SetRange(paramIndex, DescriptorType::SAMPLER, stageMaxSamplers, 0,
				spaceStart(stage, DescriptorType::SAMPLER), DescriptorFlag::DESCRIPTORS_VOLATILE);
			pipelineLayout->SetShaderStage(paramIndex++, stage);
		}
	}

	for (uint8_t i = 0; i < NUM_STAGE; ++i)
	{
		const auto& stage = getShaderStage(i);
		const auto stageMaxCbvSpaces = maxCbvSpaces ? maxCbvSpaces[stage] : 1;
		const auto stageMaxSrvSpaces = maxSrvSpaces ? maxSrvSpaces[stage] : 1;
		const auto stageMaxUavSpaces = maxUavSpaces ? maxUavSpaces[stage] : 1;
		const auto maxSpaces = (max)(stageMaxCbvSpaces, (max)(stageMaxSrvSpaces, stageMaxUavSpaces));

		auto& descriptorTables = m_cbvSrvUavTables[stage];
		auto& tableDirty = m_cbvSrvUavTableDirty[stage];
		if (descriptorTables[static_cast<uint32_t>(DescriptorType::CBV)].empty())
			descriptorTables[static_cast<uint32_t>(DescriptorType::CBV)].resize(stageMaxCbvSpaces);
		if (tableDirty[static_cast<uint32_t>(DescriptorType::CBV)].empty())
			tableDirty[static_cast<uint32_t>(DescriptorType::CBV)].resize(stageMaxCbvSpaces);
		if (descriptorTables[static_cast<uint32_t>(DescriptorType::SRV)].empty())
			descriptorTables[static_cast<uint32_t>(DescriptorType::SRV)].resize(stageMaxSrvSpaces);
		if (tableDirty[static_cast<uint32_t>(DescriptorType::SRV)].empty())
			tableDirty[static_cast<uint32_t>(DescriptorType::SRV)].resize(stageMaxSrvSpaces);
		if (descriptorTables[static_cast<uint32_t>(DescriptorType::UAV)].empty())
			descriptorTables[static_cast<uint32_t>(DescriptorType::UAV)].resize(stageMaxUavSpaces);
		if (tableDirty[static_cast<uint32_t>(DescriptorType::UAV)].empty())
			tableDirty[static_cast<uint32_t>(DescriptorType::UAV)].resize(stageMaxUavSpaces);

		auto& spaceToParamIndexMap = m_meshShaderSpaceToParamIndexMap[i];
		spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::CBV)].resize(stageMaxCbvSpaces);
		spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::SRV)].resize(stageMaxSrvSpaces);
		spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::UAV)].resize(stageMaxUavSpaces);

		const auto num32BitValues = max32BitConstants ? max32BitConstants[stage] : 0;
		const auto constantSpace = constantSpaces ? constantSpaces[stage] : spaceStart(stage, DescriptorType::CBV);
		const auto constantSlot = constantSlots ? constantSlots[stage] : 0;
		const auto cbvSpaceStart = spaceStart(stage, DescriptorType::CBV);
		const auto srvSpaceStart = spaceStart(stage, DescriptorType::SRV);
		const auto uavSpaceStart = spaceStart(stage, DescriptorType::UAV);

		for (auto s = 0u; s < maxSpaces; ++s)
		{
			if (s < stageMaxCbvSpaces)
			{
				auto maxDescriptors = pMaxCbvsEachSpace && pMaxCbvsEachSpace[stage] ? pMaxCbvsEachSpace[stage][s] : 14;
				auto slot = 0;
				if (cbvSpaceStart + s == constantSpace && num32BitValues > 0)
				{
					maxDescriptors = constantSlot ? (min)(maxDescriptors, constantSlot) : maxDescriptors - 1;
					slot = constantSlot ? 0 : 1;
				}
				spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::CBV)][s] = paramIndex;
				pipelineLayout->SetRange(paramIndex, DescriptorType::CBV, maxDescriptors, slot, cbvSpaceStart + s,
					DescriptorFlag::DESCRIPTORS_VOLATILE);
				pipelineLayout->SetShaderStage(paramIndex++, stage);
			}

			if (s < stageMaxSrvSpaces)
			{
				const auto maxDescriptors = pMaxSrvsEachSpace && pMaxSrvsEachSpace[stage] ? pMaxSrvsEachSpace[stage][s] : 32;
				spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::SRV)][s] = paramIndex;
				pipelineLayout->SetRange(paramIndex, DescriptorType::SRV, maxDescriptors, 0, srvSpaceStart + s,
					DescriptorFlag::DESCRIPTORS_VOLATILE);
				pipelineLayout->SetShaderStage(paramIndex++, stage);
			}

			if (s < stageMaxUavSpaces)
			{
				const auto maxDescriptors = pMaxUavsEachSpace && pMaxUavsEachSpace[stage] ? pMaxUavsEachSpace[stage][s] : 16;
				spaceToParamIndexMap[static_cast<uint32_t>(DescriptorType::UAV)][s] = paramIndex;
				pipelineLayout->SetRange(paramIndex, DescriptorType::UAV, maxDescriptors, 0, uavSpaceStart + s,
					DescriptorFlag::DESCRIPTORS_VOLATILE);
				pipelineLayout->SetShaderStage(paramIndex++, stage);
			}
		}

		if (num32BitValues > 0)
		{
			m_meshShaderConstantParamIndices[i] = paramIndex;
			pipelineLayout->SetConstants(paramIndex++, num32BitValues, constantSlot, constantSpace, stage);
		}
	}

	pipelineLayout->SetRange(paramIndex++, DescriptorType::UAV, 1, slotExt, spaceExt);

	XUSG_X_RETURN(m_pipelineLayout, pipelineLayout->GetPipelineLayout(m_pipelineLayoutLib.get(),
		PipelineLayoutFlag::NONE, L"EZMeshShaderLayout"), false);

	return true;
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::predispatchMesh()
{
	// Set barrier command
	CoreList::Barrier(static_cast<uint32_t>(m_barriers.size()), m_barriers.data());
	m_barriers.clear();

	// Clear DSVs, RTVs, and UAVs
	clearDSVs();
	clearRTVs();
	clearUAVs();

	// Create pipeline for dynamic states
	assert(m_meshShaderState);
	if (m_isMeshDirty)
	{
		m_meshShaderState->SetPipelineLayout(m_pipelineLayout);
		const auto pipeline = m_meshShaderState->GetPipeline(m_meshShaderPipelineLib.get());
		if (pipeline)
		{
			m_meshPipeline = pipeline;
			m_isMeshDirty = false;
		}
	}
	if (m_meshPipeline && m_pipeline != m_meshPipeline)
	{
		CoreList::SetGraphicsPipelineLayout(m_pipelineLayout);
		setGraphicsDescriptorsDirty();
		CoreList::SetPipelineState(m_meshPipeline);
		m_pipeline = m_meshPipeline;
	}

	// Set descriptor tables
	for (uint8_t i = 0; i < NUM_STAGE; ++i)
	{
		const auto& stage = getShaderStage(i);

		// Create and set sampler table
		auto& samplerTable = m_samplerTables[stage];
		if (samplerTable && m_samplerDirty[stage])
		{
			const auto descriptorTable = samplerTable->GetSamplerTable(m_descriptorTableLib.get());
			if (descriptorTable) CoreList::SetGraphicsDescriptorTable(i, descriptorTable);
			m_samplerDirty[stage] = false;
		}

		// Create and set CBV/SRV/UAV tables
		for (uint8_t t = 0; t < CbvSrvUavTypes; ++t)
		{
			auto& cbvSrvUavTables = m_cbvSrvUavTables[stage][t];
			auto& tableDirty = m_cbvSrvUavTableDirty[stage][t];
			const auto numSpaces = static_cast<uint32_t>(cbvSrvUavTables.size());
			for (auto s = 0u; s < numSpaces; ++s)
			{
				auto& cbvSrvUavTable = cbvSrvUavTables[s];
				if (cbvSrvUavTable && tableDirty[s])
				{
					const auto descriptorTable = cbvSrvUavTable->GetCbvSrvUavTable(m_descriptorTableLib.get());
					if (descriptorTable) CoreList::SetGraphicsDescriptorTable(
						m_meshShaderSpaceToParamIndexMap[i][t][s], descriptorTable);
					tableDirty[s] = false;
				}
			}
		}
	}

	for (const auto& set : m_graphicsSetDescriptorTables)
	{
		const auto stageIdx = getShaderStageIndex(set.Stage);
		const auto spaceIndex = set.Space - spaceStart(set.Stage, set.Type);
		const auto& paramIdx = m_meshShaderSpaceToParamIndexMap[stageIdx][static_cast<uint32_t>(set.Type)][spaceIndex];
		CoreList::SetGraphicsDescriptorTable(paramIdx, set.Table);
	}
	m_graphicsSetDescriptorTables.clear();

	for (const auto& set : m_graphicsSetSingle32BitConstants)
	{
		const auto stageIdx = getShaderStageIndex(set.Stage);
		const auto& paramIdx = m_meshShaderConstantParamIndices[stageIdx];
		CoreList::SetGraphics32BitConstant(paramIdx, set.SrcData, set.Offset);
	}
	m_graphicsSetSingle32BitConstants.clear();

	for (const auto& set : m_graphicsSet32BitConstants)
	{
		const auto stageIdx = getShaderStageIndex(set.Stage);
		const auto& paramIdx = m_meshShaderConstantParamIndices[stageIdx];
		CoreList::SetGraphics32BitConstants(paramIdx, set.Num32BitValues, set.pSrcData, set.Offset);
	}
	m_graphicsSet32BitConstants.clear();
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::predispatchGraph()
{
	// Set barrier command
	CoreList::Barrier(static_cast<uint32_t>(m_barriers.size()), m_barriers.data());
	m_barriers.clear();

	// Clear UAVs
	clearUAVs();

	// Create pipeline for dynamic states
	getWorkGraphPipeline();

	// Create and set sampler table
	auto& samplerTable = m_samplerTables[Shader::Stage::CS];
	if (samplerTable && m_samplerDirty[Shader::Stage::CS])
	{
		const auto descriptorTable = samplerTable->GetSamplerTable(m_descriptorTableLib.get());
		if (descriptorTable) CoreList::SetComputeDescriptorTable(0, descriptorTable);
		m_samplerDirty[Shader::Stage::CS] = false;
	}

	// Create and set CBV/SRV/UAV tables
	for (uint8_t t = 0; t < CbvSrvUavTypes; ++t)
	{
		auto& cbvSrvUavTables = m_cbvSrvUavTables[Shader::Stage::CS][t];
		auto& tableDirty = m_cbvSrvUavTableDirty[Shader::Stage::CS][t];
		const auto numSpaces = static_cast<uint32_t>(cbvSrvUavTables.size());
		for (auto s = 0u; s < numSpaces; ++s)
		{
			auto& cbvSrvUavTable = cbvSrvUavTables[s];
			if (cbvSrvUavTable && tableDirty[s])
			{
				const auto descriptorTable = cbvSrvUavTable->GetCbvSrvUavTable(m_descriptorTableLib.get());
				if (descriptorTable) CoreList::SetComputeDescriptorTable(
					m_computeSpaceToParamIndexMap[t][s], descriptorTable);
				tableDirty[s] = false;
			}
		}
	}

	for (const auto& set : m_computeSetDescriptorTables)
	{
		const auto spaceIndex = set.Space - spaceStart(Shader::Stage::CS, set.Type);
		CoreList::SetComputeDescriptorTable(m_computeSpaceToParamIndexMap[static_cast<uint32_t>(set.Type)][spaceIndex], set.Table);
	}
	m_computeSetDescriptorTables.clear();
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::predispatchComputeGraph()
{
	// Set barrier command
	CoreList::Barrier(static_cast<uint32_t>(m_barriers.size()), m_barriers.data());
	m_barriers.clear();

	// Clear UAVs
	clearUAVs();

	// Create pipeline for dynamic states
	return getComputeGraphPipeline();
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::getWorkGraphPipeline()
{
	// Create pipeline for dynamic states
	assert(m_workGraphState);
	if (m_isWGStateDirty)
	{
		m_workGraphState->SetGlobalPipelineLayout(m_pipelineLayouts[COMPUTE]);
		const auto pipeline = m_workGraphState->GetPipeline(m_workGraphPipelineLib.get());
		if (pipeline)
		{
			m_workGraphPipeline = pipeline;
			if (m_program != pipeline)
			{
				auto flags = WorkGraphFlag::NONE;
				const auto workGraphName = m_workGraphName.c_str();
				const auto workGraphIndex = m_workGraphState->GetWorkGraphIndex(workGraphName);
				assert(m_workGraphName == m_workGraphState->GetProgramName(workGraphIndex));

				auto& workGraphProperties = m_workGraphProperties[pipeline];
				if (workGraphProperties.size() <= workGraphIndex) workGraphProperties.resize(workGraphIndex + 1);
				auto& workGraph = workGraphProperties[workGraphIndex];
				m_workGraphProperty = &workGraph;

				if (workGraph.RecordByteSizes.empty())
				{
					assert(workGraph.EntrypointIDs.empty());
					assert(workGraph.NodeIDs.empty());
					assert(!workGraph.BackingMemory);
					assert(workGraph.EntryPointIndices.empty());
					assert(workGraph.NodeIndices.empty());

					workGraph.Index = workGraphIndex;
					workGraph.Identifier = m_workGraphState->GetProgramIdentifier(workGraphName);

					const auto numEntryPoints = m_workGraphState->GetNumEntrypoints(workGraph.Index);
					workGraph.EntrypointIDs.resize(numEntryPoints);
					workGraph.RecordByteSizes.resize(numEntryPoints);
					for (auto i = 0u; i < numEntryPoints; ++i)
					{
						const auto nodeID = m_workGraphState->GetEntrypointID(workGraph.Index, i);

						auto& entryPointIndices = workGraph.EntryPointIndices[nodeID.Name];
						if (entryPointIndices.size() <= nodeID.ArrayIndex) entryPointIndices.resize(nodeID.ArrayIndex + 1);
						entryPointIndices[nodeID.ArrayIndex] = m_workGraphState->GetEntrypointIndex(workGraph.Index, nodeID);

						workGraph.RecordByteSizes[i] = m_workGraphState->GetEntrypointRecordSizeInBytes(workGraph.Index, i);
						workGraph.EntrypointIDs[i] = nodeID;
					}

					const auto numNodes = m_workGraphState->GetNumNodes(workGraphIndex);
					workGraph.NodeIDs.resize(numNodes);
					for (auto i = 0u; i < numNodes; ++i)
					{
						const auto nodeID = m_workGraphState->GetNodeID(workGraphIndex, i);

						auto& nodeIndices = workGraph.NodeIndices[nodeID.Name];
						if (nodeIndices.size() <= nodeID.ArrayIndex) nodeIndices.resize(nodeID.ArrayIndex + 1);
						nodeIndices[nodeID.ArrayIndex] = m_workGraphState->GetNodeIndex(workGraphIndex, nodeID);

						workGraph.NodeIDs[i] = m_workGraphState->GetNodeID(workGraphIndex, i);
					}

					WorkGraph::MemoryRequirements memoryReq;
					m_workGraphState->GetMemoryRequirements(workGraphIndex, &memoryReq);

					workGraph.BackingMemory = Buffer::MakeUnique();
					workGraph.BackingMemory->Create(m_pDevice, memoryReq.MaxByteSize,
						ResourceFlag::ALLOW_UNORDERED_ACCESS | ResourceFlag::DENY_SHADER_RESOURCE,
						MemoryType::DEFAULT, 0, nullptr, 0, nullptr, MemoryFlag::NONE,
						(m_workGraphName + L".BackingMemory").c_str());
					flags = WorkGraphFlag::INITIALIZE;
				}

				UltimateList::SetProgram(ProgramType::WORK_GRAPH, workGraph.Identifier, flags,
					workGraph.BackingMemory->GetVirtualAddress(), workGraph.BackingMemory->GetWidth());
				m_program = pipeline;
			}

			// Different from other types of state objects, m_workGraphState cannot be reused
			// for the next different pipeline, so we need to remake it
			m_workGraphState = WorkGraph::State::MakeUnique();
			m_isWGStateDirty = false;
		}
	}

	if (m_workGraphPipeline && m_program != m_workGraphPipeline)
	{
		UltimateList::SetProgram(ProgramType::WORK_GRAPH, m_workGraphProperty->Identifier, WorkGraphFlag::NONE,
			m_workGraphProperty->BackingMemory->GetVirtualAddress(), m_workGraphProperty->BackingMemory->GetWidth());
		m_program = m_workGraphPipeline;
	}
}

template<typename CoreList, typename UltimateList>
bool XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::getComputeGraphPipeline()
{
	assert(m_computeGraphState);
	if (m_isCGStateDirty)
	{
		const auto pipeline = m_computeGraphState->GetPipeline(m_computeGraphPipelineLib.get());
		assert(pipeline);
		if (!pipeline) return false;

		m_computeGraphPipeline = pipeline;
		m_isCGStateDirty = false;
	}

	if (m_computeGraphPipeline && m_program != m_computeGraphPipeline)
	{
		UltimateList::SetProgram(ProgramType::MLIR_PROGRAM, m_computeGraphState->GetProgramIdentifier());
		m_program = m_computeGraphPipeline;
	}

	return true;
}

template<typename CoreList, typename UltimateList>
const XUSG::Shader::Stage& XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::getShaderStage(uint8_t index) const
{
	static const Shader::Stage stages[] =
	{
		Shader::Stage::PS,
		Shader::Stage::MS,
		Shader::Stage::AS
	};
	assert(stages[PS] == Shader::Stage::PS);
	assert(stages[MS] == Shader::Stage::MS);
	assert(stages[AS] == Shader::Stage::AS);

	return stages[index];
}

template<typename CoreList, typename UltimateList>
typename XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::StageIndex XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::getShaderStageIndex(Shader::Stage stage) const
{
	switch (stage)
	{
	case Shader::Stage::PS:
		return PS;
	case Shader::Stage::MS:
		return MS;
	case Shader::Stage::AS:
		return AS;
	default:
		assert(!"Invalid shader stage");
		return PS;
	}
}

template<typename CoreList, typename UltimateList>
void XUSG::Ultimate::EZ::CommandList_Impl<CoreList, UltimateList>::queueResourceBarrier(vector<XUSG::ResourceBarrier>& barriers,
	Resource* pResource, ResourceState state, uint32_t subresource)
{
	assert(pResource);

	const auto start = barriers.size();
	barriers.resize(start + 1);
	const auto count = pResource->SetBarrier(&barriers[start], state, 0, subresource);
	if (count < 1) barriers.resize(start);
}

#ifdef _WIN32
bool XUSG::Ultimate::EZ::CommandList_DX12::adoptUltimate(Ultimate::CommandList* pCommandList)
{
	m_commandListU = dynamic_cast<Ultimate::CommandList_DX12*>(pCommandList)->GetGraphicsCommandList();

	return true;
}
#endif

#ifdef _WIN32
bool XUSG::Ultimate::EZ::CommandList_DX12::hasMeshShader() const
{
	return m_commandListU != nullptr;
}

bool XUSG::Ultimate::EZ::CommandList_DX12::hasWorkGraph() const
{
	return m_commandListU != nullptr;
}

bool XUSG::Ultimate::EZ::CommandList_DX12::hasComputeGraph() const
{
	return m_commandListU != nullptr;
}
#endif

#ifndef XUSG_NO_VULKAN
bool XUSG::Ultimate::EZ::CommandList_VK::adoptUltimate(Ultimate::CommandList* pCommandList)
{
	if (pCommandList != static_cast<Ultimate::CommandList*>(this))
	{
		const auto pUltimate = dynamic_cast<Ultimate::CommandList_VK*>(pCommandList);
		if (pUltimate) AttachUltimate(*pUltimate);
	}

	return createInterface();
}

bool XUSG::Ultimate::EZ::CommandList_VK::hasMeshShader() const
{
	return true;
}

bool XUSG::Ultimate::EZ::CommandList_VK::hasWorkGraph() const
{
	return false;
}

bool XUSG::Ultimate::EZ::CommandList_VK::hasComputeGraph() const
{
	return false;
}
#endif

#ifdef _WIN32
template class XUSG::Ultimate::EZ::CommandList_Impl<XUSG::CommandList_DX12, Ultimate::CommandList_DX12>;
#endif
#ifndef XUSG_NO_VULKAN
template class XUSG::Ultimate::EZ::CommandList_Impl<XUSG::CommandList_VK, Ultimate::CommandList_VK>;
#endif
