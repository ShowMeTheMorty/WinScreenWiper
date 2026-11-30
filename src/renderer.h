#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <filesystem>
#include <random>
#include <string>
#include <vector>

struct RendererSettings {
    std::filesystem::path texturePath;
    std::filesystem::path sparklePath;
    std::filesystem::path spriteSheetPath;
    UINT spriteTileCount = 0;
    UINT spriteSpawnCount = 0;
    float spriteSpeedMultiplier = 1.0f;
};

struct ShaderPaths {
    std::filesystem::path effect;
    std::filesystem::path sprite;
    std::filesystem::path sparkleInclude;
};

class Renderer {
public:
    HRESULT initialize(HWND window, const RendererSettings& settings);
    std::wstring reloadShaders(const ShaderPaths& paths);
    HRESULT draw(UINT width, UINT height, float time, float deltaTime);

private:
    struct Sprite {
        float x, y;
        float velocityX, velocityY;
        UINT tileIndex;
    };

    HRESULT createTarget();
    HRESULT loadTextures(const RendererSettings& settings);
    HRESULT createSpritePipeline(const RendererSettings& settings);
    void drawSprites(float width, float height, float deltaTime);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> multisampleBuffer_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sparkleTexture_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> spriteVertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> spritePixelShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> spriteConstants_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> spriteSheet_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> spriteBlend_;
    std::vector<Sprite> sprites_;
    std::mt19937 spriteRandom_;
    UINT spriteTileCount_ = 0;
    UINT textureWidth_ = 0;
    UINT textureHeight_ = 0;
    bool supportsMsaa_ = false;
    UINT width_ = 0;
    UINT height_ = 0;
    bool occluded_ = false;
};
