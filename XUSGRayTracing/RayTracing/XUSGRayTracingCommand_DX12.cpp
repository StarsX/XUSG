//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "Core/XUSGCommand_DX12.h"
#include "Core/XUSGResource_DX12.h"
#include "Core/XUSGPipelineLayout_DX12.h"
#include "Ultimate/XUSGUltimate_DX12.h"
#include "XUSGRayTracingCommand_DX12.h"
#include "XUSGAccelerationStructure_DX12.h"

using namespace std;
using namespace XUSG;
using namespace XUSG::RayTracing;

uint32_t g_numUAVs = 0;

RayTracing::CommandList_DX12::CommandList_DX12() :
	Ultimate::CommandList_DX12(),
	m_pDeviceRT(nullptr)
{
}

RayTracing::CommandList_DX12::~CommandList_DX12()
{
}

RayTracing::CommandList_DX12::CommandList_DX12(XUSG::CommandList* pCommandList, RayTracing::Device* pDevice)
{
	const auto p = AsDX12(pCommandList);
	assert(p);

	m_commandList = p->GetGraphicsCommandList();
	m_pDevice = pDevice;
	m_pDeviceRT = pDevice;
	createInterface();
}

bool RayTracing::CommandList_DX12::Create(XUSG::Device* pDevice, uint32_t nodeMask, CommandListType type,
	uint8_t numAllocators, CommandAllocator* const* ppAllocators, const Pipeline& pipeline, const wchar_t* name)
{
	const auto pDeviceRT = dynamic_cast<Device*>(pDevice);
	assert(pDeviceRT);

	return Create(pDeviceRT, nodeMask, type, numAllocators, ppAllocators, pipeline, name);
}

bool RayTracing::CommandList_DX12::Create(Device* pDevice, uint32_t nodeMask, CommandListType type,
	uint8_t numAllocators, CommandAllocator* const* ppAllocators, const Pipeline& pipeline, const wchar_t* name)
{
	XUSG_N_RETURN(Ultimate::CommandList_DX12::Create(pDevice, nodeMask, type, numAllocators, ppAllocators, pipeline, name), false);
	m_pDeviceRT = pDevice;

	return createInterface();
}

void RayTracing::CommandList_DX12::Create(void* pNativeHandle, Device* pDevice)
{
	Ultimate::CommandList_DX12::Create(pNativeHandle, pDevice);
	m_pDeviceRT = pDevice;
	createInterface();
}

