//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "XUSG_DX12.h"
#include "XUSGCommand_DX12.h"
#include "XUSGResource_DX12.h"
#include "XUSGDescriptor_DX12.h"
#include "XUSGEnum_DX12.h"

using namespace std;
using namespace XUSG;

CommandAllocator_DX12::CommandAllocator_DX12() :
	m_pDevice(nullptr)
{
}

CommandAllocator_DX12::~CommandAllocator_DX12()
{
}

bool CommandAllocator_DX12::Create(Device* pDevice, CommandListType type, const wchar_t* name)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());

	assert(pDxDevice);
	V_RETURN(pDxDevice->CreateCommandAllocator(GetDX12CommandListType(type),
		IID_PPV_ARGS(&m_commandAllocator)), cerr, false);
	if (name) m_commandAllocator->SetName(name);

	m_pDevice = pDevice;

	return true;
}

bool CommandAllocator_DX12::Reset()
{
	V_RETURN(m_commandAllocator->Reset(), cerr, false);

	return true;
}

void CommandAllocator_DX12::Create(uint64_t nativeHandle, Device* pDevice)
{
	m_commandAllocator = reinterpret_cast<ID3D12CommandAllocator*>(nativeHandle);
	m_pDevice = pDevice;
}

uint64_t CommandAllocator_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uint64_t>(m_commandAllocator.get());
}

void* CommandAllocator_DX12::GetDeviceNativeHandle() const
{
	com_ptr<ID3D12Device> device;
	V_RETURN(m_commandAllocator->GetDevice(IID_PPV_ARGS(&device)), cerr, nullptr);

	return device.get();
}

Device* CommandAllocator_DX12::GetDevice() const
{
	return m_pDevice;
}

//--------------------------------------------------------------------------------------

CommandList_DX12::CommandList_DX12() :
	m_pDevice(nullptr),
	m_descriptorHeapStarts(),
	m_rtvStride(0),
	m_dsvStride(0)
{
}

CommandList_DX12::~CommandList_DX12()
{
}

bool CommandList_DX12::Create(Device* pDevice, uint32_t nodeMask, CommandListType type, uint8_t numAllocators,
	CommandAllocator* const* ppAllocators, const Pipeline& pipeline, const wchar_t* name)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());
	assert(pDxDevice);
	assert(numAllocators && ppAllocators);

	m_commandAllocators.resize(numAllocators);
	for (uint8_t i = 0; i < numAllocators; ++i)
	{
		assert(ppAllocators[i]);
		m_commandAllocators[i] = reinterpret_cast<ID3D12CommandAllocator*>(ppAllocators[i]->GetNativeHandle());
		assert(m_commandAllocators[i]);
	}

	V_RETURN(pDxDevice->CreateCommandList(nodeMask, GetDX12CommandListType(type), m_commandAllocators[0],
		static_cast<ID3D12PipelineState*>(pipeline), IID_PPV_ARGS(&m_commandList)), cerr, false);
	if (name) m_commandList->SetName(name);

	m_pDevice = pDevice;
	m_rtvStride = pDxDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	m_dsvStride = pDxDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

	D3D12_DESCRIPTOR_HEAP_DESC desc = {};
	desc.NumDescriptors = D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT + 1; // Extra one for clear
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	m_rtvHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_rtvHeap)), cerr, false);
	if (name) m_rtvHeap->SetName((wstring(name) + L".RtvHeap").c_str());

	desc.NumDescriptors = 2; // Extra one for clear
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
	m_dsvHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_dsvHeap)), cerr, false);
	if (name) m_dsvHeap->SetName((wstring(name) + L".DsvHeap").c_str());

	desc.NumDescriptors = 1;
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	m_uavHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_uavHeap)), cerr, false);
	if (name) m_uavHeap->SetName((wstring(name) + L".UavHeap").c_str());

	return true;
}

bool CommandList_DX12::Close() const
{
	V_RETURN(m_commandList->Close(), cerr, false);

	return true;
}

bool CommandList_DX12::Reset(uint8_t allocatorIndex, const Pipeline& initialState) const
{
	assert(allocatorIndex < m_commandAllocators.size());
	V_RETURN(m_commandList->Reset(m_commandAllocators[allocatorIndex],
		static_cast<ID3D12PipelineState*>(initialState)), cerr, false);

	return true;
}

void CommandList_DX12::ClearState(const Pipeline& initialState) const
{
	m_commandList->ClearState(static_cast<ID3D12PipelineState*>(initialState));
}

void CommandList_DX12::Draw(uint32_t vertexCountPerInstance, uint32_t instanceCount,
	uint32_t startVertexLocation, uint32_t startInstanceLocation) const
{
	m_commandList->DrawInstanced(vertexCountPerInstance, instanceCount,
		startVertexLocation, startInstanceLocation);
}

void CommandList_DX12::DrawIndexed(uint32_t indexCountPerInstance, uint32_t instanceCount,
	uint32_t startIndexLocation, int32_t baseVertexLocation, uint32_t startInstanceLocation) const
{
	m_commandList->DrawIndexedInstanced(indexCountPerInstance, instanceCount,
		startIndexLocation, baseVertexLocation, startInstanceLocation);
}

void CommandList_DX12::Dispatch(uint32_t threadGroupCountX, uint32_t threadGroupCountY, uint32_t threadGroupCountZ) const
{
	m_commandList->Dispatch(threadGroupCountX, threadGroupCountY, threadGroupCountZ);
}

void CommandList_DX12::CopyBufferRegion(Resource* pDstBuffer, uint64_t dstOffset,
	const Resource* pSrcBuffer, uint64_t srcOffset, uint64_t numBytes) const
{
	assert(pDstBuffer);
	assert(pSrcBuffer);
	m_commandList->CopyBufferRegion(reinterpret_cast<ID3D12Resource*>(pDstBuffer->GetNativeHandle()), dstOffset,
		reinterpret_cast<ID3D12Resource*>(pSrcBuffer->GetNativeHandle()), srcOffset, numBytes);
}

