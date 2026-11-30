#!/bin/sh
# Recompile le shader des filtres d'image pour Vulkan (SPIR-V) et écrit layer/src/image_filter_vk_spirv.h.
# À relancer après toute modification de image_filter_core.hlsli ou image_filter_entry.hlsli.
# Demande glslang (glslangValidator) 15 ou plus récent : GLSLANG=/chemin/vers/glslang sh tools/build_vk_shaders.sh
set -e
cd "$(dirname "$0")/../layer/src"
GLSLANG="${GLSLANG:-glslangValidator}"
TMP="$(mktemp -d)"
"$GLSLANG" -D -V -S vert -e VsFilter -o "$TMP/vs.spv" image_filter_vk.hlsl
"$GLSLANG" -D -V -S frag -e PsFilter -o "$TMP/ps.spv" image_filter_vk.hlsl
python3 - "$TMP/vs.spv" "$TMP/ps.spv" > image_filter_vk_spirv.h <<'PY'
import struct, sys
print("// Fichier produit par tools/build_vk_shaders.sh à partir de image_filter_vk.hlsl : ne pas modifier à la main.")
print("#pragma once\n#include <cstdint>\n\nnamespace xrpo {")
for path, name in zip(sys.argv[1:], ("kImageFilterVsSpirv", "kImageFilterPsSpirv")):
    data = open(path, "rb").read()
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    print("\nconst uint32_t %s[] = {" % name)
    for i in range(0, len(words), 8):
        print("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",")
    print("};")
print("\n}  // namespace xrpo")
PY
rm -rf "$TMP"
echo "image_filter_vk_spirv.h ecrit."
