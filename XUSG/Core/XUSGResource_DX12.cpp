//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "DXFrameworkHelper.h"
#include "XUSG_DX12.h"
#include "XUSGResource_DX12.h"
#include "XUSGCommand_DX12.h"
#include "XUSGEnum_DX12.h"

using namespace std;
using namespace XUSG;

#define DECODE_SRV_COMPONENT_MAPPING(i, mapping) static_cast<SrvComponentMapping>((mapping) >> (3 * i) & 0x7)

namespace
{
	bool IsGuidTextureLayout(const TextureLayoutDesc& textureLayout)
	{
		return textureLayout.Layout == TextureLayout::GUID;
	}

	// GPU upload heaps are ReBAR. OPTIONS16 is absent on Kepler, and a failed
	// CheckFeatureSupport means the heap is unsupported. Sysmem upload is always available.
	MemoryType ResolveGpuUpload(ID3D12Device* pDevice, MemoryType memoryType)
	{
		if (memoryType != MemoryType::GPU_UPLOAD) return memoryType;

		D3D12_FEATURE_DATA_D3D12_OPTIONS16 options16 = {};
		if (FAILED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS16, &options16, sizeof(options16))) ||
			!options16.GPUUploadHeapSupported)
			return MemoryType::UPLOAD;

		return memoryType;
	}

	// GUID layouts require DESC2 + ID3D12Device16 create APIs. Feature support is app-side native query.
	HRESULT CreateCommittedGuidTexture(ID3D12Device* pDevice, const D3D12_HEAP_PROPERTIES& heapProps,
		D3D12_HEAP_FLAGS heapFlags, const D3D12_RESOURCE_DESC2& desc, D3D12_BARRIER_LAYOUT initialLayout,
		const D3D12_CLEAR_VALUE* pClear, uint32_t numCastableFormats, const DXGI_FORMAT* pCastableFormats,
		ID3D12Resource** ppResource)
	{
		com_ptr<ID3D12Device16> device16;
		const auto hr = pDevice->QueryInterface(IID_PPV_ARGS(&device16));
		if (FAILED(hr)) return hr;

		return device16->CreateCommittedResource4(&heapProps, heapFlags, &desc, initialLayout, pClear,
			nullptr, numCastableFormats, pCastableFormats, IID_PPV_ARGS(ppResource));
	}

	HRESULT CreatePlacedGuidTexture(ID3D12Device* pDevice, ID3D12Heap* pHeap, uint64_t heapOffset,
		const D3D12_RESOURCE_DESC2& desc, D3D12_BARRIER_LAYOUT initialLayout, const D3D12_CLEAR_VALUE* pClear,
		uint32_t numCastableFormats, const DXGI_FORMAT* pCastableFormats, ID3D12Resource** ppResource)
	{
		com_ptr<ID3D12Device16> device16;
		const auto hr = pDevice->QueryInterface(IID_PPV_ARGS(&device16));
		if (FAILED(hr)) return hr;

		return device16->CreatePlacedResource3(pHeap, heapOffset, &desc, initialLayout, pClear,
			numCastableFormats, pCastableFormats, IID_PPV_ARGS(ppResource));
	}

	D3D12_RESOURCE_ALLOCATION_INFO GetGuidAllocationInfo(ID3D12Device* pDevice, const D3D12_RESOURCE_DESC2& desc)
	{
		com_ptr<ID3D12Device16> device16;
		if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&device16))))
			return {};

		return device16->GetResourceAllocationInfo4(0, 1, &desc, nullptr, nullptr, nullptr);
	}
}

//--------------------------------------------------------------------------------------
// Resource heap
//--------------------------------------------------------------------------------------

Heap_DX12::Heap_DX12() :
	m_device(nullptr),
	m_heap(nullptr),
	m_memoryType(MemoryType::DEFAULT)
{
}

Heap_DX12::~Heap_DX12()
{
}

bool Heap_DX12::Create(Device* pDevice, uint64_t byteSize, MemoryType memoryType,
	MemoryFlag memoryFlags, uint64_t alignment, const wchar_t* name)
{
	m_device = pDevice->GetNativeHandle();
	XUSG_M_RETURN(!m_device, cerr, "The device is NULL.", false);

	m_memoryType = ResolveGpuUpload(m_device.get(), memoryType);
	const CD3DX12_HEAP_DESC desc(byteSize, GetDX12HeapType(m_memoryType), alignment, GetDX12HeapFlags(memoryFlags));

	if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
	{
		com_ptr<ID3D12CompatibilityDevice> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateSharedHeap(&desc, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX, IID_PPV_ARGS(&m_heap)), clog, false);
	}
	else
	{
		V_RETURN(m_device->CreateHeap(&desc, IID_PPV_ARGS(&m_heap)), clog, false);
	}

	SetName(name);

	return true;
}

uint64_t Heap_DX12::GetSize() const
{
	assert(m_heap);
	return m_heap->GetDesc().SizeInBytes;
}

uint64_t Heap_DX12::GetAlignment() const
{
	assert(m_heap);
	return m_heap->GetDesc().Alignment;
}

MemoryType Heap_DX12::GetType() const
{
	return m_memoryType;
}

void Heap_DX12::Create(uint64_t nativeHandle, Device* pDevice)
{
	m_device = pDevice->GetNativeHandle();
	m_heap = reinterpret_cast<ID3D12Heap*>(nativeHandle);
	m_name = GetDebugObjectName(m_heap.get());
}

void Heap_DX12::SetName(const wchar_t* name)
{
	if (name)
	{
		m_name = name;
		if (m_heap) m_heap->SetName((m_name + L".Heap").c_str());
	}
}

uint64_t Heap_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uint64_t>(m_heap.get());
}

void* Heap_DX12::GetBackend()
{
	return this;
}

com_ptr<ID3D12Heap>& Heap_DX12::GetHeap()
{
	return m_heap;
}

//--------------------------------------------------------------------------------------
// Resource base
//--------------------------------------------------------------------------------------

Resource_DX12::Resource_DX12() :
	m_device(nullptr),
	m_resource(nullptr),
	m_states(0),
	m_pDataBegin(nullptr),
	m_hasPromotion(false)
{
}

Resource_DX12::~Resource_DX12()
{
	if (m_resource) Unmap();
}

bool Resource_DX12::ReadFromSubresource(void* pDstData, uint32_t dstRowPitch,
	uint32_t dstDepthPitch, uint32_t srcSubresource, const BoxRange* pSrcBox)
{
	if (!m_resource) return false;

	D3D12_BOX box;
	if (pSrcBox)
	{
		box.left = pSrcBox->Left;
		box.top = pSrcBox->Top;
		box.front = pSrcBox->Front;
		box.right = pSrcBox->Right;
		box.bottom = pSrcBox->Bottom;
		box.back = pSrcBox->Back;
	}
	V_RETURN(m_resource->ReadFromSubresource(pDstData, dstRowPitch, dstDepthPitch,
		srcSubresource, pSrcBox ? &box : nullptr), cerr, false);

	return true;
}

bool Resource_DX12::WriteToSubresource(uint32_t dstSubresource, const void* pSrcData,
	uint32_t srcRowPitch, uint32_t srcDepthPitch, const BoxRange* pDstBox)
{
	if (!m_resource) return false;

	D3D12_BOX box;
	if (pDstBox)
	{
		box.left = pDstBox->Left;
		box.top = pDstBox->Top;
		box.front = pDstBox->Front;
		box.right = pDstBox->Right;
		box.bottom = pDstBox->Bottom;
		box.back = pDstBox->Back;
	}
	V_RETURN(m_resource->WriteToSubresource(dstSubresource, pDstBox ? &box : nullptr,
		pSrcData, srcRowPitch, srcDepthPitch), cerr, false);

	return true;
}

uint32_t Resource_DX12::SetBarrier(ResourceBarrier* pBarriers, ResourceState dstState, uint32_t numBarriers,
	uint32_t subresource, BarrierFlag flags, ResourceState srcState, uint32_t threadIdx)
{
	assert(!m_resource || !m_states.empty());
	if (!m_states.empty())
	{
		const auto& state = m_states[threadIdx][subresource == XUSG_BARRIER_ALL_SUBRESOURCES ? 0 : subresource];
		if ((dstState & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON &&
			state != ResourceState::RAYTRACING_ACCELERATION_STRUCTURE)
			dstState = (dstState & ~ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) | ResourceState::UNORDERED_ACCESS;
		if ((state & dstState) != dstState || dstState == ResourceState::UNORDERED_ACCESS || dstState == ResourceState::COMMON)
		{
			srcState = Transition(dstState, subresource, flags, srcState, threadIdx);

			static const auto depthOpState = ResourceState::DEPTH_READ | ResourceState::DEPTH_WRITE;
			static const auto promotionState = ResourceState::ALL_SHADER_RESOURCE | ResourceState::COPY_SOURCE | ResourceState::COPY_DEST;
			const auto isPromoted = srcState == ResourceState::COMMON && (dstState & depthOpState) == ResourceState::COMMON &&
				(m_hasPromotion || (dstState & promotionState) != ResourceState::COMMON);

			if (!isPromoted) pBarriers[numBarriers++] = { this, srcState, dstState, subresource, flags };
		}
	}

	return numBarriers;
}

ResourceState Resource_DX12::Transition(ResourceState dstState, uint32_t subresource,
	BarrierFlag flags, ResourceState srcState, uint32_t threadIdx)
{
	const bool isBeginOnly = (flags & BarrierFlag::BEGIN_ONLY) == BarrierFlag::BEGIN_ONLY;
	if (subresource == XUSG_BARRIER_ALL_SUBRESOURCES)
	{
		srcState = srcState == ResourceState::AUTO ? m_states[threadIdx][0] : srcState;
		if (!isBeginOnly)
			for (auto& state : m_states[threadIdx]) state = dstState;
	}
	else
	{
		srcState = srcState == ResourceState::AUTO ? m_states[threadIdx][subresource] : srcState;
		m_states[threadIdx][subresource] = isBeginOnly ? srcState : dstState;
	}

	return srcState;
}

ResourceState Resource_DX12::GetResourceState(uint32_t subresource, uint32_t threadIdx) const
{
	assert(!m_resource || !m_states.empty());
	assert(m_states.empty() || threadIdx < m_states.size());

	return !m_states.empty() && subresource < m_states[threadIdx].size() ? m_states[threadIdx][subresource] : ResourceState::COMMON;
}

uint64_t Resource_DX12::GetWidth() const
{
	return m_resource ? m_resource->GetDesc().Width : 0;
}

uint64_t Resource_DX12::GetVirtualAddress(int offset) const
{
	return m_resource ? m_resource->GetGPUVirtualAddress() + offset : 0;
}

void Resource_DX12::Unmap(const Range* pWrittenRange)
{
	if (m_pDataBegin)
	{
		D3D12_RANGE range;
		if (pWrittenRange)
		{
			range.Begin = pWrittenRange->Begin;
			range.End = pWrittenRange->End;
		}

		m_resource->Unmap(0, pWrittenRange ? &range : nullptr);
		m_pDataBegin = nullptr;
	}
}

void Resource_DX12::GetTiling(uint32_t* pTotalNumTiles, PackedMipInfo* pPackedMipInfo,
	TileShape* pStandardTileShapeForNonPackedMips, uint32_t* pNumSubresourceTilings,
	uint32_t firstSubresourceTiling, SubresourceTiling* pSubresourceTilingsForNonPackedMips)
{
	D3D12_PACKED_MIP_INFO packedMipDesc = {};
	D3D12_TILE_SHAPE standardTileShapeForNonPackedMips = {};
	D3D12_SUBRESOURCE_TILING subresourceTilingsForNonPackedMips = {};

	m_device->GetResourceTiling(m_resource.get(), pTotalNumTiles, &packedMipDesc,
		&standardTileShapeForNonPackedMips, pNumSubresourceTilings,
		firstSubresourceTiling, &subresourceTilingsForNonPackedMips);

	if (pPackedMipInfo)
	{
		pPackedMipInfo->NumStandardMips = packedMipDesc.NumStandardMips;
		pPackedMipInfo->NumPackedMips = packedMipDesc.NumPackedMips;
		pPackedMipInfo->NumTilesForPackedMips = packedMipDesc.NumTilesForPackedMips;
		pPackedMipInfo->StartTileIndexInOverallResource = packedMipDesc.StartTileIndexInOverallResource;
	}

	if (pStandardTileShapeForNonPackedMips)
	{
		pStandardTileShapeForNonPackedMips->WidthInTexels = standardTileShapeForNonPackedMips.WidthInTexels;
		pStandardTileShapeForNonPackedMips->HeightInTexels = standardTileShapeForNonPackedMips.HeightInTexels;
		pStandardTileShapeForNonPackedMips->DepthInTexels = standardTileShapeForNonPackedMips.DepthInTexels;
	}

	if (pSubresourceTilingsForNonPackedMips)
	{
		pSubresourceTilingsForNonPackedMips->WidthInTiles = subresourceTilingsForNonPackedMips.WidthInTiles;
		pSubresourceTilingsForNonPackedMips->HeightInTiles = subresourceTilingsForNonPackedMips.HeightInTiles;
		pSubresourceTilingsForNonPackedMips->DepthInTiles = subresourceTilingsForNonPackedMips.DepthInTiles;
		pSubresourceTilingsForNonPackedMips->StartTileIndexInOverallResource = subresourceTilingsForNonPackedMips.StartTileIndexInOverallResource;
	}
}

void Resource_DX12::Create(uint64_t nativeHandle, Device* pDevice, uint32_t maxThreads)
{
	m_device = pDevice->GetNativeHandle();
	m_resource = reinterpret_cast<ID3D12Resource*>(nativeHandle);

	if (m_resource)
	{
		const auto desc = m_resource->GetDesc();
		m_states.resize(maxThreads);
		for (auto& states : m_states)
			states.resize(desc.MipLevels * desc.DepthOrArraySize, ResourceState::COMMON);
	}

	m_name = GetDebugObjectName(m_resource.get());
}

void Resource_DX12::SetName(const wchar_t* name)
{
	if (name)
	{
		m_name = name;
		if (m_resource) m_resource->SetName((m_name + L".Resource").c_str());
	}
}

uint64_t Resource_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uint64_t>(m_resource.get());
}

void* Resource_DX12::GetBackend()
{
	return this;
}

com_ptr<ID3D12Resource>& Resource_DX12::GetResource()
{
	return m_resource;
}

bool Resource_DX12::initialize(Device* pDevice)
{
	m_device = pDevice->GetNativeHandle();
	XUSG_M_RETURN(!m_device, cerr, "The device is NULL.", false);

	m_resource = nullptr;
	m_states.clear();
	m_pDataBegin = 0;
	m_hasPromotion = false;

	return true;
}

//--------------------------------------------------------------------------------------
// Constant buffer
//--------------------------------------------------------------------------------------

ConstantBuffer_DX12::ConstantBuffer_DX12() :
	Resource_DX12(),
	m_cbvs(0),
	m_cbvByteOffsets(0)
{
}

ConstantBuffer_DX12::~ConstantBuffer_DX12()
{
}

bool ConstantBuffer_DX12::Create(Device* pDevice, size_t requiredByteSize, uint32_t numCBVs,
	const size_t* cbvByteOffsets, MemoryType memoryType, MemoryFlag memoryFlags, const wchar_t* name)
{
	// Instanced CBVs
	assert(requiredByteSize);
	vector<size_t> offsetList;
	auto byteWidth = requiredByteSize;
	if (!cbvByteOffsets)
	{
		size_t numBytes = 0;

		// CB size is required to be D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT-byte aligned.
		const auto cbvSize = AlignCBV(pDevice, requiredByteSize / numCBVs);
		offsetList.resize(numCBVs);

		for (auto& offset : offsetList)
		{
			offset = numBytes;
			numBytes += cbvSize;
		}

		cbvByteOffsets = offsetList.data();
		byteWidth = cbvSize * numCBVs;
	}

	XUSG_N_RETURN(CreateResource(pDevice, byteWidth, memoryType, memoryFlags, ResourceState::COMMON), false);

	SetName(name);

	// Create constant buffer views.
	m_cbvs.resize(numCBVs);
	m_cbvByteOffsets.resize(numCBVs);
	const auto maxSize = static_cast<uint32_t>(byteWidth);

	for (auto i = 0u; i < numCBVs; ++i)
	{
		const auto& byteOffset = cbvByteOffsets[i];
		const auto byteSize = static_cast<uint32_t>((i + 1 >= numCBVs ? maxSize : cbvByteOffsets[i + 1]) - byteOffset);
		m_cbvByteOffsets[i] = byteOffset;

		XUSG_X_RETURN(m_cbvs[i], CreateCBV(byteSize, byteOffset), false);
	}

	return true;
}