void CommandList_DX12::CopyTextureRegion(const TextureCopyLocation& dst,
	uint32_t dstX, uint32_t dstY, uint32_t dstZ, const TextureCopyLocation& src,
	const BoxRange* pSrcBox) const
{
	D3D12_BOX srcBox;
	if (pSrcBox)
	{
		srcBox.left = pSrcBox->Left;
		srcBox.top = pSrcBox->Top;
		srcBox.front = pSrcBox->Front;
		srcBox.right = pSrcBox->Right;
		srcBox.bottom = pSrcBox->Bottom;
		srcBox.back = pSrcBox->Back;
	};

	assert(dst.pResource);
	assert(src.pResource);
	const CD3DX12_TEXTURE_COPY_LOCATION dstCopy(reinterpret_cast<ID3D12Resource*>(dst.pResource->GetNativeHandle()), dst.SubresourceIndex);
	const CD3DX12_TEXTURE_COPY_LOCATION srcCopy(reinterpret_cast<ID3D12Resource*>(src.pResource->GetNativeHandle()), src.SubresourceIndex);
	m_commandList->CopyTextureRegion(&dstCopy, dstX, dstY, dstZ, &srcCopy, pSrcBox ? &srcBox : nullptr);
}

void CommandList_DX12::CopyResource(Resource* pDstResource, Resource* pSrcResource) const
{
	assert(pDstResource);
	assert(pSrcResource);
	m_commandList->CopyResource(reinterpret_cast<ID3D12Resource*>(pDstResource->GetNativeHandle()),
		reinterpret_cast<ID3D12Resource*>(pSrcResource->GetNativeHandle()));
}

void CommandList_DX12::CopyTiles(Resource* pTiledResource, const TiledResourceCoord* pTileRegionStartCoord,
	const TileRegionSize& tileRegionSize, Resource* pBuffer, uint64_t bufferStartByteOffset,
	TileCopyFlag flags) const
{
	assert(pTiledResource);
	assert(pTileRegionStartCoord);
	assert(pBuffer);

	const D3D12_TILED_RESOURCE_COORDINATE regionStartCoord =
	{
		pTileRegionStartCoord->X,
		pTileRegionStartCoord->Y,
		pTileRegionStartCoord->Z,
		pTileRegionStartCoord->Subresource
	};

	const D3D12_TILE_REGION_SIZE regionSize =
	{
		tileRegionSize.NumTiles,
		tileRegionSize.UseBox,
		tileRegionSize.Width,
		tileRegionSize.Height,
		tileRegionSize.Depth
	};

	m_commandList->CopyTiles(reinterpret_cast<ID3D12Resource*>(pTiledResource->GetNativeHandle()), &regionStartCoord,
		&regionSize, reinterpret_cast<ID3D12Resource*>(pBuffer->GetNativeHandle()), bufferStartByteOffset,
		GetDX12TileCopyFlags(flags));
}

void CommandList_DX12::ResolveSubresource(Resource* pDstResource, uint32_t dstSubresource,
	Resource* pSrcResource, uint32_t srcSubresource, Format format) const
{
	assert(pDstResource);
	assert(pSrcResource);
	m_commandList->ResolveSubresource(reinterpret_cast<ID3D12Resource*>(pDstResource->GetNativeHandle()), dstSubresource,
		reinterpret_cast<ID3D12Resource*>(pSrcResource->GetNativeHandle()), srcSubresource, GetDXGIFormat(format));
}

void CommandList_DX12::IASetPrimitiveTopology(PrimitiveTopology primitiveTopology) const
{
	m_commandList->IASetPrimitiveTopology(GetDX12PrimitiveTopology(primitiveTopology));
}

