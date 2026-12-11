#include "game/maps/omap.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>

namespace ose::maps {
namespace {

constexpr char kMagic[8] = {'O', 'S', 'O', 'M', 'A', 'P', '0', '1'};
constexpr std::size_t kHeaderSize = 32;
constexpr std::size_t kTableEntrySize = 24;
constexpr std::uint32_t kNoMaterial = 0xFFFFFFFFu;
constexpr std::size_t kMaxString = 4096;

enum class Section : std::uint32_t {
    meta = 1,
    materials = 2,
    brushes = 3,
    geometry = 4,
    entities = 5,
    bvh = 6,
    pvs = 7,
    lightmaps = 8,
    navmesh = 9,
};
constexpr std::uint32_t kSectionCount = 9;

[[nodiscard]] std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char value : bytes) {
        hash ^= value;
        hash *= 1099511628211ull;
    }
    return hash;
}

class Writer {
  public:
    void u32(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            out_.push_back(static_cast<char>((value >> shift) & 0xFFu));
        }
    }
    void u64(std::uint64_t value) {
        for (int shift = 0; shift < 64; shift += 8) {
            out_.push_back(static_cast<char>((value >> shift) & 0xFFu));
        }
    }
    void f32(float value) {
        u32(std::bit_cast<std::uint32_t>(value));
    }
    void vec3(const Vec3& v) {
        f32(v.x);
        f32(v.y);
        f32(v.z);
    }
    void aabb(const Aabb& box) {
        vec3(box.min);
        vec3(box.max);
    }
    void string(const std::string& value) {
        u32(static_cast<std::uint32_t>(value.size()));
        out_.append(value);
    }
    void bytes(std::string_view value) {
        out_.append(value);
    }
    [[nodiscard]] std::size_t size() const {
        return out_.size();
    }
    [[nodiscard]] std::string& str() {
        return out_;
    }

  private:
    std::string out_;
};

class Reader {
  public:
    explicit Reader(std::string_view bytes) : bytes_{bytes} {}

    [[nodiscard]] bool ok() const {
        return ok_;
    }
    [[nodiscard]] std::size_t remaining() const {
        return bytes_.size() - pos_;
    }

    std::uint32_t u32() {
        if (!need(4)) {
            return 0;
        }
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[pos_ + i]))
                     << (8 * i);
        }
        pos_ += 4;
        return value;
    }
    // Raw bytes, for blobs such as the lightmap atlas.
    std::string_view raw(std::size_t length) {
        if (!need(length)) {
            return {};
        }
        const std::string_view value = bytes_.substr(pos_, length);
        pos_ += length;
        return value;
    }
    std::uint64_t u64() {
        if (!need(8)) {
            return 0;
        }
        std::uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes_[pos_ + i]))
                     << (8 * i);
        }
        pos_ += 8;
        return value;
    }
    // Non-finite floats are rejected: a map must never feed NaN into collision.
    float f32() {
        const std::uint32_t bits = u32();
        const float value = std::bit_cast<float>(bits);
        if (ok_ && !std::isfinite(value)) {
            ok_ = false;
        }
        return value;
    }
    Vec3 vec3() {
        Vec3 v;
        v.x = f32();
        v.y = f32();
        v.z = f32();
        return v;
    }
    Aabb aabb() {
        Aabb box;
        box.min = vec3();
        box.max = vec3();
        return box;
    }
    std::string string() {
        const std::uint32_t length = u32();
        if (length > kMaxString || !need(length)) {
            ok_ = false;
            return {};
        }
        std::string value{bytes_.substr(pos_, length)};
        pos_ += length;
        return value;
    }
    // A count is only believed when the bytes it implies are actually present.
    std::uint32_t count(std::size_t min_element_bytes) {
        const std::uint32_t value = u32();
        if (!ok_ || (min_element_bytes > 0 && value > remaining() / min_element_bytes)) {
            ok_ = false;
            return 0;
        }
        return value;
    }
    void fail() {
        ok_ = false;
    }

  private:
    bool need(std::size_t count) {
        if (!ok_ || count > remaining()) {
            ok_ = false;
            return false;
        }
        return true;
    }

    std::string_view bytes_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

