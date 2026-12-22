#include "physics/CollisionWorld.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace hb::physics {

namespace {

std::string to_upper_trimmed(const std::string& raw) {
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start])) != 0) {
        ++start;
    }
    size_t end = raw.size();
    while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1])) != 0) {
        --end;
    }
    std::string out;
    out.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(raw[i]))));
    }
    return out;
}

bool starts_with(const std::string& s, const char* prefix) {
    const size_t n = std::char_traits<char>::length(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

std::optional<std::string> extract_xml_tag(const std::string& upper_text, const char* tag) {
    const std::string open = std::string("<") + tag + ">";
    const std::string close = std::string("</") + tag + ">";
    const size_t p0 = upper_text.find(open);
    if (p0 == std::string::npos) {
        return std::nullopt;
    }
    const size_t v0 = p0 + open.size();
    const size_t p1 = upper_text.find(close, v0);
    if (p1 == std::string::npos) {
        return std::nullopt;
    }
    return upper_text.substr(v0, p1 - v0);
}

/** Closest point on triangle ABC to query point P (Christer Ericson, Real-Time Collision Detection). */
hb::math::Vec3 closest_point_on_triangle(const hb::math::Vec3& p,
                                         const hb::math::Vec3& a,
                                         const hb::math::Vec3& b,
                                         const hb::math::Vec3& c) {
    const hb::math::Vec3 ab = b - a;
    const hb::math::Vec3 ac = c - a;
    const hb::math::Vec3 ap = p - a;

    const float d1 = ab.dot(ap);
    const float d2 = ac.dot(ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return a;
    }

    const hb::math::Vec3 bp = p - b;
    const float d3 = ab.dot(bp);
    const float d4 = ac.dot(bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return b;
    }

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / (d1 - d3);
        return a + ab * v;
    }

    const hb::math::Vec3 cp = p - c;
    const float d5 = ab.dot(cp);
    const float d6 = ac.dot(cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return c;
    }

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / (d2 - d6);
        return a + ac * w;
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return b + (c - b) * w;
    }

    const float denom = 1.0f / (va + vb + vc);
    const float v = vb * denom;
    const float w = vc * denom;
    return a + ab * v + ac * w;
}

bool point_in_triangle(const hb::math::Vec3& p,
                       const hb::math::Vec3& a,
                       const hb::math::Vec3& b,
                       const hb::math::Vec3& c) {
    const hb::math::Vec3 v0 = c - a;
    const hb::math::Vec3 v1 = b - a;
    const hb::math::Vec3 v2 = p - a;

    const float dot00 = v0.dot(v0);
    const float dot01 = v0.dot(v1);
    const float dot02 = v0.dot(v2);
    const float dot11 = v1.dot(v1);
    const float dot12 = v1.dot(v2);

    const float denom = dot00 * dot11 - dot01 * dot01;
    if (std::abs(denom) <= 1e-10f) {
        return false;
    }
    const float inv = 1.0f / denom;
    const float u = (dot11 * dot02 - dot01 * dot12) * inv;
    const float v = (dot00 * dot12 - dot01 * dot02) * inv;
    constexpr float kEps = -1e-4f;
    return (u >= kEps) && (v >= kEps) && (u + v <= 1.0f - kEps);
}

/** Smallest positive root in [0, max_t] of a*t^2 + b*t + c = 0. */
bool lowest_quadratic_root(float a, float b, float c, float max_t, float& out_t) {
    if (a <= 1e-10f) {
        return false;
    }
    const float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) {
        return false;
    }
    const float sqrt_d = std::sqrt(disc);
    const float inv_2a = 0.5f / a;
    float r1 = (-b - sqrt_d) * inv_2a;
    float r2 = (-b + sqrt_d) * inv_2a;
    if (r1 > r2) {
        std::swap(r1, r2);
    }
    if (r1 >= 0.0f && r1 <= max_t) {
        out_t = r1;
        return true;
    }
    if (r2 >= 0.0f && r2 <= max_t) {
        out_t = r2;
        return true;
    }
    return false;
}