void CommandList_DX12::RSSetViewports(uint32_t numViewports, const Viewport* pViewports) const
{
	assert(numViewports == 0 || pViewports);
	assert(numViewports <= D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE);

	D3D12_VIEWPORT viewports[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	for (uint8_t i = 0; i < numViewports; ++i)
	{
		viewports[i].TopLeftX = pViewports[i].TopLeftX;
		viewports[i].TopLeftY = pViewports[i].TopLeftY;
		viewports[i].Width = pViewports[i].Width;
		viewports[i].Height = pViewports[i].Height;
		viewports[i].MinDepth = pViewports[i].MinDepth;
		viewports[i].MaxDepth = pViewports[i].MaxDepth;
	}

	m_commandList->RSSetViewports(numViewports, pViewports ? viewports : nullptr);
}

void CommandList_DX12::RSSetScissorRects(uint32_t numRects, const RectRange* pRects) const
{
	assert(numRects == 0 || pRects);
	assert(numRects <= D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE);

	D3D12_RECT rects[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	for (uint8_t i = 0; i < numRects; ++i)
	{
		rects[i].left = pRects[i].Left;
		rects[i].top = pRects[i].Top;
		rects[i].right = pRects[i].Right;
		rects[i].bottom = pRects[i].Bottom;
	}

	m_commandList->RSSetScissorRects(numRects, pRects ? rects : nullptr);
}

void CommandList_DX12::OMSetBlendFactor(const float blendFactor[4]) const
{
	m_commandList->OMSetBlendFactor(blendFactor);
}

void CommandList_DX12::OMSetStencilRef(uint32_t stencilRef) const
{
	m_commandList->OMSetStencilRef(stencilRef);
}

void CommandList_DX12::SetPipelineState(const Pipeline& pipelineState) const
{
	m_commandList->SetPipelineState(static_cast<ID3D12PipelineState*>(pipelineState));
}

void CommandList_DX12::Barrier(uint32_t numBarriers, const ResourceBarrier* pBarriers)
{
	if (numBarriers)
	{
		assert(pBarriers);
		if (m_barriers.size() < numBarriers) m_barriers.resize(numBarriers);
		for (auto i = 0u; i < numBarriers; ++i)
		{
			const auto& barrier = pBarriers[i];
			const auto pResourceAfter = barrier.pResourceAfter ? reinterpret_cast<ID3D12Resource*>(barrier.pResourceAfter->GetNativeHandle()) : nullptr;

			if (barrier.pResource)
			{
				const auto pResource = reinterpret_cast<ID3D12Resource*>(barrier.pResource->GetNativeHandle());

				if (barrier.StateBefore == barrier.StateAfter)
				{
					const auto isUavBarrier = barrier.StateAfter == ResourceState::UNORDERED_ACCESS ||
						(barrier.StateAfter & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON;
					m_barriers[i] = isUavBarrier ?
						CD3DX12_RESOURCE_BARRIER::UAV(pResource) : CD3DX12_RESOURCE_BARRIER::Aliasing(pResource, pResourceAfter);
				}
				else m_barriers[i] = CD3DX12_RESOURCE_BARRIER::Transition(pResource, GetDX12ResourceStates(barrier.StateBefore),
					GetDX12ResourceStates(barrier.StateAfter), barrier.Subresource, GetDX12BarrierFlags(barrier.Flags));
			}
			else
			{
				const auto isUavBarrier = barrier.StateBefore == ResourceState::UNORDERED_ACCESS ||
					(barrier.StateBefore & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON;
				m_barriers[i] = isUavBarrier ?
					CD3DX12_RESOURCE_BARRIER::UAV(nullptr) : CD3DX12_RESOURCE_BARRIER::Aliasing(nullptr, pResourceAfter);
			}
		}

		m_commandList->ResourceBarrier(numBarriers, m_barriers.data());
	}
}

void CommandList_DX12::ExecuteBundle(CommandList* pCommandList) const
{
	assert(pCommandList);
	m_commandList->ExecuteBundle(static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle()));
}

void CommandList_DX12::SetDescriptorHeaps(uint32_t numDescriptorHeaps, const DescriptorHeap* pDescriptorHeaps)
{
	assert(numDescriptorHeaps == 0 || pDescriptorHeaps);
	assert(numDescriptorHeaps <= size(m_descriptorHeapStarts));
	for (auto i = 0u; i < numDescriptorHeaps; ++i)
	{
		const auto pDescriptorHeap = static_cast<ID3D12DescriptorHeap*>(pDescriptorHeaps[i]);
		const auto desc = pDescriptorHeap->GetDesc();
		const auto isCbvSrvUavHeap = desc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		assert(isCbvSrvUavHeap || desc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
		assert(desc.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE);

		const auto heapType = isCbvSrvUavHeap ? CBV_SRV_UAV_HEAP : SAMPLER_HEAP;
		m_descriptorHeapStarts[heapType] = pDescriptorHeap->GetGPUDescriptorHandleForHeapStart().ptr;
	}

	m_commandList->SetDescriptorHeaps(numDescriptorHeaps, pDescriptorHeaps ?
		reinterpret_cast<ID3D12DescriptorHeap* const*>(pDescriptorHeaps) : nullptr);
}

void CommandList_DX12::SetComputePipelineLayout(const PipelineLayout& pipelineLayout) const
{
	m_commandList->SetComputeRootSignature(static_cast<ID3D12RootSignature*>(pipelineLayout));
}

void CommandList_DX12::SetGraphicsPipelineLayout(const PipelineLayout& pipelineLayout) const
{
	m_commandList->SetGraphicsRootSignature(static_cast<ID3D12RootSignature*>(pipelineLayout));
}

void CommandList_DX12::SetComputeDescriptorTable(uint32_t index, const DescriptorTable& descriptorTable) const
{
	const auto& tableProperty = reinterpret_cast<const DescriptorTableProperty_DX12&>(descriptorTable);
	assert(tableProperty.HeapType == 0 || tableProperty.HeapType == 1);
	const auto baseDescriptor = m_descriptorHeapStarts[tableProperty.HeapType] + tableProperty.Offset;
	m_commandList->SetComputeRootDescriptorTable(index, { baseDescriptor });
}

void CommandList_DX12::SetGraphicsDescriptorTable(uint32_t index, const DescriptorTable& descriptorTable) const
{
	const auto& tableProperty = reinterpret_cast<const DescriptorTableProperty_DX12&>(descriptorTable);
	assert(tableProperty.HeapType == 0 || tableProperty.HeapType == 1);
	const auto baseDescriptor = m_descriptorHeapStarts[tableProperty.HeapType] + tableProperty.Offset;
	m_commandList->SetGraphicsRootDescriptorTable(index, { baseDescriptor });
}

void CommandList_DX12::SetComputeDescriptorTable(uint32_t index, const DescriptorHeap& descriptorHeap, int32_t offset) const
{
	const auto pDescriptorHeap = static_cast<ID3D12DescriptorHeap*>(descriptorHeap);
	const auto heapStart = pDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
	m_commandList->SetComputeRootDescriptorTable(index, CD3DX12_GPU_DESCRIPTOR_HANDLE(heapStart, offset));
}

void CommandList_DX12::SetGraphicsDescriptorTable(uint32_t index, const DescriptorHeap& descriptorHeap, int32_t offset) const
{
	const auto pDescriptorHeap = static_cast<ID3D12DescriptorHeap*>(descriptorHeap);
	const auto heapStart = pDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
	m_commandList->SetGraphicsRootDescriptorTable(index, CD3DX12_GPU_DESCRIPTOR_HANDLE(heapStart, offset));
}

void CommandList_DX12::SetCompute32BitConstant(uint32_t index, uint32_t srcData, uint32_t destOffsetIn32BitValues) const
{
	m_commandList->SetComputeRoot32BitConstant(index, srcData, destOffsetIn32BitValues);
}

void CommandList_DX12::SetGraphics32BitConstant(uint32_t index, uint32_t srcData, uint32_t destOffsetIn32BitValues) const
{
	m_commandList->SetGraphicsRoot32BitConstant(index, srcData, destOffsetIn32BitValues);
}

void CommandList_DX12::SetCompute32BitConstants(uint32_t index, uint32_t num32BitValuesToSet,
	const void* pSrcData, uint32_t destOffsetIn32BitValues) const
{
	m_commandList->SetComputeRoot32BitConstants(index, num32BitValuesToSet, pSrcData, destOffsetIn32BitValues);
}

void CommandList_DX12::SetGraphics32BitConstants(uint32_t index, uint32_t num32BitValuesToSet,
	const void* pSrcData, uint32_t destOffsetIn32BitValues) const
{
	m_commandList->SetGraphicsRoot32BitConstants(index, num32BitValuesToSet, pSrcData, destOffsetIn32BitValues);
}

void CommandList_DX12::SetComputeRootConstantBufferView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetComputeRootConstantBufferView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetGraphicsRootConstantBufferView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetGraphicsRootConstantBufferView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetComputeRootShaderResourceView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetComputeRootShaderResourceView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetGraphicsRootShaderResourceView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetGraphicsRootShaderResourceView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetComputeRootUnorderedAccessView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetComputeRootUnorderedAccessView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetGraphicsRootUnorderedAccessView(uint32_t index, const Resource* pResource, int32_t offset) const
{
	m_commandList->SetGraphicsRootUnorderedAccessView(index, pResource ? pResource->GetVirtualAddress(offset) : 0);
}

void CommandList_DX12::SetComputeRootConstantBufferView(uint32_t index, uint64_t address) const
{
	m_commandList->SetComputeRootConstantBufferView(index, address);
}

void CommandList_DX12::SetGraphicsRootConstantBufferView(uint32_t index, uint64_t address) const
{
	m_commandList->SetGraphicsRootConstantBufferView(index, address);
}

void CommandList_DX12::SetComputeRootShaderResourceView(uint32_t index, uint64_t address) const
{
	m_commandList->SetComputeRootShaderResourceView(index, address);
}

void CommandList_DX12::SetGraphicsRootShaderResourceView(uint32_t index, uint64_t address) const
{
	m_commandList->SetGraphicsRootShaderResourceView(index, address);
}

void CommandList_DX12::SetComputeRootUnorderedAccessView(uint32_t index, uint64_t address) const
{
	m_commandList->SetComputeRootUnorderedAccessView(index, address);
}

void CommandList_DX12::SetGraphicsRootUnorderedAccessView(uint32_t index, uint64_t address) const
{
	m_commandList->SetGraphicsRootUnorderedAccessView(index, address);
}

void CommandList_DX12::IASetIndexBuffer(const IndexBufferView& view) const
{
	const D3D12_INDEX_BUFFER_VIEW ibv =
	{
		view.pResource->GetVirtualAddress() + view.ByteOffset,
		view.ByteSize,
		GetDXGIFormat(view.Format)
	};
	m_commandList->IASetIndexBuffer(&ibv);
}

void CommandList_DX12::IASetVertexBuffers(uint32_t startSlot, uint32_t numViews, const VertexBufferView* pViews) const
{
	assert(numViews <= D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT);
	if (!pViews)
	{
		m_commandList->IASetVertexBuffers(startSlot, numViews, nullptr);

		return;
	}

	D3D12_VERTEX_BUFFER_VIEW views[D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];
	for (uint8_t i = 0; i < numViews; ++i)
	{
		const auto& view = pViews[i];
		views[i].BufferLocation = view.pResource->GetVirtualAddress() + view.ByteOffset;
		views[i].SizeInBytes = view.ByteSize;
		views[i].StrideInBytes = view.ByteStride;
	}

	m_commandList->IASetVertexBuffers(startSlot, numViews, views);
}

void CommandList_DX12::SOSetTargets(uint32_t startSlot, uint32_t numViews, const StreamOutBufferView* pViews) const
{
	assert(numViews == 0 || pViews);
	assert(numViews <= 4);

	D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
	for (uint8_t i = 0; i < numViews; ++i)
	{
		const auto& view = pViews[i];
		views[i].BufferLocation = view.pResource->GetVirtualAddress() + view.ByteOffset;
		views[i].SizeInBytes = view.ByteSize;
		views[i].BufferFilledSizeLocation = view.pBufferFilledSize->GetVirtualAddress() + view.BufferFilledSizeByteOffset;
	}

	m_commandList->SOSetTargets(startSlot, numViews, pViews ? views : nullptr);
}

void CommandList_DX12::OMSetRenderTargets(uint32_t numRenderTargetDescriptors,
	const Descriptor* pRenderTargetViews, const Descriptor* pDepthStencilView) const
{
	assert(numRenderTargetDescriptors == 0 || pRenderTargetViews);
	assert(numRenderTargetDescriptors < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT);

	const auto pDxDevice = static_cast<ID3D12Device*>(m_pDevice->GetNativeHandle());

	const auto rtvHeapStart = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
	CD3DX12_CPU_DESCRIPTOR_HANDLE rtvHandle(rtvHeapStart);
	for (uint8_t i = 0; i < numRenderTargetDescriptors; ++i)
	{
		assert(pRenderTargetViews[i]);
		const auto& pRtv = static_cast<const ResourceView*>(pRenderTargetViews[i]);
		assert(pRtv->Type == ResourceViewType::RTV);
		const auto pDxResource = pRtv->pResource ? reinterpret_cast<ID3D12Resource*>(pRtv->pResource->GetNativeHandle()) : nullptr;
		pDxDevice->CreateRenderTargetView(pDxResource, pRtv->RtvDesc.ViewDimension ? &pRtv->RtvDesc : nullptr, rtvHandle);
		rtvHandle.Offset(m_rtvStride);
	}

	const auto dsvHeapStart = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
	if (pDepthStencilView)
	{
		const auto& pDsv = static_cast<const ResourceView*>(*pDepthStencilView);
		assert(pDsv->Type == ResourceViewType::DSV);
		const auto pDxResource = pDsv->pResource ? reinterpret_cast<ID3D12Resource*>(pDsv->pResource->GetNativeHandle()) : nullptr;
		pDxDevice->CreateDepthStencilView(pDxResource, &pDsv->DsvDesc, dsvHeapStart);
	}

	m_commandList->OMSetRenderTargets(numRenderTargetDescriptors, pRenderTargetViews ?
		&rtvHeapStart : nullptr, true, pDepthStencilView ? &dsvHeapStart : nullptr);
}

void CommandList_DX12::ClearDepthStencilView(ClearFlag clearFlags, float depth,
	uint8_t stencil, uint32_t numRects, const RectRange* pRects)
{
	ClearDepthStencilView(nullptr, clearFlags, depth, stencil, numRects, pRects);
}

void CommandList_DX12::ClearDepthStencilView(const Descriptor& depthStencilView, ClearFlag clearFlags, float depth,
	uint8_t stencil, uint32_t numRects, const RectRange* pRects)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(m_pDevice->GetNativeHandle());

	CD3DX12_CPU_DESCRIPTOR_HANDLE dsvHandle;
	if (depthStencilView)
	{
		dsvHandle.InitOffsetted(m_dsvHeap->GetCPUDescriptorHandleForHeapStart(), m_dsvStride);
		const auto& pDsv = static_cast<const ResourceView*>(depthStencilView);
		assert(pDsv->Type == ResourceViewType::DSV);
		assert(pDsv->pResource);
		const auto pResource = reinterpret_cast<ID3D12Resource*>(pDsv->pResource->GetNativeHandle());
		pDxDevice->CreateDepthStencilView(pResource, &pDsv->DsvDesc, dsvHandle);
	}
	else dsvHandle = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

	assert(numRects == 0 || pRects);
	if (m_rects.size() < numRects) m_rects.resize(numRects);
	for (auto i = 0u; i < numRects; ++i)
	{
		m_rects[i].left = pRects[i].Left;
		m_rects[i].top = pRects[i].Top;
		m_rects[i].right = pRects[i].Right;
		m_rects[i].bottom = pRects[i].Bottom;
	}

	m_commandList->ClearDepthStencilView(dsvHandle, GetDX12ClearFlags(clearFlags),
		depth, stencil, numRects, pRects ? m_rects.data() : nullptr);
}

void CommandList_DX12::ClearRenderTargetView(const float colorRGBA[4], uint8_t renderTargetViewIndex,
	uint32_t numRects, const RectRange* pRects)
{
	const CD3DX12_CPU_DESCRIPTOR_HANDLE rtvHandle(m_rtvHeap->GetCPUDescriptorHandleForHeapStart(),
		renderTargetViewIndex, m_rtvStride);

	assert(numRects == 0 || pRects);
	if (m_rects.size() < numRects) m_rects.resize(numRects);
	for (auto i = 0u; i < numRects; ++i)
	{
		m_rects[i].left = pRects[i].Left;
		m_rects[i].top = pRects[i].Top;
		m_rects[i].right = pRects[i].Right;
		m_rects[i].bottom = pRects[i].Bottom;
	}

	m_commandList->ClearRenderTargetView(rtvHandle, colorRGBA, numRects, pRects ? m_rects.data() : nullptr);
}

void CommandList_DX12::ClearRenderTargetView(const Descriptor& renderTargetView, const float colorRGBA[4],
	uint32_t numRects, const RectRange* pRects)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(m_pDevice->GetNativeHandle());

	const CD3DX12_CPU_DESCRIPTOR_HANDLE rtvHandle(m_rtvHeap->GetCPUDescriptorHandleForHeapStart(),
		D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT, m_rtvStride);
	assert(renderTargetView);
	const auto& pRtv = static_cast<const ResourceView*>(renderTargetView);
	assert(pRtv->Type == ResourceViewType::RTV);
	assert(pRtv->pResource);
	const auto pResource = reinterpret_cast<ID3D12Resource*>(pRtv->pResource->GetNativeHandle());
	pDxDevice->CreateRenderTargetView(pResource, pRtv->RtvDesc.ViewDimension ? &pRtv->RtvDesc : nullptr, rtvHandle);

	ClearRenderTargetView(colorRGBA, D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT, numRects, pRects);
}

void CommandList_DX12::ClearUnorderedAccessViewUint(const DescriptorTable& descriptorTable, const Descriptor& descriptor,
	const uint32_t values[4], uint32_t numRects, const RectRange* pRects)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(m_pDevice->GetNativeHandle());

	const CD3DX12_CPU_DESCRIPTOR_HANDLE uavHandle(m_uavHeap->GetCPUDescriptorHandleForHeapStart());
	assert(descriptor);
	const auto& pUav = static_cast<const ResourceView*>(descriptor);
	assert(pUav->Type == ResourceViewType::UAV);
	assert(pUav->pResource);
	const auto pResource = reinterpret_cast<ID3D12Resource*>(pUav->pResource->GetNativeHandle());
	pDxDevice->CreateUnorderedAccessView(pResource, nullptr, &pUav->UavDesc, uavHandle);

	assert(numRects == 0 || pRects);
	if (m_rects.size() < numRects) m_rects.resize(numRects);
	for (auto i = 0u; i < numRects; ++i)
	{
		m_rects[i].left = pRects[i].Left;
		m_rects[i].top = pRects[i].Top;
		m_rects[i].right = pRects[i].Right;
		m_rects[i].bottom = pRects[i].Bottom;
	}

	const auto& tableProperty = reinterpret_cast<const DescriptorTableProperty_DX12&>(descriptorTable);
	assert(tableProperty.HeapType == 0 || tableProperty.HeapType == 1);
	const auto baseDescriptor = m_descriptorHeapStarts[tableProperty.HeapType] + tableProperty.Offset;
	m_commandList->ClearUnorderedAccessViewUint({ baseDescriptor }, uavHandle, pResource,
		values, numRects, numRects ? m_rects.data() : nullptr);
}

void CommandList_DX12::ClearUnorderedAccessViewFloat(const DescriptorTable& descriptorTable, const Descriptor& descriptor,
	const float values[4], uint32_t numRects, const RectRange* pRects)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(m_pDevice->GetNativeHandle());

	const CD3DX12_CPU_DESCRIPTOR_HANDLE uavHandle(m_uavHeap->GetCPUDescriptorHandleForHeapStart());
	assert(descriptor);
	const auto& pUav = static_cast<const ResourceView*>(descriptor);
	assert(pUav->Type == ResourceViewType::UAV);
	assert(pUav->pResource);
	const auto pResource = reinterpret_cast<ID3D12Resource*>(pUav->pResource->GetNativeHandle());
	pDxDevice->CreateUnorderedAccessView(pResource, nullptr, &pUav->UavDesc, uavHandle);

	assert(numRects == 0 || pRects);
	if (m_rects.size() < numRects) m_rects.resize(numRects);
	for (auto i = 0u; i < numRects; ++i)
	{
		m_rects[i].left = pRects[i].Left;
		m_rects[i].top = pRects[i].Top;
		m_rects[i].right = pRects[i].Right;
		m_rects[i].bottom = pRects[i].Bottom;
	}

	const auto& tableProperty = reinterpret_cast<const DescriptorTableProperty_DX12&>(descriptorTable);
	assert(tableProperty.HeapType == 0 || tableProperty.HeapType == 1);
	const auto baseDescriptor = m_descriptorHeapStarts[tableProperty.HeapType] + tableProperty.Offset;
	m_commandList->ClearUnorderedAccessViewFloat({ baseDescriptor }, uavHandle, pResource,
		values, numRects, numRects ? m_rects.data() : nullptr);
}

