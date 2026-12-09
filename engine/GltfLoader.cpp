#include "GltfLoader.h"
#include "FileSystem.h"
#include "TextureLoader.h"
#include "VulkanEngine.h"

#include <cstdlib>
#include <cstring>
#include <map>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <meshoptimizer.h>

#ifdef __ANDROID__
#include <android/log.h>
#define GLOGI(...) __android_log_print(ANDROID_LOG_INFO, "GltfLoader", __VA_ARGS__)
#define GLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "GltfLoader", __VA_ARGS__)
#else
#include <cstdio>
#define GLOGI(...) (std::printf(__VA_ARGS__), std::printf("\n"))
#define GLOGE(...) (std::fprintf(stderr, __VA_ARGS__), std::fprintf(stderr, "\n"))
#endif

void Model::computeBindGlobals(std::vector<Mat4>& out) const {
    out.assign(nodes.size(), Mat4::identity());
    std::vector<int> stack(roots.begin(), roots.end());
    // Parcours parent -> enfants
    std::vector<std::pair<int, Mat4>> work;
    for (int r : roots) work.push_back({r, Mat4::identity()});
    while (!work.empty()) {
        auto [n, parent] = work.back();
        work.pop_back();
        out[n] = parent * localMatrix(n);
        for (int c : nodes[n].children) work.push_back({c, out[n]});
    }
}

namespace {

// Decompresse EXT_meshopt_compression : remplit buffer_view->data (libere par cgltf_free).
bool decodeMeshopt(cgltf_data* data) {
    for (cgltf_size i = 0; i < data->buffer_views_count; ++i) {
        cgltf_buffer_view& bv = data->buffer_views[i];
        if (!bv.has_meshopt_compression) continue;
        cgltf_meshopt_compression& mc = bv.meshopt_compression;
        if (!mc.buffer || !mc.buffer->data) return false;
        const unsigned char* src = static_cast<const unsigned char*>(mc.buffer->data) + mc.offset;
        void* result = std::malloc(mc.count * mc.stride);
        if (!result) return false;
        int rc = -1;
        switch (mc.mode) {
            case cgltf_meshopt_compression_mode_attributes:
                rc = meshopt_decodeVertexBuffer(result, mc.count, mc.stride, src, mc.size);
                break;
            case cgltf_meshopt_compression_mode_triangles:
                rc = meshopt_decodeIndexBuffer(result, mc.count, mc.stride, src, mc.size);
                break;
            case cgltf_meshopt_compression_mode_indices:
                rc = meshopt_decodeIndexSequence(result, mc.count, mc.stride, src, mc.size);
                break;
            default:
                break;
        }
        if (rc != 0) { std::free(result); return false; }
        switch (mc.filter) {
            case cgltf_meshopt_compression_filter_octahedral: meshopt_decodeFilterOct(result, mc.count, mc.stride); break;
            case cgltf_meshopt_compression_filter_quaternion: meshopt_decodeFilterQuat(result, mc.count, mc.stride); break;
            case cgltf_meshopt_compression_filter_exponential: meshopt_decodeFilterExp(result, mc.count, mc.stride); break;
            default: break;
        }
        bv.data = result;
    }
    return true;
}

bool parseFile(const std::string& path, std::vector<uint8_t>& bytes, cgltf_data** outData) {
    if (!fs::readFile(path, bytes)) {
        GLOGE("Fichier introuvable: %s", path.c_str());
        return false;
    }
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &data) != cgltf_result_success) {
        GLOGE("glTF invalide: %s", path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&opts, data, path.c_str()) != cgltf_result_success || !decodeMeshopt(data)) {
        GLOGE("Buffers glTF illisibles: %s", path.c_str());
        cgltf_free(data);
        return false;
    }
    *outData = data;
    return true;
}