bool ray_intersects_aabb(const hb::math::Vec3& origin,
                         const hb::math::Vec3& inv_dir,
                         const hb::math::AABB& box,
                         float max_dist) {
    float tmin = 0.0f;
    float tmax = max_dist;

    const float tx1 = (box.min.x - origin.x) * inv_dir.x;
    const float tx2 = (box.max.x - origin.x) * inv_dir.x;
    tmin = std::max(tmin, std::min(tx1, tx2));
    tmax = std::min(tmax, std::max(tx1, tx2));

    const float ty1 = (box.min.y - origin.y) * inv_dir.y;
    const float ty2 = (box.max.y - origin.y) * inv_dir.y;
    tmin = std::max(tmin, std::min(ty1, ty2));
    tmax = std::min(tmax, std::max(ty1, ty2));

    const float tz1 = (box.min.z - origin.z) * inv_dir.z;
    const float tz2 = (box.max.z - origin.z) * inv_dir.z;
    tmin = std::max(tmin, std::min(tz1, tz2));
    tmax = std::min(tmax, std::max(tz1, tz2));

    return tmax >= tmin && tmax >= 0.0f;
}

/** Double-sided Möller–Trumbore ray-triangle intersection. */
bool ray_intersects_triangle(const hb::math::Vec3& origin,
                             const hb::math::Vec3& dir,
                             const CollisionTriangle& tri,
                             float max_dist,
                             float& out_t) {
    const hb::math::Vec3 e1 = tri.v1 - tri.v0;
    const hb::math::Vec3 e2 = tri.v2 - tri.v0;
    const hb::math::Vec3 h = dir.cross(e2);
    const float a = e1.dot(h);
    if (std::abs(a) <= 1e-8f) {
        return false;
    }
    const float f = 1.0f / a;
    const hb::math::Vec3 s = origin - tri.v0;
    const float u = f * s.dot(h);
    if (u < -1e-5f || u > 1.0f + 1e-5f) {
        return false;
    }
    const hb::math::Vec3 q = s.cross(e1);
    const float v = f * dir.dot(q);
    if (v < -1e-5f || u + v > 1.0f + 1e-5f) {
        return false;
    }
    const float t = f * e2.dot(q);
    if (t >= 0.0f && t <= max_dist) {
        out_t = t;
        return true;
    }
    return false;
}

/**
 * Swept unit-sphere vs triangle test (SpatialTree_TestFace 0x463E20 semantics).
 * All coordinates are already normalized by 1/radius so the sphere has radius 1.0.
 * Performs NO backface culling and applies velocity gate dot(vel, n_eff) <= 0.
 */