bool ConstantBuffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t requiredByteSize,
	uint32_t numCBVs, const size_t* cbvByteOffsets, const wchar_t* name)
{
	// Instanced CBVs
	assert(requiredByteSize);
	vector<size_t> offsetList;
	auto byteWidth = requiredByteSize;
	if (!cbvByteOffsets)
	{
		size_t numBytes = 0;

		// CB size is required to be D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT-byte aligned.
		const auto cbvSize = AlignCBV(pDevice, requiredByteSize / numCBVs);
		offsetList.resize(numCBVs);

		for (auto& offset : offsetList)
		{
			offset = numBytes;
			numBytes += cbvSize;
		}

		cbvByteOffsets = offsetList.data();
		byteWidth = cbvSize * numCBVs;
	}

	XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, byteWidth, ResourceState::COMMON), false);

	SetName(name);

	// Create constant buffer views.
	m_cbvs.resize(numCBVs);
	m_cbvByteOffsets.resize(numCBVs);
	const auto maxSize = static_cast<uint32_t>(byteWidth);

	for (auto i = 0u; i < numCBVs; ++i)
	{
		const auto& byteOffset = cbvByteOffsets[i];
		const auto byteSize = static_cast<uint32_t>((i + 1 >= numCBVs ? maxSize : cbvByteOffsets[i + 1]) - byteOffset);
		m_cbvByteOffsets[i] = byteOffset;

		XUSG_X_RETURN(m_cbvs[i], CreateCBV(byteSize, byteOffset), false);
	}

	return true;
}

bool ConstantBuffer_DX12::CreateResource(Device* pDevice, size_t byteWidth, MemoryType memoryType,
	MemoryFlag memoryFlags, ResourceState initialResourceState)
{
	XUSG_N_RETURN(initialize(pDevice), false);

	assert(byteWidth);
	memoryType = ResolveGpuUpload(m_device.get(), memoryType);
	const CD3DX12_HEAP_PROPERTIES heapProperties(GetDX12HeapType(memoryType));
	const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);

	// Determine initial state. GPU upload heaps create buffers in COMMON.
	m_states.resize(1);
	m_states[0].resize(1);
	m_states[0][0] = memoryType == MemoryType::GPU_UPLOAD ? ResourceState::COMMON :
		memoryType == MemoryType::DEFAULT ? initialResourceState : ResourceState::GENERIC_READ_RESOURCE;

	if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
	{
		com_ptr<ID3D12CompatibilityDevice> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12ResourceStates(m_states[0][0]), nullptr, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
			nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
	}

	return true;
}

bool ConstantBuffer_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	size_t byteWidth, ResourceState initialResourceState)
{
	assert(byteWidth);
	const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);

	// Determine initial state. GPU upload heaps create buffers in COMMON.
	m_states.resize(1);
	m_states[0].resize(1);
	const auto heapType = pHeap ? pHeap->GetType() : MemoryType::DEFAULT;
	m_states[0][0] = heapType == MemoryType::GPU_UPLOAD ? ResourceState::COMMON :
		!pHeap || heapType == MemoryType::DEFAULT ? initialResourceState : ResourceState::GENERIC_READ_RESOURCE;

	if (pHeap)
	{
		V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
			&desc, GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
			nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
	}

	return true;
}

bool ConstantBuffer_DX12::Upload(CommandList* pCommandList, Resource* pUploader, const void* pData,
	size_t size, size_t byteOffset, ResourceState srcState, ResourceState dstState)
{
	// Create the GPU upload buffer.
	assert(pUploader);
	const auto p = AsDX12(pUploader);
	assert(p);
	auto& uploaderResource = p->GetResource();
	if (!uploaderResource)
	{
		const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const auto desc = CD3DX12_RESOURCE_DESC::Buffer(size);

		V_RETURN(m_device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploaderResource)), clog, false);
		if (!m_name.empty()) uploaderResource->SetName((m_name + L".UploaderResource").c_str());
	}

	// Copy data to the intermediate upload heap and then schedule a copy 
	// from the upload heap to the buffer.
	void* pUploadData;
	V_RETURN(uploaderResource->Map(0, nullptr, &pUploadData), clog, false);
	memcpy(pUploadData, pData, size);
	uploaderResource->Unmap(0, nullptr);

	if (srcState != ResourceState::COMMON)
	{
		const ResourceBarrier barrier = { this, srcState, ResourceState::COPY_DEST, XUSG_BARRIER_ALL_SUBRESOURCES };
		pCommandList->Barrier(1, &barrier);
	}

	const auto pGraphicsCommandList = static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle());
	pGraphicsCommandList->CopyBufferRegion(m_resource.get(), byteOffset, uploaderResource.get(), 0, size);

	const ResourceBarrier barrier = { this, ResourceState::COPY_DEST, dstState, XUSG_BARRIER_ALL_SUBRESOURCES };
	pCommandList->Barrier(1, &barrier);

	return true;
}

bool ConstantBuffer_DX12::Upload(CommandList* pCommandList, uint32_t cbvIndex, Resource* pUploader,
	const void* pData, size_t byteSize, ResourceState srcState, ResourceState dstState)
{
	const auto byteIffset = m_cbvByteOffsets.empty() ? 0 : m_cbvByteOffsets[cbvIndex];

	return Upload(pCommandList, pUploader, pData, byteSize, byteIffset, srcState, dstState);
}

Descriptor ConstantBuffer_DX12::CreateCBV(uint32_t byteSize, size_t byteOffset)
{
	// Describe and create a constant buffer view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::CBV;
	resourceView->CbvDesc.BufferLocation = m_resource->GetGPUVirtualAddress() + byteOffset;
	resourceView->CbvDesc.SizeInBytes = byteSize;

	return resourceView.get();
}

void* ConstantBuffer_DX12::Map(uint32_t cbvIndex, uintptr_t readBegin, uintptr_t readEnd)
{
	const Range range(readBegin, readEnd);

	return Map(&range, cbvIndex);
}

void* ConstantBuffer_DX12::Map(const Range* pReadRange, uint32_t cbvIndex)
{
	if (m_pDataBegin == nullptr)
	{
		D3D12_RANGE range;
		if (pReadRange)
		{
			range.Begin = pReadRange->Begin;
			range.End = pReadRange->End;
		}

		V_RETURN(m_resource->Map(0, pReadRange ? &range : nullptr, &m_pDataBegin), cerr, nullptr);
	}

	return &reinterpret_cast<uint8_t*>(m_pDataBegin)[m_cbvByteOffsets[cbvIndex]];
}

const Descriptor& ConstantBuffer_DX12::GetCBV(uint32_t index) const
{
	assert(m_cbvs.size() > index);
	return m_cbvs[index];
}

uint32_t ConstantBuffer_DX12::GetCBVOffset(uint32_t index) const
{
	return static_cast<uint32_t>(m_cbvByteOffsets[index]);
}

size_t ConstantBuffer_DX12::GetTiledResourceTileSize() const
{
	return D3D12_TILED_RESOURCE_TILE_SIZE_IN_BYTES;
}

void ConstantBuffer_DX12::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment,
	Device* pDevice, size_t byteWidth, uint64_t requiredAlignment)
{
	const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE, requiredAlignment);
	const auto info = static_cast<ID3D12Device*>(pDevice->GetNativeHandle())->GetResourceAllocationInfo(0, 1, &desc);

	byteSize = info.SizeInBytes;
	alignment = info.Alignment;
}

size_t ConstantBuffer_DX12::AlignCBV(Device* pDevice, size_t byteSize)
{
	(void)pDevice;

	return Align(byteSize, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
}

//--------------------------------------------------------------------------------------
// Resource base
//--------------------------------------------------------------------------------------

ShaderResource_DX12::ShaderResource_DX12() :
	Resource_DX12(),
	m_format(Format::UNKNOWN),
	m_srvs(0)
{
}

ShaderResource_DX12::~ShaderResource_DX12()
{
}

const Descriptor& ShaderResource_DX12::GetSRV(uint32_t index) const
{
	assert(m_srvs.size() > index);
	return m_srvs[index];
}

Format ShaderResource_DX12::GetFormat() const
{
	return m_format;
}

bool ShaderResource_DX12::checkCastableFormats(Format& format, uint8_t numUavFormats, const Format* uavFormats)
{
	auto needCastableFormats = numUavFormats && uavFormats;
	if (needCastableFormats)
	{
		// Map to typeless format if there are any castable UAV formats
		needCastableFormats = getTypelessFormat(format);
		if (!needCastableFormats)
		{
			for (uint8_t i = 0; i < numUavFormats; ++i)
			{
				if (uavFormats[i] != Format::R32_UINT && uavFormats[i] != Format::R32_SINT)
				{
					needCastableFormats = true;
					break;
				}
			}
		}
	}

	return needCastableFormats;
}

bool ShaderResource_DX12::getTypelessFormat(Format& format)
{
	switch (format)
	{
	case Format::R10G10B10A2_UNORM:
	case Format::R10G10B10A2_UINT:
		format = Format::R10G10B10A2_TYPELESS;
		break;
	case Format::R8G8B8A8_UNORM:
	case Format::R8G8B8A8_UNORM_SRGB:
	case Format::R8G8B8A8_UINT:
	case Format::R8G8B8A8_SNORM:
	case Format::R8G8B8A8_SINT:
		format = Format::R8G8B8A8_TYPELESS;
		break;
	case Format::B8G8R8A8_UNORM:
	case Format::B8G8R8A8_UNORM_SRGB:
		format = Format::B8G8R8A8_TYPELESS;
		break;
	case Format::B8G8R8X8_UNORM:
	case Format::B8G8R8X8_UNORM_SRGB:
		format = Format::B8G8R8X8_TYPELESS;
		break;
	case Format::R16G16_FLOAT:
	case Format::R16G16_UNORM:
	case Format::R16G16_UINT:
	case Format::R16G16_SNORM:
	case Format::R16G16_SINT:
		format = Format::R16G16_TYPELESS;
		break;
	case Format::R11G11B10_FLOAT:
		return true;
	case Format::BC1_UNORM:
	case Format::BC1_UNORM_SRGB:
		format = Format::BC1_TYPELESS;
		return true;
	case Format::BC2_UNORM:
	case Format::BC2_UNORM_SRGB:
		format = Format::BC2_TYPELESS;
		return true;
	case Format::BC3_UNORM:
	case Format::BC3_UNORM_SRGB:
		format = Format::BC3_TYPELESS;
		return true;
	case Format::BC4_UNORM:
	case Format::BC4_SNORM:
		format = Format::BC4_TYPELESS;
		return true;
	case Format::BC5_UNORM:
	case Format::BC5_SNORM:
		format = Format::BC5_TYPELESS;
		return true;
	case Format::BC6H_UF16:
	case Format::BC6H_SF16:
		format = Format::BC6H_TYPELESS;
		return true;
	case Format::BC7_UNORM:
	case Format::BC7_UNORM_SRGB:
		format = Format::BC7_TYPELESS;
		return true;
	}

	return false;
}

//--------------------------------------------------------------------------------------
// 2D Texture
//--------------------------------------------------------------------------------------

Texture_DX12::Texture_DX12() :
	ShaderResource_DX12(),
	m_singleLevelSrvs(0),
	m_uavs(0),
	m_castableUavs()
{
}

Texture_DX12::~Texture_DX12()
{
}

bool Texture_DX12::Create(Device* pDevice, uint32_t width, uint32_t height, Format format,
	uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount, bool isCubeMap,
	MemoryFlag memoryFlags, const wchar_t* name, uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout,
	uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips == 1);
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && arraySize)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, width, height, format, arraySize, resourceFlags,
			numMips, sampleCount, memoryFlags, ResourceState::COMMON, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
		XUSG_N_RETURN(createSRVs(arraySize, m_format, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);

	// Create UAVs
	if (hasUAV)
	{
		XUSG_N_RETURN(createUAVs(arraySize, m_format, numMips), false);
		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			XUSG_N_RETURN(createCastableUAVs(arraySize, uavFormats[i], numMips), false);
		}
	}

	// Create SRV for each level
	if (hasSRV && hasUAV)
		XUSG_N_RETURN(createSingleLevelSRVs(arraySize, numMips, m_format, sampleCount > 1, isCubeMap, srvComponentMapping), false);

	return true;
}

bool Texture_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	Format format, uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount,
	bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout,
	uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips == 1);
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && arraySize)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, width, height, format, arraySize,
			resourceFlags, numMips, sampleCount, ResourceState::COMMON, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
		XUSG_N_RETURN(createSRVs(arraySize, m_format, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);

	// Create UAVs
	if (hasUAV)
	{
		XUSG_N_RETURN(createUAVs(arraySize, m_format, numMips), false);
		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			XUSG_N_RETURN(createCastableUAVs(arraySize, uavFormats[i], numMips), false);
		}
	}

	// Create SRV for each level
	if (hasSRV && hasUAV)
		XUSG_N_RETURN(createSingleLevelSRVs(arraySize, numMips, m_format, sampleCount > 1, isCubeMap, srvComponentMapping), false);

	return true;
}

