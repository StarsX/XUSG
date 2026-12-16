//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "Core/XUSG_DX12.h"
#include "Core/XUSGCommand_DX12.h"
#include "Core/XUSGResource_DX12.h"
#include "Core/XUSGPipelineLayout_DX12.h"
#include "Core/XUSGEnum_DX12.h"
#include "XUSGGenericState_DX12.h"
#include "XUSGUltimate_DX12.h"

using namespace std;
using namespace XUSG;
using namespace Generic;

State_DX12::State_DX12()
{
	// Default state
	m_key.resize(sizeof(PipelineDesc));
	m_pKey = reinterpret_cast<PipelineDesc*>(&m_key[0]);
	memset(m_pKey, 0, sizeof(PipelineDesc));
	m_pKey->SampleMask = UINT_MAX;
	m_pKey->PrimTopologyType = PrimitiveTopologyType::TRIANGLE;
	m_pKey->SampleCount = 1;
}

State_DX12::~State_DX12()
{
}

void* State_DX12::GetBackend()
{
	return this;
}

void State_DX12::SetPipelineLayout(const PipelineLayout& layout)
{
	m_pKey->Layout = layout;
}

void State_DX12::SetShaderLibrary(uint8_t index, const Blob& shaderLib)
{
	assert(index < Shader::Stage::NUM_STAGE);
	m_pKey->ShaderLibs[index] = shaderLib;
}

void State_DX12::SetShader(Shader::Stage stage, uint8_t libIndex, const wchar_t* shaderName)
{
	auto& shaderStage = m_pKey->ShaderStages[stage];
	shaderStage.LibIndex = libIndex;
	shaderStage.ShaderName = shaderName;
}

void State_DX12::SetProgram(const wchar_t* programName)
{
	m_pKey->Program = programName;
}

void State_DX12::SetNodeMask(uint32_t nodeMask)
{
	m_pKey->NodeMask = nodeMask;
}

void State_DX12::SetFlags(PipelineFlag flag)
{
	m_pKey->Flags = flag;
}

void State_DX12::SetPartialProgramType(PartialProgramType type)
{
	m_pKey->PartialType = type;
}

void State_DX12::SetPartialProgramFlags(PartialProgramFlag flags)
{
	m_pKey->PartialFlags = flags;
}

void State_DX12::SetExistingCollection(Pipeline collection)
{
	m_pKey->ExistingCollection = collection;
}

void State_DX12::AddPartialProgram(const wchar_t* programName)
{
	assert(programName);
	assert(m_pKey->NumPartialPrograms < size(m_pKey->PartialPrograms));
	m_pKey->PartialPrograms[m_pKey->NumPartialPrograms++] = programName;
}

void State_DX12::AddPartialLibrary(Pipeline library)
{
	assert(library);
	assert(m_pKey->NumPartialLibraries < size(m_pKey->PartialLibraries));
	m_pKey->PartialLibraries[m_pKey->NumPartialLibraries++] = library;
}

void State_DX12::OMSetBlendState(const Blend* pBlend, uint32_t sampleMask)
{
	m_pKey->pBlend = pBlend;
	m_pKey->SampleMask = sampleMask;
}

void State_DX12::RSSetState(const Rasterizer* pRasterizer)
{
	m_pKey->pRasterizer = pRasterizer;
}

void State_DX12::DSSetState(const DepthStencil* pDepthStencil)
{
	m_pKey->pDepthStencil = pDepthStencil;
}

void State_DX12::OMSetBlendState(BlendPreset preset, PipelineLib* pPipelineLib,
	uint8_t numColorRTs, uint32_t sampleMask)
{
	OMSetBlendState(pPipelineLib->GetBlend(preset, numColorRTs), sampleMask);
}

void State_DX12::RSSetState(RasterizerPreset preset, PipelineLib* pPipelineLib)
{
	RSSetState(pPipelineLib->GetRasterizer(preset));
}

void State_DX12::DSSetState(DepthStencilPreset preset, PipelineLib* pPipelineLib)
{
	DSSetState(pPipelineLib->GetDepthStencil(preset));
}

void State_DX12::IASetInputLayout(const InputLayout* pLayout)
{
	m_pKey->pInputLayout = pLayout;
}

void State_DX12::IASetPrimitiveTopologyType(PrimitiveTopologyType type)
{
	m_pKey->PrimTopologyType = type;
}

void State_DX12::IASetIndexBufferStripCutValue(IBStripCutValue ibStripCutValue)
{
	m_pKey->IBStripCutValue = static_cast<uint8_t>(ibStripCutValue);
}

void State_DX12::OMSetNumRenderTargets(uint8_t n)
{
	const auto numRTVFormats = static_cast<uint8_t>(size(m_pKey->RTVFormats));
	assert(n <= numRTVFormats);
	m_pKey->NumRenderTargets = n;

	for (auto i = n; i < numRTVFormats; ++i) OMSetRTVFormat(i, Format::UNKNOWN);
}

void State_DX12::OMSetRTVFormat(uint8_t i, Format format)
{
	assert(i < size(m_pKey->RTVFormats));
	m_pKey->RTVFormats[i] = format;
}

void State_DX12::OMSetRTVFormats(uint8_t n, const Format* formats)
{
	OMSetNumRenderTargets(n);

	for (auto i = 0u; i < n; ++i) OMSetRTVFormat(i, formats[i]);
}

void State_DX12::OMSetDSVFormat(Format format)
{
	m_pKey->DSVFormat = format;
}