void test_swept_unit_sphere_triangle(const hb::math::Vec3& p0,
                                     const hb::math::Vec3& vel,
                                     const CollisionTriangle& tri,
                                     uint32_t tri_idx,
                                     float radius,
                                     SweepHit& best) {
    const float inv_r = 1.0f / radius;
    const hb::math::Vec3 a = tri.v0 * inv_r;
    const hb::math::Vec3 b = tri.v1 * inv_r;
    const hb::math::Vec3 c = tri.v2 * inv_r;

    // 1. Check initial overlap at t = 0 using exact closest point on triangle.
    const hb::math::Vec3 cp0 = closest_point_on_triangle(p0, a, b, c);
    const hb::math::Vec3 diff0 = p0 - cp0;
    const float dist0_sq = diff0.length_sq();
    if (dist0_sq < 1.0f - 1e-5f) {
        const float dist0 = std::sqrt(dist0_sq);
        hb::math::Vec3 n_eff = (dist0 > 1e-5f) ? (diff0 * (1.0f / dist0)) : tri.normal;
        if (n_eff.dot(tri.normal) < 0.0f && dist0 <= 1e-5f) {
            n_eff = -tri.normal;
        }
        const float pen = (1.0f - dist0) * radius;
        // Resolve deeper penetration first when multiple faces overlap at t = 0.
        if (!best.hit || best.toi > 0.0f || pen > best.penetration) {
            best.hit = true;
            best.toi = 0.0f;
            best.normal = n_eff;
            best.contact_point = cp0 * radius;
            best.penetration = pen;
            best.triangle_index = tri_idx;
            best.geom_index = tri.geom_index;
            best.trigger = tri.trigger;
            best.param_time = tri.param_time;
            best.param_vec = tri.param_vec;
        }
        return;
    }

    const float vel_len_sq = vel.length_sq();
    if (vel_len_sq <= 1e-12f) {
        return;
    }

    // 2. Plane sweep (double-sided: orient plane normal toward p0).
    float signed_dist = (p0 - a).dot(tri.normal);
    hb::math::Vec3 plane_n = tri.normal;
    if (signed_dist < 0.0f) {
        signed_dist = -signed_dist;
        plane_n = -plane_n;
    }

    const float n_dot_v = plane_n.dot(vel);
    // Velocity gate: if sphere is outside plane (> 1) and moving away/parallel, cannot hit.
    if (signed_dist > 1.0f && n_dot_v >= -1e-7f) {
        return;
    }

    float t0 = 0.0f;
    float t1 = 1.0f;
    bool embedded_in_plane = false;

    if (std::abs(n_dot_v) <= 1e-7f) {
        if (signed_dist > 1.0f) {
            return;
        }
        embedded_in_plane = true;
    } else {
        t0 = (1.0f - signed_dist) / n_dot_v;
        t1 = (-1.0f - signed_dist) / n_dot_v;
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        if (t0 > best.toi || t1 < 0.0f) {
            return;
        }
        t0 = std::clamp(t0, 0.0f, 1.0f);
        t1 = std::clamp(t1, 0.0f, 1.0f);
    }

    bool found = false;
    float best_t = best.toi;
    hb::math::Vec3 hit_pt_norm{};
    hb::math::Vec3 hit_normal = plane_n;

    // 3. Interior face hit.
    if (!embedded_in_plane && t0 < best_t) {
        const hb::math::Vec3 plane_hit = (p0 - plane_n) + vel * t0;
        if (point_in_triangle(plane_hit, a, b, c)) {
            found = true;
            best_t = t0;
            hit_pt_norm = plane_hit;
            hit_normal = plane_n;
        }
    }

    // 4. Swept sphere vs 3 vertices (if not already hit inside interior at smaller t).
    if (!found) {
        const hb::math::Vec3 verts[3] = {a, b, c};
        for (int i = 0; i < 3; ++i) {
            const hb::math::Vec3 base_to_v = p0 - verts[i];
            const float qa = vel_len_sq;
            const float qb = 2.0f * vel.dot(base_to_v);
            const float qc = base_to_v.length_sq() - 1.0f;
            float root = 0.0f;
            if (lowest_quadratic_root(qa, qb, qc, best_t, root)) {
                const hb::math::Vec3 center_at_t = p0 + vel * root;
                const hb::math::Vec3 n = (center_at_t - verts[i]).normalized(plane_n);
                if (vel.dot(n) <= 0.0f) {
                    found = true;
                    best_t = root;
                    hit_pt_norm = verts[i];
                    hit_normal = n;
                }
            }
        }

        // 5. Swept sphere vs 3 edges.
        const hb::math::Vec3 edge_start[3] = {a, b, c};
        const hb::math::Vec3 edge_end[3] = {b, c, a};
        for (int i = 0; i < 3; ++i) {
            const hb::math::Vec3 edge = edge_end[i] - edge_start[i];
            const hb::math::Vec3 base_to_v = edge_start[i] - p0;
            const float edge_len_sq = edge.length_sq();
            if (edge_len_sq <= 1e-10f) {
                continue;
            }
            const float edge_dot_v = edge.dot(vel);
            const float edge_dot_b = edge.dot(base_to_v);

            const float qa = edge_len_sq * (-vel_len_sq) + edge_dot_v * edge_dot_v;
            const float qb = edge_len_sq * (2.0f * vel.dot(base_to_v)) - 2.0f * edge_dot_v * edge_dot_b;
            const float qc = edge_len_sq * (1.0f - base_to_v.length_sq()) + edge_dot_b * edge_dot_b;

            float root = 0.0f;
            // Flip signs so leading coefficient is positive (-qa >= 0).
            if (lowest_quadratic_root(-qa, -qb, -qc, best_t, root)) {
                const float f = (edge_dot_v * root - edge_dot_b) / edge_len_sq;
                if (f >= 0.0f && f <= 1.0f) {
                    const hb::math::Vec3 pt = edge_start[i] + edge * f;
                    const hb::math::Vec3 center_at_t = p0 + vel * root;
                    const hb::math::Vec3 n = (center_at_t - pt).normalized(plane_n);
                    if (vel.dot(n) <= 0.0f) {
                        found = true;
                        best_t = root;
                        hit_pt_norm = pt;
                        hit_normal = n;
                    }
                }
            }
        }
    }

    if (found && (!best.hit || best_t < best.toi)) {
        best.hit = true;
        best.toi = best_t;
        best.normal = hit_normal;
        best.contact_point = hit_pt_norm * radius;
        best.penetration = 0.0f;
        best.triangle_index = tri_idx;
        best.geom_index = tri.geom_index;
        best.trigger = tri.trigger;
        best.param_time = tri.param_time;
        best.param_vec = tri.param_vec;
    }
}

}  // namespace

