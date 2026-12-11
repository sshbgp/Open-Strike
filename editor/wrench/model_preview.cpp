#include "editor/wrench/model_preview.h"

#include "engine/renderer/material_layers.h"
#include "game/maps/gltf_loader.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace ose::editor {
namespace {

using Mat = std::array<float, 16>; // column-major

Mat multiply(const Mat& a, const Mat& b) {
    Mat r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a[static_cast<std::size_t>(k * 4 + row)] *
                       b[static_cast<std::size_t>(c * 4 + k)];
            }
            r[static_cast<std::size_t>(c * 4 + row)] = sum;
        }
    }
    return r;
}

Mat identity() {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}

} // namespace

bool load_model_preview(const std::string& path, ModelPreview& preview, std::string& error) {
    ModelPreview out;
    out.path = path;
    if (maps::load_skinned_gltf(path, out.model, error) && !out.model.joints.empty()) {
        out.skinned = true;
    } else {
        maps::GeometryMesh mesh;
        if (!maps::load_gltf_mesh(path, mesh, error)) {
            return false;
        }
        out.model = {};
        maps::SkinJoint joint;
        joint.name = "root";
        joint.inverse_bind = identity();
        out.model.joints.push_back(joint);
        for (const maps::GeometryVertex& v : mesh.vertices) {
            maps::SkinVertex sv;
            sv.vertex = v;
            sv.weights = {1.0f, 0.0f, 0.0f, 0.0f};
            out.model.vertices.push_back(sv);
        }
        out.model.indices = mesh.indices;
    }
    if (out.model.vertices.empty()) {
        error = "model has no triangles";
        return false;
    }
    error.clear();
    out.triangles = out.model.indices.size() / 3;
    out.bounds_min = out.bounds_max = {out.model.vertices[0].vertex.position.x,
                                       out.model.vertices[0].vertex.position.y,
                                       out.model.vertices[0].vertex.position.z};
    std::set<int> layers;
    for (const maps::SkinVertex& v : out.model.vertices) {
        const std::array<float, 3> p{v.vertex.position.x, v.vertex.position.y, v.vertex.position.z};
        for (std::size_t i = 0; i < 3; ++i) {
            out.bounds_min[i] = std::min(out.bounds_min[i], p[i]);
            out.bounds_max[i] = std::max(out.bounds_max[i], p[i]);
        }
        layers.insert(static_cast<int>(std::lround(v.vertex.material)));
    }
    const auto& names = material_layer_names();
    for (const int layer : layers) {
        out.materials.push_back(layer >= 0 && static_cast<std::size_t>(layer) < names.size()
                                    ? names[static_cast<std::size_t>(layer)]
                                    : "?");
    }
    preview = std::move(out);
    return true;
}

std::vector<std::array<float, 16>> model_preview_palette(const ModelPreview& preview, int clip,
                                                         float time, float yaw_degrees,
                                                         float pitch_degrees, float distance) {
    std::vector<std::array<float, 16>> palette =
        preview.skinned
            ? maps::sample_skin_palette(preview.model, clip, time, maps::ClipPlayback::clamp)
            : std::vector<std::array<float, 16>>{identity()};
    float radius = 0.0f;
    std::array<float, 3> centre{};
    for (std::size_t i = 0; i < 3; ++i) {
        centre[i] = (preview.bounds_min[i] + preview.bounds_max[i]) * 0.5f;
        radius = std::max(radius, (preview.bounds_max[i] - preview.bounds_min[i]) * 0.5f);
    }
    const float s = 1.0f / std::max(radius, 1e-4f);
    const float yaw = yaw_degrees * 0.0174532925f;
    const float pitch = pitch_degrees * 0.0174532925f;
    // Engine space (x, y, z-up) -> view space (x right, z up -> y, y forward -> -z), centred and
    // scaled.
    const Mat centre_scale{
        s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, -centre[0] * s, -centre[1] * s, -centre[2] * s, 1};
    const Mat spin{std::cos(yaw),
                   std::sin(yaw),
                   0,
                   0,
                   -std::sin(yaw),
                   std::cos(yaw),
                   0,
                   0,
                   0,
                   0,
                   1,
                   0,
                   0,
                   0,
                   0,
                   1};
    const Mat to_view{1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
    const Mat tilt{
        1, 0, 0, 0, 0, std::cos(pitch), std::sin(pitch), 0, 0, -std::sin(pitch), std::cos(pitch),
        0, 0, 0, 0, 1};
    const Mat place{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -distance, 1};
    const Mat view =
        multiply(place, multiply(tilt, multiply(to_view, multiply(spin, centre_scale))));
    for (auto& joint : palette) {
        joint = multiply(view, joint);
    }
    return palette;
}

} // namespace ose::editor