void State_DX12::OMSetSample(uint8_t count, uint8_t quality)
{
	m_pKey->SampleCount = count;
	m_pKey->SampleQuality = quality;
}

void State_DX12::SetNumViewInstances(uint8_t n, ViewInstanceFlag flags)
{
	const auto numViewInstances = static_cast<uint8_t>(size(m_pKey->ViewInstances));
	assert(n <= numViewInstances);
	m_pKey->NumViewInstances = n;

	for (auto i = n; i < numViewInstances; ++i) SetViewInstance(i, ViewInstance());
}

void State_DX12::SetViewInstance(uint8_t i, const ViewInstance& viewInstance)
{
	assert(i < size(m_pKey->ViewInstances));
	m_pKey->ViewInstances[i] = viewInstance;
}

void State_DX12::SetViewInstances(uint8_t n, const ViewInstance* viewInstances, ViewInstanceFlag flags)
{
	SetNumViewInstances(n, flags);

	for (auto i = 0u; i < n; ++i) SetViewInstance(i, viewInstances[i]);
}

Pipeline State_DX12::CreatePipeline(PipelineLib* pPipelineLib, const wchar_t* name)
{
	m_pipeline = pPipelineLib->CreatePipeline(this, name);

	return m_pipeline;
}

Pipeline State_DX12::GetPipeline(PipelineLib* pPipelineLib, const wchar_t* name)
{
	m_pipeline = pPipelineLib->GetPipeline(this, name);

	return m_pipeline;
}

PipelineLayout State_DX12::GetPipelineLayout() const
{
	return m_pKey->Layout;
}

Blob State_DX12::GetShaderLibrary(uint8_t index) const
{
	assert(index < Shader::Stage::NUM_STAGE);

	return m_pKey->ShaderLibs[index];
}

uint8_t State_DX12::GetShaderLibraryIndex(Shader::Stage stage) const
{
	return m_pKey->ShaderStages[stage].LibIndex;
}

const wchar_t* State_DX12::GetShaderName(Shader::Stage stage) const
{
	return m_pKey->ShaderStages[stage].ShaderName;
}

const wchar_t* State_DX12::GetProgramName() const
{
	return m_pKey->Program;
}

ProgramIdentifier State_DX12::GetProgramIdentifier(const wchar_t* programName) const
{
	return Ultimate::GetDX12ProgramIdentifier(m_pipeline, programName ? programName : m_pKey->Program);
}

uint32_t State_DX12::GetNodeMask() const
{
	return m_pKey->NodeMask;
}

PipelineFlag State_DX12::GetFlags() const
{
	return m_pKey->Flags;
}

PartialProgramType State_DX12::GetPartialProgramType() const
{
	return m_pKey->PartialType;
}

PartialProgramFlag State_DX12::GetPartialProgramFlags() const
{
	return m_pKey->PartialFlags;
}

uint32_t State_DX12::OMGetSampleMask() const
{
	return m_pKey->SampleMask;
}

const Graphics::Blend* State_DX12::OMGetBlendState() const
{
	return m_pKey->pBlend;
}

const Graphics::Rasterizer* State_DX12::RSGetState() const
{
	return m_pKey->pRasterizer;
}

const Graphics::DepthStencil* State_DX12::DSGetState() const
{
	return m_pKey->pDepthStencil;
}

const InputLayout* State_DX12::IAGetInputLayout() const
{
	return m_pKey->pInputLayout;
}

PrimitiveTopologyType State_DX12::IAGetPrimitiveTopologyType() const
{
	return m_pKey->PrimTopologyType;
}

IBStripCutValue State_DX12::IAGetIndexBufferStripCutValue() const
{
	return static_cast<IBStripCutValue>(m_pKey->IBStripCutValue);
}

uint8_t State_DX12::OMGetNumRenderTargets() const
{
	return m_pKey->NumRenderTargets;
}

Format State_DX12::OMGetRTVFormat(uint8_t i) const
{
	assert(i < m_pKey->NumRenderTargets);

	return m_pKey->RTVFormats[i];
}

Format State_DX12::OMGetDSVFormat() const
{
	return m_pKey->DSVFormat;
}

uint8_t State_DX12::OMGetSampleCount() const
{
	return m_pKey->SampleCount;
}

uint8_t State_DX12::OMGetSampleQuality() const
{
	return m_pKey->SampleQuality;
}

uint8_t State_DX12::GetNumViewInstances(uint8_t n, ViewInstanceFlag flags) const
{
	return m_pKey->NumViewInstances;
}

ViewInstanceFlag State_DX12::GetViewInstanceFlags() const
{
	return m_pKey->ViewInstanceFlags;
}

const ViewInstance& State_DX12::GetViewInstance(uint8_t i) const
{
	return m_pKey->ViewInstances[i];
}

const string& State_DX12::GetKey() const
{
	return m_key;
}

//--------------------------------------------------------------------------------------