TriggerKind CollisionWorld::classify_trigger_name(const std::string& name,
                                                  int32_t* out_time,
                                                  hb::math::Vec3* out_vec) {
    if (out_time != nullptr) {
        *out_time = 0;
    }
    if (out_vec != nullptr) {
        *out_vec = {};
    }

    const std::string upper = to_upper_trimmed(name);
    if (upper.size() < 2 || upper[1] != ':') {
        return TriggerKind::None;
    }

    if (starts_with(upper, "N:")) {
        if (starts_with(upper, "N:GOAL")) {
            return TriggerKind::Goal;
        }
        if (starts_with(upper, "N:WATER")) {
            return TriggerKind::Water;
        }
        if (starts_with(upper, "N:TARPIT")) {
            return TriggerKind::Tarpit;
        }
        if (starts_with(upper, "N:NOCONTROL")) {
            return TriggerKind::NoControl;
        }
        if (starts_with(upper, "N:BUMPER")) {
            return TriggerKind::Bumper;
        }
        if (starts_with(upper, "N:ICE")) {
            return TriggerKind::Ice;
        }
        return TriggerKind::None;
    }

    if (starts_with(upper, "E:")) {
        if (starts_with(upper, "E:NODIZZY")) {
            if (out_time != nullptr) {
                if (const auto val = extract_xml_tag(upper, "TIME")) {
                    *out_time = static_cast<int32_t>(std::atoi(val->c_str()));
                }
            }
            return TriggerKind::NoDizzy;
        }
        if (starts_with(upper, "E:LIMIT")) {
            return TriggerKind::Limit;
        }
        if (starts_with(upper, "E:JUMP")) {
            return TriggerKind::Jump;
        }
        if (starts_with(upper, "E:DROPIN")) {
            return TriggerKind::DropIn;
        }
        if (starts_with(upper, "E:POPOUT")) {
            return TriggerKind::PopOut;
        }
        if (starts_with(upper, "E:PIPEBONK")) {
            return TriggerKind::PipeBonk;
        }
        if (starts_with(upper, "E:SHRINK")) {
            return TriggerKind::Shrink;
        }
        if (starts_with(upper, "E:GROW")) {
            return TriggerKind::Grow;
        }
        if (starts_with(upper, "E:SWALLOW")) {
            return TriggerKind::Swallow;
        }
        if (starts_with(upper, "E:TRAJECTORY")) {
            if (out_vec != nullptr) {
                if (const auto vx = extract_xml_tag(upper, "X")) {
                    out_vec->x = std::strtof(vx->c_str(), nullptr);
                }
                if (const auto vy = extract_xml_tag(upper, "Y")) {
                    out_vec->y = std::strtof(vy->c_str(), nullptr);
                }
                if (const auto vz = extract_xml_tag(upper, "Z")) {
                    out_vec->z = std::strtof(vz->c_str(), nullptr);
                }
            }
            return TriggerKind::Trajectory;
        }
        if (starts_with(upper, "E:BREAK")) {
            return TriggerKind::Break;
        }
        if (starts_with(upper, "E:SAFESWITCH")) {
            return TriggerKind::SafeSwitch;
        }
        if (starts_with(upper, "E:ACTION")) {
            return TriggerKind::Action;
        }
        return TriggerKind::GenericEvent;
    }

    return TriggerKind::None;
}

void CollisionWorld::clear() {
    solid_triangles_.clear();
    trigger_triangles_.clear();
    nodes_.clear();
    geom_names_.clear();
    start_points_.clear();
    safespots_.clear();
    world_bounds_ = {};
    visited_stamp_.clear();
    current_stamp_ = 0;
}

