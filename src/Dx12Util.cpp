// fluidtetris: free DX12 helper functions (declarations in Dx12Util.hpp).
#include "Dx12Util.hpp"

#include <cstdio>

#include <d3dcompiler.h>

using Microsoft::WRL::ComPtr;

namespace ft
{
ComPtr<ID3DBlob> compileSrc(const std::string& src, const char* entry, const char* target)
{
	ComPtr<ID3DBlob> blob, err;
	if (FAILED(D3DCompile(src.data(), src.size(), nullptr, nullptr, nullptr, entry, target, 0, 0,
	                      blob.GetAddressOf(), err.GetAddressOf())))
	{
		std::printf("pbmpm: %s compile failed: %s\n", target,
		            err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
		return {};
	}
	return blob;
}

ComPtr<ID3D12Resource> makeBuffer(ID3D12Device* dev, UINT64 bytes, D3D12_RESOURCE_STATES state,
                                  bool uav, D3D12_HEAP_TYPE heap)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = heap;
	D3D12_RESOURCE_DESC rd = {};
	rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	rd.Width = bytes; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
	rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	rd.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
	ComPtr<ID3D12Resource> r;
	dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr,
	                             IID_PPV_ARGS(r.GetAddressOf()));
	return r;
}
} // namespace ft