void CommandList_DX12::DiscardResource(Resource* pResource, uint32_t numRects, const RectRange* pRects,
	uint32_t firstSubresource, uint32_t numSubresources)
{
	assert(pResource);
	assert(numRects == 0 || pRects);

	if (m_rects.size() < numRects) m_rects.resize(numRects);
	for (auto i = 0u; i < numRects; ++i)
	{
		m_rects[i].left = pRects[i].Left;
		m_rects[i].top = pRects[i].Top;
		m_rects[i].right = pRects[i].Right;
		m_rects[i].bottom = pRects[i].Bottom;
	}

	const D3D12_DISCARD_REGION region =
	{ numRects, numRects ? m_rects.data() : nullptr, firstSubresource, numSubresources };
	m_commandList->DiscardResource(reinterpret_cast<ID3D12Resource*>(pResource->GetNativeHandle()), &region);
}

void CommandList_DX12::BeginQuery(const QueryHeap& queryHeap, QueryType type, uint32_t index) const
{
	m_commandList->BeginQuery(reinterpret_cast<ID3D12QueryHeap*>(queryHeap), GetDX12QueryType(type), index);
}

void CommandList_DX12::EndQuery(const QueryHeap& queryHeap, QueryType type, uint32_t index) const
{
	m_commandList->EndQuery(reinterpret_cast<ID3D12QueryHeap*>(queryHeap), GetDX12QueryType(type), index);
}