void RayTracing::CommandList_DX12::Barrier(uint32_t numBarriers, const ResourceBarrier* pBarriers)
{
	if (numBarriers)
	{
		assert(pBarriers);
		vector<ResourceBarrier> barriers(pBarriers, pBarriers + numBarriers);
		for (auto& barrier : barriers)
		{
			if (!barrier.pResource ||
				barrier.pResource->GetResourceState() == ResourceState::RAYTRACING_ACCELERATION_STRUCTURE)
				continue;

			if ((barrier.StateBefore & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON)
				barrier.StateBefore = (barrier.StateBefore & ~ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) |
					ResourceState::UNORDERED_ACCESS;
			if ((barrier.StateAfter & ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) != ResourceState::COMMON)
				barrier.StateAfter = (barrier.StateAfter & ~ResourceState::RAYTRACING_ACCELERATION_STRUCTURE) |
					ResourceState::UNORDERED_ACCESS;
		}

		XUSG::CommandList_DX12::Barrier(numBarriers, barriers.data());
	}
}

void RayTracing::CommandList_DX12::BuildRaytracingAccelerationStructure(const BuildDesc* pDesc, uint32_t numPostbuildInfoDescs,
	const PostbuildInfo* pPostbuildInfoDescs, const DescriptorHeap* pDescriptorHeap)
{
	assert(numPostbuildInfoDescs == 0 || pPostbuildInfoDescs);
	vector<D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC> postbuildInfoDescs(numPostbuildInfoDescs);
	for (auto i = 0u; i < numPostbuildInfoDescs; ++i)
	{
		postbuildInfoDescs[i].DestBuffer = pPostbuildInfoDescs[i].DestBuffer;
		postbuildInfoDescs[i].InfoType = GetDXRAccelerationStructurePostbuildInfoType(pPostbuildInfoDescs[i].InfoType);
	}

	// Set the descriptor heaps to be used during acceleration structure build for the Fallback Layer.
	const auto pDxDevice = static_cast<ID3D12RaytracingFallbackDevice*>(m_pDeviceRT->GetRTHandle());
	if (!pDxDevice->UsingRaytracingDriver() && pDescriptorHeap) SetDescriptorHeaps(1, pDescriptorHeap);

	assert(pDesc);
	const auto pBuildDesc = static_cast<const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC*>(pDesc);
	m_commandListRT->BuildRaytracingAccelerationStructure(pBuildDesc, numPostbuildInfoDescs,
		pPostbuildInfoDescs ? postbuildInfoDescs.data() : nullptr, g_numUAVs);
}

void RayTracing::CommandList_DX12::EmitRaytracingAccelerationStructurePostbuildInfo(const PostbuildInfo* pDesc,
	uint32_t numAccelerationStructures, const uint64_t* pAccelerationStructureData)
{
	assert(pDesc);
	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC desc;
	desc.DestBuffer = pDesc->DestBuffer;
	desc.InfoType = GetDXRAccelerationStructurePostbuildInfoType(pDesc->InfoType);

	m_commandListRT->EmitRaytracingAccelerationStructurePostbuildInfo(&desc,
		numAccelerationStructures, pAccelerationStructureData);
}

void RayTracing::CommandList_DX12::CopyRaytracingAccelerationStructure(AccelerationStructure* pDst,
	AccelerationStructure* pSrc, CopyMode mode, const DescriptorHeap* pDescriptorHeap)
{
	// Set the descriptor heaps to be used during acceleration structure build for the Fallback Layer.
	const auto pDxDevice = static_cast<ID3D12RaytracingFallbackDevice*>(m_pDeviceRT->GetRTHandle());
	if (!pDxDevice->UsingRaytracingDriver() && pDescriptorHeap) SetDescriptorHeaps(1, pDescriptorHeap);

	m_commandListRT->CopyRaytracingAccelerationStructure(pDst->GetVirtualAddress(),
		pSrc->GetVirtualAddress(), GetDXRAccelerationStructureCopyMode(mode));
}

void RayTracing::CommandList_DX12::ExecuteIndirectRTASOperations(uint32_t numOperationDescs,
	const RTASOperationDesc* pDescs, RTASExecuteFlag flags)
{
	assert(m_commandListRT2);
	assert(numOperationDescs == 0 || pDescs);

	m_commandListRT2->ExecuteIndirectRTASOperations(numOperationDescs,
		reinterpret_cast<const D3D12_RTAS_OPERATION_DESC*>(pDescs),
		static_cast<D3D12_EXECUTE_INDIRECT_RTAS_OPERATIONS_FLAGS>(flags));
}

void RayTracing::CommandList_DX12::SetDescriptorHeaps(uint32_t numDescriptorHeaps, const DescriptorHeap* pDescriptorHeaps)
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

	m_commandListRT->SetDescriptorHeaps(numDescriptorHeaps, pDescriptorHeaps ?
		reinterpret_cast<ID3D12DescriptorHeap* const*>(pDescriptorHeaps) : nullptr);
}

void RayTracing::CommandList_DX12::SetTopLevelAccelerationStructure(uint32_t index, const TopLevelAS* pTopLevelAS) const
{
	SetTopLevelAccelerationStructure(index, pTopLevelAS ? pTopLevelAS->GetResourcePointer() : 0);
}

void RayTracing::CommandList_DX12::SetTopLevelAccelerationStructure(uint32_t index, uint64_t topLevelASPtr) const
{
	m_commandListRT->SetTopLevelAccelerationStructure(index,
		reinterpret_cast<const WRAPPED_GPU_POINTER&>(topLevelASPtr));
}