bool Texture_DX12::CreateResource(Device* pDevice, uint32_t width, uint32_t height,
	Format format, uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips,
	uint8_t sampleCount, MemoryFlag memoryFlags, ResourceState initialResourceState,
	const TextureLayoutDesc& textureLayout, uint8_t numCastableFormats, const Format* pCastableFormats,
	uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Setup the heap properties.
	const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);

	// Determine initial state
	assert(maxThreads);
	assert(width && height && arraySize);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(static_cast<uint32_t>(arraySize) * numMips, initialResourceState);

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert((memoryFlags & MemoryFlag::SHARED) != MemoryFlag::SHARED &&
			"GUID texture layout is not supported with SHARED keyed-mutex create");
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0,
			GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreateCommittedGuidTexture(m_device.get(), heapProperties, GetDX12HeapFlags(memoryFlags), desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC1::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the texture.
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateCommittedResource3(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr, nullptr, numCastableFormats,
			castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the texture.
		if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
		{
			com_ptr<ID3D12CompatibilityDevice> device = nullptr;
			V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
			V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
				nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool Texture_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, ResourceState initialResourceState, const TextureLayoutDesc& textureLayout,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Determine initial state
	assert(maxThreads);
	assert(width && height && arraySize);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(static_cast<uint32_t>(arraySize) * numMips, initialResourceState);

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert(pHeap && "GUID texture layout is not supported for reserved (tiled) resources");
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0,
			GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreatePlacedGuidTexture(m_device.get(), reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()),
			heapOffset, desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC1::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
				sampleCount, 0, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the texture.
			V_RETURN(device->CreatePlacedResource2(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr, numCastableFormats,
				castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
				sampleCount, 0, GetDX12ResourceFlags(resourceFlags), textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ?
				D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE : D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the texture.
			V_RETURN(device->CreateReservedResource2(&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])),
				nullptr, nullptr, numCastableFormats, castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}
	else
	{
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
				sampleCount, 0, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the texture.
			V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
				sampleCount, 0, GetDX12ResourceFlags(resourceFlags), textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ?
				D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE : D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the texture.
			V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
				nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool Texture_DX12::Upload(CommandList* pCommandList, Resource* pUploader,
	const SubresourceData* pSubresourceData, uint32_t numSubresources,
	ResourceState dstState, uint32_t firstSubresource, uint32_t threadIdx)
{
	XUSG_N_RETURN(pSubresourceData, false);
	vector<D3D12_SUBRESOURCE_DATA> subresourceData(numSubresources);
	for (auto i = 0u; i < numSubresources; ++i)
	{
		subresourceData[i].pData = pSubresourceData[i].pData;
		subresourceData[i].RowPitch = pSubresourceData[i].RowPitch;
		subresourceData[i].SlicePitch = pSubresourceData[i].SlicePitch;
	};

	// Create the GPU upload buffer.
	assert(pUploader);
	const auto p = AsDX12(pUploader);
	assert(p);
	auto& uploaderResource = p->GetResource();
	if (!uploaderResource)
	{
		const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const auto uploadBufferSize = GetRequiredIntermediateSize(firstSubresource, numSubresources);
		const auto desc = CD3DX12_RESOURCE_DESC::Buffer(uploadBufferSize);

		V_RETURN(m_device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploaderResource)), clog, false);
		if (!m_name.empty()) uploaderResource->SetName((m_name + L".UploaderResource").c_str());
	}

	// Copy data to the intermediate upload heap and then schedule a copy 
	// from the upload heap to the Texture2D.
	vector<ResourceBarrier> barriers(numSubresources);
	auto numBarriers = 0u;
	for (auto i = 0u; i < numSubresources; ++i)
		numBarriers = SetBarrier(barriers.data(), ResourceState::COPY_DEST, numBarriers,
			firstSubresource + i, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, barriers.data());

	const auto pGraphicsCommandList = static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle());
	XUSG_M_RETURN(UpdateSubresources(pGraphicsCommandList, m_resource.get(), uploaderResource.get(),
		0, firstSubresource, numSubresources, subresourceData.data()) <= 0,
		clog, "Failed to upload the resource.", false);

	numBarriers = 0;
	for (auto i = 0u; i < numSubresources; ++i)
		numBarriers = SetBarrier(barriers.data(), dstState, numBarriers, firstSubresource + i,
			BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, barriers.data());

	return true;
}

bool Texture_DX12::Upload(CommandList* pCommandList, Resource* pUploader, const void* pData,
	uint8_t byteStride, ResourceState dstState, uint32_t threadIdx)
{
	const auto desc = m_resource->GetDesc();

	SubresourceData subresourceData;
	subresourceData.pData = pData;
	subresourceData.RowPitch = byteStride * static_cast<intptr_t>(desc.Width);
	subresourceData.SlicePitch = subresourceData.RowPitch * desc.Height;

	return Upload(pCommandList, pUploader, &subresourceData, 1, dstState, threadIdx);
}

bool Texture_DX12::ReadBack(CommandList* pCommandList, Buffer* pReadBuffer, uint32_t* pRowPitches,
	uint32_t numSubresources, uint32_t firstSubresource, size_t offset, ResourceState dstState, uint32_t threadIdx)
{
	// Get copyable footprints
	vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(numSubresources);
	vector<uint32_t> numRows(numSubresources);
	vector<uint64_t> rowSizesInBytes(numSubresources);
	uint64_t readBufferSize;

	const auto desc = m_resource->GetDesc();

	com_ptr<ID3D12Device> device = nullptr;
	m_resource->GetDevice(IID_PPV_ARGS(&device));
	device->GetCopyableFootprints(&desc, firstSubresource, numSubresources, offset,
		layouts.data(), numRows.data(), rowSizesInBytes.data(), &readBufferSize);

	// Create the GPU read-back buffer.
	assert(pReadBuffer);
	if (!pReadBuffer->GetNativeHandle())
		XUSG_N_RETURN(pReadBuffer->Create(pCommandList->GetDevice(), static_cast<size_t>(readBufferSize),
			ResourceFlag::DENY_SHADER_RESOURCE, MemoryType::READBACK, 0, nullptr, 0, nullptr, MemoryFlag::NONE,
			(m_name + L".ReadResource").c_str()), false);

	const auto p = AsDX12(pReadBuffer);
	assert(p);
	auto& readResource = p->GetResource();
	assert(readResource);

	vector<ResourceState> dstStates(numSubresources);
	vector<ResourceBarrier> barriers(numSubresources);
	auto numBarriers = 0u;
	for (auto i = 0u; i < numSubresources; ++i)
	{
		const auto subresource = firstSubresource + i;
		dstStates[i] = dstState == ResourceState::COMMON ? m_states[threadIdx][subresource] : dstState;
		numBarriers = SetBarrier(barriers.data(), ResourceState::COPY_SOURCE, numBarriers, subresource,
			BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	}
	pCommandList->Barrier(numBarriers, barriers.data());

	const auto pGraphicsCommandList = static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle());
	for (auto i = 0u; i < numSubresources; ++i)
	{
		const CD3DX12_TEXTURE_COPY_LOCATION dst(readResource.get(), layouts[i]);
		const CD3DX12_TEXTURE_COPY_LOCATION src(m_resource.get(), firstSubresource + i);
		pGraphicsCommandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		if (pRowPitches) pRowPitches[i] = layouts[i].Footprint.RowPitch;
	}

	numBarriers = 0;
	for (auto i = 0u; i < numSubresources; ++i)
		numBarriers = SetBarrier(barriers.data(), dstStates[i], numBarriers, firstSubresource + i,
			BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, barriers.data());

	return true;
}

Descriptor Texture_DX12::CreateSRV(uint16_t arraySize, uint16_t firstArraySlice, Format format, uint8_t numMips,
	uint8_t mostDetailedMip, bool multisamples, bool isCubeMap, uint16_t srvComponentMapping, uint8_t plane)
{
	// Setup the description of the shader resource view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::SRV;
	resourceView->pResource = this;

	resourceView->SrvDesc = {};
	assert(m_resource || format != Format::UNKNOWN);
	resourceView->SrvDesc.Format = format != Format::UNKNOWN ? GetDXGIFormat(format) : m_resource->GetDesc().Format;
	resourceView->SrvDesc.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(0, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(1, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(2, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(3, srvComponentMapping)));

	if (isCubeMap)
	{
		assert(arraySize % 6 == 0);
		if (arraySize > 6)
		{
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
			resourceView->SrvDesc.TextureCubeArray.MipLevels = numMips;
			resourceView->SrvDesc.TextureCubeArray.MostDetailedMip = mostDetailedMip;
			resourceView->SrvDesc.TextureCubeArray.NumCubes = arraySize / 6;
		}
		else
		{
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			resourceView->SrvDesc.TextureCube.MipLevels = numMips;
			resourceView->SrvDesc.TextureCube.MostDetailedMip = mostDetailedMip;
		}
	}
	else if (arraySize > 1 || firstArraySlice > 0)
	{
		if (multisamples)
		{
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY;
			resourceView->SrvDesc.Texture2DMSArray.ArraySize = arraySize;
			resourceView->SrvDesc.Texture2DMSArray.FirstArraySlice = firstArraySlice;
		}
		else
		{
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
			resourceView->SrvDesc.Texture2DArray.ArraySize = arraySize;
			resourceView->SrvDesc.Texture2DArray.FirstArraySlice = firstArraySlice;
			resourceView->SrvDesc.Texture2DArray.MipLevels = numMips;
			resourceView->SrvDesc.Texture2DArray.MostDetailedMip = mostDetailedMip;
			resourceView->SrvDesc.Texture2DArray.PlaneSlice = plane;
		}
	}
	else
	{
		if (multisamples)
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
		else
		{
			resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			resourceView->SrvDesc.Texture2D.MipLevels = numMips;
			resourceView->SrvDesc.Texture2D.MostDetailedMip = mostDetailedMip;
			resourceView->SrvDesc.Texture2D.PlaneSlice = plane;
		}
	}

	return resourceView.get();
}

Descriptor Texture_DX12::CreateUAV(uint16_t arraySize, uint16_t firstArraySlice, Format format, uint8_t mipLevel, uint8_t plane)
{
	// Setup the description of the unordered access view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::UAV;
	resourceView->pResource = this;

	resourceView->UavDesc = {};
	assert(m_resource || format != Format::UNKNOWN);
	resourceView->UavDesc.Format = format != Format::UNKNOWN ? GetDXGIFormat(format) : m_resource->GetDesc().Format;

	if (arraySize > 1 || firstArraySlice > 0)
	{
		resourceView->UavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
		resourceView->UavDesc.Texture2DArray.ArraySize = arraySize;
		resourceView->UavDesc.Texture2DArray.FirstArraySlice = firstArraySlice;
		resourceView->UavDesc.Texture2DArray.MipSlice = mipLevel;
		resourceView->UavDesc.Texture2DArray.PlaneSlice = plane;
	}
	else
	{
		resourceView->UavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		resourceView->UavDesc.Texture2D.MipSlice = mipLevel;
		resourceView->UavDesc.Texture2D.PlaneSlice = plane;
	}

	return resourceView.get();
}

uint32_t Texture_DX12::SetBarrier(ResourceBarrier* pBarriers, uint8_t mipLevel, ResourceState dstState,
	uint32_t numBarriers, uint16_t arraySlice, BarrierFlag flags, ResourceState srcState, uint8_t plane,
	uint32_t threadIdx)
{
	assert(m_resource);
	const auto subresource = CalculateSubresource(mipLevel, arraySlice, plane);

	return SetBarrier(pBarriers, dstState, numBarriers, subresource, flags, srcState, threadIdx);
}

void Texture_DX12::Blit(CommandList* pCommandList, uint32_t groupSizeX, uint32_t groupSizeY,
	uint32_t groupSizeZ, const DescriptorTable& uavSrvTable, uint32_t uavSrvSlot, uint8_t mipLevel,
	const DescriptorTable& srvTable, uint32_t srvSlot, const DescriptorTable& samplerTable,
	uint32_t samplerSlot, const Pipeline& pipeline) const
{
	// Set pipeline layout and descriptor tables
	if (uavSrvTable) pCommandList->SetComputeDescriptorTable(uavSrvSlot, uavSrvTable);
	if (srvTable) pCommandList->SetComputeDescriptorTable(srvSlot, srvTable);
	if (samplerTable) pCommandList->SetComputeDescriptorTable(samplerSlot, samplerTable);

	// Set pipeline
	if (pipeline) pCommandList->SetPipelineState(pipeline);

	// Dispatch
	const auto desc = m_resource->GetDesc();
	const auto width = (max)(static_cast<uint32_t>(desc.Width >> mipLevel), 1u);
	const auto height = (max)(desc.Height >> mipLevel, 1u);
	pCommandList->Dispatch(XUSG_DIV_UP(width, groupSizeX), XUSG_DIV_UP(height, groupSizeY),
		XUSG_DIV_UP(desc.DepthOrArraySize, groupSizeZ));
}

uint32_t Texture_DX12::Blit(CommandList* pCommandList, ResourceBarrier* pBarriers,
	uint32_t groupSizeX, uint32_t groupSizeY, uint32_t groupSizeZ, uint8_t mipLevel,
	int8_t srcMipLevel, ResourceState srcState, const DescriptorTable& uavSrvTable,
	uint32_t uavSrvSlot, uint32_t numBarriers, const DescriptorTable& srvTable,
	uint32_t srvSlot, uint16_t baseSlice, uint16_t numSlices, uint32_t threadIdx)
{
	const auto prevBarriers = numBarriers;
	if (!numSlices) numSlices = GetArraySize() - baseSlice;

	if (!mipLevel && srcMipLevel <= mipLevel)
		numBarriers = SetBarrier(pBarriers, ResourceState::UNORDERED_ACCESS, numBarriers,
			XUSG_BARRIER_ALL_SUBRESOURCES, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	else for (uint16_t i = 0; i < numSlices; ++i)
	{
		const uint16_t j = baseSlice + i;
		const auto subresource = CalculateSubresource(mipLevel, j);
		if (m_states[threadIdx][subresource] != ResourceState::UNORDERED_ACCESS)
		{
			pBarriers[numBarriers++] = { this, m_states[threadIdx][subresource], ResourceState::UNORDERED_ACCESS, subresource };
			m_states[threadIdx][subresource] = ResourceState::UNORDERED_ACCESS;
		}
		numBarriers = SetBarrier(pBarriers, srcMipLevel, srcState,
			numBarriers, j, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	}

	if (numBarriers > prevBarriers)
	{
		pCommandList->Barrier(numBarriers, pBarriers);
		numBarriers = 0;
	}

	Blit(pCommandList, groupSizeX, groupSizeY, groupSizeZ, uavSrvTable, uavSrvSlot, mipLevel, srvTable, srvSlot);

	return numBarriers;
}

uint32_t Texture_DX12::GenerateMips(CommandList* pCommandList, ResourceBarrier* pBarriers, uint32_t groupSizeX,
	uint32_t groupSizeY, uint32_t groupSizeZ, ResourceState dstState, const PipelineLayout& pipelineLayout,
	const Pipeline& pipeline, const DescriptorTable* pUavSrvTables, uint32_t uavSrvSlot, const DescriptorTable& samplerTable,
	uint32_t samplerSlot, uint32_t numBarriers, const DescriptorTable* pSrvTables, uint32_t srvSlot, uint8_t baseMip,
	uint8_t numMips, uint16_t baseSlice, uint16_t numSlices, uint32_t threadIdx)
{
	if (pipelineLayout) pCommandList->SetComputePipelineLayout(pipelineLayout);
	if (samplerTable) pCommandList->SetComputeDescriptorTable(samplerSlot, samplerTable);
	if (pipeline) pCommandList->SetPipelineState(pipeline);

	if (!(numMips || baseMip || numSlices || baseSlice))
		numBarriers = SetBarrier(pBarriers, ResourceState::UNORDERED_ACCESS, numBarriers,
			XUSG_BARRIER_ALL_SUBRESOURCES, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);

	if (!numSlices) numSlices = GetArraySize() - baseSlice;
	if (!numMips) numMips = GetNumMips() - baseMip;

	for (uint8_t i = 0; i < numMips; ++i)
	{
		const uint8_t j = baseMip + i;
		const auto prevBarriers = numBarriers;

		if (j) for (uint16_t k = 0; k < numSlices; ++k)
		{
			const uint16_t n = baseSlice + k;
			auto subresource = CalculateSubresource(j, n);
			if (m_states[threadIdx][subresource] != ResourceState::UNORDERED_ACCESS)
			{
				pBarriers[numBarriers++] = { this, m_states[threadIdx][subresource], ResourceState::UNORDERED_ACCESS, subresource };
				m_states[threadIdx][subresource] = ResourceState::UNORDERED_ACCESS;
			}

			subresource = CalculateSubresource(j - 1, n);
			if ((m_states[threadIdx][subresource] & dstState) != dstState)
				numBarriers = SetBarrier(pBarriers, dstState, numBarriers, subresource,
					BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
		}

		pCommandList->Barrier(numBarriers, pBarriers);
		numBarriers = 0;

		Blit(pCommandList, groupSizeX, groupSizeY, groupSizeZ, pUavSrvTables[i], uavSrvSlot, j,
			pSrvTables ? pSrvTables[i] : XUSG_NULL, srvSlot);
	}

	const auto m = baseMip + numMips - 1;
	for (uint16_t i = 0; i < numSlices; ++i)
		numBarriers = SetBarrier(pBarriers, m, dstState, numBarriers, baseSlice + i,
			BarrierFlag::NONE, ResourceState::AUTO, threadIdx);

	return numBarriers;
}

const Descriptor& Texture_DX12::GetUAV(uint8_t level, Format format) const
{
	if (format != Format::UNKNOWN && format != m_format)
	{
		const auto iter = m_castableUavs.find(format);
		assert(iter != m_castableUavs.cend());
		assert(iter->second.size() > level);

		return iter->second[level];
	}
	else
	{
		assert(m_uavs.size() > level);
		return m_uavs[level];
	}
}

const Descriptor& Texture_DX12::GetSRV(uint8_t firstLevel, bool singleLevel) const
{
	if (singleLevel)
	{
		assert(m_singleLevelSrvs.size() > firstLevel);
		return m_singleLevelSrvs[firstLevel];
	}
	else return ShaderResource_DX12::GetSRV(firstLevel);
}

uint32_t Texture_DX12::CalculateSubresource(uint8_t mipLevel, uint16_t arraySlice, uint8_t plane) const
{
	const auto numMips = GetNumMips();

	return mipLevel + arraySlice * numMips + plane * numMips * GetArraySize();
	//return D3D12CalcSubresource(mipLevel, arraySlice, plane, numMips, GetArraySize());
}

uint32_t Texture_DX12::GetHeight() const
{
	return m_resource ? m_resource->GetDesc().Height : 0;
}

uint16_t Texture_DX12::GetArraySize() const
{
	return m_resource ? m_resource->GetDesc().DepthOrArraySize : 1;
}

uint8_t Texture_DX12::GetNumMips() const
{
	return m_resource ? static_cast<uint8_t>(m_resource->GetDesc().MipLevels) : 1;
}

size_t Texture_DX12::GetRequiredIntermediateSize(uint32_t firstSubresource, uint32_t numSubresources) const
{
	return static_cast<size_t>(::GetRequiredIntermediateSize(m_resource.get(), firstSubresource, numSubresources));
}

size_t Texture_DX12::GetTiledResourceTileSize() const
{
	return D3D12_TILED_RESOURCE_TILE_SIZE_IN_BYTES;
}

void* Texture_DX12::Map(uint32_t subresource, uintptr_t readBegin, uintptr_t readEnd)
{
	const Range range(readBegin, readEnd);

	return Map(&range, subresource);
}

void* Texture_DX12::Map(const Range* pReadRange, uint32_t subresource)
{
	// Map the texture.
	if (m_pDataBegin == nullptr)
	{
		D3D12_RANGE range;
		if (pReadRange)
		{
			range.Begin = pReadRange->Begin;
			range.End = pReadRange->End;
		}

		V_RETURN(m_resource->Map(subresource, pReadRange ? &range : nullptr, &m_pDataBegin), cerr, nullptr);
	}

	return m_pDataBegin;
}

void Texture_DX12::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
	const auto device = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());
	if (IsGuidTextureLayout(textureLayout))
	{
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID, requiredAlignment,
			0, 0, 0, GetDX12TextureLayoutGuid(textureLayout));
		const auto info = GetGuidAllocationInfo(device, desc);
		byteSize = info.SizeInBytes;
		alignment = info.Alignment;

		return;
	}

	const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
		sampleCount, 0, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout), requiredAlignment);
	const auto info = device->GetResourceAllocationInfo(0, 1, &desc);

	byteSize = info.SizeInBytes;
	alignment = info.Alignment;
}