PipelineLib_DX12::PipelineLib_DX12() :
	m_device(nullptr),
	m_stateObjects(),
	m_blends(),
	m_rasterizers(),
	m_depthStencils()
{
	// Blend states
	m_pfnBlends[BlendPreset::DEFAULT_OPAQUE] = Graphics::PipelineLib::DefaultOpaque;
	m_pfnBlends[BlendPreset::PREMULTIPLITED] = Graphics::PipelineLib::Premultiplied;
	m_pfnBlends[BlendPreset::ADDTIVE] = Graphics::PipelineLib::Additive;
	m_pfnBlends[BlendPreset::NON_PRE_MUL] = Graphics::PipelineLib::NonPremultiplied;
	m_pfnBlends[BlendPreset::NON_PREMUL_RT0] = Graphics::PipelineLib::NonPremultipliedRT0;
	m_pfnBlends[BlendPreset::ALPHA_TO_COVERAGE] = Graphics::PipelineLib::AlphaToCoverage;
	m_pfnBlends[BlendPreset::ACCUMULATIVE] = Graphics::PipelineLib::Accumulative;
	m_pfnBlends[BlendPreset::AUTO_NON_PREMUL] = Graphics::PipelineLib::AutoNonPremultiplied;
	m_pfnBlends[BlendPreset::ZERO_ALPHA_PREMUL] = Graphics::PipelineLib::ZeroAlphaNonPremultiplied;
	m_pfnBlends[BlendPreset::MULTIPLITED] = Graphics::PipelineLib::Multiplied;
	m_pfnBlends[BlendPreset::WEIGHTED_PREMUL] = Graphics::PipelineLib::WeightedPremul;
	m_pfnBlends[BlendPreset::WEIGHTED_PREMUL_PER_RT] = Graphics::PipelineLib::WeightedPremulPerRT;
	m_pfnBlends[BlendPreset::WEIGHTED_PER_RT] = Graphics::PipelineLib::WeightedPerRT;
	m_pfnBlends[BlendPreset::SELECT_MIN] = Graphics::PipelineLib::SelectMin;
	m_pfnBlends[BlendPreset::SELECT_MAX] = Graphics::PipelineLib::SelectMax;

	// Rasterizer states
	m_pfnRasterizers[RasterizerPreset::CULL_BACK] = Graphics::PipelineLib::CullBack;
	m_pfnRasterizers[RasterizerPreset::CULL_NONE] = Graphics::PipelineLib::CullNone;
	m_pfnRasterizers[RasterizerPreset::CULL_FRONT] = Graphics::PipelineLib::CullFront;
	m_pfnRasterizers[RasterizerPreset::FILL_WIREFRAME] = Graphics::PipelineLib::FillWireframe;
	m_pfnRasterizers[RasterizerPreset::CULL_BACK_CONSERVATIVE] = Graphics::PipelineLib::CullBack_Conservative;
	m_pfnRasterizers[RasterizerPreset::CULL_NONE_CONSERVATIVE] = Graphics::PipelineLib::CullNone_Conservative;
	m_pfnRasterizers[RasterizerPreset::CULL_FRONT_CONSERVATIVE] = Graphics::PipelineLib::CullFront_Conservative;

	// Depth stencil states
	m_pfnDepthStencils[DepthStencilPreset::DEFAULT_LESS] = Graphics::PipelineLib::DepthStencilDefault;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_STENCIL_NONE] = Graphics::PipelineLib::DepthStencilNone;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_EQUAL] = Graphics::PipelineLib::DepthLessEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_EQUAL] = Graphics::PipelineLib::DepthEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER] = Graphics::PipelineLib::DepthGreater;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_EQUAL] = Graphics::PipelineLib::DepthGreaterEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NOT_EQUAL] = Graphics::PipelineLib::DepthNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_ALWAYS] = Graphics::PipelineLib::DepthAlways;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_LESS] = Graphics::PipelineLib::DepthReadLess;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_LESS_EQUAL] = Graphics::PipelineLib::DepthReadLessEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_EQUAL] = Graphics::PipelineLib::DepthReadEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_GREATER] = Graphics::PipelineLib::DepthReadGreater;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_GREATER_EQUAL] = Graphics::PipelineLib::DepthReadGreaterEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_NOT_EQUAL] = Graphics::PipelineLib::DepthReadNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_NEVER] = Graphics::PipelineLib::DepthReadNever;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_READ_ALWAYS] = Graphics::PipelineLib::DepthReadAlways;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_STENCIL_ZERO] = Graphics::PipelineLib::DepthLess_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_EQUAL_STENCIL_ZERO] = Graphics::PipelineLib::DepthLessEqual_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_EQUAL_STENCIL_ZERO] = Graphics::PipelineLib::DepthEqual_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_STENCIL_ZERO] = Graphics::PipelineLib::DepthGreater_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_EQUAL_STENCIL_ZERO] = Graphics::PipelineLib::DepthGreaterEqual_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NOT_EQUAL_STENCIL_ZERO] = Graphics::PipelineLib::DepthNotEqual_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NEVER_STENCIL_ZERO] = Graphics::PipelineLib::DepthNever_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_ALWAYS_STENCIL_ZERO] = Graphics::PipelineLib::DepthAlways_StencilZero;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_STENCIL_REPLACE] = Graphics::PipelineLib::DepthLess_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_EQUAL_STENCIL_REPLACE] = Graphics::PipelineLib::DepthLessEqual_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_EQUAL_STENCIL_REPLACE] = Graphics::PipelineLib::DepthEqual_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_STENCIL_REPLACE] = Graphics::PipelineLib::DepthGreater_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_EQUAL_STENCIL_REPLACE] = Graphics::PipelineLib::DepthGreaterEqual_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NOT_EQUAL_STENCIL_REPLACE] = Graphics::PipelineLib::DepthNotEqual_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NEVER_STENCIL_REPLACE] = Graphics::PipelineLib::DepthNever_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_ALWAYS_STENCIL_REPLACE] = Graphics::PipelineLib::DepthAlways_StencilReplace;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_STENCIL_EQUAL] = Graphics::PipelineLib::DepthLess_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_EQUAL_STENCIL_EQUAL] = Graphics::PipelineLib::DepthLessEqual_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_EQUAL_STENCIL_EQUAL] = Graphics::PipelineLib::DepthEqual_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_STENCIL_EQUAL] = Graphics::PipelineLib::DepthGreater_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_EQUAL_STENCIL_EQUAL] = Graphics::PipelineLib::DepthGreaterEqual_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NOT_EQUAL_STENCIL_EQUAL] = Graphics::PipelineLib::DepthNotEqual_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NEVER_STENCIL_EQUAL] = Graphics::PipelineLib::DepthNever_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_ALWAYS_STENCIL_EQUAL] = Graphics::PipelineLib::DepthAlways_StencilEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthLess_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_LESS_EQUAL_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthLessEqual_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_EQUAL_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthEqual_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthGreater_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_GREATER_EQUAL_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthGreaterEqual_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NOT_EQUAL_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthNotEqual_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_NEVER_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthNever_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::DEPTH_ALWAYS_STENCIL_NOT_EQUAL] = Graphics::PipelineLib::DepthAlways_StencilNotEqual;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_INC_BACK_DEC] = Graphics::PipelineLib::StencilFrontIncrBackDecr;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_DEC_BACK_INC] = Graphics::PipelineLib::StencilFrontDecrBackIncr;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_PASS_ZERO] = Graphics::PipelineLib::StencilPassZero;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_FAIL_ZERO] = Graphics::PipelineLib::StencilFailZero;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_PASS_INVERT] = Graphics::PipelineLib::StencilPassInvert;
	m_pfnDepthStencils[DepthStencilPreset::STENCIL_FRONT_FAIL_INVERT] = Graphics::PipelineLib::StencilFailInvert;
}