void CommandList_DX12::ResolveQueryData(const QueryHeap& queryHeap, QueryType type, uint32_t startIndex,
	uint32_t numQueries, const Resource* pDstBuffer, uint64_t alignedDstBufferOffset) const
{
	assert(pDstBuffer);
	m_commandList->ResolveQueryData(reinterpret_cast<ID3D12QueryHeap*>(queryHeap), GetDX12QueryType(type),
		startIndex, numQueries, reinterpret_cast<ID3D12Resource*>(pDstBuffer->GetNativeHandle()), alignedDstBufferOffset);
}

void CommandList_DX12::SetPredication(const Resource* pBuffer, uint64_t alignedBufferOffset, bool opEqualZero) const
{
	assert(pBuffer);
	m_commandList->SetPredication(reinterpret_cast<ID3D12Resource*>(pBuffer->GetNativeHandle()), alignedBufferOffset,
		opEqualZero ? D3D12_PREDICATION_OP_EQUAL_ZERO : D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
}

void CommandList_DX12::SetMarker(uint32_t metaData, const void* pData, uint32_t size) const
{
	m_commandList->SetMarker(metaData, pData, size);
}

void CommandList_DX12::BeginEvent(uint32_t metaData, const void* pData, uint32_t size) const
{
	m_commandList->BeginEvent(metaData, pData, size);
}

void CommandList_DX12::EndEvent() const
{
	m_commandList->EndEvent();
}

void CommandList_DX12::ExecuteIndirect(CommandLayout* pCommandlayout, uint32_t maxCommandCount,
	const Resource* pArgumentBuffer, uint64_t argumentBufferOffset,
	const Resource* pCountBuffer, uint64_t countBufferOffset) const
{
	assert(pCommandlayout);
	assert(pArgumentBuffer);
	m_commandList->ExecuteIndirect(reinterpret_cast<ID3D12CommandSignature*>(pCommandlayout->GetNativeHandle()),
		maxCommandCount, reinterpret_cast<ID3D12Resource*>(pArgumentBuffer->GetNativeHandle()), argumentBufferOffset,
		pCountBuffer ? reinterpret_cast<ID3D12Resource*>(pCountBuffer->GetNativeHandle()) : nullptr,
		countBufferOffset);
}

void CommandList_DX12::Create(void* pNativeHandle, Device* pDevice)
{
	m_commandList = pNativeHandle;
	const auto name = GetDebugObjectName(m_commandList.get());

	m_pDevice = pDevice;
	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());
	m_rtvStride = pDxDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	m_dsvStride = pDxDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

	D3D12_DESCRIPTOR_HEAP_DESC desc = {};
	desc.NumDescriptors = D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT + 1; // Extra one for clear
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	m_rtvHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_rtvHeap)), cerr, static_cast<void>(0));
	if (!name.empty()) m_rtvHeap->SetName((name + L".RtvHeap").c_str());

	desc.NumDescriptors = 2; // Extra one for clear
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
	m_dsvHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_dsvHeap)), cerr, static_cast<void>(0));
	if (!name.empty()) m_dsvHeap->SetName((name + L".DsvHeap").c_str());

	desc.NumDescriptors = 1;
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	m_uavHeap = nullptr;
	V_RETURN(pDxDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_uavHeap)), cerr, static_cast<void>(0));
	if (!name.empty()) m_uavHeap->SetName((name + L".UavHeap").c_str());
}