bool Texture_DX12::createSRVs(uint16_t arraySize, Format format, uint8_t numMips,
	bool multisamples, bool isCubeMap, uint16_t srvComponentMapping)
{
	m_srvs.resize(numMips);

	for (auto i = 0u; i < numMips; ++i)
		XUSG_X_RETURN(m_srvs[i], CreateSRV(arraySize, 0, format, numMips - i,
			i, multisamples, isCubeMap, srvComponentMapping), false);

	return true;
}

bool Texture_DX12::createSingleLevelSRVs(uint16_t arraySize, uint8_t numMips, Format format,
	bool multisamples, bool isCubeMap, uint16_t srvComponentMapping)
{
	m_singleLevelSrvs.resize(numMips);

	if (numMips <= 1 && !m_srvs.empty()) m_singleLevelSrvs[0] = m_srvs[0];
	else
	{
		for (auto i = 0u; i < numMips; ++i)
			XUSG_X_RETURN(m_singleLevelSrvs[i], CreateSRV(arraySize, 0, format,
				1, i, multisamples, isCubeMap, srvComponentMapping), false);
	}

	return true;
}

bool Texture_DX12::createUAVs(uint16_t arraySize, Format format, uint8_t numMips)
{
	m_uavs.resize(numMips);

	for (auto i = 0u; i < numMips; ++i)
		XUSG_X_RETURN(m_uavs[i], CreateUAV(arraySize, 0, format, i), false);

	return true;
}

bool Texture_DX12::createCastableUAVs(uint16_t arraySize, Format format, uint8_t numMips)
{
	auto& castableUavs = m_castableUavs[format];
	castableUavs.resize(numMips);

	for (auto i = 0u; i < numMips; ++i)
		XUSG_X_RETURN(castableUavs[i], CreateUAV(arraySize, 0, format, i), false);

	return true;
}

//--------------------------------------------------------------------------------------
// Render target
//--------------------------------------------------------------------------------------

RenderTarget_DX12::RenderTarget_DX12() :
	Texture_DX12(),
	m_rtvs(0)
{
}

RenderTarget_DX12::~RenderTarget_DX12()
{
}

bool RenderTarget_DX12::Create(Device* pDevice, uint32_t width, uint32_t height, Format format,
	uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount,
	const float* pClearColor, bool isCubeMap, MemoryFlag memoryFlags, const wchar_t* name,
	uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout, uint8_t numUavFormats,
	const Format* uavFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(create(pDevice, width, height, arraySize, format, numMips, sampleCount,
		resourceFlags, pClearColor, isCubeMap, memoryFlags, name, srvComponentMapping,
		textureLayout, numUavFormats, uavFormats, maxThreads), false);

	// Create render target views.
	m_rtvs.resize(arraySize);
	for (uint16_t i = 0; i < arraySize; ++i)
	{
		m_rtvs[i].resize(numMips);
		for (auto j = 0u; j < numMips; ++j)
			XUSG_X_RETURN(m_rtvs[i][j], CreateRTV(1, i, format, j, sampleCount > 1), false);
	}

	return true;
}

bool RenderTarget_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	Format format, uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount,
	const float* pClearColor, bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(create(pDevice, pHeap, heapOffset, width, height, arraySize, format, numMips,
		sampleCount, resourceFlags, pClearColor, isCubeMap, name, srvComponentMapping,
		textureLayout, numUavFormats, uavFormats, maxThreads), false);

	// Create render target views.
	m_rtvs.resize(arraySize);
	for (uint16_t i = 0; i < arraySize; ++i)
	{
		m_rtvs[i].resize(numMips);
		for (auto j = 0u; j < numMips; ++j)
			XUSG_X_RETURN(m_rtvs[i][j], CreateRTV(1, i, format, j, sampleCount > 1), false);
	}

	return true;
}

bool RenderTarget_DX12::CreateArray(Device* pDevice, uint32_t width, uint32_t height,
	uint16_t arraySize, Format format, ResourceFlag resourceFlags, uint8_t numMips,
	uint8_t sampleCount, const float* pClearColor, bool isCubeMap, MemoryFlag memoryFlags,
	const wchar_t* name, uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout,
	uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(create(pDevice, width, height, arraySize, format, numMips, sampleCount,
		resourceFlags, pClearColor, isCubeMap, memoryFlags, name, srvComponentMapping,
		textureLayout, numUavFormats, uavFormats, maxThreads), false);

	// Create render target views.
	m_rtvs.resize(1);
	m_rtvs[0].resize(numMips);

	for (auto i = 0u; i < numMips; ++i)
		XUSG_X_RETURN(m_rtvs[0][i], CreateRTV(arraySize, 0, format, i, sampleCount > 1), false);

	return true;
}

bool RenderTarget_DX12::CreateArray(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	uint16_t arraySize, Format format, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount,
	const float* pClearColor, bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(create(pDevice, pHeap, heapOffset, width, height, arraySize, format, numMips,
		sampleCount, resourceFlags, pClearColor, isCubeMap, name, srvComponentMapping,
		textureLayout, numUavFormats, uavFormats, maxThreads), false);

	// Create render target views.
	m_rtvs.resize(1);
	m_rtvs[0].resize(numMips);

	for (auto i = 0u; i < numMips; ++i)
		XUSG_X_RETURN(m_rtvs[0][i], CreateRTV(arraySize, 0, format, i, sampleCount > 1), false);

	return true;
}

bool RenderTarget_DX12::CreateFromSwapChain(Device* pDevice, SwapChain* pSwapChain,
	uint32_t bufferIndex, uint32_t maxThreads)
{
	XUSG_N_RETURN(initialize(pDevice), false);

	m_name = L"SwapChain[" + to_wstring(bufferIndex) + L"]";

	// Determine initial state
	assert(maxThreads);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
	{
		states.resize(1);
		states[0] = ResourceState::PRESENT;
	}

	// Get resource
	XUSG_N_RETURN(pSwapChain->GetBuffer(bufferIndex, this), false);

	// Create RTV
	m_rtvs.resize(1);
	m_rtvs[0].resize(1);

	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::RTV;
	resourceView->pResource = this;
	m_rtvs[0][0] = resourceView.get();

	switch (m_resource->GetDesc().Format)
	{
	case DXGI_FORMAT_R16G16B16A16_FLOAT:
		m_format = Format::R16G16B16A16_FLOAT;
		break;
	case DXGI_FORMAT_B8G8R8A8_UNORM:
		m_format = Format::B8G8R8A8_UNORM;
		break;
	case DXGI_FORMAT_R8G8B8A8_UNORM:
		m_format = Format::R8G8B8A8_UNORM;
		break;
	default:
		assert("Unsupported swapchain format!");
	}

	return true;
}

bool RenderTarget_DX12::CreateResource(Device* pDevice, uint32_t width, uint32_t height, Format format,
	uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount, MemoryFlag memoryFlags,
	ResourceState initialResourceState, const float* pClearColor, const TextureLayoutDesc& textureLayout,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Setup the heap properties.
	const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);

	// Determine initial state
	assert(maxThreads);
	assert(width && height && arraySize);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(static_cast<uint32_t>(arraySize) * numMips, initialResourceState);

	// Optimized clear value
	D3D12_CLEAR_VALUE clearValue = { GetDXGIFormat(m_format) };
	if (pClearColor) memcpy(clearValue.Color, pClearColor, sizeof(clearValue.Color));

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert((memoryFlags & MemoryFlag::SHARED) != MemoryFlag::SHARED);
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags),
			D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0, GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreateCommittedGuidTexture(m_device.get(), heapProperties, GetDX12HeapFlags(memoryFlags), desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC1::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
			0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the render-target texture.
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateCommittedResource3(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue, nullptr,
			numCastableFormats, castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
			0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the render-target texture.
		if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
		{
			com_ptr<ID3D12CompatibilityDevice> device = nullptr;
			V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
			V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), &clearValue, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
				nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), &clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool RenderTarget_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, ResourceState initialResourceState, const float* pClearColor,
	const TextureLayoutDesc& textureLayout, uint8_t numCastableFormats, const Format* pCastableFormats,
	uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Determine initial state
	assert(maxThreads);
	assert(width && height && arraySize);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(static_cast<uint32_t>(arraySize) * numMips, initialResourceState);

	// Optimized clear value
	D3D12_CLEAR_VALUE clearValue = { GetDXGIFormat(m_format) };
	if (pClearColor) memcpy(clearValue.Color, pClearColor, sizeof(clearValue.Color));

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert(pHeap && "GUID texture layout is not supported for reserved (tiled) resources");
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags),
			D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0, GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreatePlacedGuidTexture(m_device.get(), reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()),
			heapOffset, desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC1::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
				0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the render-target texture.
			V_RETURN(device->CreatePlacedResource2(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue, numCastableFormats,
				castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize,
				numMips, sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags),
				textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ? D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE :
				D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the render-target texture.
			V_RETURN(device->CreateReservedResource2(&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])),
				&clearValue, nullptr, numCastableFormats, castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}
	else
	{
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
				0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the render-target texture.
			V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12ResourceStates(m_states[0][0]), &clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize,
				numMips, sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags),
				textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ? D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE :
				D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the render-target texture.
			V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
				&clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

Descriptor RenderTarget_DX12::CreateRTV(uint16_t arraySize, uint16_t firstArraySlice,
	Format format, uint8_t mipLevel, bool multisamples)
{
	// Setup the description of the render target view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::RTV;
	resourceView->pResource = this;

	resourceView->RtvDesc = {};
	resourceView->RtvDesc.Format = GetDXGIFormat(m_format);

	// Setup the description of the render target view.
	if (arraySize > 1 || firstArraySlice > 0)
	{
		if (multisamples)
		{
			resourceView->RtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY;
			resourceView->RtvDesc.Texture2DMSArray.FirstArraySlice = firstArraySlice;
			resourceView->RtvDesc.Texture2DMSArray.ArraySize = arraySize;
		}
		else
		{
			resourceView->RtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
			resourceView->RtvDesc.Texture2DArray.FirstArraySlice = firstArraySlice;
			resourceView->RtvDesc.Texture2DArray.ArraySize = arraySize;
			resourceView->RtvDesc.Texture2DArray.MipSlice = mipLevel;
		}
	}
	else
	{
		if (multisamples)
			resourceView->RtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
		else
		{
			resourceView->RtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
			resourceView->RtvDesc.Texture2D.MipSlice = mipLevel;
		}
	}

	return resourceView.get();
}

void RenderTarget_DX12::Blit(CommandList* pCommandList, const DescriptorTable& srcSrvTable,
	uint32_t srcSlot, uint8_t mipLevel, uint16_t baseSlice, uint16_t numSlices,
	const DescriptorTable& samplerTable, uint32_t samplerSlot, const Pipeline& pipeline,
	uint32_t offsetForSliceId, uint32_t cbSlot) const
{
	// Set pipeline layout and descriptor tables
	if (srcSrvTable) pCommandList->SetGraphicsDescriptorTable(srcSlot, srcSrvTable);
	if (samplerTable) pCommandList->SetGraphicsDescriptorTable(samplerSlot, samplerTable);

	// Set pipeline
	if (pipeline) pCommandList->SetPipelineState(pipeline);

	// Set viewport
	const auto desc = m_resource->GetDesc();
	const auto width = (max)(static_cast<uint32_t>(desc.Width >> mipLevel), 1u);
	const auto height = (max)(desc.Height >> mipLevel, 1u);
	const Viewport viewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
	const RectRange rect(0, 0, width, height);
	pCommandList->RSSetViewports(1, &viewport);
	pCommandList->RSSetScissorRects(1, &rect);

	// Draw quads
	if (numSlices == 0) numSlices = desc.DepthOrArraySize - baseSlice;
	pCommandList->IASetPrimitiveTopology(PrimitiveTopology::TRIANGLELIST);
	if (numSlices == 1)
	{
		// Set render target
		pCommandList->OMSetRenderTargets(1, &GetRTV(baseSlice, mipLevel));
		pCommandList->Draw(3, 1, 0, 0);
	}
	else for (uint16_t i = 0; i < numSlices; ++i)
	{
		// Set render target
		pCommandList->OMSetRenderTargets(1, &GetRTV(baseSlice + i, mipLevel));
		pCommandList->SetGraphics32BitConstant(cbSlot, i, offsetForSliceId);
		pCommandList->Draw(3, 1, 0, 0);
	}
}