void CollisionWorld::build_from_meshworld(const hb::core::MeshWorld& world) {
    clear();

    geom_names_.reserve(world.geoms.size());
    for (const auto& g : world.geoms) {
        geom_names_.push_back(g.name);
    }

    // Collect START* and SAFESPOT* markers from Section 1 ref_points.
    for (const auto& rp : world.ref_points) {
        const std::string upper = to_upper_trimmed(rp.name);
        if (starts_with(upper, "START")) {
            start_points_.push_back({upper, hb::math::Vec3(rp.position)});
        } else if (starts_with(upper, "SAFESPOT")) {
            safespots_.push_back({upper, hb::math::Vec3(rp.position)});
        }
    }

    // Extract collision and trigger triangles from all geoms.
    for (uint32_t gi = 0; gi < world.geoms.size(); ++gi) {
        const auto& geom = world.geoms[gi];
        if (geom.flags.no_collide && !geom.flags.no_render) {
            continue;
        }

        int32_t param_time = 0;
        hb::math::Vec3 param_vec{};
        const TriggerKind trig = classify_trigger_name(geom.name, &param_time, &param_vec);
        const bool is_trigger_only = geom.flags.no_render;  // E: prefix

        const size_t tri_count = geom.indices.size() / 3;
        for (size_t t = 0; t < tri_count; ++t) {
            const uint32_t i0 = geom.indices[t * 3 + 0];
            const uint32_t i1 = geom.indices[t * 3 + 1];
            const uint32_t i2 = geom.indices[t * 3 + 2];
            if (i0 >= world.vertices.size() || i1 >= world.vertices.size() ||
                i2 >= world.vertices.size()) {
                continue;
            }

            const auto& mv0 = world.vertices[i0];
            const auto& mv1 = world.vertices[i1];
            const auto& mv2 = world.vertices[i2];
            const hb::math::Vec3 v0{mv0.x, mv0.y, mv0.z};
            const hb::math::Vec3 v1{mv1.x, mv1.y, mv1.z};
            const hb::math::Vec3 v2{mv2.x, mv2.y, mv2.z};

            const hb::math::Vec3 cross_n = (v1 - v0).cross(v2 - v0);
            const float area2 = cross_n.length();
            if (area2 <= 1e-6f) {
                continue;  // Degenerate triangle
            }

            CollisionTriangle tri;
            tri.v0 = v0;
            tri.v1 = v1;
            tri.v2 = v2;
            tri.normal = cross_n * (1.0f / area2);
            tri.bounds = hb::math::AABB::from_triangle(v0, v1, v2);
            tri.geom_index = gi;
            tri.trigger = trig;
            tri.is_trigger_only = is_trigger_only;
            tri.param_time = param_time;
            tri.param_vec = param_vec;

            if (is_trigger_only) {
                trigger_triangles_.push_back(tri);
            } else {
                solid_triangles_.push_back(tri);
                if (trig != TriggerKind::None) {
                    // N: interactive geometry is both solid and queryable as a trigger surface.
                    trigger_triangles_.push_back(tri);
                }
            }
        }
    }

    rebuild_octree();
}

void CollisionWorld::build_from_triangles(std::vector<CollisionTriangle> triangles,
                                          std::vector<Safespot> safespots) {
    clear();
    safespots_ = std::move(safespots);
    for (auto& tri : triangles) {
        const hb::math::Vec3 cross_n = (tri.v1 - tri.v0).cross(tri.v2 - tri.v0);
        const float area2 = cross_n.length();
        if (area2 <= 1e-6f) {
            continue;
        }
        tri.normal = cross_n * (1.0f / area2);
        tri.bounds = hb::math::AABB::from_triangle(tri.v0, tri.v1, tri.v2);
        if (tri.is_trigger_only) {
            trigger_triangles_.push_back(tri);
        } else {
            solid_triangles_.push_back(tri);
            if (tri.trigger != TriggerKind::None) {
                trigger_triangles_.push_back(tri);
            }
        }
    }
    rebuild_octree();
}

void CollisionWorld::rebuild_octree() {
    nodes_.clear();
    visited_stamp_.assign(solid_triangles_.size(), 0);
    current_stamp_ = 0;

    if (solid_triangles_.empty()) {
        world_bounds_ = {};
        return;
    }

    world_bounds_ = solid_triangles_.front().bounds;
    std::vector<uint32_t> all_indices;
    all_indices.reserve(solid_triangles_.size());
    for (uint32_t i = 0; i < solid_triangles_.size(); ++i) {
        world_bounds_.min = hb::math::Vec3::min(world_bounds_.min, solid_triangles_[i].bounds.min);
        world_bounds_.max = hb::math::Vec3::max(world_bounds_.max, solid_triangles_[i].bounds.max);
        all_indices.push_back(i);
    }

    // Slight padding so boundary triangles sit comfortably inside the root.
    const hb::math::Vec3 pad{1.0f, 1.0f, 1.0f};
    const hb::math::AABB root_bounds{world_bounds_.min - pad, world_bounds_.max + pad};
    (void)build_node_recursive(root_bounds, all_indices, 0);
}

