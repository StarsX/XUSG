//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#pragma once

#include "XUSGUltimate.h"
#include "Core/XUSGInputLayout.h"

namespace XUSG
{
	namespace Generic
	{
		struct ShaderStages
		{
			uint8_t LibIndex;
			const wchar_t* ShaderName;
		};

		struct PipelineDesc
		{
			PipelineLayout Layout;
			Blob ShaderLibs[Shader::Stage::NUM_STAGE];
			ShaderStages ShaderStages[Shader::Stage::NUM_STAGE];
			const Blend* pBlend;
			const Rasterizer* pRasterizer;
			const DepthStencil* pDepthStencil;
			const InputLayout* pInputLayout;
			PrimitiveTopologyType PrimTopologyType;
			uint8_t	NumRenderTargets;
			Format RTVFormats[8];
			Format	DSVFormat;
			uint8_t	SampleCount;
			uint8_t SampleQuality;
			uint32_t SampleMask;
			uint8_t IBStripCutValue;
			uint32_t NodeMask;
			PipelineFlag Flags;
			uint8_t NumViewInstances;
			ViewInstance ViewInstances[4];
			ViewInstanceFlag ViewInstanceFlags;
			const wchar_t* Program;
			PartialProgramType PartialType;
			PartialProgramFlag PartialFlags;
			Pipeline ExistingCollection;
			const wchar_t* PartialPrograms[8];
			uint8_t NumPartialPrograms;
			Pipeline PartialLibraries[4];
			uint8_t NumPartialLibraries;
		};

#ifdef _WIN32
		class State_DX12 :
			public virtual State
		{
		public:
			State_DX12();
			virtual ~State_DX12();
			void* GetBackend();

			void SetPipelineLayout(const PipelineLayout& layout);
			void SetShaderLibrary(uint8_t index, const Blob& shaderLib);
			void SetShader(Shader::Stage stage, uint8_t libIndex, const wchar_t* shaderName);
			void SetProgram(const wchar_t* programName);
			void SetNodeMask(uint32_t nodeMask);
			void SetFlags(PipelineFlag flag);
			void SetPartialProgramType(PartialProgramType type);
			void SetPartialProgramFlags(PartialProgramFlag flags);
			void SetExistingCollection(Pipeline collection);
			void AddPartialProgram(const wchar_t* programName);
			void AddPartialLibrary(Pipeline library);

			void OMSetBlendState(const Blend* pBlend, uint32_t sampleMask = UINT_MAX);
			void RSSetState(const Rasterizer* pRasterizer);
			void DSSetState(const DepthStencil* pDepthStencil);

			void OMSetBlendState(BlendPreset preset, PipelineLib* pPipelineLib,
				uint8_t numColorRTs = 1, uint32_t sampleMask = UINT_MAX);
			void RSSetState(RasterizerPreset preset, PipelineLib* pPipelineLib);
			void DSSetState(DepthStencilPreset preset, PipelineLib* pPipelineLib);

			void IASetInputLayout(const InputLayout* pLayout);
			void IASetPrimitiveTopologyType(PrimitiveTopologyType type);
			void IASetIndexBufferStripCutValue(IBStripCutValue ibStripCutValue);

			void OMSetNumRenderTargets(uint8_t n);
			void OMSetRTVFormat(uint8_t i, Format format);
			void OMSetRTVFormats(uint8_t n, const Format* formats);
			void OMSetDSVFormat(Format format);
			void OMSetSample(uint8_t count, uint8_t quality = 0);

			void SetNumViewInstances(uint8_t n, ViewInstanceFlag flags);
			void SetViewInstance(uint8_t i, const ViewInstance& viewInstance);
			void SetViewInstances(uint8_t n, const ViewInstance* viewInstances, ViewInstanceFlag flags);

			Pipeline CreatePipeline(PipelineLib* pPipelineLib, const wchar_t* name = nullptr);
			Pipeline GetPipeline(PipelineLib* pPipelineLib, const wchar_t* name = nullptr);

			PipelineLayout GetPipelineLayout() const;
			Blob GetShaderLibrary(uint8_t index) const;
			uint8_t GetShaderLibraryIndex(Shader::Stage stage) const;
			const wchar_t* GetShaderName(Shader::Stage stage) const;
			const wchar_t* GetProgramName() const;
			ProgramIdentifier GetProgramIdentifier(const wchar_t* programName = nullptr) const;
			uint32_t GetNodeMask() const;
			PipelineFlag GetFlags() const;
			PartialProgramType GetPartialProgramType() const;
			PartialProgramFlag GetPartialProgramFlags() const;

			uint32_t OMGetSampleMask() const;
			const Graphics::Blend* OMGetBlendState() const;
			const Graphics::Rasterizer* RSGetState() const;
			const Graphics::DepthStencil* DSGetState() const;

			const InputLayout* IAGetInputLayout() const;
			PrimitiveTopologyType IAGetPrimitiveTopologyType() const;
			IBStripCutValue IAGetIndexBufferStripCutValue() const;

			uint8_t OMGetNumRenderTargets() const;
			Format OMGetRTVFormat(uint8_t i) const;
			Format OMGetDSVFormat() const;
			uint8_t OMGetSampleCount() const;
			uint8_t OMGetSampleQuality() const;

			uint8_t GetNumViewInstances(uint8_t n, ViewInstanceFlag flags) const;
			ViewInstanceFlag GetViewInstanceFlags() const;
			const ViewInstance& GetViewInstance(uint8_t i) const;

			const std::string& GetKey() const;

		protected:
			PipelineDesc* m_pKey;
			std::string m_key;

			Pipeline m_pipeline;
		};