uint32_t RenderTarget_DX12::Blit(CommandList* pCommandList, ResourceBarrier* pBarriers, uint8_t mipLevel,
	int8_t srcMipLevel, ResourceState srcState, const DescriptorTable& srcSrvTable, uint32_t srcSlot,
	uint32_t numBarriers, uint16_t baseSlice, uint16_t numSlices,
	uint32_t offsetForSliceId, uint32_t cbSlot, uint32_t threadIdx)
{
	const auto prevBarriers = numBarriers;
	if (!numSlices) numSlices = m_resource->GetDesc().DepthOrArraySize - baseSlice;

	if (!mipLevel && srcMipLevel <= mipLevel)
		numBarriers = SetBarrier(pBarriers, ResourceState::RENDER_TARGET, numBarriers,
			XUSG_BARRIER_ALL_SUBRESOURCES, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	else for (uint16_t i = 0; i < numSlices; ++i)
	{
		const auto j = baseSlice + i;
		numBarriers = SetBarrier(pBarriers, mipLevel, ResourceState::RENDER_TARGET,
			numBarriers, j, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
		numBarriers = SetBarrier(pBarriers, srcMipLevel, srcState, numBarriers,
			j, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	}

	if (numBarriers > prevBarriers)
	{
		pCommandList->Barrier(numBarriers, pBarriers);
		numBarriers = 0;
	}

	Blit(pCommandList, srcSrvTable, srcSlot, mipLevel, baseSlice,
		numSlices, XUSG_NULL, 1, nullptr, offsetForSliceId, cbSlot);

	return numBarriers;
}

uint32_t RenderTarget_DX12::GenerateMips(CommandList* pCommandList, ResourceBarrier* pBarriers,
	ResourceState dstState, const PipelineLayout& pipelineLayout, const Pipeline& pipeline,
	const DescriptorTable* pSrcSrvTables, uint32_t srcSlot, const DescriptorTable& samplerTable,
	uint32_t samplerSlot, uint32_t numBarriers, uint8_t baseMip, uint8_t numMips,
	uint16_t baseSlice, uint16_t numSlices, uint32_t offsetForSliceId,
	uint32_t cbSlot, uint32_t threadIdx)
{
	if (pipelineLayout) pCommandList->SetGraphicsPipelineLayout(pipelineLayout);
	if (samplerTable) pCommandList->SetGraphicsDescriptorTable(samplerSlot, samplerTable);
	if (pipeline) pCommandList->SetPipelineState(pipeline);

	if (!(numMips || baseMip || numSlices || baseSlice))
		numBarriers = SetBarrier(pBarriers, ResourceState::RENDER_TARGET, numBarriers,
			XUSG_BARRIER_ALL_SUBRESOURCES, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);

	const auto& desc = m_resource->GetDesc();
	if (!numSlices) numSlices = desc.DepthOrArraySize - baseSlice;
	if (!numMips) numMips = desc.MipLevels - baseMip;

	for (uint8_t i = 0; i < numMips; ++i)
	{
		const uint8_t j = baseMip + i;
		const auto prevBarriers = numBarriers;

		if (j) for (uint16_t k = 0; k < numSlices; ++k)
		{
			const uint16_t n = baseSlice + k;
			numBarriers = SetBarrier(pBarriers, j, ResourceState::RENDER_TARGET,
				numBarriers, n, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);

			const auto subresource = D3D12CalcSubresource(j - 1, n, 0, desc.MipLevels, desc.DepthOrArraySize);
			if ((m_states[threadIdx][subresource] & dstState) != dstState)
				numBarriers = SetBarrier(pBarriers, dstState, numBarriers, subresource,
					BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
		}

		pCommandList->Barrier(numBarriers, pBarriers);
		numBarriers = 0;

		if (numSlices > 1) pCommandList->SetGraphics32BitConstant(cbSlot, 0, offsetForSliceId);
		Blit(pCommandList, pSrcSrvTables[i], srcSlot, j, baseSlice, numSlices,
			XUSG_NULL, samplerSlot, nullptr, offsetForSliceId, cbSlot);
	}

	const auto m = baseMip + numMips - 1;
	for (uint16_t i = 0; i < numSlices; ++i)
		numBarriers = SetBarrier(pBarriers, m, dstState, numBarriers, baseSlice + i,
			BarrierFlag::NONE, ResourceState::AUTO, threadIdx);

	return numBarriers;
}

const Descriptor& RenderTarget_DX12::GetRTV(uint16_t slice, uint8_t mipLevel) const
{
	assert(m_rtvs.size() > slice && m_rtvs[slice].size() > mipLevel);
	return m_rtvs[slice][mipLevel];
}

bool RenderTarget_DX12::create(Device* pDevice, uint32_t width, uint32_t height, uint16_t arraySize,
	Format format, uint8_t& numMips, uint8_t sampleCount, ResourceFlag resourceFlags, const float* pClearColor,
	bool isCubeMap, MemoryFlag memoryFlags, const wchar_t* name, uint16_t srvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips == 1);
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && arraySize)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, width, height, format, arraySize,
			ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags, numMips, sampleCount,
			memoryFlags, ResourceState::COMMON, pClearColor, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
	{
		XUSG_N_RETURN(createSRVs(arraySize, m_format, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);
		XUSG_N_RETURN(createSingleLevelSRVs(arraySize, numMips, m_format, sampleCount > 1, isCubeMap, srvComponentMapping), false);
	}

	// Create UAVs
	if (hasUAV)
	{
		XUSG_N_RETURN(createUAVs(arraySize, m_format, numMips), false);
		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			XUSG_N_RETURN(createCastableUAVs(arraySize, uavFormats[i], numMips), false);
		}
	}

	return true;
}

bool RenderTarget_DX12::create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	uint16_t arraySize, Format format, uint8_t& numMips, uint8_t sampleCount, ResourceFlag resourceFlags,
	const float* pClearColor, bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips == 1);
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && arraySize)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, width, height, format,
			arraySize, ResourceFlag::ALLOW_RENDER_TARGET | resourceFlags, numMips,
			sampleCount, ResourceState::COMMON, pClearColor, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
	{
		XUSG_N_RETURN(createSRVs(arraySize, m_format, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);
		XUSG_N_RETURN(createSingleLevelSRVs(arraySize, numMips, m_format, sampleCount > 1, isCubeMap, srvComponentMapping), false);
	}

	// Create UAVs
	if (hasUAV)
	{
		XUSG_N_RETURN(createUAVs(arraySize, m_format, numMips), false);
		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			XUSG_N_RETURN(createCastableUAVs(arraySize, uavFormats[i], numMips), false);
		}
	}

	return true;
}

//--------------------------------------------------------------------------------------
// Depth stencil
//--------------------------------------------------------------------------------------

DepthStencil_DX12::DepthStencil_DX12() :
	Texture_DX12(),
	m_dsvs(0),
	m_readOnlyDsvs(0),
	m_stencilSrv(0)
{
}

DepthStencil_DX12::~DepthStencil_DX12()
{
}

bool DepthStencil_DX12::Create(Device* pDevice, uint32_t width, uint32_t height, Format format,
	ResourceFlag resourceFlags, uint16_t arraySize, uint8_t numMips, uint8_t sampleCount,
	float clearDepth, uint8_t clearStencil, bool isCubeMap, MemoryFlag memoryFlags,
	const wchar_t* name, uint16_t srvComponentMapping, uint16_t stencilSrvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	bool hasSRV;
	Format formatStencil;
	XUSG_N_RETURN(create(pDevice, width, height, arraySize, numMips, sampleCount, format,
		resourceFlags, clearDepth, clearStencil, hasSRV, formatStencil, isCubeMap, memoryFlags,
		name, srvComponentMapping, stencilSrvComponentMapping, textureLayout, maxThreads), false);

	// Create depth-stencil views.
	m_dsvs.resize(arraySize);
	m_readOnlyDsvs.resize(arraySize);

	for (uint16_t i = 0; i < arraySize; ++i)
	{
		uint8_t mipLevel = 0;
		m_dsvs[i].resize(numMips);
		m_readOnlyDsvs[i].resize(numMips);

		for (uint8_t j = 0; j < numMips; ++j)
		{
			XUSG_X_RETURN(m_dsvs[i][j], CreateDSV(1, i, m_format, j, sampleCount > 1), false);

			// Read-only depth stencil
			if (hasSRV)
			{
				XUSG_X_RETURN(m_readOnlyDsvs[i][j], CreateDSV(1, i, m_format, j,
					sampleCount > 1, true, formatStencil != Format::UNKNOWN), false);
			}
			else m_readOnlyDsvs[i][j] = m_dsvs[i][j];
		}
	}

	return true;
}

bool DepthStencil_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	Format format, ResourceFlag resourceFlags, uint16_t arraySize, uint8_t numMips, uint8_t sampleCount,
	float clearDepth, uint8_t clearStencil, bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping,
	uint16_t stencilSrvComponentMapping, const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	bool hasSRV;
	Format formatStencil;
	XUSG_N_RETURN(create(pDevice, pHeap, heapOffset, width, height, arraySize, numMips, sampleCount,
		format, resourceFlags, clearDepth, clearStencil, hasSRV, formatStencil, isCubeMap, name,
		srvComponentMapping, stencilSrvComponentMapping, textureLayout, maxThreads), false);

	// Create depth-stencil views.
	m_dsvs.resize(arraySize);
	m_readOnlyDsvs.resize(arraySize);

	for (uint16_t i = 0; i < arraySize; ++i)
	{
		uint8_t mipLevel = 0;
		m_dsvs[i].resize(numMips);
		m_readOnlyDsvs[i].resize(numMips);

		for (uint8_t j = 0; j < numMips; ++j)
		{
			XUSG_X_RETURN(m_dsvs[i][j], CreateDSV(1, i, m_format, j, sampleCount > 1), false);

			// Read-only depth stencil
			if (hasSRV)
			{
				XUSG_X_RETURN(m_readOnlyDsvs[i][j], CreateDSV(1, i, m_format, j,
					sampleCount > 1, true, formatStencil != Format::UNKNOWN), false);
			}
			else m_readOnlyDsvs[i][j] = m_dsvs[i][j];
		}
	}

	return true;
}

bool DepthStencil_DX12::CreateArray(Device* pDevice, uint32_t width, uint32_t height,
	uint16_t arraySize, Format format, ResourceFlag resourceFlags, uint8_t numMips,
	uint8_t sampleCount, float clearDepth, uint8_t clearStencil, bool isCubeMap,
	MemoryFlag memoryFlags, const wchar_t* name, uint16_t srvComponentMapping,
	uint16_t stencilSrvComponentMapping, const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	bool hasSRV;
	Format formatStencil;
	XUSG_N_RETURN(create(pDevice, width, height, arraySize, numMips, sampleCount, format,
		resourceFlags, clearDepth, clearStencil, hasSRV, formatStencil, isCubeMap, memoryFlags,
		name, srvComponentMapping, stencilSrvComponentMapping, textureLayout, maxThreads), false);

	// Create depth-stencil views.
	numMips = max<uint8_t>(numMips, 1);
	m_dsvs.resize(1);
	m_dsvs[0].resize(numMips);
	m_readOnlyDsvs.resize(1);
	m_readOnlyDsvs[0].resize(numMips);

	for (uint8_t i = 0; i < numMips; ++i)
	{
		XUSG_X_RETURN(m_dsvs[0][i], CreateDSV(arraySize, 0, m_format, i, sampleCount > 1), false);

		// Read-only depth stencil
		if (hasSRV)
		{
			XUSG_X_RETURN(m_dsvs[0][i], CreateDSV(arraySize, 0, m_format, i,
				sampleCount > 1, true, formatStencil != Format::UNKNOWN), false);
		}
		else m_readOnlyDsvs[0][i] = m_dsvs[0][i];
	}

	return true;
}

bool DepthStencil_DX12::CreateArray(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	uint16_t arraySize, Format format, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount, float clearDepth,
	uint8_t clearStencil, bool isCubeMap, const wchar_t* name, uint16_t srvComponentMapping,
	uint16_t stencilSrvComponentMapping, const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	bool hasSRV;
	Format formatStencil;
	XUSG_N_RETURN(create(pDevice, pHeap, heapOffset, width, height, arraySize, numMips, sampleCount,
		format, resourceFlags, clearDepth, clearStencil, hasSRV, formatStencil, isCubeMap,
		name, srvComponentMapping, stencilSrvComponentMapping, textureLayout, maxThreads), false);

	// Create depth-stencil views.
	numMips = max<uint8_t>(numMips, 1);
	m_dsvs.resize(1);
	m_dsvs[0].resize(numMips);
	m_readOnlyDsvs.resize(1);
	m_readOnlyDsvs[0].resize(numMips);

	for (uint8_t i = 0; i < numMips; ++i)
	{
		XUSG_X_RETURN(m_dsvs[0][i], CreateDSV(arraySize, 0, m_format, i, sampleCount > 1), false);

		// Read-only depth stencil
		if (hasSRV)
		{
			XUSG_X_RETURN(m_dsvs[0][i], CreateDSV(arraySize, 0, m_format, i,
				sampleCount > 1, true, formatStencil != Format::UNKNOWN), false);
		}
		else m_readOnlyDsvs[0][i] = m_dsvs[0][i];
	}

	return true;
}

bool DepthStencil_DX12::CreateResource(Device* pDevice, uint32_t width, uint32_t height, Format format,
	uint16_t arraySize, ResourceFlag resourceFlags, uint8_t numMips, uint8_t sampleCount, MemoryFlag memoryFlags,
	ResourceState initialResourceState, float clearDepth, uint8_t clearStencil, const TextureLayoutDesc& textureLayout,
	uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	assert(width && height && arraySize);
	const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);

	// Determine initial state (include stencil plane for multi-plane DS formats)
	assert(maxThreads);
	const auto numSubresources = static_cast<uint32_t>(arraySize) * numMips * Resource::GetFormatPlaneCount(m_format);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(numSubresources, initialResourceState);

	// Optimized clear value
	D3D12_CLEAR_VALUE clearValue = { GetDXGIFormat(m_format) };
	clearValue.DepthStencil.Depth = clearDepth;
	clearValue.DepthStencil.Stencil = clearStencil;

	if (IsGuidTextureLayout(textureLayout))
	{
		assert((memoryFlags & MemoryFlag::SHARED) != MemoryFlag::SHARED);
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags),
			D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0, GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreateCommittedGuidTexture(m_device.get(), heapProperties, GetDX12HeapFlags(memoryFlags), desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue, 0, nullptr,
			m_resource.put()), clog, false);

		return true;
	}

	const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
		0, GetDX12ResourceFlags(ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags), GetDX12TextureLayout(textureLayout));

	// Create the depth-stencil texture.
	if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
	{
		com_ptr<ID3D12CompatibilityDevice> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12ResourceStates(m_states[0][0]), &clearValue, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
			nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12ResourceStates(m_states[0][0]), &clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
	}

	return true;
}

bool DepthStencil_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	uint32_t width, uint32_t height, Format format, uint16_t arraySize, ResourceFlag resourceFlags,
	uint8_t numMips, uint8_t sampleCount, ResourceState initialResourceState, float clearDepth,
	uint8_t clearStencil, const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	assert(numMips >= 1);
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Determine initial state (include stencil plane for multi-plane DS formats)
	assert(maxThreads);
	assert(width && height && arraySize);
	const auto numSubresources = static_cast<uint32_t>(arraySize) * numMips * Resource::GetFormatPlaneCount(m_format);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
		states.resize(numSubresources, initialResourceState);

	// Optimized clear value
	D3D12_CLEAR_VALUE clearValue = { GetDXGIFormat(m_format) };
	clearValue.DepthStencil.Depth = clearDepth;
	clearValue.DepthStencil.Stencil = clearStencil;

	if (IsGuidTextureLayout(textureLayout))
	{
		assert(pHeap && "GUID texture layout is not supported for reserved (tiled) resources");
		const auto desc = CD3DX12_RESOURCE_DESC2::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips,
			sampleCount, 0, GetDX12ResourceFlags(ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags),
			D3D12_TEXTURE_LAYOUT_GUID, 0, 0, 0, 0, GetDX12TextureLayoutGuid(textureLayout));
		V_RETURN(CreatePlacedGuidTexture(m_device.get(), reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()),
			heapOffset, desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), &clearValue, 0, nullptr,
			m_resource.put()), clog, false);

		return true;
	}

	// Create the depth-stencil texture.
	if (pHeap)
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount,
			0, GetDX12ResourceFlags(ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags), GetDX12TextureLayout(textureLayout));

		V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
			&desc, GetDX12ResourceStates(m_states[0][0]), &clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(GetDXGIFormat(format), width, height, arraySize, numMips, sampleCount, 0,
			GetDX12ResourceFlags(ResourceFlag::ALLOW_DEPTH_STENCIL | resourceFlags), D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

		V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
			&clearValue, IID_PPV_ARGS(&m_resource)), clog, false);
	}

	return true;
}

Descriptor DepthStencil_DX12::CreateDSV(uint16_t arraySize, uint16_t firstArraySlice, Format format,
	uint8_t mipLevel, bool multisamples, bool readOnlyDepth, bool readOnlyStencil)
{
	// Setup the description of the depth stencil view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::DSV;
	resourceView->pResource = this;

	resourceView->DsvDesc = {};
	resourceView->DsvDesc.Format = GetDXGIFormat(m_format);

	if (arraySize > 1 || firstArraySlice > 0)
	{
		if (multisamples)
		{
			resourceView->DsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMSARRAY;
			resourceView->DsvDesc.Texture2DMSArray.FirstArraySlice = firstArraySlice;
			resourceView->DsvDesc.Texture2DMSArray.ArraySize = arraySize;
		}
		else
		{
			resourceView->DsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
			resourceView->DsvDesc.Texture2DArray.FirstArraySlice = firstArraySlice;
			resourceView->DsvDesc.Texture2DArray.ArraySize = arraySize;
			resourceView->DsvDesc.Texture2DArray.MipSlice = mipLevel;
		}
	}
	else
	{
		if (multisamples)
			resourceView->DsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
		else
		{
			resourceView->DsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
			resourceView->DsvDesc.Texture2D.MipSlice = mipLevel;
		}
	}

	if (readOnlyDepth) resourceView->DsvDesc.Flags |= D3D12_DSV_FLAG_READ_ONLY_DEPTH;
	if (readOnlyStencil) resourceView->DsvDesc.Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;

	return resourceView.get();
}

const Descriptor& DepthStencil_DX12::GetDSV(uint16_t slice, uint8_t mipLevel, bool readOnly) const
{
	const auto& dsvs = readOnly ? m_readOnlyDsvs : m_dsvs;
	assert(dsvs.size() > slice && dsvs[slice].size() > mipLevel);

	return dsvs[slice][mipLevel];
}

const Descriptor& DepthStencil_DX12::GetSRV(uint8_t firstLevel, bool singleLevel, bool stencil) const
{
	return stencil ? m_stencilSrv : Texture_DX12::GetSRV(firstLevel, singleLevel);
}