void readClips(const cgltf_data* data, std::vector<AnimClip>& clips) {
    for (cgltf_size a = 0; a < data->animations_count; ++a) {
        const cgltf_animation& anim = data->animations[a];
        AnimClip clip;
        clip.name = anim.name ? anim.name : ("anim" + std::to_string(a));
        for (cgltf_size c = 0; c < anim.channels_count; ++c) {
            const cgltf_animation_channel& ch = anim.channels[c];
            if (!ch.target_node || !ch.sampler) continue;
            AnimChannel out;
            switch (ch.target_path) {
                case cgltf_animation_path_type_translation: out.path = AnimPath::Translation; break;
                case cgltf_animation_path_type_rotation: out.path = AnimPath::Rotation; break;
                case cgltf_animation_path_type_scale: out.path = AnimPath::Scale; break;
                default: continue;
            }
            out.node = static_cast<int>(ch.target_node - data->nodes);
            out.nodeName = ch.target_node->name ? ch.target_node->name : "";
            out.step = ch.sampler->interpolation == cgltf_interpolation_type_step;
            bool cubic = ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline;

            const cgltf_accessor* in = ch.sampler->input;
            const cgltf_accessor* val = ch.sampler->output;
            out.times.resize(in->count);
            cgltf_accessor_unpack_floats(in, out.times.data(), in->count);
            size_t comps = out.path == AnimPath::Rotation ? 4 : 3;
            std::vector<float> raw(val->count * comps);
            cgltf_accessor_unpack_floats(val, raw.data(), raw.size());
            if (cubic) {
                // Conserve uniquement les valeurs (in-tangent, value, out-tangent) -> value
                out.values.resize(in->count * comps);
                for (size_t k = 0; k < in->count; ++k)
                    for (size_t j = 0; j < comps; ++j) out.values[k * comps + j] = raw[(k * 3 + 1) * comps + j];
            } else {
                out.values = std::move(raw);
            }
            if (!out.times.empty()) clip.duration = std::max(clip.duration, out.times.back());
            clip.channels.push_back(std::move(out));
        }
        clips.push_back(std::move(clip));
    }
}

void computeNormals(std::vector<Vec3>& normals, const std::vector<Vec3>& pos, const std::vector<uint32_t>& idx) {
    normals.assign(pos.size(), Vec3{0, 0, 0});
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        Vec3 a = pos[idx[i]], b = pos[idx[i + 1]], c = pos[idx[i + 2]];
        Vec3 n = cross(b - a, c - a);
        normals[idx[i]] += n; normals[idx[i + 1]] += n; normals[idx[i + 2]] += n;
    }
    for (auto& n : normals) { n = normalize(n); if (length(n) < 0.5f) n = {0, 1, 0}; }
}

}  // namespace

bool loadGltfAnimations(const std::string& path, std::vector<AnimClip>& outClips) {
    std::vector<uint8_t> bytes;
    cgltf_data* data = nullptr;
    if (!parseFile(path, bytes, &data)) return false;
    readClips(data, outClips);
    cgltf_free(data);
    return !outClips.empty();
}

