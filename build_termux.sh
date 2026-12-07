#!/data/data/com.termux/files/usr/bin/bash
set -e

echo "=== 1. Verification des outils Termux ==="
# Installer si besoin : pkg install clang cmake glslang vulkan-headers
command -v glslangValidator >/dev/null 2>&1 || { echo "Installe glslang : pkg install glslang"; exit 1; }

echo "=== 2. Compilation des shaders GLSL -> SPIR-V ==="
glslangValidator -V shaders/mobile_baked.vert -o shaders/mobile_baked.vert.spv
glslangValidator -V shaders/mobile_baked.frag -o shaders/mobile_baked.frag.spv

echo "=== 3. Verification syntaxique C++17 (Android NDK / Clang) ==="
clang++ -std=c++17 -fsyntax-only -I. engine/VulkanEngine.cpp game_racing_demo.cpp || true

echo "Termine ! Shaders SPIR-V prets dans shaders/"