PipelineLib_DX12::PipelineLib_DX12(Device* pDevice) :
	PipelineLib_DX12()
{
	SetDevice(pDevice);
}

PipelineLib_DX12::~PipelineLib_DX12()
{
}

void PipelineLib_DX12::SetDevice(Device* pDevice)
{
	m_device = pDevice->GetNativeHandle();
	assert(m_device);
}

void PipelineLib_DX12::SetPipeline(State* pState, const Pipeline& pipeline)
{
	const auto p = AsDX12(pState);
	assert(p);

	lock_guard<mutex> lock(m_mtx);

	m_stateObjects[p->GetKey()] = static_cast<ID3D12StateObject*>(pipeline);
}

void PipelineLib_DX12::SetInputLayout(uint32_t index, uint32_t numElements, const InputElement* pElements)
{
	m_inputLayoutLib.SetLayout(index, numElements, pElements);
}

const InputLayout* PipelineLib_DX12::GetInputLayout(uint32_t index)
{
	return m_inputLayoutLib.GetLayout(index);
}

const InputLayout* PipelineLib_DX12::CreateInputLayout(uint32_t numElements, const InputElement* pElements)
{
	return m_inputLayoutLib.CreateLayout(numElements, pElements);
}

Pipeline PipelineLib_DX12::CreatePipeline(State* pState, const wchar_t* name)
{
	const auto p = AsDX12(pState);
	assert(p);

	lock_guard<mutex> lock(m_mtx);

	return createStateObject(p->GetKey(), name).get();
}

Pipeline PipelineLib_DX12::GetPipeline(State* pState, const wchar_t* name)
{
	const auto p = AsDX12(pState);
	assert(p);

	lock_guard<mutex> lock(m_mtx);

	return getStateObject(p->GetKey(), name).get();
}

ProgramIdentifier PipelineLib_DX12::GetProgramIdentifier(const Pipeline& stateObject, const wchar_t* programName) const
{
	return Ultimate::GetDX12ProgramIdentifier(stateObject, programName);
}

const Generic::Blend* PipelineLib_DX12::GetBlend(BlendPreset preset, uint8_t numColorRTs)
{
	lock_guard<mutex> lock(m_mtx);

	if (m_blends[preset] == nullptr)
		m_blends[preset] = make_unique<Blend>(m_pfnBlends[preset](numColorRTs));

	return m_blends[preset].get();
}

const Generic::Rasterizer* PipelineLib_DX12::GetRasterizer(RasterizerPreset preset)
{
	lock_guard<mutex> lock(m_mtx);

	if (m_rasterizers[preset] == nullptr)
		m_rasterizers[preset] = make_unique<Rasterizer>(m_pfnRasterizers[preset]());

	return m_rasterizers[preset].get();
}

const Generic::DepthStencil* PipelineLib_DX12::GetDepthStencil(DepthStencilPreset preset)
{
	lock_guard<mutex> lock(m_mtx);

	if (m_depthStencils[preset] == nullptr)
		m_depthStencils[preset] = make_unique<DepthStencil>(m_pfnDepthStencils[preset]());

	return m_depthStencils[preset].get();
}

#ifndef D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_GENERIC
static constexpr D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_GENERIC =
	static_cast<D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE>(3);
#endif