int32_t CollisionWorld::build_node_recursive(const hb::math::AABB& bounds,
                                             const std::vector<uint32_t>& indices,
                                             int depth) {
    const int32_t node_idx = static_cast<int32_t>(nodes_.size());
    nodes_.push_back(SpatialNode{});
    nodes_[static_cast<size_t>(node_idx)].bounds = bounds;

    const hb::math::Vec3 size = bounds.max - bounds.min;
    const float max_axis = std::max({size.x, size.y, size.z});

    if (depth >= kMaxOctreeDepth || indices.size() <= kMaxLeafTriangles || max_axis <= kMinLeafSize) {
        nodes_[static_cast<size_t>(node_idx)].is_leaf = true;
        nodes_[static_cast<size_t>(node_idx)].tri_indices = indices;
        return node_idx;
    }

    const hb::math::Vec3 center = bounds.center();
    std::vector<uint32_t> child_tris[8];
    hb::math::AABB child_bounds[8];
    size_t total_assigned = 0;

    for (int oct = 0; oct < 8; ++oct) {
        hb::math::Vec3 cmin{
            (oct & 1) ? center.x : bounds.min.x,
            (oct & 2) ? center.y : bounds.min.y,
            (oct & 4) ? center.z : bounds.min.z,
        };
        hb::math::Vec3 cmax{
            (oct & 1) ? bounds.max.x : center.x,
            (oct & 2) ? bounds.max.y : center.y,
            (oct & 4) ? bounds.max.z : center.z,
        };
        child_bounds[oct] = {cmin, cmax};
        for (uint32_t idx : indices) {
            if (solid_triangles_[idx].bounds.overlaps(child_bounds[oct])) {
                child_tris[oct].push_back(idx);
            }
        }
        total_assigned += child_tris[oct].size();
    }

    // Stop splitting if triangles span almost every octant (prevents pathological blowup).
    if (total_assigned > indices.size() * 4) {
        nodes_[static_cast<size_t>(node_idx)].is_leaf = true;
        nodes_[static_cast<size_t>(node_idx)].tri_indices = indices;
        return node_idx;
    }

    nodes_[static_cast<size_t>(node_idx)].is_leaf = false;
    for (int oct = 0; oct < 8; ++oct) {
        if (!child_tris[oct].empty()) {
            const int32_t child_idx = build_node_recursive(child_bounds[oct], child_tris[oct], depth + 1);
            nodes_[static_cast<size_t>(node_idx)].children[oct] = child_idx;
        }
    }
    return node_idx;
}

void CollisionWorld::query_octree_aabb(int32_t node_idx,
                                       const hb::math::AABB& query,
                                       std::vector<uint32_t>& out_indices) const {
    if (node_idx < 0 || static_cast<size_t>(node_idx) >= nodes_.size()) {
        return;
    }
    const SpatialNode& node = nodes_[static_cast<size_t>(node_idx)];
    if (!node.bounds.overlaps(query)) {
        return;
    }
    if (node.is_leaf) {
        for (uint32_t tri_idx : node.tri_indices) {
            if (visited_stamp_[tri_idx] != current_stamp_) {
                visited_stamp_[tri_idx] = current_stamp_;
                if (solid_triangles_[tri_idx].bounds.overlaps(query)) {
                    out_indices.push_back(tri_idx);
                }
            }
        }
        return;
    }
    for (int oct = 0; oct < 8; ++oct) {
        if (node.children[oct] >= 0) {
            query_octree_aabb(node.children[oct], query, out_indices);
        }
    }
}

void CollisionWorld::query_octree_ray(int32_t node_idx,
                                      const hb::math::Vec3& origin,
                                      const hb::math::Vec3& inv_dir,
                                      float max_dist,
                                      std::vector<uint32_t>& out_indices) const {
    if (node_idx < 0 || static_cast<size_t>(node_idx) >= nodes_.size()) {
        return;
    }
    const SpatialNode& node = nodes_[static_cast<size_t>(node_idx)];
    if (!ray_intersects_aabb(origin, inv_dir, node.bounds, max_dist)) {
        return;
    }
    if (node.is_leaf) {
        for (uint32_t tri_idx : node.tri_indices) {
            if (visited_stamp_[tri_idx] != current_stamp_) {
                visited_stamp_[tri_idx] = current_stamp_;
                if (ray_intersects_aabb(origin, inv_dir, solid_triangles_[tri_idx].bounds, max_dist)) {
                    out_indices.push_back(tri_idx);
                }
            }
        }
        return;
    }
    for (int oct = 0; oct < 8; ++oct) {
        if (node.children[oct] >= 0) {
            query_octree_ray(node.children[oct], origin, inv_dir, max_dist, out_indices);
        }
    }
}