bool DepthStencil_DX12::create(Device* pDevice, uint32_t width, uint32_t height, uint16_t arraySize,
	uint8_t& numMips, uint8_t sampleCount, Format format, ResourceFlag resourceFlags, float clearDepth,
	uint8_t clearStencil, bool& hasSRV, Format& formatStencil, bool isCubeMap, MemoryFlag memoryFlags,
	const wchar_t* name, uint16_t srvComponentMapping, uint16_t stencilSrvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	mapFormat(format);

	hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Map formats
	auto formatDepth = Format::UNKNOWN;
	formatStencil = Format::UNKNOWN;
	if (hasSRV) separateFormat(format, formatDepth, formatStencil);

	if (width && height && arraySize)
	{
		XUSG_N_RETURN(CreateResource(pDevice, width, height, format, arraySize, resourceFlags,
			numMips, sampleCount, memoryFlags, ResourceState::DEPTH_WRITE, clearDepth,
			clearStencil, textureLayout, maxThreads), false);
	}

	SetName(name);

	if (hasSRV)
	{
		// Create SRV
		XUSG_N_RETURN(createSRVs(arraySize, formatDepth, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);

		// Has stencil
		if (formatStencil != Format::UNKNOWN)
			XUSG_X_RETURN(m_stencilSrv, CreateSRV(arraySize, 0, formatStencil, numMips, 0,
				sampleCount > 1, isCubeMap, stencilSrvComponentMapping, 1), false);
	}

	return true;
}

bool DepthStencil_DX12::create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	uint16_t arraySize, uint8_t& numMips, uint8_t sampleCount, Format format, ResourceFlag resourceFlags,
	float clearDepth, uint8_t clearStencil, bool& hasSRV, Format& formatStencil, bool isCubeMap,
	const wchar_t* name, uint16_t srvComponentMapping, uint16_t stencilSrvComponentMapping,
	const TextureLayoutDesc& textureLayout, uint32_t maxThreads)
{
	assert(sampleCount >= 1 && sampleCount <= 16);
	assert(sampleCount <= 1 || numMips <= 1);
	mapFormat(format);

	hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Map formats
	auto formatDepth = Format::UNKNOWN;
	formatStencil = Format::UNKNOWN;
	if (hasSRV) separateFormat(format, formatDepth, formatStencil);

	if (width && height && arraySize)
	{
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, width, height, format, arraySize,
			resourceFlags, numMips, sampleCount, ResourceState::DEPTH_WRITE, clearDepth,
			clearStencil, textureLayout, maxThreads), false);
	}

	SetName(name);

	if (hasSRV)
	{
		// Create SRV
		XUSG_N_RETURN(createSRVs(arraySize, formatDepth, numMips, sampleCount > 1, isCubeMap, srvComponentMapping), false);

		// Has stencil
		if (formatStencil != Format::UNKNOWN)
			XUSG_X_RETURN(m_stencilSrv, CreateSRV(arraySize, 0, formatStencil, numMips, 0,
				sampleCount > 1, isCubeMap, stencilSrvComponentMapping, 1), false);
	}

	return true;
}

void DepthStencil_DX12::mapFormat(Format& format)
{
	// Map format
	switch (format)
	{
	//case Format::D24_UNORM_S8_UINT:
	//case Format::R24_UNORM_X8_TYPELESS:
	//case Format::R24G8_TYPELESS:
	//case Format::X24_TYPELESS_G8_UINT:
	//	format = Format::D24_UNORM_S8_UINT;
	//	break;
	case Format::D32_FLOAT_S8X24_UINT:
	case Format::R32_FLOAT_X8X24_TYPELESS:
	case Format::R32G8X24_TYPELESS:
	case Format::X32_TYPELESS_G8X24_UINT:
		format = Format::D32_FLOAT_S8X24_UINT;
		break;
	case Format::D16_UNORM:
	case Format::R16_UNORM:
	case Format::R16_TYPELESS:
		format = Format::D16_UNORM;
		break;
	case Format::D32_FLOAT:
	case Format::R32_FLOAT:
	case Format::R32_TYPELESS:
		format = Format::D32_FLOAT;
		break;
	default:
		format = Format::D24_UNORM_S8_UINT;
	}

	m_format = format;
}

void DepthStencil_DX12::separateFormat(Format& format, Format& formatDepth, Format& formatStencil)
{
	switch (format)
	{
	case Format::D24_UNORM_S8_UINT:
		format = Format::R24G8_TYPELESS;
		formatDepth = Format::R24_UNORM_X8_TYPELESS;
		formatStencil = Format::X24_TYPELESS_G8_UINT;
		break;
	case Format::D32_FLOAT_S8X24_UINT:
		format = Format::R32G8X24_TYPELESS;
		formatDepth = Format::R32_FLOAT_X8X24_TYPELESS;
		formatStencil = Format::X32_TYPELESS_G8X24_UINT;
		break;
	case Format::D16_UNORM:
		format = Format::R16_TYPELESS;
		formatDepth = Format::R16_UNORM;
		break;
	case Format::D32_FLOAT:
		format = Format::R32_TYPELESS;
		formatDepth = Format::R32_FLOAT;
		break;
	default:
		format = Format::R24G8_TYPELESS;
		formatDepth = Format::R24_UNORM_X8_TYPELESS;
	}
}

//--------------------------------------------------------------------------------------
// 3D Texture
//--------------------------------------------------------------------------------------

Texture3D_DX12::Texture3D_DX12() :
	Texture_DX12()
{
}

Texture3D_DX12::~Texture3D_DX12()
{
}

bool Texture3D_DX12::Create(Device* pDevice, uint32_t width, uint32_t height, uint16_t depth,
	Format format, ResourceFlag resourceFlags, uint8_t numMips, MemoryFlag memoryFlags,
	const wchar_t* name, uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout,
	uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && depth)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, width, height, depth, format, resourceFlags,
			numMips, memoryFlags, ResourceState::COMMON, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
	{
		m_srvs.resize(numMips);
		for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_srvs[i], CreateSRV(m_format, numMips - i, i, srvComponentMapping), false);
	}

	// Create UAVs
	if (hasUAV)
	{
		m_uavs.resize(numMips);
		for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_uavs[i], CreateUAV(depth >> i, 0, m_format, i), false);

		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			const auto& uavFormat = uavFormats[i];
			auto& castableUavs = m_castableUavs[uavFormat];
			castableUavs.resize(numMips);
			for (uint8_t j = 0; j < numMips; ++j)
				XUSG_X_RETURN(castableUavs[j], CreateUAV(depth >> j, 0, uavFormat, j), false);
		}
	}

	// Create SRV for each level
	if (hasSRV && hasUAV)
	{
		m_singleLevelSrvs.resize(numMips);
		if (numMips <= 1 && !m_srvs.empty()) m_singleLevelSrvs[0] = m_srvs[0];
		else for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_singleLevelSrvs[i], CreateSRV(m_format, 1, i, srvComponentMapping), false);
	}

	return true;
}

bool Texture3D_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, uint32_t width, uint32_t height,
	uint16_t depth, Format format, ResourceFlag resourceFlags, uint8_t numMips, const wchar_t* name,
	uint16_t srvComponentMapping, const TextureLayoutDesc& textureLayout, uint8_t numUavFormats,
	const Format* uavFormats, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	// Process MIP levels
	const auto fullMips = CalculateMipLevels(width, height);
	numMips = numMips ? (min)(numMips, fullMips) : fullMips;
	numMips = max<uint8_t>(numMips, 1);

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	if (width && height && depth)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, width, height, depth,
			format, resourceFlags, numMips, ResourceState::COMMON, textureLayout,
			numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (hasSRV)
	{
		m_srvs.resize(numMips);
		for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_srvs[i], CreateSRV(m_format, numMips - i, i, srvComponentMapping), false);
	}

	// Create UAVs
	if (hasUAV)
	{
		m_uavs.resize(numMips);
		for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_uavs[i], CreateUAV(depth >> i, 0, m_format, i), false);

		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			const auto& uavFormat = uavFormats[i];
			auto& castableUavs = m_castableUavs[uavFormat];
			castableUavs.resize(numMips);
			for (uint8_t j = 0; j < numMips; ++j)
				XUSG_X_RETURN(castableUavs[j], CreateUAV(depth >> j, 0, uavFormat, j), false);
		}
	}

	// Create SRV for each level
	if (hasSRV && hasUAV)
	{
		m_singleLevelSrvs.resize(numMips);
		if (numMips <= 1 && !m_srvs.empty()) m_singleLevelSrvs[0] = m_srvs[0];
		else for (uint8_t i = 0; i < numMips; ++i)
			XUSG_X_RETURN(m_singleLevelSrvs[i], CreateSRV(m_format, 1, i, srvComponentMapping), false);
	}

	return true;
}