struct SectionEntry {
    std::uint32_t type = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

// A tree is { u32 primitive count, u32 node count, nodes (min, right_or_first, max, count),
// indices }. Nodes are preorder; see AabbBvh.
void write_tree(Writer& w, const AabbBvh& tree) {
    w.u32(static_cast<std::uint32_t>(tree.primitive_count()));
    w.u32(static_cast<std::uint32_t>(tree.nodes().size()));
    for (const AabbBvh::Node& node : tree.nodes()) {
        w.vec3(node.min);
        w.u32(node.right_or_first);
        w.vec3(node.max);
        w.u32(node.count);
    }
    for (const std::uint32_t index : tree.indices()) {
        w.u32(index);
    }
}

bool read_tree(Reader& r, AabbBvh& tree) {
    const std::uint32_t primitives = r.count(4);
    const std::uint32_t node_count = r.count(32);
    std::vector<AabbBvh::Node> nodes;
    nodes.reserve(node_count);
    for (std::uint32_t i = 0; i < node_count && r.ok(); ++i) {
        AabbBvh::Node node;
        node.min = r.vec3();
        node.right_or_first = r.u32();
        node.max = r.vec3();
        node.count = r.u32();
        nodes.push_back(node);
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(primitives);
    for (std::uint32_t i = 0; i < primitives && r.ok(); ++i) {
        indices.push_back(r.u32());
    }
    return r.ok() && tree.assign(std::move(nodes), std::move(indices));
}

std::string encode_bvh(const StaticBvhs& bvh) {
    Writer w;
    write_tree(w, bvh.boxes);
    write_tree(w, bvh.slopes);
    write_tree(w, bvh.convex);
    return std::move(w.str());
}

void write_brushes(Writer& w, const RuntimeMap& map, std::vector<std::string>& materials) {
    const auto material_index = [&](const std::string& name) {
        for (std::size_t i = 0; i < materials.size(); ++i) {
            if (materials[i] == name) {
                return static_cast<std::uint32_t>(i);
            }
        }
        materials.push_back(name);
        return static_cast<std::uint32_t>(materials.size() - 1);
    };
    w.u32(static_cast<std::uint32_t>(map.brushes.size()));
    for (const MapBrush& brush : map.brushes) {
        w.string(brush.name);
        w.u32(material_index(brush.material));
        w.aabb(brush.box);
        w.f32(brush.slope_height);
        w.u32(static_cast<std::uint32_t>(brush.planes.size()));
        for (const Plane& plane : brush.planes) {
            w.vec3(plane.normal);
            w.f32(plane.distance);
        }
        w.u32(static_cast<std::uint32_t>(brush.faces.size()));
        for (const FaceTexture& face : brush.faces) {
            w.u32(face.material.empty() ? kNoMaterial : material_index(face.material));
            w.f32(face.offset_u);
            w.f32(face.offset_v);
            w.f32(face.scale_u);
            w.f32(face.scale_v);
            w.f32(face.rotation);
        }
    }
}

void write_spawns(Writer& w, const std::vector<MapSpawn>& spawns) {
    w.u32(static_cast<std::uint32_t>(spawns.size()));
    for (const MapSpawn& spawn : spawns) {
        w.vec3(spawn.position);
        w.f32(spawn.angle);
    }
}

void write_zones(Writer& w, const std::vector<MapZone>& zones) {
    w.u32(static_cast<std::uint32_t>(zones.size()));
    for (const MapZone& zone : zones) {
        w.aabb(zone.box);
        w.string(zone.property);
        w.string(zone.name);
    }
}

std::string encode_entities(const RuntimeMap& map) {
    Writer w;
    write_spawns(w, map.terrorist_spawns);
    write_spawns(w, map.counter_terrorist_spawns);
    w.u32(static_cast<std::uint32_t>(map.bot_spawns.size()));
    for (const MapBotSpawn& bot : map.bot_spawns) {
        w.vec3(bot.position);
        w.f32(bot.angle);
        w.string(bot.motion);
    }
    write_zones(w, map.bombsites);
    write_zones(w, map.buyzones);
    write_zones(w, map.timer_zones);
    w.u32(static_cast<std::uint32_t>(map.lights.size()));
    for (const MapLight& light : map.lights) {
        w.vec3(light.position);
        w.vec3(light.color);
        w.f32(light.intensity);
        w.f32(light.radius);
        w.u32((light.spot ? 1u : 0u) | (light.dynamic ? 2u : 0u));
        w.vec3(light.direction);
        w.f32(light.cone_degrees);
    }
    w.u32(static_cast<std::uint32_t>(map.props.size()));
    for (const MapProp& prop : map.props) {
        w.string(prop.model);
        w.vec3(prop.position);
        w.f32(prop.angle);
        w.f32(prop.scale);
        w.string(prop.name);
    }
    return std::move(w.str());
}

std::string encode_geometry(const std::vector<GeometryChunk>& chunks) {
    Writer w;
    w.u32(static_cast<std::uint32_t>(chunks.size()));
    for (const GeometryChunk& chunk : chunks) {
        w.aabb(chunk.bounds);
        w.u32(static_cast<std::uint32_t>(chunk.mesh.vertices.size()));
        w.u32(static_cast<std::uint32_t>(chunk.mesh.indices.size()));
        for (const GeometryVertex& v : chunk.mesh.vertices) {
            w.vec3(v.position);
            w.vec3(v.normal);
            w.vec3(v.color);
            w.f32(v.u);
            w.f32(v.v);
            w.f32(v.material);
            w.f32(v.lightmap_u);
            w.f32(v.lightmap_v);
        }
        for (const uint32_t index : chunk.mesh.indices) {
            w.u32(index);
        }
    }
    return std::move(w.str());
}

// PVS: grid header, then one bit row per cell. An empty PVS is an empty section.
std::string encode_pvs(const Pvs& pvs) {
    if (pvs.empty()) {
        return {};
    }
    Writer w;
    w.u32(pvs.nx);
    w.u32(pvs.ny);
    w.u32(pvs.nz);
    w.vec3(pvs.origin);
    w.f32(pvs.cell_size);
    w.u32(static_cast<std::uint32_t>(pvs.rows.size()));
    for (const std::uint64_t row : pvs.rows) {
        w.u64(row);
    }
    return std::move(w.str());
}

bool decode_pvs(std::string_view body, Pvs& pvs) {
    if (body.empty()) {
        return true;
    }
    Reader r{body};
    pvs.nx = r.u32();
    pvs.ny = r.u32();
    pvs.nz = r.u32();
    pvs.origin = r.vec3();
    pvs.cell_size = r.f32();
    const std::uint64_t cells = static_cast<std::uint64_t>(pvs.nx) * pvs.ny * pvs.nz;
    if (!r.ok() || pvs.nx == 0 || pvs.ny == 0 || pvs.nz == 0 || cells > kMaxPvsCells ||
        pvs.cell_size <= 0.0f) {
        return false;
    }
    const std::uint32_t words = r.count(8);
    if (words != pvs.words_per_row() * cells) {
        return false;
    }
    pvs.rows.reserve(words);
    for (std::uint32_t i = 0; i < words && r.ok(); ++i) {
        pvs.rows.push_back(r.u64());
    }
    return r.ok() && r.remaining() == 0;
}

// NAVMESH: node count, then per node its position and link list. Links are checked here.
std::string encode_navmesh(const std::vector<bots::NavNode>& nodes) {
    Writer w;
    w.u32(static_cast<std::uint32_t>(nodes.size()));
    for (const bots::NavNode& node : nodes) {
        w.vec3(node.position);
        w.u32(static_cast<std::uint32_t>(node.links.size()));
        for (const int link : node.links) {
            w.u32(static_cast<std::uint32_t>(link));
        }
    }
    return std::move(w.str());
}

bool decode_navmesh(std::string_view body, std::vector<bots::NavNode>& nodes) {
    Reader r{body};
    const std::uint32_t count = r.count(12 + 4);
    nodes.reserve(count);
    for (std::uint32_t i = 0; i < count && r.ok(); ++i) {
        bots::NavNode node;
        node.position = r.vec3();
        const std::uint32_t links = r.count(4);
        for (std::uint32_t l = 0; l < links && r.ok(); ++l) {
            const std::uint32_t link = r.u32();
            if (link >= count) {
                return false;
            }
            node.links.push_back(static_cast<int>(link));
        }
        nodes.push_back(std::move(node));
    }
    return r.ok() && r.remaining() == 0;
}

// An empty atlas is an empty section (the decoder reads that as "no lightmap").
std::string encode_lightmap(const LightmapImage& lightmap) {
    if (lightmap.empty()) {
        return {};
    }
    Writer w;
    w.u32(lightmap.width);
    w.u32(lightmap.height);
    w.u32(static_cast<std::uint32_t>(lightmap.rgb.size()));
    w.bytes(
        std::string_view{reinterpret_cast<const char*>(lightmap.rgb.data()), lightmap.rgb.size()});
    return std::move(w.str());
}

// An empty section means "no lightmap". Otherwise the byte count must match the dimensions.
bool decode_lightmap(std::string_view body, LightmapImage& lightmap) {
    if (body.empty()) {
        return true;
    }
    Reader r{body};
    lightmap.width = r.u32();
    lightmap.height = r.u32();
    const std::uint32_t bytes = r.u32();
    if (!r.ok() || lightmap.width == 0 || lightmap.height == 0 ||
        lightmap.width > kMaxLightmapSize || lightmap.height > kMaxLightmapSize ||
        static_cast<std::uint64_t>(bytes) !=
            static_cast<std::uint64_t>(lightmap.width) * lightmap.height * 3u) {
        return false;
    }
    const std::string_view pixels = r.raw(bytes);
    if (!r.ok() || r.remaining() != 0) {
        return false;
    }
    lightmap.rgb.assign(pixels.begin(), pixels.end());
    return true;
}

// Reads one section body; the reader must end exactly at the section end.
bool decode_brushes(std::string_view body, const std::vector<std::string>& materials,
                    RuntimeMap& map) {
    Reader r{body};
    const std::uint32_t count = r.count(4 + 4 + 24 + 4 + 4 + 4);
    map.brushes.reserve(count);
    for (std::uint32_t i = 0; i < count && r.ok(); ++i) {
        MapBrush brush;
        brush.name = r.string();
        const std::uint32_t material = r.u32();
        if (material >= materials.size()) {
            return false;
        }
        brush.material = materials[material];
        brush.box = r.aabb();
        brush.slope_height = r.f32();
        const std::uint32_t planes = r.count(16);
        for (std::uint32_t p = 0; p < planes && r.ok(); ++p) {
            Plane plane;
            plane.normal = r.vec3();
            plane.distance = r.f32();
            brush.planes.push_back(plane);
        }
        const std::uint32_t faces = r.count(24);
        for (std::uint32_t f = 0; f < faces && r.ok(); ++f) {
            FaceTexture face;
            const std::uint32_t face_material = r.u32();
            if (face_material != kNoMaterial) {
                if (face_material >= materials.size()) {
                    return false;
                }
                face.material = materials[face_material];
            }
            face.offset_u = r.f32();
            face.offset_v = r.f32();
            face.scale_u = r.f32();
            face.scale_v = r.f32();
            face.rotation = r.f32();
            brush.faces.push_back(face);
        }
        map.brushes.push_back(std::move(brush));
    }
    return r.ok() && r.remaining() == 0;
}

bool decode_spawns(Reader& r, std::vector<MapSpawn>& spawns) {
    const std::uint32_t count = r.count(16);
    for (std::uint32_t i = 0; i < count && r.ok(); ++i) {
        MapSpawn spawn;
        spawn.position = r.vec3();
        spawn.angle = r.f32();
        spawns.push_back(spawn);
    }
    return r.ok();
}

bool decode_zones(Reader& r, std::vector<MapZone>& zones) {
    const std::uint32_t count = r.count(24 + 4 + 4);
    for (std::uint32_t i = 0; i < count && r.ok(); ++i) {
        MapZone zone;
        zone.box = r.aabb();
        zone.property = r.string();
        zone.name = r.string();
        zones.push_back(std::move(zone));
    }
    return r.ok();
}

bool decode_entities(std::string_view body, RuntimeMap& map) {
    Reader r{body};
    if (!decode_spawns(r, map.terrorist_spawns) ||
        !decode_spawns(r, map.counter_terrorist_spawns)) {
        return false;
    }
    const std::uint32_t bots = r.count(16 + 4);
    for (std::uint32_t i = 0; i < bots && r.ok(); ++i) {
        MapBotSpawn bot;
        bot.position = r.vec3();
        bot.angle = r.f32();
        bot.motion = r.string();
        map.bot_spawns.push_back(std::move(bot));
    }
    if (!decode_zones(r, map.bombsites) || !decode_zones(r, map.buyzones) ||
        !decode_zones(r, map.timer_zones)) {
        return false;
    }
    const std::uint32_t lights = r.count(12 + 12 + 4 + 4 + 4 + 12 + 4);
    for (std::uint32_t i = 0; i < lights && r.ok(); ++i) {
        MapLight light;
        light.position = r.vec3();
        light.color = r.vec3();
        light.intensity = r.f32();
        light.radius = r.f32();
        const std::uint32_t flags = r.u32();
        if (flags > 3u) {
            return false;
        }
        light.spot = (flags & 1u) != 0;
        light.dynamic = (flags & 2u) != 0;
        light.direction = r.vec3();
        light.cone_degrees = r.f32();
        map.lights.push_back(light);
    }
    const std::uint32_t props = r.count(4 + 12 + 4 + 4 + 4);
    for (std::uint32_t i = 0; i < props && r.ok(); ++i) {
        MapProp prop;
        prop.model = r.string();
        prop.position = r.vec3();
        prop.angle = r.f32();
        prop.scale = r.f32();
        prop.name = r.string();
        map.props.push_back(std::move(prop));
    }
    return r.ok() && r.remaining() == 0;
}

bool decode_geometry(std::string_view body, std::vector<GeometryChunk>& chunks) {
    Reader r{body};
    const std::uint32_t count = r.count(24 + 8);
    for (std::uint32_t c = 0; c < count && r.ok(); ++c) {
        GeometryChunk chunk;
        chunk.bounds = r.aabb();
        const std::uint32_t vertex_count = r.count(56);
        const std::uint32_t index_count = r.count(4);
        chunk.mesh.vertices.reserve(vertex_count);
        for (std::uint32_t v = 0; v < vertex_count && r.ok(); ++v) {
            GeometryVertex vertex;
            vertex.position = r.vec3();
            vertex.normal = r.vec3();
            vertex.color = r.vec3();
            vertex.u = r.f32();
            vertex.v = r.f32();
            vertex.material = r.f32();
            vertex.lightmap_u = r.f32();
            vertex.lightmap_v = r.f32();
            chunk.mesh.vertices.push_back(vertex);
        }
        chunk.mesh.indices.reserve(index_count);
        for (std::uint32_t i = 0; i < index_count && r.ok(); ++i) {
            const std::uint32_t index = r.u32();
            if (index >= vertex_count) {
                return false;
            }
            chunk.mesh.indices.push_back(index);
        }
        chunks.push_back(std::move(chunk));
    }
    return r.ok() && r.remaining() == 0;
}

} // namespace

std::string encode_omap(const RuntimeMap& map, const std::vector<GeometryChunk>& chunks,
                        const BakedData& baked) {
    std::vector<std::string> materials;
    Writer brushes;
    write_brushes(brushes, map, materials);

    Writer meta;
    meta.string(map.name);
    meta.string(map.author);

    Writer table_materials;
    table_materials.u32(static_cast<std::uint32_t>(materials.size()));
    for (const std::string& name : materials) {
        table_materials.string(name);
    }

    CollisionWorld world;
    for (const MapBrush& brush : map.brushes) {
        add_brush_to_collision(world, brush);
    }

    const std::string bodies[kSectionCount] = {
        meta.str(),
        table_materials.str(),
        brushes.str(),
        encode_geometry(chunks),
        encode_entities(map),
        encode_bvh(world.build_static_bvhs()),
        encode_pvs(baked.pvs),
        encode_lightmap(baked.lightmap),
        encode_navmesh(baked.navmesh),
    };
    const std::uint32_t types[kSectionCount] = {
        static_cast<std::uint32_t>(Section::meta),
        static_cast<std::uint32_t>(Section::materials),
        static_cast<std::uint32_t>(Section::brushes),
        static_cast<std::uint32_t>(Section::geometry),
        static_cast<std::uint32_t>(Section::entities),
        static_cast<std::uint32_t>(Section::bvh),
        static_cast<std::uint32_t>(Section::pvs),
        static_cast<std::uint32_t>(Section::lightmaps),
        static_cast<std::uint32_t>(Section::navmesh),
    };

    const std::size_t table_end = kHeaderSize + kSectionCount * kTableEntrySize;
    Writer body;
    Writer table;
    std::uint64_t offset = table_end;
    for (std::uint32_t i = 0; i < kSectionCount; ++i) {
        table.u32(types[i]);
        table.u32(0);
        table.u64(offset);
        table.u64(bodies[i].size());
        body.bytes(bodies[i]);
        offset += bodies[i].size();
    }
    const std::string payload = table.str() + body.str();

    Writer header;
    header.bytes(std::string_view{kMagic, sizeof kMagic});
    header.u32(kOmapVersion);
    header.u32(kSectionCount);
    header.u64(kHeaderSize + payload.size());
    header.u64(fnv1a(payload));
    return header.str() + payload;
}

bool decode_omap(std::string_view bytes, CompiledMap& out, std::string& error) {
    if (bytes.size() < kHeaderSize + kSectionCount * kTableEntrySize) {
        error = "omap is too small";
        return false;
    }
    if (bytes.substr(0, sizeof kMagic) != std::string_view{kMagic, sizeof kMagic}) {
        error = "not an omap file (bad magic)";
        return false;
    }
    Reader header{bytes.substr(8)};
    const std::uint32_t version = header.u32();
    const std::uint32_t sections = header.u32();
    const std::uint64_t file_size = header.u64();
    const std::uint64_t checksum = header.u64();
    if (version != kOmapVersion) {
        error = "unsupported omap version " + std::to_string(version);
        return false;
    }
    if (sections != kSectionCount || file_size != bytes.size()) {
        error = "omap header does not match the file size";
        return false;
    }
    if (fnv1a(bytes.substr(kHeaderSize)) != checksum) {
        error = "omap checksum mismatch";
        return false;
    }

    std::vector<SectionEntry> table;
    Reader entries{bytes.substr(kHeaderSize, kSectionCount * kTableEntrySize)};
    for (std::uint32_t i = 0; i < kSectionCount; ++i) {
        SectionEntry entry;
        entry.type = entries.u32();
        entries.u32();
        entry.offset = entries.u64();
        entry.size = entries.u64();
        table.push_back(entry);
    }
    const std::uint64_t body_start = kHeaderSize + kSectionCount * kTableEntrySize;
    for (std::uint32_t i = 0; i < kSectionCount; ++i) {
        const SectionEntry& entry = table[i];
        if (entry.type != i + 1 || entry.offset < body_start || entry.offset > bytes.size() ||
            entry.size > bytes.size() - entry.offset) {
            error = "omap section table is invalid";
            return false;
        }
    }
    const auto body = [&](Section section) {
        const SectionEntry& entry = table[static_cast<std::uint32_t>(section) - 1];
        return bytes.substr(entry.offset, entry.size);
    };

    CompiledMap decoded;
    Reader meta{body(Section::meta)};
    decoded.map.name = meta.string();
    decoded.map.author = meta.string();
    if (!meta.ok() || meta.remaining() != 0) {
        error = "omap meta section is invalid";
        return false;
    }

    std::vector<std::string> materials;
    Reader table_materials{body(Section::materials)};
    const std::uint32_t material_count = table_materials.count(4);
    for (std::uint32_t i = 0; i < material_count && table_materials.ok(); ++i) {
        materials.push_back(table_materials.string());
    }
    if (!table_materials.ok() || table_materials.remaining() != 0) {
        error = "omap material table is invalid";
        return false;
    }

    if (!decode_brushes(body(Section::brushes), materials, decoded.map)) {
        error = "omap brush section is invalid";
        return false;
    }
    if (!decode_geometry(body(Section::geometry), decoded.chunks)) {
        error = "omap geometry section is invalid";
        return false;
    }
    if (!decode_entities(body(Section::entities), decoded.map)) {
        error = "omap entity section is invalid";
        return false;
    }
    if (!decode_pvs(body(Section::pvs), decoded.baked.pvs)) {
        error = "omap PVS section is invalid";
        return false;
    }
    if (!decode_navmesh(body(Section::navmesh), decoded.baked.navmesh)) {
        error = "omap navmesh section is invalid";
        return false;
    }
    if (!decode_lightmap(body(Section::lightmaps), decoded.baked.lightmap)) {
        error = "omap lightmap section is invalid";
        return false;
    }
    {
        Reader bvh{body(Section::bvh)};
        if (!read_tree(bvh, decoded.bvh.boxes) || !read_tree(bvh, decoded.bvh.slopes) ||
            !read_tree(bvh, decoded.bvh.convex) || bvh.remaining() != 0) {
            error = "omap BVH section is invalid";
            return false;
        }
    }
    out = std::move(decoded);
    return true;
}

bool build_compiled_collision(CompiledMap& map, CollisionWorld& world, std::string& error) {
    world.clear_boxes();
    for (const MapBrush& brush : map.map.brushes) {
        add_brush_to_collision(world, brush);
    }
    if (!world.adopt_static_bvhs(std::move(map.bvh))) {
        error = "omap BVH does not match the map's brushes";
        return false;
    }
    return true;
}

bool load_compiled_map(const std::string& path, CompiledMap& out, std::string& error) {
    try {
        std::ifstream in{path, std::ios::binary};
        if (!in) {
            error = "cannot open omap: " + path;
            return false;
        }
        const std::string bytes{std::istreambuf_iterator<char>{in},
                                std::istreambuf_iterator<char>{}};
        return decode_omap(bytes, out, error);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace ose::maps
