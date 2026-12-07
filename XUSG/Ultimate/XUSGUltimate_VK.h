//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#pragma once

#include "Core/XUSGCommand_VK.h"
#include "Core/XUSGResource_VK.h"
#include "Core/XUSGPipelineLayout_VK.h"
#include "XUSGUltimate.h"

namespace XUSG
{
	namespace Ultimate
	{
		class CommandList_VK :
			public virtual CommandList,
			public virtual XUSG::CommandList_VK
		{
		public:
			CommandList_VK();
			CommandList_VK(XUSG::CommandList& commandList);
			virtual ~CommandList_VK();

			bool Create(Device* pDevice, uint32_t nodeMask, CommandListType type,
				uint8_t numAllocators, CommandAllocator* const* ppAllocators, const Pipeline& pipeline,
				const wchar_t* name = nullptr);
			void AttachUltimate(const CommandList_VK& source);
			void* GetUltimateBackend();

			using XUSG::CommandList_VK::Barrier;
			void Barrier(uint32_t numBarrierGroups, BarrierGroup* pBarrierGroups);
			void Barrier(uint32_t numBufferBarriers, ResourceBarrier* pBufferBarriers,
				uint32_t numTextureBarriers, ResourceBarrier* pTextureBarriers,
				uint32_t numGlobalBarriers, ResourceBarrier* pGlobalBarriers);
			void SignalBarrier(uint32_t numBarrierGroups, BarrierGroup* pBarrierGroups,
				Fence* pFence, uint64_t fenceValue);
			void WaitBarrier(uint32_t numBarrierGroups, BarrierGroup* pBarrierGroups,
				uint32_t numFences, Fence* const* ppFences, const uint64_t* pFenceValues);
			void SetSamplePositions(uint8_t numSamplesPerPixel, uint8_t numPixels, SamplePosition* pPositions) const;
			void ResolveSubresourceRegion(Resource* pDstResource, uint32_t dstSubresource,
				uint32_t dstX, uint32_t dstY, Resource* pSrcResource, uint32_t srcSubresource,
				const RectRange& srcRect, Format format, ResolveMode resolveMode) const;

			void RSSetShadingRate(ShadingRate baseShadingRate, const ShadingRateCombiner* pCombiners) const;
			void RSSetShadingRateImage(Resource* pShadingRateImage) const;
			void DispatchMesh(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ) const;

			void SetStateObject(const Pipeline& stateObject) const;
			void SetProgram(ProgramType type, ProgramIdentifier identifier, WorkGraphFlag flags = WorkGraphFlag::NONE,
				uint64_t backingMemoryAddress = 0, uint64_t backingMemoryByteSize = 0,
				uint64_t localRootArgTableAddress = 0, uint64_t localRootArgTableByteSize = 0,
				uint64_t localRootArgTableByteStride = 0);
			void DispatchGraph(uint32_t numNodeInputs, const NodeCPUInput* pNodeInputs, uint64_t nodeInputByteStride = 0);
			void DispatchGraph(uint64_t nodeGPUInputAddress, bool isMultiNodes = false);
			void DispatchGraph(uint32_t numBindings, const ProgramBinding* pBindings);

			void ConvertLinearAlgebraMatrix(const LinearAlgebraMatrixConversionInfo* pConversions, uint32_t numConversions);

			void CopyBufferRegions(uint32_t numRegions, Resource* const* ppDestBuffers, const uint64_t* pDestOffsets,
				Resource* const* ppSourceBuffers, const uint64_t* pSourceOffsets, const uint64_t* pSizes);
			void CopyTextureRegions(uint32_t numCopyDescs, const TextureCopyDesc* pCopyDescs);
			void CopyResources(uint32_t numSourceDestPairs, Resource* const* ppDestResources,
				Resource* const* ppSourceResources);
			void CopyTilesAsync(Resource* pTiledResource, const TiledResourceCoord* pTileRegionStartCoord,
				const TileRegionSize& tileRegionSize, Resource* pBuffer, uint64_t bufferOffset,
				TileCopyFlag flags = TileCopyFlag::NONE);
			void ResolveSubresourceRegionAsync(Resource* pDstResource, uint32_t dstSubresource,
				uint32_t dstX, uint32_t dstY, Resource* pSrcResource, uint32_t srcSubresource,
				const RectRange* pSrcRect, Format format, ResolveMode resolveMode);
			void ResolveQueryDataAsync(const QueryHeap& queryHeap, QueryType type, uint32_t startIndex,
				uint32_t numQueries, Resource* pDestBuffer, uint64_t destOffset);
			void ClearBoundDepthStencilView(ClearFlag clearFlags, float depth, uint8_t stencil = 0,
				uint32_t numRegions = 0, const BoxRange* pRegions = nullptr);
			void ClearBoundRenderTargetViews(uint32_t renderTargetMask, const ClearData* pClearValues,
				const uint32_t* pNumRegions = nullptr, const BoxRange* const* ppRegions = nullptr);
			void ClearTextureSubresources(uint32_t numClearDescs, const ClearTextureDesc* pClearDescs);
			void FillBuffers(uint32_t numFillDescs, const FillBufferDesc* pFillDescs);

		protected:
			struct CachedView
			{
				VkImage Image;
				VkFormat Format;
				VkImageViewType Type;
				uint32_t Mip;
				uint32_t Layer;
				VkImageAspectFlags Aspect;
				VkImageView View;
			};

			bool createInterface();
			const void* renderingPNext() const;
			void loadProcs();
			void prepareFenceBarrierGroups(uint32_t numBarrierGroups, BarrierGroup* pBarrierGroups,
				VkMemoryBarrier2& memory) const;
			void flushBarriers(VkMemoryBarrier2& memory) const;
			void addBarrier(const ResourceBarrier& barrier, VkMemoryBarrier2& memory) const;
			bool ultimateBarriersTouchBoundAttachment(uint32_t numBarriers, const ResourceBarrier* pBarriers) const;
			void prepareUltimateBarriersOutsidePass(uint32_t numBarriers, const ResourceBarrier* pBarriers) const;
			void resolveMinMax(Resource* pDstResource, uint32_t dstSubresource, uint32_t dstX, uint32_t dstY,
				Resource* pSrcResource, uint32_t srcSubresource, const RectRange& srcRect,
				ResolveMode resolveMode) const;
			bool viewCached(const CachedView& cached, const XUSG::Resource_VK* pResource, uint32_t mip,
				uint32_t layer, VkImageAspectFlags aspect, VkImageViewType type) const;
			bool cachedView(CachedView& cached, const XUSG::Resource_VK* pResource, uint32_t mip,
				uint32_t layer, VkImageAspectFlags aspect, VkImageViewType type) const;

			struct UltimateState
			{
				~UltimateState();

				Device_VK*								m_pDevice = nullptr;
				PFN_vkCmdSetFragmentShadingRateKHR		m_setShadingRate = nullptr;
				PFN_vkCmdDrawMeshTasksEXT				m_drawMesh = nullptr;
				CachedView	m_shadingRate = {};
				CachedView	m_resolveSrc = {};
				CachedView	m_resolveDst = {};
				VkRenderingFragmentShadingRateAttachmentInfoKHR m_shadingRateInfo = {};
			};

#if defined(VK_EXT_cooperative_vector)
			std::vector<VkConvertCooperativeVectorMatrixInfoEXT>	m_matrixConversions;
#elif defined(VK_NV_cooperative_vector)
			std::vector<VkConvertCooperativeVectorMatrixInfoNV>	m_matrixConversions;
#endif
#if defined(VK_EXT_cooperative_vector) || defined(VK_NV_cooperative_vector)
			std::vector<size_t>	m_matrixDstSizes;
#endif
			std::shared_ptr<UltimateState> m_ultimate;
		};