		class PipelineLib_DX12 :
			public virtual PipelineLib
		{
		public:
			PipelineLib_DX12();
			PipelineLib_DX12(Device* pDevice);
			virtual ~PipelineLib_DX12();

			void SetDevice(Device* pDevice);
			void SetPipeline(State* pState, const Pipeline& pipeline);

			void SetInputLayout(uint32_t index, uint32_t numElements, const InputElement* pElements);
			const InputLayout* GetInputLayout(uint32_t index);
			const InputLayout* CreateInputLayout(uint32_t numElements, const InputElement* pElements);

			Pipeline CreatePipeline(State* pState, const wchar_t* name = nullptr);
			Pipeline GetPipeline(State* pState, const wchar_t* name = nullptr);

			ProgramIdentifier GetProgramIdentifier(const Pipeline& stateObject, const wchar_t* programName) const;

			const Blend* GetBlend(BlendPreset preset, uint8_t numColorRTs = 1);
			const Rasterizer* GetRasterizer(RasterizerPreset preset);
			const DepthStencil* GetDepthStencil(DepthStencilPreset preset);

		protected:
			com_ptr<ID3D12StateObject> createStateObject(const std::string& key, const wchar_t* name);
			com_ptr<ID3D12StateObject> getStateObject(const std::string& key, const wchar_t* name);

			com_ptr<ID3D12Device> m_device;

			InputLayoutLib_Impl m_inputLayoutLib;

			std::unordered_map<std::string, com_ptr<ID3D12StateObject>> m_stateObjects;
			std::unique_ptr<Blend>			m_blends[Graphics::NUM_BLEND_PRESET];
			std::unique_ptr<Rasterizer>		m_rasterizers[Graphics::NUM_RS_PRESET];
			std::unique_ptr<DepthStencil>	m_depthStencils[Graphics::NUM_DS_PRESET];

			std::function<Blend(uint8_t)>	m_pfnBlends[Graphics::NUM_BLEND_PRESET];
			std::function<Rasterizer()>		m_pfnRasterizers[Graphics::NUM_RS_PRESET];
			std::function<DepthStencil()>	m_pfnDepthStencils[Graphics::NUM_DS_PRESET];

			std::mutex m_mtx;
		};

		State_DX12* AsDX12(State* p);
#endif
	}
}