bool Texture3D_DX12::CreateResource(Device* pDevice, uint32_t width, uint32_t height, uint16_t depth,
	Format format, ResourceFlag resourceFlags, uint8_t numMips, MemoryFlag memoryFlags,
	ResourceState initialResourceState, const TextureLayoutDesc& textureLayout,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	assert(numMips >= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Setup the heap properties.
	const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);

	// Determine initial state
	assert(maxThreads);
	assert(width && height && depth);
	m_states.resize(maxThreads);
	for (auto& states : m_states) states.resize(numMips, initialResourceState);

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert((memoryFlags & MemoryFlag::SHARED) != MemoryFlag::SHARED);
		auto desc = CD3DX12_RESOURCE_DESC2::Tex3D(GetDXGIFormat(format), width, height, depth,
			numMips, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID);
		desc.LayoutGuid = GetDX12TextureLayoutGuid(textureLayout);
		V_RETURN(CreateCommittedGuidTexture(m_device.get(), heapProperties, GetDX12HeapFlags(memoryFlags), desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC1::Tex3D(GetDXGIFormat(format), width, height, depth,
			numMips, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the texture.
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateCommittedResource3(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr, nullptr, numCastableFormats,
			castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		// Setup the texture description.
		const auto desc = CD3DX12_RESOURCE_DESC::Tex3D(GetDXGIFormat(format), width, height, depth,
			numMips, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

		// Create the texture.
		if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
		{
			com_ptr<ID3D12CompatibilityDevice> device = nullptr;
			V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
			V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
				nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool Texture3D_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	uint32_t width, uint32_t height, uint16_t depth, Format format, ResourceFlag resourceFlags,
	uint8_t numMips, ResourceState initialResourceState, const TextureLayoutDesc& textureLayout,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	assert(numMips >= 1);
	XUSG_N_RETURN(initialize(pDevice), false);

	m_format = m_format != Format::UNKNOWN ? m_format : format;
	m_hasPromotion = (resourceFlags & ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS) == ResourceFlag::ALLOW_SIMULTANEOUS_ACCESS;

	// Determine initial state
	assert(maxThreads);
	assert(width && height && depth);
	m_states.resize(maxThreads);
	for (auto& states : m_states) states.resize(numMips, initialResourceState);

	vector<DXGI_FORMAT> castableFormats;
	if (numCastableFormats && pCastableFormats)
	{
		castableFormats.resize(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);
	}

	if (IsGuidTextureLayout(textureLayout))
	{
		assert(pHeap && "GUID texture layout is not supported for reserved (tiled) resources");
		auto desc = CD3DX12_RESOURCE_DESC2::Tex3D(GetDXGIFormat(format), width, height, depth,
			numMips, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID);
		desc.LayoutGuid = GetDX12TextureLayoutGuid(textureLayout);
		V_RETURN(CreatePlacedGuidTexture(m_device.get(), reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()),
			heapOffset, desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr,
			numCastableFormats, castableFormats.empty() ? nullptr : castableFormats.data(),
			m_resource.put()), clog, false);

		return true;
	}

	if (numCastableFormats && pCastableFormats)
	{
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC1::Tex3D(GetDXGIFormat(format), width, height, depth,
				numMips, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the texture.
			V_RETURN(device->CreatePlacedResource2(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])), nullptr, numCastableFormats,
				castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex3D(GetDXGIFormat(format), width, height, depth, numMips,
				GetDX12ResourceFlags(resourceFlags), textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ?
				D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE : D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the texture.
			V_RETURN(device->CreateReservedResource2(&desc, GetDX12BarrierLayout(GetBarrierLayout(m_states[0][0])),
				nullptr, nullptr, numCastableFormats, castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}
	else
	{
		if (pHeap)
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex3D(GetDXGIFormat(format), width, height, depth,
				numMips, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout));

			// Create the texture.
			V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the texture description.
			const auto desc = CD3DX12_RESOURCE_DESC::Tex3D(GetDXGIFormat(format), width, height, depth,
				numMips, GetDX12ResourceFlags(resourceFlags), textureLayout.Layout == TextureLayout::TILE_STANDARD_SWIZZLE ?
				D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE : D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE);

			// Create the texture.
			V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
				nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

Descriptor Texture3D_DX12::CreateSRV(Format format, uint8_t numMips, uint8_t mostDetailedMip, uint16_t srvComponentMapping)
{
	// Setup the description of the shader resource view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::SRV;
	resourceView->pResource = this;

	resourceView->SrvDesc = {};
	assert(m_resource || format != Format::UNKNOWN);
	resourceView->SrvDesc.Format = format != Format::UNKNOWN ? GetDXGIFormat(format) : m_resource->GetDesc().Format;
	resourceView->SrvDesc.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(0, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(1, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(2, srvComponentMapping)),
		GetDX12ShaderComponentMapping(DECODE_SRV_COMPONENT_MAPPING(3, srvComponentMapping)));
	resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;

	resourceView->SrvDesc.Texture3D.MipLevels = numMips;
	resourceView->SrvDesc.Texture3D.MostDetailedMip = mostDetailedMip;

	return resourceView.get();
}

Descriptor Texture3D_DX12::CreateUAV(uint16_t wSize, uint16_t firstWSlice, Format format, uint8_t mipLevel)
{
	// Setup the description of the unordered access view.
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::UAV;
	resourceView->pResource = this;

	resourceView->UavDesc = {};
	assert(m_resource || format != Format::UNKNOWN);
	resourceView->UavDesc.Format = format != Format::UNKNOWN ? GetDXGIFormat(format) : m_resource->GetDesc().Format;
	resourceView->UavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;

	resourceView->UavDesc.Texture3D.MipSlice = mipLevel;
	resourceView->UavDesc.Texture3D.WSize = wSize;
	resourceView->UavDesc.Texture3D.FirstWSlice = firstWSlice;

	return resourceView.get();
}

uint32_t Texture3D_DX12::CalculateSubresource(uint8_t mipLevel) const
{
	return mipLevel;
}

uint16_t Texture3D_DX12::GetDepth() const
{
	return m_resource ? m_resource->GetDesc().DepthOrArraySize : 0;
}

void Texture3D_DX12::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	uint32_t width, uint32_t height, uint16_t depth, Format format, ResourceFlag resourceFlags,
	uint8_t numMips, const TextureLayoutDesc& textureLayout, uint64_t requiredAlignment)
{
	const auto device = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());
	if (IsGuidTextureLayout(textureLayout))
	{
		auto desc = CD3DX12_RESOURCE_DESC2::Tex3D(GetDXGIFormat(format), width, height, depth,
			numMips, GetDX12ResourceFlags(resourceFlags), D3D12_TEXTURE_LAYOUT_GUID, requiredAlignment);
		desc.LayoutGuid = GetDX12TextureLayoutGuid(textureLayout);
		const auto info = GetGuidAllocationInfo(device, desc);
		byteSize = info.SizeInBytes;
		alignment = info.Alignment;

		return;
	}

	const auto desc = CD3DX12_RESOURCE_DESC::Tex3D(GetDXGIFormat(format), width, height, depth,
		numMips, GetDX12ResourceFlags(resourceFlags), GetDX12TextureLayout(textureLayout), requiredAlignment);
	const auto info = device->GetResourceAllocationInfo(0, 1, &desc);

	byteSize = info.SizeInBytes;
	alignment = info.Alignment;
}

//--------------------------------------------------------------------------------------
// Raw buffer
//--------------------------------------------------------------------------------------

Buffer_DX12::Buffer_DX12() :
	ShaderResource_DX12(),
	m_uavs(0),
	m_srvByteOffsets(0)
{
	m_hasPromotion = true;
}

Buffer_DX12::~Buffer_DX12()
{
}

bool Buffer_DX12::Create(Device* pDevice, size_t byteWidth, ResourceFlag resourceFlags,
	MemoryType memoryType, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags,
	const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	const uint32_t byteStride = sizeof(uint32_t);

	return create(pDevice, byteWidth / byteStride, byteStride, Format::R32_TYPELESS,
		resourceFlags, memoryType, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		memoryFlags, name, counterByteOffsets, maxThreads);
}

bool Buffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t byteWidth,
	ResourceFlag resourceFlags, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, const wchar_t* name,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	const uint32_t byteStride = sizeof(uint32_t);

	return create(pDevice, pHeap, heapOffset, byteWidth / byteStride, byteStride,
		Format::R32_TYPELESS, resourceFlags, numSRVs, firstSrvElements, numUAVs,
		firstUavElements, name, counterByteOffsets, maxThreads);
}

bool Buffer_DX12::CreateResource(Device* pDevice, size_t byteWidth, ResourceFlag resourceFlags,
	MemoryType memoryType, MemoryFlag memoryFlags, ResourceState initialResourceState,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(initialize(pDevice), false);

	const auto isRaytracingAS = (resourceFlags & ResourceFlag::ACCELERATION_STRUCTURE) == ResourceFlag::ACCELERATION_STRUCTURE;

	// Setup the heap properties.
	memoryType = ResolveGpuUpload(m_device.get(), memoryType);
	const CD3DX12_HEAP_PROPERTIES heapProperties(GetDX12HeapType(memoryType));

	// Determine initial state. GPU upload heaps create buffers in COMMON.
	assert(maxThreads);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
	{
		states.resize(1);
		switch (memoryType)
		{
		case MemoryType::UPLOAD:
			states[0] = ResourceState::GENERIC_READ_RESOURCE;
			break;
		case MemoryType::GPU_UPLOAD:
			states[0] = ResourceState::COMMON;
			break;
		case MemoryType::READBACK:
			states[0] = ResourceState::COPY_DEST;
			break;
		default:
			if (isRaytracingAS) states[0] = ResourceState::RAYTRACING_ACCELERATION_STRUCTURE;
			else states[0] = initialResourceState;
		}
	}

	assert(byteWidth);
	if (numCastableFormats && pCastableFormats)
	{
		vector<DXGI_FORMAT> castableFormats(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);

		// Setup the buffer description.
		const auto desc = CD3DX12_RESOURCE_DESC1::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags));

		// Create the buffer.
		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		V_RETURN(device->CreateCommittedResource3(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
			D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, numCastableFormats, castableFormats.data(),
			IID_PPV_ARGS(&m_resource)), clog, false);
	}
	else
	{
		// Setup the buffer description.
		const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags));

		// Create the buffer.
		if ((memoryFlags & MemoryFlag::SHARED) == MemoryFlag::SHARED)
		{
			com_ptr<ID3D12CompatibilityDevice> device = nullptr;
			V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
			V_RETURN(device->CreateSharedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, nullptr, D3D12_COMPATIBILITY_SHARED_FLAG_KEYED_MUTEX,
				nullptr, nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		{
			V_RETURN(m_device->CreateCommittedResource(&heapProperties, GetDX12HeapFlags(memoryFlags), &desc,
				GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool Buffer_DX12::CreateResource(Device* pDevice, Heap* pHeap, uint64_t heapOffset,
	size_t byteWidth, ResourceFlag resourceFlags, ResourceState initialResourceState,
	uint8_t numCastableFormats, const Format* pCastableFormats, uint32_t maxThreads)
{
	XUSG_N_RETURN(initialize(pDevice), false);

	const auto isRaytracingAS = (resourceFlags & ResourceFlag::ACCELERATION_STRUCTURE) == ResourceFlag::ACCELERATION_STRUCTURE;

	// Determine initial state. GPU upload heaps create buffers in COMMON.
	assert(maxThreads);
	m_states.resize(maxThreads);
	for (auto& states : m_states)
	{
		states.resize(1);
		if (pHeap)
		{
			switch (pHeap->GetType())
			{
			case MemoryType::UPLOAD:
				states[0] = ResourceState::GENERIC_READ_RESOURCE;
				break;
			case MemoryType::GPU_UPLOAD:
				states[0] = ResourceState::COMMON;
				break;
			case MemoryType::READBACK:
				states[0] = ResourceState::COPY_DEST;
				break;
			default:
				if (isRaytracingAS) states[0] = ResourceState::RAYTRACING_ACCELERATION_STRUCTURE;
				else states[0] = initialResourceState;
			}
		}
		else
		{
			if (isRaytracingAS) states[0] = ResourceState::RAYTRACING_ACCELERATION_STRUCTURE;
			else states[0] = initialResourceState;
		}
	}

	assert(byteWidth);
	if (numCastableFormats && pCastableFormats)
	{
		vector<DXGI_FORMAT> castableFormats(numCastableFormats);
		for (uint8_t i = 0; i < numCastableFormats; ++i)
			castableFormats[i] = GetDXGIFormat(pCastableFormats[i]);

		com_ptr<ID3D12Device10> device = nullptr;
		V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, false);
		if (pHeap)
		{
			// Setup the buffer description.
			const auto desc = CD3DX12_RESOURCE_DESC1::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags));

			// Create the buffer.
			V_RETURN(device->CreatePlacedResource2(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, numCastableFormats, castableFormats.data(),
				IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			// Setup the buffer description.
			const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags));

			// Create the buffer.
			V_RETURN(device->CreateReservedResource2(&desc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr,
				numCastableFormats, castableFormats.data(), IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}
	else
	{
		// Setup the buffer description.
		const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags));

		// Create the buffer.
		if (pHeap)
		{
			V_RETURN(m_device->CreatePlacedResource(reinterpret_cast<ID3D12Heap*>(pHeap->GetNativeHandle()), heapOffset,
				&desc, GetDX12ResourceStates(m_states[0][0]), nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
		else
		{
			V_RETURN(m_device->CreateReservedResource(&desc, GetDX12ResourceStates(m_states[0][0]),
				nullptr, IID_PPV_ARGS(&m_resource)), clog, false);
		}
	}

	return true;
}

bool Buffer_DX12::Upload(CommandList* pCommandList, Resource* pUploader, const void* pData,
	size_t size, size_t offset, ResourceState dstState, uint32_t threadIdx)
{
	// Create the GPU upload buffer.
	assert(pUploader);
	const auto p = AsDX12(pUploader);
	assert(p);
	auto& uploaderResource = p->GetResource();
	if (!uploaderResource)
	{
		const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const auto desc = CD3DX12_RESOURCE_DESC::Buffer(size);

		V_RETURN(m_device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploaderResource)), clog, false);
		if (!m_name.empty()) uploaderResource->SetName((m_name + L".UploaderResource").c_str());
	}

	// Copy data to the intermediate upload heap and then schedule a copy 
	// from the upload heap to the buffer.
	void* pUploadData;
	V_RETURN(uploaderResource->Map(0, nullptr, &pUploadData), clog, false);
	memcpy(pUploadData, pData, size);
	uploaderResource->Unmap(0, nullptr);

	ResourceBarrier barrier;
	auto numBarriers = SetBarrier(&barrier, ResourceState::COPY_DEST, 0, XUSG_BARRIER_ALL_SUBRESOURCES,
		BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, &barrier);

	const auto pGraphicsCommandList = static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle());
	pGraphicsCommandList->CopyBufferRegion(m_resource.get(), offset, uploaderResource.get(), 0, size);

	numBarriers = SetBarrier(&barrier, dstState, 0, XUSG_BARRIER_ALL_SUBRESOURCES,
		BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, &barrier);

	return true;
}

bool Buffer_DX12::Upload(CommandList* pCommandList, uint32_t descriptorIndex, Resource* pUploader,
	const void* pData, size_t size, ResourceState dstState, uint32_t threadIdx)
{
	const auto offset = m_srvByteOffsets.empty() ? 0 : m_srvByteOffsets[descriptorIndex];

	return Upload(pCommandList, pUploader, pData, size, offset, dstState, threadIdx);
}

bool Buffer_DX12::ReadBack(CommandList* pCommandList, Buffer* pReadBuffer, size_t size,
	size_t dstOffset, size_t srcOffset, ResourceState dstState, uint32_t threadIdx)
{
	const auto readSize = size ? size : static_cast<size_t>(GetWidth());

	// Create the GPU read-back buffer.
	assert(pReadBuffer);
	if (!pReadBuffer->GetNativeHandle())
		XUSG_N_RETURN(pReadBuffer->Create(pCommandList->GetDevice(), readSize + dstOffset, ResourceFlag::DENY_SHADER_RESOURCE,
			MemoryType::READBACK, 0, nullptr, 0, nullptr, MemoryFlag::NONE, (m_name + L".ReadResource").c_str()), false);

	const auto p = AsDX12(pReadBuffer);
	assert(p);
	auto& readResource = p->GetResource();
	assert(readResource);

	ResourceBarrier barrier;
	dstState = dstState == ResourceState::COMMON ? m_states[threadIdx][0] : dstState;
	auto numBarriers = SetBarrier(&barrier, ResourceState::COPY_SOURCE, 0,
		XUSG_BARRIER_ALL_SUBRESOURCES, BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, &barrier);

	const auto pGraphicsCommandList = static_cast<ID3D12GraphicsCommandList*>(pCommandList->GetNativeHandle());
	pGraphicsCommandList->CopyBufferRegion(readResource.get(), dstOffset, m_resource.get(), srcOffset, readSize);

	numBarriers = SetBarrier(&barrier, dstState, 0, XUSG_BARRIER_ALL_SUBRESOURCES,
		BarrierFlag::NONE, ResourceState::AUTO, threadIdx);
	pCommandList->Barrier(numBarriers, &barrier);

	return true;
}

Descriptor Buffer_DX12::CreateSRV(uint32_t numElements, uint32_t byteStride, Format format,
	uintptr_t firstElement, uint16_t srvComponentMapping)
{
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::SRV;

	resourceView->SrvDesc = {};
	resourceView->SrvDesc.Shader4ComponentMapping = srvComponentMapping;

	if (m_resource && m_states[0][0] == ResourceState::RAYTRACING_ACCELERATION_STRUCTURE)
	{
		resourceView->SrvDesc.Format = DXGI_FORMAT_UNKNOWN;
		resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
		resourceView->SrvDesc.RaytracingAccelerationStructure.Location = m_resource->GetGPUVirtualAddress();
		resourceView->SrvDesc.RaytracingAccelerationStructure.Location += static_cast<uint64_t>(byteStride) * firstElement;
	}
	else
	{
		resourceView->pResource = this;
		resourceView->SrvDesc.Format = GetDXGIFormat(format);
		resourceView->SrvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		resourceView->SrvDesc.Buffer.FirstElement = firstElement;
		resourceView->SrvDesc.Buffer.NumElements = numElements;
		resourceView->SrvDesc.Buffer.StructureByteStride = format == Format::UNKNOWN ? byteStride : 0;
		resourceView->SrvDesc.Buffer.Flags = format == Format::R32_TYPELESS ? D3D12_BUFFER_SRV_FLAG_RAW : D3D12_BUFFER_SRV_FLAG_NONE;
	}

	return resourceView.get();
}

Descriptor Buffer_DX12::CreateUAV(uint32_t numElements, uint32_t byteStride, Format format,
	uintptr_t firstElement, size_t counterByteOffset)
{
	auto& resourceView = m_resourceViews.emplace_back(make_shared<ResourceView>());
	*resourceView = {};
	resourceView->Type = ResourceViewType::UAV;
	resourceView->pResource = this;
	resourceView->pCounterResource = m_counter.get();

	resourceView->UavDesc = {};
	resourceView->UavDesc.Format = GetDXGIFormat(format);
	resourceView->UavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
	resourceView->UavDesc.Buffer.FirstElement = firstElement;
	resourceView->UavDesc.Buffer.NumElements = numElements;
	resourceView->UavDesc.Buffer.StructureByteStride = format == Format::UNKNOWN ? byteStride : 0;
	resourceView->UavDesc.Buffer.CounterOffsetInBytes = counterByteOffset;
	resourceView->UavDesc.Buffer.Flags = format == Format::R32_TYPELESS ? D3D12_BUFFER_UAV_FLAG_RAW : D3D12_BUFFER_UAV_FLAG_NONE;

	return resourceView.get();
}

const Descriptor& Buffer_DX12::GetUAV(uint32_t index) const
{
	assert(m_uavs.size() > index);
	return m_uavs[index];
}

void* Buffer_DX12::Map(uint32_t descriptorIndex, uintptr_t readBegin, uintptr_t readEnd)
{
	const Range range(readBegin, readEnd);

	return Map(&range, descriptorIndex);
}

void* Buffer_DX12::Map(const Range* pReadRange, uint32_t descriptorIndex)
{
	// Map the buffer.
	if (m_pDataBegin == nullptr)
	{
		D3D12_RANGE range;
		if (pReadRange)
		{
			range.Begin = pReadRange->Begin;
			range.End = pReadRange->End;
		}

		V_RETURN(m_resource->Map(0, pReadRange ? &range : nullptr, &m_pDataBegin), cerr, nullptr);
	}

	const auto offset = descriptorIndex ? m_srvByteOffsets[descriptorIndex] : 0;

	return &reinterpret_cast<uint8_t*>(m_pDataBegin)[offset];
}

void Buffer_DX12::SetCounter(const Resource::sptr& counter)
{
	m_counter = counter;
}

Resource::sptr Buffer_DX12::GetCounter() const
{
	return m_counter;
}

size_t Buffer_DX12::GetTiledResourceTileSize() const
{
	return D3D12_TILED_RESOURCE_TILE_SIZE_IN_BYTES;
}

void Buffer_DX12::GetAllocationInfo(uint64_t& byteSize, uint64_t& alignment, Device* pDevice,
	size_t byteWidth, ResourceFlag resourceFlags, uint64_t requiredAlignment)
{
	const auto desc = CD3DX12_RESOURCE_DESC::Buffer(byteWidth, GetDX12ResourceFlags(resourceFlags), requiredAlignment);
	const auto info = static_cast<ID3D12Device*>(pDevice->GetNativeHandle())->GetResourceAllocationInfo(0, 1, &desc);

	byteSize = info.SizeInBytes;
	alignment = info.Alignment;
}

size_t Buffer_DX12::AlignRawView(size_t byteSize)
{
	return Align(byteSize, D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT);
}

size_t Buffer_DX12::AlignCounter(size_t byteSize)
{
	return Align(byteSize, D3D12_UAV_COUNTER_PLACEMENT_ALIGNMENT);
}

bool Buffer_DX12::create(Device* pDevice, size_t numElements, uint32_t byteStride, Format format,
	ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags, const wchar_t* name,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	numSRVs = hasSRV ? numSRVs : 0;
	numUAVs = hasUAV ? numUAVs : 0;

	// Create buffer
	if (numElements)
		XUSG_N_RETURN(CreateResource(pDevice, byteStride * numElements, resourceFlags, memoryType,
			memoryFlags, ResourceState::COMMON, 0, nullptr, maxThreads), false);

	SetName(name);

	// Create SRVs
	if (numSRVs)
	{
		m_srvByteOffsets.resize(numSRVs);
		m_srvs.resize(numSRVs);
		for (auto i = 0u; i < numSRVs; ++i)
		{
			uint32_t srvNumElements;
			size_t firstElement;
			getViewRange(srvNumElements, firstElement, i, numElements, byteStride, firstSrvElements, numSRVs, &m_srvByteOffsets[i]);
			XUSG_X_RETURN(m_srvs[i], CreateSRV(srvNumElements, byteStride, format, firstElement), false);
		}
	}

	// Create UAVs
	if (numUAVs)
	{
		m_uavs.resize(numUAVs);
		for (auto i = 0u; i < numUAVs; ++i)
		{
			uint32_t uavNumElements;
			size_t firstElement;
			getViewRange(uavNumElements, firstElement, i, numElements, byteStride, firstUavElements, numUAVs);
			XUSG_X_RETURN(m_uavs[i], CreateUAV(uavNumElements, byteStride, format, firstElement,
				counterByteOffsets ? counterByteOffsets[i] : 0), false);
		}
	}

	return true;
}

bool Buffer_DX12::create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t numElements, uint32_t byteStride,
	Format format, ResourceFlag resourceFlags, uint32_t numSRVs, const uintptr_t* firstSrvElements, uint32_t numUAVs,
	const uintptr_t* firstUavElements, const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	numSRVs = hasSRV ? numSRVs : 0;
	numUAVs = hasUAV ? numUAVs : 0;

	// Create buffer
	if (numElements)
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, byteStride * numElements,
			resourceFlags, ResourceState::COMMON, 0, nullptr, maxThreads), false);

	SetName(name);

	// Create SRVs
	if (numSRVs)
	{
		m_srvByteOffsets.resize(numSRVs);
		m_srvs.resize(numSRVs);
		for (auto i = 0u; i < numSRVs; ++i)
		{
			uint32_t srvNumElements;
			size_t firstElement;
			getViewRange(srvNumElements, firstElement, i, numElements, byteStride, firstSrvElements, numSRVs, &m_srvByteOffsets[i]);
			XUSG_X_RETURN(m_srvs[i], CreateSRV(srvNumElements, byteStride, format, firstElement), false);
		}
	}

	// Create UAVs
	if (numUAVs)
	{
		m_uavs.resize(numUAVs);
		for (auto i = 0u; i < numUAVs; ++i)
		{
			uint32_t uavNumElements;
			size_t firstElement;
			getViewRange(uavNumElements, firstElement, i, numElements, byteStride, firstUavElements, numUAVs);
			XUSG_X_RETURN(m_uavs[i], CreateUAV(uavNumElements, byteStride, format, firstElement,
				counterByteOffsets ? counterByteOffsets[i] : 0), false);
		}
	}

	return true;
}

void Buffer_DX12::getViewRange(uint32_t& viewElements, uintptr_t& firstElement, uint32_t i,
	size_t bufferElements, uint32_t byteStride, const uintptr_t* firstElements,
	uint32_t numDescriptors, uintptr_t* pByteOffset)
{
	firstElement = firstElements ? firstElements[i] : 0;
	const auto next = (firstElements && i + 1 < numDescriptors) ? firstElements[i + 1] : bufferElements;
	assert(next >= firstElement);
	viewElements = static_cast<uint32_t>(next - firstElement);

	if (pByteOffset) *pByteOffset = byteStride * firstElement;
}

//--------------------------------------------------------------------------------------
// Structured buffer
//--------------------------------------------------------------------------------------

StructuredBuffer_DX12::StructuredBuffer_DX12() :
	Buffer_DX12()
{
}

StructuredBuffer_DX12::~StructuredBuffer_DX12()
{
}

bool StructuredBuffer_DX12::Create(Device* pDevice, size_t numElements, uint32_t byteStride,
	ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags, const wchar_t* name,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	return create(pDevice, numElements, byteStride, Format::UNKNOWN, resourceFlags,
		memoryType, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		memoryFlags, name, counterByteOffsets, maxThreads);
}

bool StructuredBuffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t numElements,
	uint32_t byteStride, ResourceFlag resourceFlags, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, const wchar_t* name,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	return create(pDevice, pHeap, heapOffset, numElements, byteStride, Format::UNKNOWN,
		resourceFlags, numSRVs, firstSrvElements, numUAVs, firstUavElements, name,
		counterByteOffsets, maxThreads);
}

//--------------------------------------------------------------------------------------
// Typed buffer
//--------------------------------------------------------------------------------------

TypedBuffer_DX12::TypedBuffer_DX12() :
	Buffer_DX12()
{
}

TypedBuffer_DX12::~TypedBuffer_DX12()
{
}

bool TypedBuffer_DX12::Create(Device* pDevice, size_t numElements, uint32_t byteStride,
	Format format, ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numSRVs,
	const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	MemoryFlag memoryFlags, const wchar_t* name, uint16_t srvComponentMapping,
	const uintptr_t* counterByteOffsets, uint8_t numUavFormats,
	const Format* uavFormats, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;
	if (hasSRV || hasUAV) resourceFlags |= ResourceFlag::TYPED_BUFFER;

	numSRVs = hasSRV ? numSRVs : 0;
	numUAVs = hasUAV ? numUAVs : 0;

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	// Create buffer
	if (numElements)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, byteStride * numElements, resourceFlags, memoryType, memoryFlags,
			ResourceState::COMMON, numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (numSRVs)
	{
		m_srvByteOffsets.resize(numSRVs);
		m_srvs.resize(numSRVs);
		for (auto i = 0u; i < numSRVs; ++i)
		{
			uint32_t srvNumElements;
			size_t firstElement;
			getViewRange(srvNumElements, firstElement, i, numElements, byteStride, firstSrvElements, numSRVs, &m_srvByteOffsets[i]);
			XUSG_X_RETURN(m_srvs[i], CreateSRV(srvNumElements, byteStride, m_format, firstElement, srvComponentMapping), false);
		}
	}

	// Create UAVs
	if (numUAVs)
	{
		m_uavs.resize(numUAVs);
		for (auto i = 0u; i < numUAVs; ++i)
		{
			uint32_t uavNumElements;
			size_t firstElement;
			getViewRange(uavNumElements, firstElement, i, numElements, byteStride, firstUavElements, numUAVs);
			XUSG_X_RETURN(m_uavs[i], CreateUAV(uavNumElements, byteStride, m_format, firstElement,
				counterByteOffsets ? counterByteOffsets[i] : 0), false);
		}

		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			const auto& uavFormat = uavFormats[i];
			auto& castableUavs = m_castableUavs[uavFormat];
			castableUavs.resize(numUAVs);
			for (auto j = 0u; j < numUAVs; ++j)
			{
				uint32_t uavNumElements;
				size_t firstElement;
				getViewRange(uavNumElements, firstElement, j, numElements, byteStride, firstUavElements, numUAVs);
				XUSG_X_RETURN(castableUavs[j], CreateUAV(uavNumElements, byteStride, uavFormat, firstElement,
					counterByteOffsets ? counterByteOffsets[j] : 0), false);
			}
		}
	}

	return true;
}

bool TypedBuffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t numElements,
	uint32_t byteStride, Format format, ResourceFlag resourceFlags, uint32_t numSRVs,
	const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	const wchar_t* name, uint16_t srvComponentMapping, const uintptr_t* counterByteOffsets,
	uint8_t numUavFormats, const Format* uavFormats, uint32_t maxThreads)
{
	m_format = format;

	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;
	if (hasSRV || hasUAV) resourceFlags |= ResourceFlag::TYPED_BUFFER;

	numSRVs = hasSRV ? numSRVs : 0;
	numUAVs = hasUAV ? numUAVs : 0;

	// Check castable UAV formats
	const auto needCastableFormats = checkCastableFormats(format, numUavFormats, uavFormats);

	// Create buffer
	if (numElements)
	{
		const uint8_t numCastableFormats = needCastableFormats ? numUavFormats : 0;
		const auto pCastableFormats = needCastableFormats ? uavFormats : nullptr;
		XUSG_N_RETURN(CreateResource(pDevice, pHeap, heapOffset, byteStride * numElements, resourceFlags,
			ResourceState::COMMON, numCastableFormats, pCastableFormats, maxThreads), false);
	}

	SetName(name);

	// Create SRVs
	if (numSRVs)
	{
		m_srvByteOffsets.resize(numSRVs);
		m_srvs.resize(numSRVs);
		for (auto i = 0u; i < numSRVs; ++i)
		{
			uint32_t srvNumElements;
			size_t firstElement;
			getViewRange(srvNumElements, firstElement, i, numElements, byteStride, firstSrvElements, numSRVs, &m_srvByteOffsets[i]);
			XUSG_X_RETURN(m_srvs[i], CreateSRV(srvNumElements, byteStride, m_format, firstElement, srvComponentMapping), false);
		}
	}

	// Create UAVs
	if (numUAVs)
	{
		m_uavs.resize(numUAVs);
		for (auto i = 0u; i < numUAVs; ++i)
		{
			uint32_t uavNumElements;
			size_t firstElement;
			getViewRange(uavNumElements, firstElement, i, numElements, byteStride, firstUavElements, numUAVs);
			XUSG_X_RETURN(m_uavs[i], CreateUAV(uavNumElements, byteStride, m_format, firstElement,
				counterByteOffsets ? counterByteOffsets[i] : 0), false);
		}

		for (uint8_t i = 0; i < numUavFormats; ++i)
		{
			assert(uavFormats);
			const auto& uavFormat = uavFormats[i];
			auto& castableUavs = m_castableUavs[uavFormat];
			castableUavs.resize(numUAVs);
			for (auto j = 0u; j < numUAVs; ++j)
			{
				uint32_t uavNumElements;
				size_t firstElement;
				getViewRange(uavNumElements, firstElement, j, numElements, byteStride, firstUavElements, numUAVs);
				XUSG_X_RETURN(castableUavs[j], CreateUAV(uavNumElements, byteStride, uavFormat, firstElement,
					counterByteOffsets ? counterByteOffsets[j] : 0), false);
			}
		}
	}

	return true;
}

const Descriptor& TypedBuffer_DX12::GetUAV(uint32_t index, Format format) const
{
	if (format != Format::UNKNOWN && format != m_format)
	{
		const auto iter = m_castableUavs.find(format);
		assert(iter != m_castableUavs.cend());
		assert(iter->second.size() > index);

		return iter->second[index];
	}
	else return Buffer_DX12::GetUAV(index);
}

//--------------------------------------------------------------------------------------
// Vertex buffer
//--------------------------------------------------------------------------------------

VertexBuffer_DX12::VertexBuffer_DX12() :
	StructuredBuffer_DX12(),
	m_vbvs(0)
{
}

VertexBuffer_DX12::~VertexBuffer_DX12()
{
}

bool VertexBuffer_DX12::Create(Device* pDevice, size_t numVertices, uint32_t byteStride,
	ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numVBVs,
	const uintptr_t* firstVertices, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags,
	const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	resourceFlags |= ResourceFlag::VERTEX_BUFFER;
	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	XUSG_N_RETURN(StructuredBuffer_DX12::Create(pDevice, numVertices, byteStride, resourceFlags,
		memoryType, numSRVs, firstSrvElements, numUAVs, firstUavElements, memoryFlags, name,
		counterByteOffsets, maxThreads), false);

	// Create vertex buffer views.
	createVBVs(numVertices, byteStride, numVBVs, firstVertices);

	return true;
}

bool VertexBuffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t numVertices,
	uint32_t byteStride, ResourceFlag resourceFlags, uint32_t numVBVs, const uintptr_t* firstVertices,
	uint32_t numSRVs, const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	resourceFlags |= ResourceFlag::VERTEX_BUFFER;
	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	XUSG_N_RETURN(StructuredBuffer_DX12::Create(pDevice, pHeap, heapOffset, numVertices, byteStride, resourceFlags,
		numSRVs, firstSrvElements, numUAVs, firstUavElements, name, counterByteOffsets, maxThreads), false);

	// Create vertex buffer views.
	createVBVs(numVertices, byteStride, numVBVs, firstVertices);

	return true;
}