		void GetVKLinearAlgebraMatrixInfo(const Device* pDevice, LinearAlgebraMatrixInfo& matrixInfo);

		class PipelineLayoutLib_VK :
			public XUSG::PipelineLayoutLib_VK,
			public virtual PipelineLayoutLib
		{
		public:
			PipelineLayoutLib_VK();
			PipelineLayoutLib_VK(Device* pDevice);
			virtual ~PipelineLayoutLib_VK();

			PipelineLayout CreateRootSignatureFromLibSubobject(const Blob& blobLib,
				const wchar_t* name, uint32_t nodeMask = 0);
			PipelineLayout GetRootSignatureFromLibSubobject(const Blob& blobLib,
				const wchar_t* name, bool create = true, uint32_t nodeMask = 0);

		protected:
			virtual PipelineLayout createRootSignatureFromLibSubobject(const std::string& key,
				const Blob& blobLib, const wchar_t* name, uint32_t nodeMask);
			PipelineLayout getRootSignatureFromLibSubobject(const std::string& key, const Blob& blobLib,
				const wchar_t* name, bool create, uint32_t nodeMask);
		};

		class SamplerFeedBack_VK :
			public virtual SamplerFeedBack,
			public virtual Texture_VK
		{
		public:
			SamplerFeedBack_VK();
			~SamplerFeedBack_VK();

			using Resource_VK::Create;
			bool Create(Device* pDevice, Texture* pTarget, Format format, uint32_t mipRegionWidth,
				uint32_t mipRegionHeight, uint32_t mipRegionDepth, ResourceFlag resourceFlags = ResourceFlag::NONE,
				bool isCubeMap = false, MemoryFlag memoryFlags = MemoryFlag::NONE, const wchar_t* name = nullptr,
				uint16_t srvComponentMapping = XUSG_DEFAULT_SRV_COMPONENT_MAPPING,
				const TextureLayoutDesc& textureLayout = {},
				uint32_t maxThreads = 1);
			bool Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, Texture* pTarget,
				Format format, uint32_t mipRegionWidth, uint32_t mipRegionHeight, uint32_t mipRegionDepth,
				ResourceFlag resourceFlags = ResourceFlag::NONE, bool isCubeMap = false,
				const wchar_t* name = nullptr, uint16_t srvComponentMapping = XUSG_DEFAULT_SRV_COMPONENT_MAPPING,
				const TextureLayoutDesc& textureLayout = {},
				uint32_t maxThreads = 1);
			bool CreateResource(Device* pDevice, Texture* pTarget, Format format, uint32_t mipRegionWidth,
				uint32_t mipRegionHeight, uint32_t mipRegionDepth, ResourceFlag resourceFlags = ResourceFlag::NONE,
				bool isCubeMap = false, MemoryFlag memoryFlags = MemoryFlag::NONE,
				ResourceState initialResourceState = ResourceState::COMMON,
				const TextureLayoutDesc& textureLayout = {},
				uint32_t maxThreads = 1);
			bool CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset, Texture* pTarget,
				Format format, uint32_t mipRegionWidth, uint32_t mipRegionHeight, uint32_t mipRegionDepth,
				ResourceFlag resourceFlags = ResourceFlag::NONE, bool isCubeMap = false,
				ResourceState initialResourceState = ResourceState::COMMON,
				const TextureLayoutDesc& textureLayout = {},
				uint32_t maxThreads = 1);

			Descriptor CreateUAV(Resource* pTarget);
		};
	}
}