void RayTracing::CommandList_DX12::SetRayTracingPipeline(const Pipeline& pipeline) const
{
	m_commandListRT->SetPipelineState1(static_cast<ID3D12RaytracingFallbackStateObject*>(pipeline));
}

void RayTracing::CommandList_DX12::DispatchRays(uint32_t width, uint32_t height, uint32_t depth,
	const ShaderTable* pRayGen,
	const ShaderTable* pHitGroup,
	const ShaderTable* pMiss,
	const ShaderTable* pCallable) const
{
	D3D12_DISPATCH_RAYS_DESC dispatchDesc = {};

	// Since each shader table has only one shader record, the stride is same as the size.
	dispatchDesc.RayGenerationShaderRecord.StartAddress = pRayGen ? pRayGen->GetVirtualAddress() : 0;
	dispatchDesc.RayGenerationShaderRecord.SizeInBytes = pRayGen ? pRayGen->GetByteSize() : 0;
	dispatchDesc.HitGroupTable.StartAddress = pHitGroup ? pHitGroup->GetVirtualAddress() : 0;
	dispatchDesc.HitGroupTable.SizeInBytes = pHitGroup ? pHitGroup->GetByteSize() : 0;
	dispatchDesc.HitGroupTable.StrideInBytes = pHitGroup ? pHitGroup->GetByteStride() : 0;
	dispatchDesc.MissShaderTable.StartAddress = pMiss ? pMiss->GetVirtualAddress() : 0;
	dispatchDesc.MissShaderTable.SizeInBytes = pMiss ? pMiss->GetByteSize() : 0;
	dispatchDesc.MissShaderTable.StrideInBytes = pMiss ? pMiss->GetByteStride() : 0;
	dispatchDesc.CallableShaderTable.StartAddress = pCallable ? pCallable->GetVirtualAddress() : 0;
	dispatchDesc.CallableShaderTable.SizeInBytes = pCallable ? pCallable->GetByteSize() : 0;
	dispatchDesc.CallableShaderTable.StrideInBytes = pCallable ? pCallable->GetByteStride() : 0;
	dispatchDesc.Width = width;
	dispatchDesc.Height = height;
	dispatchDesc.Depth = depth;

	m_commandListRT->DispatchRays(&dispatchDesc);
}

RayTracing::Device* RayTracing::CommandList_DX12::GetRTDevice() const
{
	return m_pDeviceRT;
}

void* RayTracing::CommandList_DX12::GetRTBackend()
{
	return this;
}

bool RayTracing::CommandList_DX12::createInterface()
{
	if (!Ultimate::CommandList_DX12::createInterface()) m_commandListU = nullptr;

	assert(m_pDeviceRT);

	const auto pDxDevice = static_cast<ID3D12RaytracingFallbackDevice*>(m_pDeviceRT->GetRTHandle());
	XUSG_N_RETURN(pDxDevice, false);

	pDxDevice->QueryRaytracingCommandList(m_commandList.get(), IID_PPV_ARGS(&m_commandListRT));

	m_commandListRT2 = nullptr;
	if (m_commandList) m_commandList->QueryInterface(IID_PPV_ARGS(&m_commandListRT2));

	return true;
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TYPE XUSG::RayTracing::GetDXRAccelerationStructurePostbuildInfoType(
	PostbuildInfoType type)
{
	static const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TYPE postbuildInfoTypes[] =
	{
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TOOLS_VISUALIZATION,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_SERIALIZATION,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE
	};

	return postbuildInfoTypes[static_cast<uint32_t>(type)];
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE XUSG::RayTracing::GetDXRAccelerationStructureCopyMode(
	CopyMode mode)
{
	static const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE copyModes[] =
	{
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_VISUALIZATION_DECODE_FOR_TOOLS,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_SERIALIZE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_DESERIALIZE
	};

	return copyModes[static_cast<uint32_t>(mode)];
}
#endif
