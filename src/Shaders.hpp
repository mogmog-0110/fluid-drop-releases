#pragma once
// fluidtetris: declarations of embedded HLSL shader sources (see Shaders.cpp).
#include <string_view>

namespace ft
{
extern const std::string_view HLSL_COMMON;
extern const std::string_view CS_G2P2G;
extern const std::string_view CS_EMIT;
extern const std::string_view CS_SET_INDIRECT;
extern const std::string_view CS_BUKKIT_COUNT;
extern const std::string_view CS_BUKKIT_ALLOCATE;
extern const std::string_view CS_CLEAR;
extern const std::string_view CS_TRANSFORM;
extern const std::string_view CS_BUKKIT_INSERT;
extern const std::string_view VS_SPLAT;
extern const std::string_view VS_GRAIN;
extern const std::string_view PS_GRAIN;
extern const std::string_view PS_GRAIN_PT;
extern const std::string_view VS_SPLAT_PT;
extern const std::string_view PS_SPLAT;
extern const std::string_view VS_COMP;
extern const std::string_view PS_COMP;
extern const std::string_view PS_FILL;
extern const std::string_view VS_BALL;
extern const std::string_view PS_BALL;
} // namespace ft