com_ptr<ID3D12StateObject> PipelineLib_DX12::createStateObject(const string& key, const wchar_t* name)
{
	const auto pDesc = reinterpret_cast<const PipelineDesc*>(key.data());
	const auto isPartial = pDesc->PartialType != PartialProgramType::NONE;
	CD3DX12_STATE_OBJECT_DESC pPsoDesc(isPartial ?
		D3D12_STATE_OBJECT_TYPE_COLLECTION : D3D12_STATE_OBJECT_TYPE_EXECUTABLE);

	if (!isPartial && pDesc->ExistingCollection)
	{
		const auto pCollection = pPsoDesc.CreateSubobject<CD3DX12_EXISTING_COLLECTION_SUBOBJECT>();
		pCollection->SetExistingCollection(static_cast<ID3D12StateObject*>(pDesc->ExistingCollection));
	}

	// Program
	// Defines the shader program name.
	CD3DX12_GENERIC_PROGRAM_SUBOBJECT* pProgram = nullptr;
	CD3DX12_PARTIAL_GRAPHICS_PROGRAM_SUBOBJECT* pPartial = nullptr;
	if (isPartial)
	{
		pPartial = pPsoDesc.CreateSubobject<CD3DX12_PARTIAL_GRAPHICS_PROGRAM_SUBOBJECT>();
		pPartial->SetProgramName(pDesc->Program);
		switch (pDesc->PartialType)
		{
		case PartialProgramType::PRERASTERIZATION:
			pPartial->SetPartialGraphicsProgramType(D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PRERASTERIZATION_SHADER);
			break;
		case PartialProgramType::PIXEL:
			pPartial->SetPartialGraphicsProgramType(D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PIXEL_SHADER);
			break;
		default:
			pPartial->SetPartialGraphicsProgramType(D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_GENERIC);
			break;
		}
	}
	else
	{
		pProgram = pPsoDesc.CreateSubobject<CD3DX12_GENERIC_PROGRAM_SUBOBJECT>();
		pProgram->SetProgramName(pDesc->Program);
		for (uint8_t i = 0; i < pDesc->NumPartialPrograms; ++i)
			pProgram->AddExport(pDesc->PartialPrograms[i]);
	}

	// Root signature
	if (pDesc->Layout)
	{
		const auto pRootSignature = pPsoDesc.CreateSubobject<CD3DX12_GLOBAL_ROOT_SIGNATURE_SUBOBJECT>();
		pRootSignature->SetRootSignature(static_cast<ID3D12RootSignature*>(pDesc->Layout));
	}

	// DXIL library
	const uint8_t numLibs = Shader::Stage::NUM_STAGE;
	vector<const wchar_t*> libShaderNames[numLibs];
	for (uint8_t i = 0; i < Shader::Stage::NUM_STAGE; ++i)
	{
		const auto shaderStage = pDesc->ShaderStages[i];
		if (shaderStage.ShaderName)
		{
			const auto stage = static_cast<Shader::Stage>(i);
			auto includeStage = stage != Shader::CS;
			if (isPartial)
			{
				switch (pDesc->PartialType)
				{
				case PartialProgramType::PRERASTERIZATION:
					includeStage = stage == Shader::VS || stage == Shader::HS || stage == Shader::DS ||
						stage == Shader::GS || stage == Shader::AS || stage == Shader::MS;
					break;
				case PartialProgramType::PIXEL:
					includeStage = stage == Shader::PS;
					break;
				default:
					break;
				}
			}
			if (!includeStage) continue;

			libShaderNames[shaderStage.LibIndex].emplace_back(shaderStage.ShaderName);
			if (pProgram) pProgram->AddExport(shaderStage.ShaderName);
			else pPartial->AddExport(shaderStage.ShaderName);
		}
	}

	for (uint8_t i = 0; i < numLibs; ++i)
	{
		if (pDesc->ShaderLibs[i])
		{
			const auto pLib = pPsoDesc.CreateSubobject<CD3DX12_DXIL_LIBRARY_SUBOBJECT>();
			const auto libDXIL = CD3DX12_SHADER_BYTECODE(static_cast<ID3DBlob*>(pDesc->ShaderLibs[i]));
			pLib->SetDXILLibrary(&libDXIL);

			for (const auto& shaderName : libShaderNames[i]) // Export shaders
				pLib->DefineExport(shaderName, L"*");

			// Else, use default shader exports for a DXIL library/collection subobject ~ surface all shaders.
		}
	}

	const auto lateLink = pDesc->PartialFlags;
	const auto skipBlend = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_BLEND) == PartialProgramFlag::LATE_LINK_BLEND;
	const auto skipRasterizer = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_RASTERIZER) == PartialProgramFlag::LATE_LINK_RASTERIZER;
	const auto skipInputLayout = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_INPUT_LAYOUT) == PartialProgramFlag::LATE_LINK_INPUT_LAYOUT;
	const auto skipSampleMask = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_SAMPLE_MASK) == PartialProgramFlag::LATE_LINK_SAMPLE_MASK;
	const auto skipSampleDesc = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_SAMPLE_DESC) == PartialProgramFlag::LATE_LINK_SAMPLE_DESC;
	const auto skipRTVFormats = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_RENDER_TARGET_FORMAT) == PartialProgramFlag::LATE_LINK_RENDER_TARGET_FORMAT;
	const auto skipDSVFormat = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_DEPTH_STENCIL_FORMAT) == PartialProgramFlag::LATE_LINK_DEPTH_STENCIL_FORMAT;
	const auto skipDepthStencil = isPartial && (lateLink & PartialProgramFlag::LATE_LINK_DEPTH_STENCIL) == PartialProgramFlag::LATE_LINK_DEPTH_STENCIL;

	// Blend state
	if (pDesc->pBlend && !skipBlend)
	{
		const auto pBlend = pPsoDesc.CreateSubobject<CD3DX12_BLEND_SUBOBJECT>();
		pBlend->SetAlphaToCoverageEnable(pDesc->pBlend->AlphaToCoverageEnable);
		pBlend->SetIndependentBlendEnable(pDesc->pBlend->IndependentBlendEnable);
		for (uint8_t i = 0; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
		{
			const auto& src = pDesc->pBlend->RenderTargets[i];
			D3D12_RENDER_TARGET_BLEND_DESC dst;
			dst.BlendEnable = src.BlendEnable ? TRUE : FALSE;
			dst.LogicOpEnable = src.LogicOpEnable ? TRUE : FALSE;
			dst.SrcBlend = GetDX12Blend(src.SrcBlend);
			dst.DestBlend = GetDX12Blend(src.DestBlend);
			dst.BlendOp = GetDX12BlendOp(src.BlendOp);
			dst.SrcBlendAlpha = GetDX12Blend(src.SrcBlendAlpha);
			dst.DestBlendAlpha = GetDX12Blend(src.DestBlendAlpha);
			dst.BlendOpAlpha = GetDX12BlendOp(src.BlendOpAlpha);
			dst.LogicOp = GetDX12LogicOp(src.LogicOp);
			dst.RenderTargetWriteMask = GetDX12ColorWrite(src.WriteMask);
			pBlend->SetRenderTarget(i, dst);
		}
		if (pProgram) pProgram->AddSubobject(*pBlend);
		else pPartial->AddSubobject(*pBlend);
	}
	
	// Sample mask
	if (pDesc->SampleMask != UINT_MAX && !skipSampleMask)
	{
		const auto pSampleMask = pPsoDesc.CreateSubobject<CD3DX12_SAMPLE_MASK_SUBOBJECT>();
		pSampleMask->SetSampleMask(pDesc->SampleMask);
		if (pProgram) pProgram->AddSubobject(*pSampleMask);
		else pPartial->AddSubobject(*pSampleMask);
	}

	// Rasterizer state
	if (pDesc->pRasterizer && !skipRasterizer)
	{
		const auto pRasterizer = pPsoDesc.CreateSubobject<CD3DX12_RASTERIZER_SUBOBJECT>();
		pRasterizer->SetFillMode(GetDX12FillMode(pDesc->pRasterizer->Fill));
		pRasterizer->SetCullMode(GetDX12CullMode(pDesc->pRasterizer->Cull));
		pRasterizer->SetFrontCounterClockwise(pDesc->pRasterizer->FrontCounterClockwise ? TRUE : FALSE);
		pRasterizer->SetDepthBias(pDesc->pRasterizer->DepthBias);
		pRasterizer->SetDepthBiasClamp(pDesc->pRasterizer->DepthBiasClamp);
		pRasterizer->SetSlopeScaledDepthBias(pDesc->pRasterizer->SlopeScaledDepthBias);
		pRasterizer->SetDepthClipEnable(pDesc->pRasterizer->DepthClipEnable ? TRUE : FALSE);
		pRasterizer->SetLineRasterizationMode(GetDX12LineRasterizationMode(pDesc->pRasterizer->LineRasterizationMode));
		pRasterizer->SetForcedSampleCount(pDesc->pRasterizer->ForcedSampleCount);
		pRasterizer->SetConservativeRaster(pDesc->pRasterizer->ConservativeRaster ?
			D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON : D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF);
		if (pProgram) pProgram->AddSubobject(*pRasterizer);
		else pPartial->AddSubobject(*pRasterizer);
	}

	// Depth-stencil state
	if (pDesc->pDepthStencil && !skipDepthStencil)
	{
		const auto pDepthStencil = pPsoDesc.CreateSubobject<CD3DX12_DEPTH_STENCIL2_SUBOBJECT>();
		pDepthStencil->SetDepthEnable(pDesc->pDepthStencil->DepthEnable ? TRUE : FALSE);
		pDepthStencil->SetDepthWriteMask(pDesc->pDepthStencil->DepthWriteMask ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO);
		pDepthStencil->SetDepthFunc(GetDX12ComparisonFunc(pDesc->pDepthStencil->Comparison));
		pDepthStencil->SetStencilEnable(pDesc->pDepthStencil->StencilEnable ? TRUE : FALSE);
		D3D12_DEPTH_STENCILOP_DESC1 frontFace, backFace;
		frontFace.StencilFailOp = GetDX12StencilOp(pDesc->pDepthStencil->FrontFace.StencilFailOp);
		frontFace.StencilDepthFailOp = GetDX12StencilOp(pDesc->pDepthStencil->FrontFace.StencilDepthFailOp);
		frontFace.StencilPassOp = GetDX12StencilOp(pDesc->pDepthStencil->FrontFace.StencilPassOp);
		frontFace.StencilFunc = GetDX12ComparisonFunc(pDesc->pDepthStencil->FrontFace.StencilFunc);
		frontFace.StencilReadMask = pDesc->pDepthStencil->FrontFace.StencilReadMask;
		frontFace.StencilWriteMask = pDesc->pDepthStencil->FrontFace.StencilWriteMask;
		pDepthStencil->SetFrontFace(frontFace);
		backFace.StencilFailOp = GetDX12StencilOp(pDesc->pDepthStencil->BackFace.StencilFailOp);
		backFace.StencilDepthFailOp = GetDX12StencilOp(pDesc->pDepthStencil->BackFace.StencilDepthFailOp);
		backFace.StencilPassOp = GetDX12StencilOp(pDesc->pDepthStencil->BackFace.StencilPassOp);
		backFace.StencilFunc = GetDX12ComparisonFunc(pDesc->pDepthStencil->BackFace.StencilFunc);
		backFace.StencilReadMask = pDesc->pDepthStencil->BackFace.StencilReadMask;
		backFace.StencilWriteMask = pDesc->pDepthStencil->BackFace.StencilWriteMask;
		pDepthStencil->SetBackFace(frontFace);
		pDepthStencil->SetDepthBoundsTestEnable(pDesc->pDepthStencil->DepthBoundsTestEnable ? TRUE : FALSE);
		if (pProgram) pProgram->AddSubobject(*pDepthStencil);
		else pPartial->AddSubobject(*pDepthStencil);
	}

	// Input layout
	if (pDesc->pInputLayout && !skipInputLayout)
	{
		const auto pInputLayout = pPsoDesc.CreateSubobject<CD3DX12_INPUT_LAYOUT_SUBOBJECT>();
		const auto numElements = static_cast<uint32_t>(pDesc->pInputLayout->size());
		for (auto i = 0u; i < numElements; ++i)
		{
			const auto& src = pDesc->pInputLayout->at(i);
			D3D12_INPUT_ELEMENT_DESC dst;
			dst.SemanticName = src.SemanticName;
			dst.SemanticIndex = src.SemanticIndex;
			dst.Format = GetDXGIFormat(src.Format);
			dst.InputSlot = src.InputSlot;
			dst.AlignedByteOffset = src.AlignedByteOffset != XUSG_APPEND_ALIGNED_ELEMENT ? src.AlignedByteOffset : D3D12_APPEND_ALIGNED_ELEMENT;
			dst.InputSlotClass = GetDX12InputClassification(src.InputSlotClass);
			dst.InstanceDataStepRate = src.InstanceDataStepRate;
			pInputLayout->AddInputLayoutElementDesc(dst);
		}
		if (pProgram) pProgram->AddSubobject(*pInputLayout);
		else pPartial->AddSubobject(*pInputLayout);
	}

	// Primitive Topology
	if (pDesc->PrimTopologyType != PrimitiveTopologyType::UNDEFINED)
	{
		const auto pPrimitiveTopology = pPsoDesc.CreateSubobject<CD3DX12_PRIMITIVE_TOPOLOGY_SUBOBJECT>();
		pPrimitiveTopology->SetPrimitiveTopologyType(GetDX12PrimitiveTopologyType(pDesc->PrimTopologyType));
		if (pProgram) pProgram->AddSubobject(*pPrimitiveTopology);
		else pPartial->AddSubobject(*pPrimitiveTopology);
	}

	// RTV formats
	if (pDesc->NumRenderTargets && !skipRTVFormats)
	{
		const auto pRTVFormats = pPsoDesc.CreateSubobject<CD3DX12_RENDER_TARGET_FORMATS_SUBOBJECT>();
		pRTVFormats->SetNumRenderTargets(pDesc->NumRenderTargets);
		for (uint8_t i = 0; i < pDesc->NumRenderTargets; ++i)
			pRTVFormats->SetRenderTargetFormat(i, GetDXGIFormat(pDesc->RTVFormats[i]));
		if (pProgram) pProgram->AddSubobject(*pRTVFormats);
		else pPartial->AddSubobject(*pRTVFormats);
	}

	// DSV format
	if (pDesc->DSVFormat != Format::UNKNOWN && !skipDSVFormat)
	{
		const auto pDSVFormat = pPsoDesc.CreateSubobject<CD3DX12_DEPTH_STENCIL_FORMAT_SUBOBJECT>();
		pDSVFormat->SetDepthStencilFormat(GetDXGIFormat(pDesc->DSVFormat));
		if (pProgram) pProgram->AddSubobject(*pDSVFormat);
		else pPartial->AddSubobject(*pDSVFormat);
	}

	// Sample desc
	if ((pDesc->SampleCount > 1 || pDesc->SampleQuality) && !skipSampleDesc)
	{
		const auto pSampleDesc = pPsoDesc.CreateSubobject<CD3DX12_SAMPLE_DESC_SUBOBJECT>();
		pSampleDesc->SetCount(pDesc->SampleCount);
		pSampleDesc->SetQuality(pDesc->SampleQuality);
		if (pProgram) pProgram->AddSubobject(*pSampleDesc);
		else pPartial->AddSubobject(*pSampleDesc);
	}

	// Node mask
	if (pDesc->NodeMask)
	{
		const auto pNodeMask = pPsoDesc.CreateSubobject<CD3DX12_NODE_MASK_SUBOBJECT>();
		pNodeMask->SetNodeMask(pDesc->NodeMask);
		if (pProgram) pProgram->AddSubobject(*pNodeMask);
		else pPartial->AddSubobject(*pNodeMask);
	}

	// Flags
	if (pDesc->Flags != PipelineFlag::NONE)
	{
		const auto pFlags = pPsoDesc.CreateSubobject<CD3DX12_FLAGS_SUBOBJECT>();
		pFlags->SetFlags(GetDX12PipelineFlags(pDesc->Flags));
		if (pProgram) pProgram->AddSubobject(*pFlags);
		else pPartial->AddSubobject(*pFlags);
	}

	// IB strip cube value
	if (pDesc->IBStripCutValue)
	{
		const auto pIBStripCutValue = pPsoDesc.CreateSubobject<CD3DX12_IB_STRIP_CUT_VALUE_SUBOBJECT>();
		switch (static_cast<IBStripCutValue>(pDesc->IBStripCutValue))
		{
		case IBStripCutValue::FFFF:
			pIBStripCutValue->SetIBStripCutValue(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF);
			break;
		case IBStripCutValue::FFFFFFFF:
			pIBStripCutValue->SetIBStripCutValue(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFFFFFF);
			break;
		default:
			assert(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE(*pIBStripCutValue) == D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED);
		}
		if (pProgram) pProgram->AddSubobject(*pIBStripCutValue);
		else pPartial->AddSubobject(*pIBStripCutValue);
	}

	// View instancing
	if (pDesc->NumViewInstances)
	{
		const auto pViewInstancing = pPsoDesc.CreateSubobject<CD3DX12_VIEW_INSTANCING_SUBOBJECT>();
		for (uint8_t i = 0; i < pDesc->NumViewInstances; ++i)
		{
			D3D12_VIEW_INSTANCE_LOCATION viewInstance;
			viewInstance.ViewportArrayIndex = pDesc->ViewInstances[i].ViewportArrayIndex;
			viewInstance.RenderTargetArrayIndex = pDesc->ViewInstances[i].RenderTargetArrayIndex;
			pViewInstancing->AddViewInstanceLocation(viewInstance);
		}
		pViewInstancing->SetFlags(GetDX12ViewInstanceFlags(pDesc->ViewInstanceFlags));
		if (pProgram) pProgram->AddSubobject(*pViewInstancing);
		else pPartial->AddSubobject(*pViewInstancing);
	}

	// Late-link fields
	if (isPartial && pDesc->PartialType == PartialProgramType::PRERASTERIZATION &&
		((lateLink & (PartialProgramFlag::LATE_LINK_INPUT_LAYOUT | PartialProgramFlag::EXCLUDE_PS)) != PartialProgramFlag::NONE))
	{
		const auto pFields = pPsoDesc.CreateSubobject<CD3DX12_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS_SUBOBJECT>();
		pFields->SetExcludePS((lateLink & PartialProgramFlag::EXCLUDE_PS) == PartialProgramFlag::EXCLUDE_PS ? TRUE : FALSE);
		pFields->SetLateLinkInputLayoutSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_INPUT_LAYOUT) == PartialProgramFlag::LATE_LINK_INPUT_LAYOUT ? TRUE : FALSE);
		pPartial->AddSubobject(*pFields);
	}
	if (isPartial && (pDesc->PartialType == PartialProgramType::PIXEL || pDesc->PartialType == PartialProgramType::COMBINED) &&
		(lateLink & (PartialProgramFlag::LATE_LINK_BLEND | PartialProgramFlag::LATE_LINK_RASTERIZER |
			PartialProgramFlag::LATE_LINK_SAMPLE_MASK | PartialProgramFlag::LATE_LINK_SAMPLE_DESC |
			PartialProgramFlag::LATE_LINK_DEPTH_STENCIL_FORMAT | PartialProgramFlag::LATE_LINK_RENDER_TARGET_FORMAT |
			PartialProgramFlag::LATE_LINK_DEPTH_STENCIL)) != PartialProgramFlag::NONE)
	{
		const auto pFields = pPsoDesc.CreateSubobject<CD3DX12_PIXEL_SHADER_PARTIAL_PROGRAM_FIELDS_SUBOBJECT>();
		pFields->SetLateLinkBlendSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_BLEND) == PartialProgramFlag::LATE_LINK_BLEND ? TRUE : FALSE);
		pFields->SetLateLinkRasterizerSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_RASTERIZER) == PartialProgramFlag::LATE_LINK_RASTERIZER ? TRUE : FALSE);
		pFields->SetLateLinkSampleMaskSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_SAMPLE_MASK) == PartialProgramFlag::LATE_LINK_SAMPLE_MASK ? TRUE : FALSE);
		pFields->SetLateLinkSampleDescSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_SAMPLE_DESC) == PartialProgramFlag::LATE_LINK_SAMPLE_DESC ? TRUE : FALSE);
		pFields->SetLateLinkDepthStencilFormatSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_DEPTH_STENCIL_FORMAT) == PartialProgramFlag::LATE_LINK_DEPTH_STENCIL_FORMAT ? TRUE : FALSE);
		pFields->SetLateLinkRenderTargetFormatSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_RENDER_TARGET_FORMAT) == PartialProgramFlag::LATE_LINK_RENDER_TARGET_FORMAT ? TRUE : FALSE);
		pFields->SetLateLinkDepthStencilSubobject(
			(lateLink & PartialProgramFlag::LATE_LINK_DEPTH_STENCIL) == PartialProgramFlag::LATE_LINK_DEPTH_STENCIL ? TRUE : FALSE);
		pPartial->AddSubobject(*pFields);
	}

	// Create pipeline
	com_ptr<ID3D12StateObject> stateObject = nullptr;
	com_ptr<ID3D12Device9> device = nullptr;
	V_RETURN(m_device->QueryInterface(IID_PPV_ARGS(&device)), cerr, nullptr);
	H_RETURN(device->CreateStateObject(pPsoDesc, IID_PPV_ARGS(&stateObject)), cerr,
		L"Couldn't create DirectX generic state object.\n", stateObject.get());

	if (name) stateObject->SetName(name);
	m_stateObjects[key] = stateObject;

	return stateObject;
}

com_ptr<ID3D12StateObject> PipelineLib_DX12::getStateObject(const string& key, const wchar_t* name)
{
	const auto pStateObject = m_stateObjects.find(key);

	// Create one, if it does not exist
	if (pStateObject == m_stateObjects.cend()) return createStateObject(key, name);

	return pStateObject->second;
}

State_DX12* XUSG::Generic::AsDX12(State* p)
{
	assert(!p || p->GetBackend());
	return static_cast<State_DX12*>(p ? p->GetBackend() : nullptr);
}
#endif