bool VertexBuffer_DX12::CreateAsRaw(Device* pDevice, size_t numVertices, uint32_t byteStride,
	ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numVBVs,
	const uintptr_t* firstVertices, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags,
	const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	resourceFlags |= ResourceFlag::VERTEX_BUFFER;
	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	XUSG_N_RETURN(Buffer_DX12::Create(pDevice, static_cast<size_t>(byteStride) * numVertices,
		resourceFlags, memoryType, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		memoryFlags, name, counterByteOffsets, maxThreads), false);

	// Create vertex buffer view
	createVBVs(numVertices, byteStride, numVBVs, firstVertices);

	return true;
}

bool VertexBuffer_DX12::CreateAsRaw(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t numVertices,
	uint32_t byteStride, ResourceFlag resourceFlags, uint32_t numVBVs, const uintptr_t* firstVertices,
	uint32_t numSRVs, const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	const wchar_t* name, const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	resourceFlags |= ResourceFlag::VERTEX_BUFFER;
	const auto hasSRV = (resourceFlags & ResourceFlag::DENY_SHADER_RESOURCE) == ResourceFlag::NONE;
	const auto hasUAV = (resourceFlags & ResourceFlag::ALLOW_UNORDERED_ACCESS) == ResourceFlag::ALLOW_UNORDERED_ACCESS;

	XUSG_N_RETURN(Buffer_DX12::Create(pDevice, pHeap, heapOffset, static_cast<size_t>(byteStride) * numVertices,
		resourceFlags, numSRVs, firstSrvElements, numUAVs, firstUavElements, name, counterByteOffsets, maxThreads), false);

	// Create vertex buffer view
	createVBVs(numVertices, byteStride, numVBVs, firstVertices);

	return true;
}

void VertexBuffer_DX12::CreateVBV(VertexBufferView& vbv, uint32_t numVertices, uint32_t byteStride, uintptr_t firstVertex)
{
	vbv.pResource = this;
	vbv.ByteOffset = byteStride * firstVertex;
	vbv.ByteStride = byteStride;
	vbv.ByteSize = byteStride * numVertices;
}

const VertexBufferView& VertexBuffer_DX12::GetVBV(uint32_t index) const
{
	assert(m_vbvs.size() > index);
	return m_vbvs[index];
}

void VertexBuffer_DX12::createVBVs(size_t numVertices, uint32_t byteStride, uint32_t numVBVs, const uintptr_t* firstVertices)
{
	m_vbvs.resize(numVBVs);
	for (auto i = 0u; i < numVBVs; ++i)
	{
		uint32_t vbvNumVertices;
		size_t firstVertex;
		getViewRange(vbvNumVertices, firstVertex, i, numVertices, byteStride, firstVertices, numVBVs);
		CreateVBV(m_vbvs[i], vbvNumVertices, byteStride, firstVertex);
	}
}

//--------------------------------------------------------------------------------------
// Index buffer
//--------------------------------------------------------------------------------------

IndexBuffer_DX12::IndexBuffer_DX12() :
	TypedBuffer_DX12(),
	m_ibvs(0)
{
}

IndexBuffer_DX12::~IndexBuffer_DX12()
{
}

bool IndexBuffer_DX12::Create(Device* pDevice, size_t byteWidth, Format format,
	ResourceFlag resourceFlags, MemoryType memoryType, uint32_t numIBVs,
	const uintptr_t* ibvByteOffsets, uint32_t numSRVs, const uintptr_t* firstSrvElements,
	uint32_t numUAVs, const uintptr_t* firstUavElements, MemoryFlag memoryFlags,
	const wchar_t* name, uint16_t srvComponentMapping,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	assert(format == Format::R32_UINT || format == Format::R16_UINT);
	const uint32_t byteStride = format == Format::R32_UINT ? sizeof(uint32_t) : sizeof(uint16_t);
	resourceFlags |= ResourceFlag::INDEX_BUFFER;

	XUSG_N_RETURN(TypedBuffer_DX12::Create(pDevice, byteWidth / byteStride, byteStride, format,
		resourceFlags, memoryType, numSRVs, firstSrvElements, numUAVs, firstUavElements, memoryFlags,
		name, srvComponentMapping, counterByteOffsets, 0, nullptr, maxThreads), false);

	// Create index buffer views.
	m_ibvs.resize(numIBVs);
	for (auto i = 0u; i < numIBVs; ++i)
	{
		const auto byteOffset = ibvByteOffsets ? ibvByteOffsets[i] : 0;
		const auto byteSize = static_cast<uint32_t>((!ibvByteOffsets || i + 1 >= numIBVs ?
			byteWidth : ibvByteOffsets[i + 1]) - byteOffset);
		CreateIBV(m_ibvs[i], format, byteSize, byteOffset);
	}

	return true;
}

bool IndexBuffer_DX12::Create(Device* pDevice, Heap* pHeap, uint64_t heapOffset, size_t byteWidth,
	Format format, ResourceFlag resourceFlags, uint32_t numIBVs, const uintptr_t* ibvByteOffsets,
	uint32_t numSRVs, const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	const wchar_t* name, uint16_t srvComponentMapping,
	const uintptr_t* counterByteOffsets, uint32_t maxThreads)
{
	assert(format == Format::R32_UINT || format == Format::R16_UINT);
	const uint32_t byteStride = format == Format::R32_UINT ? sizeof(uint32_t) : sizeof(uint16_t);
	resourceFlags |= ResourceFlag::INDEX_BUFFER;

	XUSG_N_RETURN(TypedBuffer_DX12::Create(pDevice, pHeap, heapOffset, byteWidth / byteStride,
		byteStride, format, resourceFlags, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		name, srvComponentMapping, counterByteOffsets, 0, nullptr, maxThreads), false);

	// Create index buffer views.
	m_ibvs.resize(numIBVs);
	for (auto i = 0u; i < numIBVs; ++i)
	{
		const auto byteOffset = ibvByteOffsets ? ibvByteOffsets[i] : 0;
		const auto byteSize = static_cast<uint32_t>((!ibvByteOffsets || i + 1 >= numIBVs ?
			byteWidth : ibvByteOffsets[i + 1]) - byteOffset);
		CreateIBV(m_ibvs[i], format, byteSize, byteOffset);
	}

	return true;
}

void IndexBuffer_DX12::CreateIBV(IndexBufferView& ibv, Format format, uint32_t byteSize, size_t byteOffset)
{
	ibv.pResource = this;
	ibv.ByteOffset = byteOffset;
	ibv.ByteSize = byteSize;
	ibv.Format = format;
}

const IndexBufferView& IndexBuffer_DX12::GetIBV(uint32_t index) const
{
	assert(m_ibvs.size() > index);
	return m_ibvs[index];
}

Heap_DX12* XUSG::AsDX12(Heap* p)
{
	assert(!p || p->GetBackend());
	return static_cast<Heap_DX12*>(p ? p->GetBackend() : nullptr);
}
#endif
