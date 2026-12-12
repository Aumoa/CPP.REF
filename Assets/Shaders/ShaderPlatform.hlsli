#pragma once

// BuildTool selects the shader backend independently of the host compiler process.
#if !defined(LIBE_SHADER_D3D12) || !defined(LIBE_SHADER_VULKAN) || !defined(LIBE_SHADER_METAL)
#error BuildTool must define the shader backend.
#endif
#if (LIBE_SHADER_D3D12 + LIBE_SHADER_VULKAN + LIBE_SHADER_METAL) != 1
#error Exactly one shader backend must be selected.
#endif
#ifndef LIBE_SHADER_RAY_QUERY
#define LIBE_SHADER_RAY_QUERY 0
#endif

#ifndef LIBE_SHADER_RAY_SURFACE
#define LIBE_SHADER_RAY_SURFACE 0
#endif

#ifndef LIBE_SHADER_RAY_DISPATCH
#define LIBE_SHADER_RAY_DISPATCH 0
#endif

#ifndef LIBE_SHADER_RAY_COMPUTE
#define LIBE_SHADER_RAY_COMPUTE 0
#endif

#ifndef LIBE_WITH_TOON_RENDERING
#define LIBE_WITH_TOON_RENDERING 0
#endif

#if LIBE_SHADER_VULKAN
#define LIBE_PUSH_CONSTANT(Type, Name, Slot) [[vk::push_constant]] ConstantBuffer<Type> Name
#define LIBE_BINDING(Binding, Set) [[vk::binding(Binding, Set)]]
#else
#define LIBE_PUSH_CONSTANT(Type, Name, Slot) ConstantBuffer<Type> Name : register(b##Slot)
#define LIBE_BINDING(Binding, Set)
#endif
