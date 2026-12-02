/// @file
/// @ingroup gfx
/// The renderer's world map uploads: the terrain's sprites, the ground, rivers and roads, the route and cursor, and the
/// fog's clouds.

#include "gfx/internal/renderer_impl.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/profile.hpp"
#include "gfx/camera.hpp"
#include "gfx/cloud_draw.hpp"
#include "gfx/ground.hpp"
#include "gfx/river_draw.hpp"
#include "gfx/road_draw.hpp"
#include "gfx/route_draw.hpp"
#include "gfx/terrain_draw.hpp"

namespace gfx {

core::Rect Renderer::Impl::ViewRect(const Shown& shown) {
    const ClipTransform transform = WorldToClip(shown.view->camera, std::max(shown.width, 1U), std::max(shown.height, 1U));
    return { .min = ClipToWorld(transform, { .x = -1.0F, .y = 1.0F }),
             .max = ClipToWorld(transform, { .x = 1.0F, .y = -1.0F }) };
}

std::expected<std::size_t, core::Error> Renderer::Impl::UploadTerrain(internal::CopyPass& copy, const Shown& shown) {
    PN_PROFILE_ZONE();
    terrainShown = false;
    if (!shown.snapshot->worldMap || worldMap == nullptr || !Holds(shown.snapshot->scene)) {
        return std::size_t{ 0 };
    }
    // The world the camera shows, whole tiles of it: nothing culls ahead, so the map never lags the camera.
    const core::Rect view = ViewRect(shown);
    const f32 zoom = shown.view->camera.zoom;
    const TerrainKey key{ .span = worldMap->TilesIn(view), .zoom = zoom, .version = worldVersion };
    if (terrainUploaded.Holds(key) && terrainLaid == key) {
        terrainShown = true;
        return std::size_t{ 0 };
    }
    DrawTerrain(*worldMap, worldLook, roadCurves, *manifest, view, zoom, terrainDrawing);
    terrainLaid = key;
    const std::expected<std::size_t, core::Error> dropped = terrain.Upload(copy, terrainDrawing.instances);
    if (dropped) {
        terrainUploaded.Recorded(key);
        terrainShown = true;
    }
    return dropped;
}

std::expected<void, core::Error> Renderer::Impl::UploadGround(internal::CopyPass& copy, const Shown& shown) {
    PN_PROFILE_ZONE();
    groundQuad.reset();
    if (!shown.snapshot->worldMap || worldMap == nullptr || !Holds(shown.snapshot->scene)) {
        return {};
    }
    // SetWorld() counts each new map or look, which is all the field and the ribbons are built from.
    const std::expected<void, core::Error> field = ground.Update(copy, *worldMap, worldLook, worldVersion);
    const std::expected<void, core::Error> riversLaid = rivers.Update(copy, worldVersion, [&](std::vector<RibbonVertex>& into) {
        const RibbonShape shape = RibbonShapeOf(*worldMap, worldLook.river);
        // DrawRivers() leaves out whole the rivers past MAX_RIVER_QUADS, and logs it.
        const std::array<u8, 2> water{ { worldLook.ground.shallowKind, worldLook.ground.deepKind } };
        DrawRivers(*worldMap, shape, water, into);
        return RimStart(shape.coreWidth, shape.edgeWidth);
    });
    const std::expected<void, core::Error> roadsLaid = roads.Update(copy, worldVersion, [&](std::vector<RibbonVertex>& into) {
        const RibbonShape shape = RibbonShapeOf(*worldMap, worldLook.road);
        // DrawRoads() leaves out whole the roads past MAX_ROAD_QUADS, and logs it.
        DrawRoads(roadCurves, shape, into);
        return RimStart(shape.coreWidth, shape.edgeWidth);
    });
    groundQuad = GroundQuad(ViewRect(shown), *worldMap);
    const bool paperOnly = shown.view->terrainParts == TerrainParts::PaperOnly;
    // Turning the look's colours linear takes some sixty of core's deterministic powers, so it waits for a new map or look;
    // only the zoom follows the camera.
    const std::pair<u64, bool> uniformsFor{ worldVersion, paperOnly };
    if (groundUniformsFor != uniformsFor) {
        groundUniforms = GroundUniformsOf(*worldMap, worldLook, paperOnly ? GROUND_MODE_PAPER : GROUND_MODE_GROUND);
        veilUniforms = groundUniforms;
        veilUniforms.mode = GROUND_MODE_VEIL;
        cloudShadeUniforms = groundUniforms;
        cloudShadeUniforms.mode = GROUND_MODE_CLOUD_SHADE;
        groundUniformsFor = uniformsFor;
    }
    groundUniforms.zoom = shown.view->camera.zoom;
    veilUniforms.zoom = groundUniforms.zoom;
    cloudShadeUniforms.zoom = groundUniforms.zoom;
    return core::Combine(field, core::Combine(riversLaid, roadsLaid));
}

std::expected<void, core::Error> Renderer::Impl::CreateGround(SDL_GPUDevice* gpu) {
    std::expected<internal::GroundRenderer, core::Error> madeGround =
        internal::GroundRenderer::Create(gpu, internal::SCENE_FORMAT);
    if (!madeGround) {
        return std::unexpected{ std::move(madeGround.error()) };
    }
    ground = std::move(*madeGround);
    std::expected<internal::LineRibbonRenderer, core::Error> madeRivers =
        internal::LineRibbonRenderer::Create(gpu, internal::SCENE_FORMAT, MAX_RIVER_QUADS, "river");
    if (!madeRivers) {
        return std::unexpected{ std::move(madeRivers.error()) };
    }
    rivers = std::move(*madeRivers);
    std::expected<internal::LineRibbonRenderer, core::Error> madeRoads =
        internal::LineRibbonRenderer::Create(gpu, internal::SCENE_FORMAT, MAX_ROAD_QUADS, "road");
    if (!madeRoads) {
        return std::unexpected{ std::move(madeRoads.error()) };
    }
    roads = std::move(*madeRoads);
    return {};
}

internal::Dropped Renderer::Impl::UploadRoute(internal::CopyPass& copy, const Shown& shown) {
    PN_PROFILE_ZONE();
    routeShown = false;
    targetShown = false;
    if (!shown.snapshot->worldMap || worldMap == nullptr || !Holds(shown.snapshot->scene)) {
        return {};
    }
    const CursorKey cursorKey{ .centre = targetTile.transform([](core::Vec2 centre) {
                                  return std::array<u32, 2>{ { std::bit_cast<u32>(centre.x), std::bit_cast<u32>(centre.y) } };
                              }),
                               .world = worldVersion };
    if (!cursorUploaded.Holds(cursorKey)) {
        targetDrawing.instances.clear();
        targetDrawing.batches.clear();
        DrawTargetTile(targetTile, worldLook.route, *manifest, targetDrawing);
        if (!targetDrawing.instances.empty()) {
            // One instance in a buffer of one: it can't overflow, only fail.
            if (std::expected<std::size_t, core::Error> placed = cursor.Upload(copy, targetDrawing.instances); !placed) {
                cursorUploaded.Forget();
                return std::unexpected{ std::move(placed.error()) };
            }
        }
        cursorUploaded.Recorded(cursorKey);
    }
    targetShown = !targetDrawing.instances.empty();
    const RouteKey routeKey{ .sequence = shown.snapshot->sequence, .world = worldVersion };
    if (routeUploaded.Holds(routeKey)) {
        routeShown = !routeDrawing.instances.empty();
        return {};
    }
    routeDrawing.instances.clear();
    routeDrawing.batches.clear();
    DrawRoute(shown.snapshot->route, worldLook.route, *manifest, routeDrawing);
    if (routeDrawing.instances.empty()) {
        routeUploaded.Recorded(routeKey);
        return std::optional{ std::size_t{ 0 } };
    }
    std::expected<std::size_t, core::Error> dropped = route.Upload(copy, routeDrawing.instances);
    if (!dropped) {
        routeUploaded.Forget();
        return std::unexpected{ std::move(dropped.error()) };
    }
    routeUploaded.Recorded(routeKey);
    routeShown = true;
    return std::optional{ *dropped };
}

internal::Dropped Renderer::Impl::UploadClouds(internal::CopyPass& copy, const Shown& shown) {
    PN_PROFILE_ZONE();
    cloudsShown = false;
    const FogFrame& fogFrame = shown.view->fog;
    if (!shown.snapshot->worldMap || worldMap == nullptr || !Holds(shown.snapshot->scene) || fogFrame.columns == 0) {
        return {};
    }
    // The clouds move with the render clock and the camera, and the eased fog pulls them in over newly explored land.
    const f64 seconds = CloudSeconds(shown.snapshot->simulationTick, *shown.view);
    const CloudKey key{ .fog = fogFrame.revision,
                        .fogColumns = fogFrame.columns,
                        .fogRows = fogFrame.rows,
                        .seconds = std::bit_cast<u64>(seconds),
                        .camera = CameraBits(shown.view->camera),
                        .width = shown.width,
                        .height = shown.height,
                        .world = worldVersion };
    if (cloudsUploaded.Holds(key)) {
        cloudsShown = !cloudDrawing.instances.empty();
        return {};
    }
    DrawClouds(fogFrame, worldLook.fog, *manifest, ViewRect(shown), shown.view->camera.zoom, seconds, cloudDrawing);
    if (cloudDrawing.instances.empty()) {
        cloudsUploaded.Recorded(key);
        return std::optional{ std::size_t{ 0 } };
    }
    std::expected<std::size_t, core::Error> dropped = clouds.Upload(copy, cloudDrawing.instances);
    if (!dropped) {
        cloudsUploaded.Forget();
        return std::unexpected{ std::move(dropped.error()) };
    }
    cloudsUploaded.Recorded(key);
    cloudsShown = true;
    return std::optional{ *dropped + cloudDrawing.dropped };
}

} // namespace gfx
