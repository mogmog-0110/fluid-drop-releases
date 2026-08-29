#pragma once
// fluidtetris: free DX12 helper functions (see Dx12Util.cpp).
// 純粋ヘルパー: device/引数を明示的に受け取り、main() の状態を一切捕捉しない。
#include <string>

#include <d3d12.h>
#include <wrl/client.h>

namespace ft
{
// HLSL をコンパイルしてバイトコード blob を返す。失敗時は空 ComPtr。
Microsoft::WRL::ComPtr<ID3DBlob> compileSrc(const std::string& src, const char* entry,
                                            const char* target);

// CreateCommittedResource の薄いラッパ。バッファリソースを生成して返す。
Microsoft::WRL::ComPtr<ID3D12Resource> makeBuffer(ID3D12Device* dev, UINT64 bytes,
                                                  D3D12_RESOURCE_STATES state, bool uav,
                                                  D3D12_HEAP_TYPE heap = D3D12_HEAP_TYPE_DEFAULT);
} // namespace ft