// ---------------------------------------------------------------------------
// Phase 1 (CPU, n'importe quel thread) : lecture, decodage meshopt/KTX2, construction des sommets.
// Aucun appel Vulkan ici : c'est ce qui permet au WorldStreamer de charger en arriere-plan.
// ---------------------------------------------------------------------------
bool parseGltfModel(const std::string& path, const std::string& modelId, GltfCpuModel& out,
                    const GltfLoadOptions& options) {
    std::vector<uint8_t> bytes;
    cgltf_data* data = nullptr;
    if (!parseFile(path, bytes, &data)) return false;

    out = GltfCpuModel{};
    Model& model = out.model;
    model.id = modelId;

    // ---------- Noeuds ----------
    model.nodes.resize(data->nodes_count);
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& n = data->nodes[i];
        NodeDesc& nd = model.nodes[i];
        nd.name = n.name ? n.name : ("node" + std::to_string(i));
        nd.parent = n.parent ? static_cast<int>(n.parent - data->nodes) : -1;
        for (cgltf_size c = 0; c < n.children_count; ++c) nd.children.push_back(static_cast<int>(n.children[c] - data->nodes));
        if (n.has_matrix) {
            Mat4 m; std::memcpy(m.m, n.matrix, sizeof(m.m));
            m.decompose(nd.translation, nd.rotation, nd.scale);
        } else {
            if (n.has_translation) nd.translation = {n.translation[0], n.translation[1], n.translation[2]};
            if (n.has_rotation) nd.rotation = normalize(Quat{n.rotation[0], n.rotation[1], n.rotation[2], n.rotation[3]});
            if (n.has_scale) nd.scale = {n.scale[0], n.scale[1], n.scale[2]};
        }
        nd.mesh = n.mesh ? static_cast<int>(n.mesh - data->meshes) : -1;
        nd.skin = n.skin ? static_cast<int>(n.skin - data->skins) : -1;
        model.nodeByName[nd.name] = static_cast<int>(i);
        if (!n.parent) model.roots.push_back(static_cast<int>(i));
    }

    // ---------- Skins ----------
    for (cgltf_size s = 0; s < data->skins_count; ++s) {
        const cgltf_skin& sk = data->skins[s];
        SkinDesc sd;
        for (cgltf_size j = 0; j < sk.joints_count; ++j) sd.joints.push_back(static_cast<int>(sk.joints[j] - data->nodes));
        sd.inverseBind.assign(sk.joints_count, Mat4::identity());
        if (sk.inverse_bind_matrices) {
            for (cgltf_size j = 0; j < sk.joints_count; ++j)
                cgltf_accessor_read_float(sk.inverse_bind_matrices, j, sd.inverseBind[j].m, 16);
        }
        model.skins.push_back(std::move(sd));
    }

    readClips(data, model.animations);

    // Animations seules (fichiers Rocketbox) : pas de geometrie
    if (!options.uploadToGpu && !options.keepCollisionMesh) {
        cgltf_free(data);
        return true;
    }
    const bool wantGpu = options.uploadToGpu;
    const bool wantTextures = wantGpu && options.decodeTextures;

    // ---------- Textures (cache par image + espace couleur) ----------
    std::map<std::pair<int, bool>, std::string> textureCache;
    auto textureFor = [&](const cgltf_texture_view& view, bool srgb) -> std::string {
        if (!wantTextures || !view.texture) return {};
        const cgltf_texture* t = view.texture;
        const cgltf_image* img = (t->has_basisu && t->basisu_image) ? t->basisu_image : t->image;
        if (!img) return {};
        int imgIndex = static_cast<int>(img - data->images);
        auto key = std::make_pair(imgIndex, srgb);
        auto it = textureCache.find(key);
        if (it != textureCache.end()) return it->second;

        GltfCpuModel::Texture ct;
        ct.srgb = srgb;
        bool ok = false;
        if (img->buffer_view) {
            const uint8_t* p = static_cast<const uint8_t*>(cgltf_buffer_view_data(img->buffer_view));
            ok = p && tex::decodeImage(p, img->buffer_view->size, ct.data);
        } else if (img->uri) {
            std::string dir = path.substr(0, path.find_last_of('/') + 1);
            ok = tex::loadTexture(dir + img->uri, ct.data);
        }
        std::string id;
        if (ok) {
            if (options.maxTextureSize > 0) tex::limitSize(ct.data, options.maxTextureSize);
            id = modelId + "/img" + std::to_string(imgIndex) + (srgb ? "_srgb" : "_lin");
            ct.id = id;
            out.gpuBytes += ct.data.rgbaPixels.size();
            out.textures.push_back(std::move(ct));
        } else {
            GLOGE("Texture %d illisible dans %s", imgIndex, path.c_str());
        }
        textureCache[key] = id;
        return id;
    };

    // ---------- Materiaux ----------
    std::vector<std::string> materialIds(data->materials_count);
    // Rocketbox : le materiau "*_opacity" (cheveux en meches, cils) a perdu sa texture a l'export glTF.
    // Rendu tel quel, il dessine un quadrillage blanc sur la tete : on masque ces primitives.
    std::vector<bool> hiddenMaterial(data->materials_count, false);
    for (cgltf_size m = 0; m < data->materials_count; ++m) {
        const cgltf_material& mat = data->materials[m];
        PbrMaterialDesc desc;
        if (mat.has_pbr_metallic_roughness) {
            const auto& pbr = mat.pbr_metallic_roughness;
            desc.albedoTex = textureFor(pbr.base_color_texture, true);
            desc.ormTex = textureFor(pbr.metallic_roughness_texture, false);
            desc.baseColor = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2], pbr.base_color_factor[3]};
            desc.metallic = pbr.metallic_factor;
            desc.roughness = pbr.roughness_factor;
        }
        desc.normalTex = textureFor(mat.normal_texture, false);
        desc.normalScale = mat.normal_texture.texture ? mat.normal_texture.scale : 0.0f;
        desc.emissive = {mat.emissive_factor[0], mat.emissive_factor[1], mat.emissive_factor[2]};
        if (mat.has_emissive_strength) desc.emissive = desc.emissive * mat.emissive_strength.emissive_strength;
        desc.doubleSided = mat.double_sided;
        desc.alphaBlend = mat.alpha_mode == cgltf_alpha_mode_blend;
        if (mat.alpha_mode == cgltf_alpha_mode_mask) desc.alphaCutoff = std::max(0.01f, mat.alpha_cutoff);
        if (mat.has_transmission && mat.transmission.transmission_factor > 0.01f) {
            // Vitres : approximation de la transmission par de la transparence
            desc.alphaBlend = true;
            desc.baseColor.w = std::min(desc.baseColor.w, 1.0f - 0.7f * mat.transmission.transmission_factor);
        }
        {
            std::string name = mat.name ? mat.name : "";
            bool noTexture = !(mat.has_pbr_metallic_roughness && mat.pbr_metallic_roughness.base_color_texture.texture);
            if (noTexture && name.size() >= 8 && name.compare(name.size() - 8, 8, "_opacity") == 0) hiddenMaterial[m] = true;
        }
        materialIds[m] = modelId + "/mat" + std::to_string(m);
        if (wantGpu) out.materials.push_back({materialIds[m], desc});
    }
    std::string defaultMaterial = modelId + "/mat_default";
    if (wantGpu) out.materials.push_back({defaultMaterial, PbrMaterialDesc{}});

    // ---------- Meshes ----------
    std::vector<Mat4> bindGlobals;
    model.computeBindGlobals(bindGlobals);

    model.meshes.resize(data->meshes_count);
    for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
        const cgltf_mesh& mesh = data->meshes[mi];
        for (cgltf_size pi = 0; pi < mesh.primitives_count; ++pi) {
            const cgltf_primitive& prim = mesh.primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;
            if (prim.material && hiddenMaterial[prim.material - data->materials]) continue;

            const cgltf_accessor *aPos = nullptr, *aNrm = nullptr, *aUV0 = nullptr, *aUV1 = nullptr, *aJ = nullptr, *aW = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& at = prim.attributes[a];
                switch (at.type) {
                    case cgltf_attribute_type_position: aPos = at.data; break;
                    case cgltf_attribute_type_normal: aNrm = at.data; break;
                    case cgltf_attribute_type_texcoord: (at.index == 0 ? aUV0 : aUV1) = at.data; break;
                    case cgltf_attribute_type_joints: if (at.index == 0) aJ = at.data; break;
                    case cgltf_attribute_type_weights: if (at.index == 0) aW = at.data; break;
                    default: break;
                }
            }
            if (!aPos) continue;
            size_t vc = aPos->count;

            std::vector<Vec3> pos(vc), nrm;
            for (size_t v = 0; v < vc; ++v) cgltf_accessor_read_float(aPos, v, &pos[v].x, 3);

            std::vector<uint32_t> idx;
            if (prim.indices) {
                idx.resize(prim.indices->count);
                for (size_t k = 0; k < idx.size(); ++k) idx[k] = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k));
            } else {
                idx.resize(vc);
                for (size_t k = 0; k < vc; ++k) idx[k] = static_cast<uint32_t>(k);
            }

            PrimitiveDesc pd;
            pd.meshId = modelId + "/m" + std::to_string(mi) + "_p" + std::to_string(pi);
            pd.materialId = prim.material ? materialIds[prim.material - data->materials] : defaultMaterial;
            pd.boundsMin = {1e30f, 1e30f, 1e30f};
            pd.boundsMax = {-1e30f, -1e30f, -1e30f};
            for (auto& p : pos) { pd.boundsMin = vmin(pd.boundsMin, p); pd.boundsMax = vmax(pd.boundsMax, p); }

            bool skinned = aJ && aW && data->skins_count > 0;
            pd.skinned = skinned;
            if (wantGpu) {
                if (aNrm) {
                    nrm.resize(vc);
                    for (size_t v = 0; v < vc; ++v) { cgltf_accessor_read_float(aNrm, v, &nrm[v].x, 3); nrm[v] = normalize(nrm[v]); }
                } else {
                    computeNormals(nrm, pos, idx);
                }
                if (skinned) {
                    GltfCpuModel::SkinnedMesh sm;
                    sm.id = pd.meshId;
                    SkinnedMeshData& md = sm.data;
                    md.vertices.resize(vc);
                    md.indices = idx;
                    for (size_t v = 0; v < vc; ++v) {
                        SkinnedVertex& sv = md.vertices[v];
                        sv.pos = pos[v];
                        sv.normal = nrm[v];
                        if (aUV0) cgltf_accessor_read_float(aUV0, v, &sv.uv0.x, 2);
                        cgltf_uint j[4] = {0, 0, 0, 0};
                        cgltf_accessor_read_uint(aJ, v, j, 4);
                        float w[4] = {0, 0, 0, 0};
                        cgltf_accessor_read_float(aW, v, w, 4);
                        float sum = w[0] + w[1] + w[2] + w[3];
                        if (sum < 1e-6f) { w[0] = 1.0f; sum = 1.0f; }
                        for (int k = 0; k < 4; ++k) { sv.joints[k] = static_cast<uint16_t>(j[k]); sv.weights[k] = w[k] / sum; }
                    }
                    out.gpuBytes += md.vertices.size() * sizeof(SkinnedVertex) + md.indices.size() * sizeof(uint32_t);
                    out.skinnedMeshes.push_back(std::move(sm));
                } else {
                    GltfCpuModel::StaticMesh sm;
                    sm.id = pd.meshId;
                    MeshData& md = sm.data;
                    md.vertices.resize(vc);
                    md.indices = idx;
                    for (size_t v = 0; v < vc; ++v) {
                        Vertex& sv = md.vertices[v];
                        sv.pos = pos[v];
                        sv.normal = nrm[v];
                        if (aUV0) cgltf_accessor_read_float(aUV0, v, &sv.uv0.x, 2);
                        if (aUV1) cgltf_accessor_read_float(aUV1, v, &sv.uv1.x, 2);
                        else sv.uv1 = sv.uv0;
                    }
                    out.gpuBytes += md.vertices.size() * sizeof(Vertex) + md.indices.size() * sizeof(uint32_t);
                    out.meshes.push_back(std::move(sm));
                }
            }

            // Geometrie de collision + bornes globales, pour chaque noeud qui utilise ce mesh
            for (size_t n = 0; n < model.nodes.size(); ++n) {
                if (model.nodes[n].mesh != static_cast<int>(mi)) continue;
                const Mat4& g = bindGlobals[n];
                uint32_t base = static_cast<uint32_t>(model.collisionVertices.size());
                for (auto& p : pos) {
                    Vec3 wp = g.transformPoint(p);
                    model.boundsMin = vmin(model.boundsMin, wp);
                    model.boundsMax = vmax(model.boundsMax, wp);
                    if (options.keepCollisionMesh && !skinned) model.collisionVertices.push_back(wp);
                }
                if (options.keepCollisionMesh && !skinned)
                    for (uint32_t k : idx) model.collisionIndices.push_back(base + k);
            }
            model.meshes[mi].push_back(pd);
        }
    }

    cgltf_free(data);
    return true;
}

