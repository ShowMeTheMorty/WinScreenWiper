#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <filesystem>
#include <string>

class Renderer {
public:
    HRESULT initialize(HWND window, const std::filesystem::path& texturePath);
    bool reloadShader(const std::filesystem::path& path, std::wstring& error);
    HRESULT draw(UINT width, UINT height, float time, float deltaTime);

private:
    HRESULT createTarget();
    void loadTexture(const std::filesystem::path& path);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texture_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    UINT textureWidth_ = 0;
    UINT textureHeight_ = 0;
    UINT width_ = 0;
    UINT height_ = 0;
    bool occluded_ = false;
};