SweepHit CollisionWorld::sweep_sphere(const hb::math::Vec3& origin,
                                      const hb::math::Vec3& displacement,
                                      float radius) const {
    SweepHit best;
    if (nodes_.empty() || radius <= 1e-4f) {
        return best;
    }

    const hb::math::AABB query = hb::math::AABB::from_swept_sphere(
        origin, origin + displacement, radius, 0.05f);

    if (++current_stamp_ == 0) {
        std::fill(visited_stamp_.begin(), visited_stamp_.end(), 0);
        current_stamp_ = 1;
    }
    scratch_candidates_.clear();
    query_octree_aabb(0, query, scratch_candidates_);

    const float inv_r = 1.0f / radius;
    const hb::math::Vec3 p0_norm = origin * inv_r;
    const hb::math::Vec3 vel_norm = displacement * inv_r;

    for (uint32_t tri_idx : scratch_candidates_) {
        test_swept_unit_sphere_triangle(p0_norm, vel_norm, solid_triangles_[tri_idx],
                                        tri_idx, radius, best);
    }

    return best;
}

std::optional<RaycastHit> CollisionWorld::raycast(const hb::math::Vec3& origin,
                                                  const hb::math::Vec3& direction,
                                                  float max_distance,
                                                  bool include_triggers) const {
    const hb::math::Vec3 dir = direction.normalized();
    if (dir.length_sq() <= 1e-6f || max_distance <= 0.0f) {
        return std::nullopt;
    }

    const hb::math::Vec3 inv_dir{
        (std::abs(dir.x) > 1e-8f) ? (1.0f / dir.x) : 1e30f,
        (std::abs(dir.y) > 1e-8f) ? (1.0f / dir.y) : 1e30f,
        (std::abs(dir.z) > 1e-8f) ? (1.0f / dir.z) : 1e30f,
    };

    bool found = false;
    RaycastHit best;
    best.distance = max_distance;

    if (!nodes_.empty()) {
        if (++current_stamp_ == 0) {
            std::fill(visited_stamp_.begin(), visited_stamp_.end(), 0);
            current_stamp_ = 1;
        }
        scratch_candidates_.clear();
        query_octree_ray(0, origin, inv_dir, max_distance, scratch_candidates_);

        for (uint32_t tri_idx : scratch_candidates_) {
            const auto& tri = solid_triangles_[tri_idx];
            float t = 0.0f;
            if (ray_intersects_triangle(origin, dir, tri, best.distance, t)) {
                found = true;
                best.distance = t;
                best.point = origin + dir * t;
                best.normal = (tri.normal.dot(dir) <= 0.0f) ? tri.normal : -tri.normal;
                best.triangle_index = tri_idx;
                best.geom_index = tri.geom_index;
                best.trigger = tri.trigger;
            }
        }
    }

    if (include_triggers) {
        for (uint32_t i = 0; i < trigger_triangles_.size(); ++i) {
            const auto& tri = trigger_triangles_[i];
            if (!tri.is_trigger_only) {
                continue;  // Already tested as solid
            }
            if (!ray_intersects_aabb(origin, inv_dir, tri.bounds, best.distance)) {
                continue;
            }
            float t = 0.0f;
            if (ray_intersects_triangle(origin, dir, tri, best.distance, t)) {
                found = true;
                best.distance = t;
                best.point = origin + dir * t;
                best.normal = (tri.normal.dot(dir) <= 0.0f) ? tri.normal : -tri.normal;
                best.triangle_index = i;
                best.geom_index = tri.geom_index;
                best.trigger = tri.trigger;
            }
        }
    }

    if (!found) {
        return std::nullopt;
    }
    return best;
}