// ---------------------------------------------------------------------------
// Phase 2 (thread de rendu) : envoi au GPU. Les identifiants GPU sont notes dans le Model
// pour pouvoir les liberer plus tard (VulkanEngine::releaseModel).
// ---------------------------------------------------------------------------
bool uploadGltfModel(VulkanEngine* engine, GltfCpuModel& cpu, Model& model) {
    if (!engine) return false;
    model = std::move(cpu.model);
    model.gpuTextureIds.clear();
    model.gpuMaterialIds.clear();
    model.gpuMeshIds.clear();
    // Textures d'abord : un materiau dont la texture a echoue retombe sur la texture par defaut.
    for (auto& t : cpu.textures) {
        if (engine->registerTexture(t.id, t.data, t.srgb)) model.gpuTextureIds.push_back(t.id);
        t.data = TextureData{};
    }
    for (auto& m : cpu.materials) {
        if (engine->registerPbrMaterial(m.id, m.desc)) model.gpuMaterialIds.push_back(m.id);
    }
    for (auto& m : cpu.meshes) {
        if (engine->registerMesh(m.id, m.data)) model.gpuMeshIds.push_back(m.id);
        m.data = MeshData{};
    }
    for (auto& m : cpu.skinnedMeshes) {
        if (engine->registerSkinnedMesh(m.id, m.data)) model.gpuMeshIds.push_back(m.id);
        m.data = SkinnedMeshData{};
    }
    cpu = GltfCpuModel{};
    return true;
}

bool loadGltfModel(VulkanEngine* engine, const std::string& path, const std::string& modelId,
                   Model& model, const GltfLoadOptions& options) {
    GltfCpuModel cpu;
    GltfLoadOptions opts = options;
    if (!engine) opts.uploadToGpu = false;
    if (!parseGltfModel(path, modelId, cpu, opts)) return false;
    if (opts.uploadToGpu) {
        uploadGltfModel(engine, cpu, model);
    } else {
        model = std::move(cpu.model);
    }
    GLOGI("Modele charge: %s (%zu noeuds, %zu skins, %zu anims)", path.c_str(), model.nodes.size(),
          model.skins.size(), model.animations.size());
    return true;
}