void* CommandList_DX12::GetNativeHandle()
{
	return m_commandList.get();
}

void* CommandList_DX12::GetDeviceNativeHandle() const
{
	com_ptr<ID3D12Device> device;
	V_RETURN(m_commandList->GetDevice(IID_PPV_ARGS(&device)), cerr, nullptr);

	return device.get();
}

void* CommandList_DX12::GetBackend()
{
	return this;
}

Device* CommandList_DX12::GetDevice() const
{
	return m_pDevice;
}

com_ptr<ID3D12GraphicsCommandList>& CommandList_DX12::GetGraphicsCommandList()
{
	return m_commandList;
}

com_ptr<ID3D12DescriptorHeap>& CommandList_DX12::GetRtvHeap()
{
	return m_rtvHeap;
}

com_ptr<ID3D12DescriptorHeap>& CommandList_DX12::GetDsvHeap()
{
	return m_dsvHeap;
}

com_ptr<ID3D12DescriptorHeap>& CommandList_DX12::GetUavHeap()
{
	return m_uavHeap;
}

const vector<ID3D12CommandAllocator*>& CommandList_DX12::GetCommandAllocators() const
{
	return m_commandAllocators;
}

//--------------------------------------------------------------------------------------

CommandQueue_DX12::CommandQueue_DX12() :
	m_pDevice(nullptr)
{
}