std::vector<TriggerOverlap> CollisionWorld::query_triggers(const hb::math::Vec3& center,
                                                           float radius) const {
    std::vector<TriggerOverlap> overlaps;
    if (trigger_triangles_.empty() || radius <= 0.0f) {
        return overlaps;
    }

    const hb::math::Vec3 pad{radius + 0.05f, radius + 0.05f, radius + 0.05f};
    const hb::math::AABB query{center - pad, center + pad};
    const float r_sq = (radius + 0.05f) * (radius + 0.05f);

    for (const auto& tri : trigger_triangles_) {
        if (!tri.bounds.overlaps(query)) {
            continue;
        }
        const hb::math::Vec3 cp = closest_point_on_triangle(center, tri.v0, tri.v1, tri.v2);
        const hb::math::Vec3 diff = center - cp;
        if (diff.length_sq() <= r_sq) {
            // Deduplicate per geom_index in the same query.
            const bool dup = std::any_of(overlaps.begin(), overlaps.end(),
                                         [&](const TriggerOverlap& o) {
                                             return o.geom_index == tri.geom_index;
                                         });
            if (!dup) {
                TriggerOverlap ov;
                ov.kind = tri.trigger;
                ov.geom_index = tri.geom_index;
                ov.geom_name = geom_name(tri.geom_index);
                ov.contact_point = cp;
                ov.normal = diff.normalized(tri.normal);
                ov.param_time = tri.param_time;
                ov.param_vec = tri.param_vec;
                overlaps.push_back(std::move(ov));
            }
        }
    }
    return overlaps;
}

std::optional<hb::math::Vec3> CollisionWorld::find_spawn_position(
    float ball_radius,
    const hb::math::Vec3& gravity_dir,
    const std::string& preferred_start) const {
    if (start_points_.empty()) {
        return std::nullopt;
    }

    const std::string pref_upper = to_upper_trimmed(preferred_start);
    const Safespot* chosen = nullptr;
    for (const auto& sp : start_points_) {
        if (sp.name == pref_upper) {
            chosen = &sp;
            break;
        }
    }
    if (chosen == nullptr) {
        chosen = &start_points_.front();
    }

    const hb::math::Vec3 gdir = gravity_dir.normalized({0.0f, -1.0f, 0.0f});
    const hb::math::Vec3 up = -gdir;

    // Probe downward from slightly above the START marker so we land cleanly on the track
    // even when START lies flush with or slightly above the floor (07-REIMPL-LESSONS.md §5).
    const hb::math::Vec3 probe_origin = chosen->position + up * (ball_radius * 2.5f);
    if (const auto hit = raycast(probe_origin, gdir, 600.0f, false)) {
        return hit->point + up * (ball_radius + 0.5f);
    }

    return chosen->position + up * (ball_radius + 0.5f);
}

std::optional<hb::math::Vec3> CollisionWorld::find_closest_safespot(
    const hb::math::Vec3& lgp,
    float ball_radius) const {
    if (safespots_.empty()) {
        return std::nullopt;
    }

    const float min_y = lgp.y - (ball_radius + 2.0f);
    float best_dist_sq = std::numeric_limits<float>::max();
    const Safespot* best = nullptr;

    for (const auto& sp : safespots_) {
        if (sp.position.y <= min_y) {
            continue;  // Ball_FindClosestRespawnPoint height gate (0x00405190)
        }
        const float d2 = (sp.position - lgp).length_sq();
        if (d2 < best_dist_sq) {
            best_dist_sq = d2;
            best = &sp;
        }
    }

    if (best == nullptr) {
        // Fallback: closest safespot regardless of height if LGP fell below all spots.
        for (const auto& sp : safespots_) {
            const float d2 = (sp.position - lgp).length_sq();
            if (d2 < best_dist_sq) {
                best_dist_sq = d2;
                best = &sp;
            }
        }
    }

    if (best == nullptr) {
        return std::nullopt;
    }

    // Probe downward so respawn sits cleanly above floor surface.
    const hb::math::Vec3 probe_origin = best->position + hb::math::Vec3{0.0f, ball_radius * 2.5f, 0.0f};
    if (const auto hit = raycast(probe_origin, {0.0f, -1.0f, 0.0f}, 300.0f, false)) {
        return hit->point + hb::math::Vec3{0.0f, ball_radius + 0.5f, 0.0f};
    }
    return best->position + hb::math::Vec3{0.0f, ball_radius + 0.5f, 0.0f};
}

const std::string& CollisionWorld::geom_name(uint32_t geom_index) const {
    static const std::string kEmpty;
    if (geom_index < geom_names_.size()) {
        return geom_names_[geom_index];
    }
    return kEmpty;
}

}  // namespace hb::physics