CommandQueue_DX12::~CommandQueue_DX12()
{
}

bool CommandQueue_DX12::Create(Device* pDevice, CommandListType type,
	CommandQueueFlag flags, int32_t priority, uint32_t nodeMask, const wchar_t* name)
{
	D3D12_COMMAND_QUEUE_DESC queueDesc;
	queueDesc.Type = GetDX12CommandListType(type);
	queueDesc.Priority = priority;
	queueDesc.Flags = GetDX12CommandQueueFlags(flags);
	queueDesc.NodeMask = nodeMask;

	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());

	assert(pDxDevice);
	V_RETURN(pDxDevice->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_commandQueue)), cerr, false);
	if (name) m_commandQueue->SetName(name);

	m_pDevice = pDevice;

	return true;
}

bool CommandQueue_DX12::SubmitCommandLists(uint32_t numCommandLists, CommandList* const* ppCommandLists,
	const Semaphore* pWaits, uint32_t numWaits, const Semaphore* pSignals, uint32_t numSignals)
{
	for (auto i = 0u; i < numWaits; ++i)
		XUSG_N_RETURN(Wait(pWaits[i].Fence, pWaits[i].Value), false);
	ExecuteCommandLists(numCommandLists, ppCommandLists);
	for (auto i = 0u; i < numSignals; ++i)
		XUSG_N_RETURN(Signal(pSignals[i].Fence, pSignals[i].Value), false);

	return true;
}

bool CommandQueue_DX12::SubmitCommandList(CommandList* pCommandList,
	const Semaphore* pWaits, uint32_t numWaits, const Semaphore* pSignals, uint32_t numSignals)
{
	for (auto i = 0u; i < numWaits; ++i)
		XUSG_N_RETURN(Wait(pWaits[i].Fence, pWaits[i].Value), false);
	ExecuteCommandList(pCommandList);
	for (auto i = 0u; i < numSignals; ++i)
		XUSG_N_RETURN(Signal(pSignals[i].Fence, pSignals[i].Value), false);

	return true;
}

bool CommandQueue_DX12::Wait(Fence* pFence, uint64_t value)
{
	V_RETURN(m_commandQueue->Wait(reinterpret_cast<ID3D12Fence*>(pFence->GetNativeHandle()), value), cerr, false);

	return true;
}

bool CommandQueue_DX12::Signal(Fence* pFence, uint64_t value)
{
	V_RETURN(m_commandQueue->Signal(reinterpret_cast<ID3D12Fence*>(pFence->GetNativeHandle()), value), cerr, false);

	return true;
}

void CommandQueue_DX12::ExecuteCommandLists(uint32_t numCommandLists, CommandList* const* ppCommandLists)
{
	if (m_pCommandLists.size() < numCommandLists) m_pCommandLists.resize(numCommandLists);
	for (auto i = 0u; i < numCommandLists; ++i)
		m_pCommandLists[i] = static_cast<ID3D12CommandList*>(ppCommandLists[i]->GetNativeHandle());

	m_commandQueue->ExecuteCommandLists(numCommandLists, m_pCommandLists.data());
}

void CommandQueue_DX12::ExecuteCommandList(CommandList* pCommandList)
{
	const auto pDxCommandList = static_cast<ID3D12CommandList*>(pCommandList->GetNativeHandle());

	m_commandQueue->ExecuteCommandLists(1, &pDxCommandList);
}

void CommandQueue_DX12::UpdateTileMappings(Resource* pResource, uint32_t numResourceRegions,
	const TiledResourceCoord* pResourceRegionStartCoords, const TileRegionSize* pResourceRegionSizes,
	Heap* pHeap, uint32_t numHeapRanges, const TileRangeFlag* pHeapRangeFlags,
	const uint32_t* pHeapRangeStartOffsets, const uint32_t* pHeapRangeTileCounts,
	TileMappingFlag flags)
{
	assert(pResource);
	assert(numResourceRegions == 0 || pResourceRegionStartCoords);
	assert(numResourceRegions == 0 || pResourceRegionSizes);
	assert(numHeapRanges == 0 || pHeapRangeFlags);
	assert(numHeapRanges == 0 || pHeapRangeStartOffsets);
	assert(numHeapRanges == 0 || pHeapRangeTileCounts);

	m_resourceRegionStartCoords.resize(numResourceRegions);
	m_resourceRegionSizes.resize(numResourceRegions);
	m_heapRangeFlags.resize(numHeapRanges);

	for (auto i = 0u; i < numResourceRegions; ++i)
	{
		m_resourceRegionStartCoords[i] =
		{
			pResourceRegionStartCoords[i].X,
			pResourceRegionStartCoords[i].Y,
			pResourceRegionStartCoords[i].Z,
			pResourceRegionStartCoords[i].Subresource
		};

		m_resourceRegionSizes[i] =
		{
			pResourceRegionSizes[i].NumTiles,
			pResourceRegionSizes[i].UseBox,
			pResourceRegionSizes[i].Width,
			pResourceRegionSizes[i].Height,
			pResourceRegionSizes[i].Depth
		};
	}

	for (auto i = 0u; i < numHeapRanges; ++i) m_heapRangeFlags[i] = GetDX12TileRangeFlag(pHeapRangeFlags[i]);

	m_commandQueue->UpdateTileMappings(reinterpret_cast<ID3D12Resource*>(pResource->GetNativeHandle()), numResourceRegions,
		m_resourceRegionStartCoords.data(), m_resourceRegionSizes.data(),
		pHeap ? reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()) : nullptr, numHeapRanges,
		m_heapRangeFlags.data(), pHeapRangeStartOffsets, pHeapRangeTileCounts,
		GetDX12TileMappingFlags(flags));
}

void CommandQueue_DX12::CopyTileMappings(Resource* pDstResource, const TiledResourceCoord* pDstRegionStartCoord,
	Resource* pSrcResource, const TiledResourceCoord* pSrcRegionStartCoordinate, const TileRegionSize& regionSize,
	TileMappingFlag Flags) const
{
	assert(pDstResource);
	assert(pDstRegionStartCoord);
	assert(pSrcResource);
	assert(pSrcRegionStartCoordinate);

	const D3D12_TILED_RESOURCE_COORDINATE dstRegionStartCoord =
	{
		pDstRegionStartCoord->X,
		pDstRegionStartCoord->Y,
		pDstRegionStartCoord->Z,
		pDstRegionStartCoord->Subresource
	};

	const D3D12_TILED_RESOURCE_COORDINATE srcRegionStartCoord =
	{
		pSrcRegionStartCoordinate->X,
		pSrcRegionStartCoordinate->Y,
		pSrcRegionStartCoordinate->Z,
		pSrcRegionStartCoordinate->Subresource
	};

	const D3D12_TILE_REGION_SIZE tileRegionSize =
	{
		regionSize.NumTiles,
		regionSize.UseBox,
		regionSize.Width,
		regionSize.Height,
		regionSize.Depth
	};

	m_commandQueue->CopyTileMappings(reinterpret_cast<ID3D12Resource*>(pDstResource->GetNativeHandle()), &dstRegionStartCoord,
		reinterpret_cast<ID3D12Resource*>(pSrcResource->GetNativeHandle()), &srcRegionStartCoord,
		&tileRegionSize, GetDX12TileMappingFlags(Flags));
}

void CommandQueue_DX12::Create(void* pNativeHandle, Device* pDevice)
{
	m_commandQueue = pNativeHandle;

	m_pDevice = pDevice;
}

void* CommandQueue_DX12::GetNativeHandle() const
{
	return m_commandQueue.get();
}

void* CommandQueue_DX12::GetDeviceNativeHandle() const
{
	com_ptr<ID3D12Device> device;
	V_RETURN(m_commandQueue->GetDevice(IID_PPV_ARGS(&device)), cerr, nullptr);

	return device.get();
}

Device* CommandQueue_DX12::GetDevice() const
{
	return m_pDevice;
}

com_ptr<ID3D12CommandQueue>& CommandQueue_DX12::GetCommandQueue()
{
	return m_commandQueue;
}

CommandList_DX12* XUSG::AsDX12(CommandList* p)
{
	assert(!p || p->GetBackend());
	return static_cast<CommandList_DX12*>(p ? p->GetBackend() : nullptr);
}
#endif
