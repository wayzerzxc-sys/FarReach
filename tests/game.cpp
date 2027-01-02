#include "../game/internal.hpp"
#include <Game.hpp>
#include <Particles.hpp>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <windows.h>
using namespace fr;
void expect(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
void testEngineFeatures(const fs::path &temp);
int main(int argc, char **argv) try {
  auto temp =
      fs::temp_directory_path() /
      ("fr-check-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directory(temp);
  testEngineFeatures(temp);
  {
    Project project;
    for (const auto &preset : particlePresets()) {
      ParticleEmitter em;
      expect(applyParticlePreset(em, preset.id), "particle preset");
      auto &obj = project.objects.emplace_back();
      obj.name = preset.id;
      writeParticleEmitter(obj, em);
    }
    writeProject(temp / "particles.frproj", project);
    auto loaded = readProject(temp / "particles.frproj");
    expect(loaded.objects.size() == particlePresets().size(), "particle preset count");
    for (const auto &obj : loaded.objects) {
      ParticleEmitter original, restored;
      expect(applyParticlePreset(original, obj.name) && readParticleEmitter(obj, restored) &&
             restored.proceduralTex == original.proceduralTex &&
             restored.shape == original.shape && restored.rate == original.rate &&
             restored.localOffset == original.localOffset, "particle preset round trip");
    }
  }
  auto script = temp / "test.lua";
  auto write = [&](const char *text) { std::ofstream(script) << text; };
  write("function start() state.n=7 animation.play(world.self,'Walk',true,0) "
        "animation.speed(world.self,2) end function update(dt) "
        "entity.set_position(state.n,0,0) end");
  Object slab;
  slab.name = "slab";
  slab.body = Body::Static;
  slab.size = {20, 1, 20};
  slab.pos.y = -.5f;
  Object cube;
  cube.name = "cube";
  cube.body = Body::Dynamic;
  cube.pos = {3, 4, 0};
  Object controller;
  controller.name = "player";
  controller.body = Body::Character;
  controller.pos.y = 1;
  Object logic;
  logic.name = "logic";
  logic.script = script;
  std::vector<Object> original{slab, cube, controller, logic};
  auto logger = [](auto line) { puts(line.c_str()); };
  {
    auto tps = controller;
    tps.follow = 0;
    tps.script = temp / "scripted-controller.lua";
    std::ofstream(tps.script) << "function start() world.set_player(nil) end "
        "function fixed_update(dt) entity.set_rotation(0,90,0) "
        "entity.move_character(0,0,-2) end "
        "function late_update(dt) local x,y,z=entity.render_position() "
        "camera.set(x,y,z+4,0,0,0) end";
    Game scripted({slab, tps}, {}, logger);
    for (int i = 0; i < 30; ++i)
      scripted.tick(1.f / 60, {});
    auto id = scripted.findByGuid(tps.guid);
    auto pos = scripted.scene().entities.get<Transform>(id).position;
    expect(scripted.playerEntity() == entt::null && pos.x > .8 &&
           std::abs(pos.z) < .01, "Lua start must override default FPS controller");
    for (int fps : {180, 144, 75}) {
      for (int i = 0; i < 30; ++i) {
        double before = scripted.camera().position.x;
        scripted.tick(1.f / fps, {});
        auto &pose = scripted.scene().entities.get<RenderMotion>(id);
        const auto &camera = scripted.camera().position;
        expect(std::abs(camera.x - before - 2.0 / fps) < 1e-5 &&
               glm::length(camera - pose.position - glm::dvec3(0,0,4)) < 1e-6,
               "TPS camera and mesh must move together between physics ticks");
      }
    }
  }
  {
    Object canopy;
    canopy.body = Body::Static;
    canopy.size = {3.85f, .23f, 2.21f};
    canopy.pos.y = 2.955; // 2.84 m clear above the entrance landing
    auto jumper = controller;
    jumper.pos.y = .05;
    jumper.height = 1.75f;
    jumper.width = .26f;
    jumper.jump = 6.4f;
    Game entrance({slab, canopy, jumper}, {}, logger);
    auto id = entrance.playerEntity();
    for (int i = 0; i < 30; ++i)
      entrance.tick(1.f / 60, {});
    double peak = 0;
    for (int i = 0; i < 22; ++i) {
      Actions input;
      input.jump = i == 0;
      entrance.tick(1.f / 60, input);
      auto y = entrance.scene().entities.get<Transform>(id).position.y;
      peak = std::max(peak, y);
      expect(y < 1.1, "Capsule passed through entrance canopy");
    }
    expect(peak > 1.0, "Jump did not reach canopy");
    expect(entrance.scene().entities.get<Transform>(id).position.y < peak - .02,
           "Character hovered after hitting ceiling");
  }
  Game game(original, {}, logger);
  auto cubeId = game.findByGuid(cube.guid);
  auto playerId = game.playerEntity();
  auto logicId = game.findByGuid(logic.guid);
  expect(cubeId != entt::null && playerId != entt::null &&
             logicId != entt::null,
         "Entity GUID lookup");
  expect(game.scene().entities.get<Animator>(logicId).current.clip == "Walk",
         "Lua animator attached");
  auto posOf = [&](entt::entity e) {
    return game.scene().entities.get<Transform>(e).position;
  };
  auto steps = [&](int count, Actions a = {}) {
    for (int i = 0; i < count; i++)
      game.tick(1.f / 60, a);
  };
  steps(120);
  printf("Jolt y %.3f feet %.3f grounded %d Lua %.2f\n", posOf(cubeId).y,
         posOf(playerId).y, int(game.grounded(playerId)), posOf(logicId).x);
  expect(std::abs(posOf(cubeId).y - .5f) < .05f && game.grounded(playerId),
         "Contact failure");
  expect(original[1].pos.y == 4 && posOf(logicId).x == 7,
         "Play isolation or Lua start");
  Actions jump;
  jump.jump = true;
  steps(1, jump);
  Actions move;
  move.move.y = 1;
  steps(12, move);
  expect(posOf(playerId).y > .4f && posOf(playerId).z < -.5f, "Jump and walk");
  write("function on_reload() state.n=state.n+4 end function update(dt) "
        "entity.set_position(state.n,0,0) end");
  steps(18);
  expect(posOf(logicId).x == 11, "Hot reload");
  write("function broken(");
  steps(18);
  expect(posOf(logicId).x == 11, "Compile rollback");
  write(
      "function on_reload() entity.set_position(42,0,0) animation.stop(world.self) error('expected') end");
  steps(18);
  expect(posOf(logicId).x == 11, "Reload rollback");
  expect(game.scene().entities.get<Animator>(logicId).current.clip == "Walk",
         "Animator reload rollback");
  write("function fixed_update(dt) entity.set_position(12,0,0) end");
  steps(18);
  expect(posOf(logicId).x == 12, "Recovery");
  // Verify generational entity handle safety via spawn/destroy.
  write("function on_reload() local a = world.spawn('temp') "
        "state.stale = a world.destroy(a) end "
        "function update(dt) if state.stale then "
        "local b = world.spawn('temp2') "
        "if b == state.stale then error('ID reused') end "
        "state.stale = nil entity.set_position(99,0,0) end end");
  steps(18);
  expect(posOf(logicId).x == 99, "Generational entity ID safety");
  // Verify double precision at large world coordinates (1,000,000 m).
  {
    constexpr double originX = 1000000.0;
    Object farSlab;
    farSlab.body = Body::Static;
    farSlab.size = {20, 1, 20};
    farSlab.pos = {originX, -0.5, 0.0};
    Object farCube;
    farCube.body = Body::Dynamic;
    farCube.pos = {originX, 2.0, 0.0};
    Game farGame({farSlab, farCube}, {}, logger);
    for (int i = 0; i < 120; i++)
      farGame.tick(1.f / 60, {});
    auto fCube = farGame.findByGuid(farCube.guid);
    auto fp = farGame.scene().entities.get<Transform>(fCube).position;
    expect(std::abs(fp.y - 0.5) < 0.05 && std::abs(fp.x - originX) < 0.01,
           "Large coordinate double precision physics");
  }
  // ---- Test the 5 story-game features ----
  {
    auto projDir = temp / "storyproj";
    auto libDir = projDir / "lib";
    auto savesDir = projDir / "Saves" / "test-guid";
    fs::create_directories(libDir);
    auto outsideFile = temp / "secret.lua";
    std::ofstream(outsideFile) << "return { leaked = true }";

    std::ofstream(libDir / "nested.lua") << "return { bonus = 5 }";
    std::ofstream(libDir / "helper.lua")
        << "local n = require('nested')\nreturn { val = 10 + n.bonus }\n";

    // Target scene for world.load_scene
    Project scene2;
    Object marker2;
    marker2.name = "marker2";
    scene2.objects = {marker2};
    writeProject(projDir / "scene2.frproj", scene2);

    auto s1Path = projDir / "s1.lua";
    auto s2Path = projDir / "s2.lua";
    std::ofstream(s1Path) << R"LUA(
local h1 = require("lib/helper")
local h2 = require("lib.helper")
assert(h1 == h2, "require cache mismatch")

function start()
    state.stage = 0
    story.set("flag_bool", true)
    story.set("flag_num", h1.val)
    story.set("flag_str", "hello")
    story.set("temp_del", 123)
    story.set("temp_del", nil)
    assert(story.has("flag_bool") and not story.has("temp_del"))
    assert(story.save() == true, "story.save failed")

    -- Test camera API
    camera.set(1, 2, 3, 90, 10, 15)
    local px, py, pz = camera.position()
    local cp, cy, cr = camera.rotation()
    local fx, fy, fz = camera.forward()
    assert(math.abs(px - 1) < 1e-4 and math.abs(py - 2) < 1e-4 and math.abs(pz - 3) < 1e-4)
    assert(math.abs(cp - 10) < 1e-3 and math.abs(cy - 90) < 1e-3 and math.abs(cr - 15) < 1e-3)
    local flen = math.sqrt(fx*fx + fy*fy + fz*fz)
    assert(math.abs(flen - 1.0) < 1e-4)
    camera.fov(80)
    camera.shake(0.5, 0.1)
    camera.look_at(1, 2, -7)

    -- Test UI API
    ui.crosshair(true, 10, 5, 1, 1, 1, 0.8)
    ui.subtitle("Hello world", "NPC", 0.25)
    ui.prompt("[E] Open")
    ui.text("hp_lbl", 0.05, 0.05, "HP", 20, 1, 1, 1, 1)
    ui.bar("hp_bar", 0.05, 0.1, 0.2, 0.02, 0.75, 0, 1, 0, 1)
    ui.choice("Pick one", {"Alpha", "Beta"})

    -- Test graceful missing audio handling
    assert(audio.play("missing.wav", 0.5) == 0)
    assert(audio.play_3d("missing.wav", 0, 0, 0, 0.5, 10) == 0)
    audio.volume(0.5)
    assert(math.abs(audio.volume() - 0.5) < 1e-4)
    audio.stop(0)
    audio.stop_all()
end

function on_reload()
    local h = require("lib/helper")
    story.set("flag_num", h.val)
end

function on_choice(idx, label)
    story.set("choice_idx", idx)
    story.set("choice_label", label)
end

function update(dt)
    if input.key_pressed("e") then
        story.set("e_pressed", (story.get("e_pressed", 0)) + 1)
    end
    if input.key("e") and input.key_down("e") then
        story.set("e_held", (story.get("e_held", 0)) + 1)
    end
    if input.key_pressed("f") then
        world.load_scene("scene2.frproj")
    end
end
)LUA";

    // Reader script verifies story.* is shared across scripts
    std::ofstream(s2Path) << R"LUA(
function update(dt)
    if story.get("flag_bool") and story.get("flag_num") == 15 and story.get("flag_str") == "hello" then
        entity.set_position(story.get("flag_num"), 0, 0)
    end
    local all = story.all()
    if all.flag_str == "hello" then
        story.set("seen_by_s2", true)
    end
end
)LUA";

    Object o1, o2, pl;
    o1.name = "s1";
    o1.script = s1Path;
    o2.name = "s2";
    o2.script = s2Path;
    pl.name = "player";
    pl.body = Body::Character;
    pl.pos = {0, 1, 0};

    std::vector<std::string> logs;
    auto capLog = [&](std::string s) {
      logs.push_back(s);
      puts(s.c_str());
    };
    Game sg({o1, o2, pl}, {}, capLog, savesDir, true, projDir);
    auto o2Id = sg.findByGuid(o2.guid);

    // Tick 1: s1 sets story, camera, ui, choice; s2 reads shared story
    sg.tick(1.f / 60, {});
    expect(sg.scene().entities.get<Transform>(o2Id).position.x == 15.0,
           "story.* shared across scripts and require() value");
    expect(std::abs(sg.camera().verticalFov - 80.f) < 0.01f, "camera.fov");
    expect(sg.hud().crosshair.enabled, "ui.crosshair");
    expect(sg.hud().prompt == "[E] Open", "ui.prompt");
    expect(sg.hud().texts.contains("hp_lbl"), "ui.text");
    expect(sg.hud().bars.contains("hp_bar"), "ui.bar");
    expect(sg.hud().choice.active && sg.hud().choice.options.size() == 2,
           "ui.choice");

    // Pick choice 2 via keyboard '2'
    Actions pick2;
    int bit2 = keyBit("2");
    expect(bit2 >= 0, "keyBit('2')");
    pick2.keysDown = uint64_t(1) << bit2;
    pick2.keysPressed = uint64_t(1) << bit2;
    sg.tick(1.f / 60, pick2);
    expect(!sg.hud().choice.active, "ui.choice closed after selection");
    expect(std::get<double>(sg.story().at("choice_idx")) == 2.0 &&
               std::get<std::string>(sg.story().at("choice_label")) == "Beta",
           "on_choice callback");

    // Test input.key / key_down / key_pressed edge vs hold
    int bitE = keyBit("e");
    expect(bitE >= 0, "keyBit('e')");
    Actions holdE;
    holdE.keysDown = uint64_t(1) << bitE;
    holdE.keysPressed = uint64_t(1) << bitE;
    sg.tick(1.f / 60, holdE);
    holdE.keysPressed = 0; // held on second frame
    sg.tick(1.f / 60, holdE);
    expect(std::get<double>(sg.story().at("e_pressed")) == 1.0 &&
               std::get<double>(sg.story().at("e_held")) == 2.0,
           "input.key / key_down / key_pressed");

    // Wait out subtitle duration (0.25s)
    for (int i = 0; i < 20; ++i)
      sg.tick(1.f / 60, {});
    expect(sg.hud().subtitle.text.empty(), "ui.subtitle auto-expire");

    // Test require() hot reload when lib/helper.lua changes on disk
    std::ofstream(libDir / "helper.lua")
        << "local n = require('nested')\nreturn { val = 30 + n.bonus }\n";
    for (int i = 0; i < 20; ++i)
      sg.tick(1.f / 60, {});
    expect(std::get<double>(sg.story().at("flag_num")) == 35.0,
           "require() hot reload on module change");

    // Test world.load_scene deferred trigger + story carry-over + invalid path
    int bitF = keyBit("f");
    Actions pressF;
    pressF.keysDown = uint64_t(1) << bitF;
    pressF.keysPressed = uint64_t(1) << bitF;
    sg.tick(1.f / 60, pressF);
    auto nextScene = sg.consumeSceneLoad();
    expect(nextScene == "scene2.frproj", "world.load_scene deferred");
    auto resolvedScene = resolveProjectPath(projDir, projDir, nextScene);
    expect(!resolvedScene.empty(), "resolveProjectPath valid scene");
    expect(resolveProjectPath(projDir, projDir, "../secret.lua").empty(),
           "resolveProjectPath blocks .. escape");
    expect(resolveProjectPath(projDir, projDir, "does_not_exist.frproj").empty(),
           "resolveProjectPath rejects missing");

    // Verify story.json persistence across a brand new Game instance
    auto loadedProj = readProject(resolvedScene);
    Game sg2(std::move(loadedProj.objects), loadedProj.camera, capLog, savesDir,
             false, projDir, sg.story());
    expect(std::get<double>(sg2.story().at("flag_num")) == 35.0,
           "story preserved across scene load");

    // Verify story.load() reads story.json from disk
    auto loaderScript = projDir / "loader.lua";
    std::ofstream(loaderScript)
        << "function start() assert(story.load() == true) "
           "entity.set_position(story.get('flag_num', 0), 0, 0) end";
    Object lo;
    lo.name = "loader";
    lo.script = loaderScript;
    Game sg3({lo}, {}, capLog, savesDir, false, projDir);
    auto loId = sg3.findByGuid(lo.guid);
    expect(sg3.scene().entities.get<Transform>(loId).position.x == 15.0,
           "story.load() from Saves/<GUID>/story.json");

    // Verify exportGame preserves dynamically referenced assets (Lua modules,
    // WAV audio, JSON data, and secondary scenes) WITHOUT regex guessing.
    auto audioDir = projDir / "audio";
    auto scenesDir = projDir / "scenes";
    fs::create_directories(audioDir);
    fs::create_directories(scenesDir);
    // Write a valid minimal PCM16 mono 22050 Hz WAV file (0.05s silence/tone)
    {
      uint32_t sampleRate = 22050, numSamples = 1102;
      uint16_t channels = 1, bits = 16;
      uint32_t byteRate = sampleRate * channels * bits / 8;
      uint16_t blockAlign = channels * bits / 8;
      uint32_t dataSize = numSamples * blockAlign;
      uint32_t riffSize = 36 + dataSize;
      uint32_t fmtSize = 16;
      uint16_t pcmFmt = 1;
      std::ofstream wav(audioDir / "beep.wav", std::ios::binary);
      wav.write("RIFF", 4);
      wav.write(reinterpret_cast<const char *>(&riffSize), 4);
      wav.write("WAVEfmt ", 8);
      wav.write(reinterpret_cast<const char *>(&fmtSize), 4);
      wav.write(reinterpret_cast<const char *>(&pcmFmt), 2);
      wav.write(reinterpret_cast<const char *>(&channels), 2);
      wav.write(reinterpret_cast<const char *>(&sampleRate), 4);
      wav.write(reinterpret_cast<const char *>(&byteRate), 4);
      wav.write(reinterpret_cast<const char *>(&blockAlign), 2);
      wav.write(reinterpret_cast<const char *>(&bits), 2);
      wav.write("data", 4);
      wav.write(reinterpret_cast<const char *>(&dataSize), 4);
      std::vector<int16_t> samples(numSamples, 0);
      wav.write(reinterpret_cast<const char *>(samples.data()), dataSize);
    }
    std::ofstream(projDir / "dialog.json") << R"({"ok":true})";

    // Test real WAV parsing/playback (no invalid/unsupported format errors)
    {
      auto wavTestScript = projDir / "wav_test.lua";
      std::ofstream(wavTestScript) << R"LUA(
function start()
    local p = "audio/" .. "be" .. "ep.wav"
    local h = audio.play(p, 0.25)
    local h3 = audio.play_3d(p, 2, 0, 0, 0.25, 20)
    audio.stop(h)
    audio.stop(h3)
    story.set("wav_ran", true)
end
)LUA";
      Object wo;
      wo.name = "wav";
      wo.script = wavTestScript;
      std::vector<std::string> wlogs;
      Game wg({wo}, {}, [&](std::string m) { wlogs.push_back(m); }, savesDir,
              false, projDir);
      wg.tick(1.f / 60, {});
      expect(std::get<bool>(wg.story().at("wav_ran")), "real WAV script ran");
      for (auto &l : wlogs)
        expect(l.find("Invalid") == std::string::npos &&
                   l.find("Unsupported") == std::string::npos &&
                   l.find("Cannot open") == std::string::npos &&
                   l.find("not found") == std::string::npos,
               "real WAV loaded without format/path error");
    }

    // Real end-to-end exported Game.exe dynamic transition + dynamic require
    auto dynStartScript = projDir / "dyn_start.lua";
    std::ofstream(dynStartScript) << R"LUA(
function start()
    local mod = "hel" .. "per"
    local h = require("lib/" .. mod)
    story.set("dyn_mod", h.val)
    local nextS = "scenes/" .. "chap" .. "2.frproj"
    world.load_scene(nextS)
end
)LUA";
    auto dynScene2Script = projDir / "dyn_s2.lua";
    std::ofstream(dynScene2Script) << R"LUA(
function start()
    local sfx = "audio/" .. "be" .. "ep.wav"
    audio.play(sfx, 0.1)
    story.set("arrived_scene2", true)
    story.set("dyn_sum", (story.get("dyn_mod", 0)) + 7)
    assert(story.save() == true, "story.save in scene2")
end
)LUA";
    Project dynScene2;
    Object ds2;
    ds2.name = "ds2";
    ds2.script = dynScene2Script;
    dynScene2.objects = {ds2};
    writeProject(scenesDir / "chap2.frproj", dynScene2);

    Project ep;
    Object ds1;
    ds1.name = "ds1";
    ds1.script = dynStartScript;
    ep.objects = {ds1};
    auto expDir = projDir / "export_dyn";
    exportGame(fs::absolute(argv[1]), expDir, ep, projDir);
    expect(fs::exists(expDir / "Data" / "lib" / "helper.lua") &&
               fs::exists(expDir / "Data" / "lib" / "nested.lua") &&
               fs::exists(expDir / "Data" / "audio" / "beep.wav") &&
               fs::exists(expDir / "Data" / "dialog.json") &&
               fs::exists(expDir / "Data" / "scenes" / "chap2.frproj"),
           "exportGame copies full runtime tree without regex");

    // Actually launch exported Game.exe and verify scene2 executed & persisted
    auto expExe = (expDir / "Game.exe").wstring();
    STARTUPINFOW si2{};
    si2.cb = sizeof(si2);
    PROCESS_INFORMATION pi2{};
    std::wstring cmd2 = L"\"" + expExe + L"\" --smoke";
    expect(CreateProcessW(expExe.c_str(), cmd2.data(), nullptr, nullptr, FALSE,
                          CREATE_NO_WINDOW, nullptr, nullptr, &si2, &pi2),
           "Start exported multi-scene Game.exe");
    WaitForSingleObject(pi2.hProcess, 15000);
    DWORD code2 = 1;
    GetExitCodeProcess(pi2.hProcess, &code2);
    CloseHandle(pi2.hThread);
    CloseHandle(pi2.hProcess);
    expect(code2 == 0, "Exported multi-scene Game.exe exited cleanly");
    auto storyFile = expDir / "Saves" / ep.guid / "story.json";
    expect(fs::exists(storyFile),
           "Exported Game.exe persisted story.json after dynamic load_scene");
    std::ifstream sin(storyFile);
    std::string sjson((std::istreambuf_iterator<char>(sin)), {});
    expect(sjson.find("\"arrived_scene2\"") != std::string::npos &&
               sjson.find("true") != std::string::npos &&
               sjson.find("\"dyn_sum\"") != std::string::npos &&
               sjson.find("42") != std::string::npos,
           "Exported Game.exe transitioned to chap2 and carried dynamic story state");
  }
  Project p;
  p.objects = {logic};
  writeProject(temp / "test.frproj", p);
  auto roundtrip = readProject(temp / "test.frproj");
  expect(roundtrip.objects[0].script == script, "Project serialization");
  exportGame(fs::absolute(argv[1]), temp / "out", roundtrip);
  auto packed = readProject(temp / "out" / "Data.frproj");
  expect(fs::exists(packed.objects[0].script) &&
             packed.objects[0].script != script,
         "Packaged script");
  auto exe = (temp / "out" / "Game.exe").wstring();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe + L"\" --smoke";
  expect(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi),
         "Start exported player");
  WaitForSingleObject(pi.hProcess, 15000);
  DWORD code;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  expect(code == 0, "Standalone player failed");
  // ---- Test Universal Game UI System ----
  {
    auto uiDir = temp / "uiproj";
    fs::create_directories(uiDir / "Fonts");
    fs::create_directories(uiDir / "Images");
    // Dummy asset files to verify exportGame copies UI assets automatically
    std::ofstream(uiDir / "Images" / "btn.png", std::ios::binary) << "PNG";
    std::ofstream(uiDir / "Images" / "bg.jpg", std::ios::binary) << "JPG";
    std::ofstream(uiDir / "Fonts" / "ui.ttf", std::ios::binary) << "TTF";
    std::ofstream(uiDir / "Fonts" / "ui2.otf", std::ios::binary) << "OTF";

    auto uiSaves = uiDir / "Saves" / "ui-test";
    auto uiScript = uiDir / "ui_test.lua";
    std::ofstream(uiScript) << R"LUA(
function start()
    -- Two distinct themes
    ui.register_theme("alpha", {
        reference_resolution = {1280, 720},
        scale_mode = "fit",
        accent = "#FF7538",
        transition = 0,
        button = {
            background = "#191919",
            color = "#FFFFFF",
            radius = 8,
            padding = 12,
            hover = { background = "#333333" },
            pressed = { background = "#FF7538" }
        }
    })
    ui.register_theme("beta", {
        reference_resolution = {1280, 720},
        accent = "#00E5FF",
        transition = 0,
        button = { background = "#0C2238", radius = 2 }
    })
    assert(ui.theme("alpha") == true)
    assert(ui.get_theme() == "alpha")

    ui.style("danger", {
        background = "#BB2222",
        radius = 4
    })

    -- Create all 19 widget types
    ui.panel({
        id = "root",
        anchor = "center",
        pivot = {0.5, 0.5},
        layout = "vertical",
        spacing = 8,
        padding = 16,
        width = 400,
        height = "auto",
        children = {
            { type = "text", id = "t1", text = "Привет мир!" },
            { type = "rich_text", id = "rt1", text = "[b]HP[/b] [color=#FF0000]100[/color]" },
            { type = "image", id = "img1", image = "Images/btn.png", width = 32, height = 32 },
            { type = "button", id = "btn_exit", text = "Выход", style = "danger", width = 240, height = 50,
              on_click = function() story.set("clicked_exit", true) end },
            { type = "image_button", id = "ib1", image = "Images/btn.png", width = 40, height = 40 },
            { type = "slider", id = "sl1", min = 0, max = 100, step = 5, value = 25, width = 200,
              on_change = function(v) story.set("slider_val", v) end },
            { type = "checkbox", id = "cb1", text = "Тени", checked = false,
              on_change = function(v) story.set("cb_val", v) end },
            { type = "toggle", id = "tg1", text = "Звук", checked = true,
              on_change = function(v) story.set("tg_val", v) end },
            { type = "dropdown", id = "dd1", items = {"A", "B", "C"}, selected_index = 1,
              on_change = function(i, lbl) story.set("dd_val", lbl) end },
            { type = "radio", id = "r1", group = "g1", text = "One", checked = true },
            { type = "radio", id = "r2", group = "g1", text = "Two", checked = false },
            { type = "input", id = "inp1", placeholder = "Имя", width = 200,
              on_change = function(s) story.set("inp_val", s) end },
            { type = "progress", id = "pr1", value = 0.5, min = 0, max = 1, width = 200, height = 14 },
            { type = "scroll", id = "sc1", width = 200, height = 60 },
            { type = "list", id = "ls1", items = {"One", "Two"}, selected_index = 1 },
            { type = "tabs", id = "tb1", items = {"Общие", "Графика"}, active_tab = 1 },
            { type = "separator", id = "sep1", width = "100%", height = 2 },
        }
    })
    ui.tooltip({ id = "tip1", target = "btn_exit", text = "Подсказка" })
    ui.modal({ id = "mod1", title = "Пауза", open = false, width = 300 })

    -- Legacy positional ui.text compatibility
    ui.text("legacy_lbl", 0.05, 0.05, "Legacy", 16, 1, 1, 1, 1)

    -- Test animations + pause
    ui.set("btn_exit", { opacity = 1 })
    ui.fade_in("root", 0.2, "out_cubic")
    game.pause()
    assert(game.is_paused() == true)
    game.time_scale(0.5)
    assert(math.abs(game.time_scale() - 0.5) < 1e-4)

    -- Test settings & input APIs
    settings.set("volume", 0.42)
    settings.set("sensitivity", 1.75)
    settings.set("fov", 85)
    settings.set("custom_flag", true)
    settings.set("custom_name", "FarReach")
    input.bind("jump", "f")
    input.cursor_visible(true)
    input.cursor_locked(false)
    assert(settings.save() == true)
    assert(input.get_bind("jump") == "f")
    assert(input.cursor_visible() == true)
    assert(input.cursor_locked() == false)
    assert(math.abs(input.sensitivity() - 1.75) < 1e-4)
    local res = settings.resolutions()
    assert(#res > 0)
end

function update(dt)
    if input.key_pressed("k") then
        game.resume()
    end
end
)LUA";

    auto owner2Script = uiDir / "owner2.lua";
    std::ofstream(owner2Script) << R"LUA(
function start()
    ui.button({ id = "other_btn", text = "Другой", x = 10, y = 10, width = 100, height = 40 })
end
)LUA";

    Object u1, u2, dynBox;
    u1.name = "ui_main";
    u1.script = uiScript;
    u2.name = "ui_other";
    u2.script = owner2Script;
    dynBox.name = "dyn_box";
    dynBox.body = Body::Dynamic;
    dynBox.pos = {0, 5, 0};

    Game ug({u1, u2, dynBox}, {}, logger, uiSaves, true, uiDir);
    auto boxId = ug.findByGuid(dynBox.guid);
    auto u2Id = ug.findByGuid(u2.guid);

    // Tick while paused: UI animation runs, dynamic body MUST stay frozen at y=5!
    UIInputFrame frame;
    frame.vx = 0; frame.vy = 0; frame.vw = 1280; frame.vh = 720;
    frame.interactive = true;
    for (int i = 0; i < 15; ++i) {
      ug.ui().update(1.f / 60, frame);
      ug.tick(1.f / 60, {});
    }
    expect(ug.isPaused(), "game.pause() active");
    expect(std::abs(ug.scene().entities.get<Transform>(boxId).position.y - 5.0) < 1e-4,
           "Physics frozen while paused");
    expect(ug.ui().find("btn_exit") != nullptr && ug.ui().find("mod1") != nullptr,
           "All widgets created");
    expect(ug.hud().texts.contains("legacy_lbl"),
           "Legacy positional ui.text still works");

    // Verify style cascade priority: theme -> named style "danger" (#BB2222, radius 4)
    auto *btn = ug.ui().find("btn_exit");
    expect(btn && std::abs(btn->resolved.background.r - (0xBB / 255.f)) < 0.02f &&
               std::abs(btn->resolved.radius.tl - 4.f) < 0.1f,
           "Style cascade priority (named style overrides theme)");

    // Verify fade_in animation actually progressed while paused!
    auto *rootW = ug.ui().find("root");
    expect(rootW && rootW->animOpacity > 0.9f,
           "UI animation progressed while game is paused");

    // Simulate click on btn_exit
    UIInputFrame clickIn = frame;
    clickIn.mouseX = btn->rect.x + btn->rect.w * 0.5f;
    clickIn.mouseY = btn->rect.y + btn->rect.h * 0.5f;
    clickIn.mouseDown = true;
    clickIn.mouseClicked = true;
    ug.ui().update(1.f / 60, clickIn);
    clickIn.mouseDown = false;
    clickIn.mouseClicked = false;
    clickIn.mouseReleased = true;
    ug.ui().update(1.f / 60, clickIn);
    ug.tick(1.f / 60, {});
    expect(ug.story().contains("clicked_exit") &&
               std::get<bool>(ug.story().at("clicked_exit")),
           "on_click fired even while paused");

    // Verify runtime theme switching
    expect(ug.ui().switchTheme("beta"), "Switch theme to beta");
    ug.ui().update(1.f / 60, frame);
    expect(ug.ui().theme().name == "beta", "Active theme is beta");

    // Verify settings roundtrip from disk
    GameSettings loadedSet;
    expect(loadSettingsFile(uiSaves, loadedSet, logger), "settings.json loaded");
    expect(std::abs(loadedSet.volume - 0.42f) < 0.01f &&
               std::abs(loadedSet.sensitivity - 1.75f) < 0.01f &&
               std::abs(loadedSet.fov - 85.f) < 0.1f &&
               loadedSet.customBools["custom_flag"] &&
               loadedSet.customStrings["custom_name"] == "FarReach" &&
               loadedSet.bindings["jump"] == "f",
           "settings.json values roundtrip");

    // Verify multi-script cleanup: destroying u2 removes only u2's widgets!
    expect(ug.ui().find("other_btn") != nullptr, "owner2 widget exists");
    ug.ui().clearByOwner(u2Id);
    expect(ug.ui().find("other_btn") == nullptr &&
               ug.ui().find("btn_exit") != nullptr,
           "Owner-scoped widget cleanup preserves other scripts' UI");

    // Verify exportGame includes UI images & fonts automatically
    Project uiProj;
    uiProj.objects = {u1};
    auto uiExp = uiDir / "export_ui";
    exportGame(fs::absolute(argv[1]), uiExp, uiProj, uiDir);
    expect(fs::exists(uiExp / "Data" / "Images" / "btn.png") &&
               fs::exists(uiExp / "Data" / "Images" / "bg.jpg") &&
               fs::exists(uiExp / "Data" / "Fonts" / "ui.ttf") &&
               fs::exists(uiExp / "Data" / "Fonts" / "ui2.otf"),
           "exportGame bundles PNG/JPG/TTF/OTF UI assets automatically");
  }
  // ---- Test Root Motion + Jolt CharacterVirtual collisions + Lua IK API + .frproj roundtrip ----
  {
    auto rmDir = temp / "rm_ik_test";
    fs::create_directories(rmDir);
    auto rmScript = rmDir / "hero.lua";
    std::ofstream(rmScript) << R"LUA(
function start()
    state.events = 0
    state.moved = false
    animation.play(world.self, "Walk", true, 0)
    animation.root_motion(world.self, {
        enabled = true,
        mode = "character",
        bone = "Root",
        x = true, y = false, z = true,
        rotation = false,
        weight = 1.0
    })
    animation.auto_map(world.self)
    animation.add_event(world.self, "Walk", 0.5, "step", "L")
    animation.socket(world.self, "hand", "RightHand", 0, 0.1, 0)
    ik.two_bone(world.self, {
        id = "right_arm",
        root = "RightArm", mid = "RightForeArm", tip = "RightHand",
        target = {0.4, 1.3, -0.3}, pole = {0, 0, 1}, weight = 1.0, smoothing = 0
    })
    ik.look_at(world.self, {
        id = "head",
        bones = {"Neck", "Head"},
        target = {0, 1.7, -5}, max_yaw = 60, max_pitch = 45, weight = 1.0, smoothing = 0
    })
    ik.foot_placement(world.self, {
        enabled = true,
        ray_length = 1.2, foot_offset = 0.08, smoothing = 0
    })
    local bones = animation.bones(world.self)
    local clips = animation.clips(world.self)
    assert(#bones >= 10 and #clips == 1, "bones/clips API")
end
function on_animation_event(name, clip, t, payload)
    if name == "step" and payload == "L" then state.events = state.events + 1 end
end
function update(dt)
    local dx, dy, dz, dyaw = animation.root_delta(world.self)
    local vx, vy, vz = animation.root_velocity(world.self)
    if math.abs(dz) > 1e-4 or math.abs(vz) > 1e-3 then state.moved = true end
    local sx, sy, sz = animation.socket_transform(world.self, "hand")
    assert(sx and sy and sz, "socket transform valid")
    local bx, by, bz = animation.bone_position(world.self, "RightHand")
    assert(bx and by and bz, "bone_position valid")
    if state.events >= 1 then story.set("rm_event", true) end
    if state.moved then story.set("rm_moved", true) end
end
)LUA";

    auto makeSkin = []() {
      auto rig = std::make_shared<Rig>();
      auto add = [&](const char *n, int p, glm::vec3 pos) {
        int i = int(rig->nodes.size());
        Rig::Node node;
        node.name = n;
        node.parent = p;
        node.rest.translation = pos;
        rig->nodes.push_back(std::move(node));
        rig->order.push_back(i);
        return i;
      };
      int root = add("Root", -1, {0, 0, 0});
      int hips = add("Hips", root, {0, 1.0f, 0});
      int spine = add("Spine", hips, {0, 0.25f, 0});
      int neck = add("Neck", spine, {0, 0.35f, 0});
      add("Head", neck, {0, 0.15f, 0});
      int arm = add("RightArm", spine, {0.2f, 0.2f, 0});
      int fore = add("RightForeArm", arm, {0.3f, 0, 0});
      add("RightHand", fore, {0.3f, 0, 0});
      int lUp = add("LeftUpLeg", hips, {-0.1f, 0, 0});
      int lLow = add("LeftLeg", lUp, {0, -0.45f, 0});
      add("LeftFoot", lLow, {0, -0.45f, 0});
      int rUp = add("RightUpLeg", hips, {0.1f, 0, 0});
      int rLow = add("RightLeg", rUp, {0, -0.45f, 0});
      add("RightFoot", rLow, {0, -0.45f, 0});

      Rig::Clip walk;
      walk.name = "Walk";
      walk.length = 1.0f;
      Rig::Track wt;
      wt.path = Rig::Track::Translation;
      wt.mode = Rig::Track::Linear;
      wt.node = root;
      wt.times = {0.f, 1.0f};
      wt.values = {{0, 0, 0, 0}, {0, 0, -2.5f, 0}};
      walk.tracks.push_back(wt);
      rig->clips.push_back(walk);
      rig->buildIndices();

      auto sk = std::make_shared<Skin>();
      sk->rig = rig;
      for (int i = 0; i < int(rig->nodes.size()); ++i) {
        sk->joints.push_back(i);
        sk->inverseBind.emplace_back(1.0f);
      }
      return sk;
    };

    Object floor;
    floor.name = "floor";
    floor.body = Body::Static;
    floor.size = {20, 1, 20};
    floor.pos = {0, -0.5, 0};

    Object wall;
    wall.name = "wall";
    wall.body = Body::Static;
    wall.size = {10, 4, 0.5f};
    wall.pos = {0, 2.0, -1.5}; // Front face at z = -1.25

    Object hero;
    hero.name = "hero";
    hero.body = Body::Character;
    hero.pos = {0, 0.05, 0};
    hero.script = rmScript;

    // Bind skin BEFORE scripts run by creating hero without script? No: bind right after construction,
    // then run ticks (scripts.start runs on construction; bones/clips checked inside update).
    auto rmSkin = makeSkin();
    // Write a minimal script version where bones/clips are verified after skin bind in update().
    std::ofstream(rmScript) << R"LUA(
function start()
    state.events = 0
    state.moved = false
    animation.play(world.self, "Walk", true, 0)
    animation.root_motion(world.self, {
        enabled = true,
        mode = "character",
        bone = "Root",
        x = true, y = false, z = true,
        rotation = false,
        weight = 1.0
    })
    animation.add_event(world.self, "Walk", 0.5, "step", "L")
    animation.socket(world.self, "hand", "RightHand", 0, 0.1, 0)
    ik.two_bone(world.self, {
        id = "right_arm",
        root = "RightArm", mid = "RightForeArm", tip = "RightHand",
        target = {0.4, 1.3, -0.3}, pole = {0, 0, 1}, weight = 1.0, smoothing = 0
    })
    ik.look_at(world.self, {
        id = "head",
        bones = {"Neck", "Head"},
        target = {0, 1.7, -5}, max_yaw = 60, max_pitch = 45, weight = 1.0, smoothing = 0
    })
    ik.foot_placement(world.self, {
        enabled = true,
        ray_length = 1.2, foot_offset = 0.08, smoothing = 0
    })
end
function on_animation_event(name, clip, t, payload)
    if name == "step" and payload == "L" then state.events = state.events + 1 end
end
function update(dt)
    local bones = animation.bones(world.self)
    local clips = animation.clips(world.self)
    if #bones >= 10 and #clips == 1 then story.set("rm_rig_ok", true) end
    local dx, dy, dz = animation.root_delta(world.self)
    local vx, vy, vz = animation.root_velocity(world.self)
    if math.abs(dz) > 1e-4 or math.abs(vz) > 1e-3 then state.moved = true end
    local sx, sy, sz = animation.socket_transform(world.self, "hand")
    if sx and sy and sz then story.set("rm_socket_ok", true) end
    local bx, by, bz = animation.bone_position(world.self, "RightHand")
    if bx and by and bz then story.set("rm_bone_ok", true) end
    if state.events >= 1 then story.set("rm_event", true) end
    if state.moved then story.set("rm_moved", true) end
end
)LUA";

    Game rmGame({floor, wall, hero}, {}, logger, rmDir / "Saves", false, rmDir);
    auto hEnt = rmGame.findByGuid(hero.guid);
    rmGame.bindSkin(hEnt, rmSkin);
    for (int i = 0; i < 90; ++i)
      rmGame.tick(1.f / 60.f, {});
    auto hp = rmGame.scene().entities.get<Transform>(hEnt).position;
    printf("RM Jolt char z=%.3f (wall front -1.25, radius 0.35)\n", hp.z);
    // Character must have moved forward toward wall AND been blocked cleanly by Jolt!
    expect(hp.z < -0.5 && hp.z > -1.15, "RM CharacterVirtual moves and collides with wall");
    expect(std::get<bool>(rmGame.story().at("rm_rig_ok")) &&
               std::get<bool>(rmGame.story().at("rm_moved")) &&
               std::get<bool>(rmGame.story().at("rm_event")) &&
               std::get<bool>(rmGame.story().at("rm_socket_ok")) &&
               std::get<bool>(rmGame.story().at("rm_bone_ok")),
           "Lua RM + IK + Events + Sockets integration");

    // Verify .frproj serialization roundtrip of AnimationConfig!
    Project rmProj;
    Object serObj;
    serObj.name = "rigged";
    serObj.animConfig.rootMotion = {true, RootMotionMode::ApplyToCharacter, "Root", true, false, true, true, 0.85f};
    serObj.animConfig.boneMapping.set(HumanoidBone::Hips, "Hips");
    serObj.animConfig.boneMapping.set(HumanoidBone::Head, "Head");
    IKConstraintDesc ikc;
    ikc.id = "arm";
    ikc.type = IKChainType::TwoBone;
    ikc.rootBone = "RightArm";
    ikc.midBone = "RightForeArm";
    ikc.tipBone = "RightHand";
    ikc.targetPos = {1.0, 1.5, -0.2};
    ikc.weight = 0.75f;
    serObj.animConfig.ikConstraints.push_back(ikc);
    serObj.animConfig.footPlacement.enabled = true;
    serObj.animConfig.footPlacement.rayLength = 1.4f;
    serObj.animConfig.sockets.push_back({"weapon", "RightHand", {0, 0.1f, 0}, {0, 90, 0}, 1.f});
    serObj.animConfig.events.push_back({"Walk", 0.5f, "step", "L"});
    rmProj.objects = {serObj};
    auto projPath = rmDir / "anim_roundtrip.frproj";
    writeProject(projPath, rmProj);
    Project loaded = readProject(projPath);
    expect(loaded.objects.size() == 1 &&
               loaded.objects[0].animConfig == serObj.animConfig,
           ".frproj AnimationConfig roundtrip");
  }
  // ---- Test Multiple CharacterVirtual + Player Switch + Auto Skeleton Binding & Cleanup ----
  {
    auto mcDir = temp / "multi_char_test";
    fs::create_directories(mcDir);
    auto npcLua = mcDir / "npc.lua";
    std::ofstream(npcLua) << R"LUA(
function fixed_update(dt)
    if state.walk then
        entity.move_character(-2.5, 0, 0) -- Walk left toward player at x=0
    end
end
)LUA";
    auto spawnerLua = mcDir / "spawner.lua";
    std::ofstream(spawnerLua) << R"LUA(
function start()
    local src = world.find("rig_src")
    animation.play(src, "Walk", true, 0)
    animation.time(src, 0.4)
    state.src = src
end
function on_message(from, topic, payload)
    if topic == "spawn_clone" then
        local c = world.spawn("rig_clone", state.src, false)
        local bones = animation.bones(c)
        story.set("clone_bones", #bones)
        story.set("src_time_after_spawn", animation.time(state.src))
        state.clone = c
    elseif topic == "destroy_clone" and state.clone then
        world.destroy(state.clone)
        state.clone = nil
    elseif topic == "switch_player" then
        local npc = world.find("npc")
        world.set_player(npc)
        story.set("switched_ok", world.player() == npc)
    end
end
)LUA";

    auto makeSimpleSkin = []() {
      auto rig = std::make_shared<Rig>();
      Rig::Node r;
      r.name = "Root";
      rig->nodes.push_back(r);
      rig->order = {0};
      Rig::Clip cl;
      cl.name = "Walk";
      cl.length = 1.0f;
      rig->clips.push_back(cl);
      rig->buildIndices();
      auto sk = std::make_shared<Skin>();
      sk->rig = rig;
      sk->joints = {0};
      sk->inverseBind = {glm::mat4(1.0f)};
      return sk;
    };

    Object floor;
    floor.name = "floor";
    floor.body = Body::Static;
    floor.size = {30, 1, 30};
    floor.pos = {0, -0.5, 0};

    Object p1;
    p1.name = "player1";
    p1.body = Body::Character;
    p1.pos = {0, 0.05, 0};
    p1.width = 0.35f;

    Object npc;
    npc.name = "npc";
    npc.body = Body::Character;
    npc.pos = {2.0, 0.05, 0};
    npc.width = 0.35f;
    npc.script = npcLua;

    Object rigSrc;
    rigSrc.name = "rig_src";
    rigSrc.meshes = {777001};
    rigSrc.pos = {5, 0, 5};

    Object spawner;
    spawner.name = "spawner";
    spawner.script = spawnerLua;

    Game mg({floor, p1, npc, rigSrc, spawner}, {}, logger, mcDir / "Saves", false, mcDir);
    auto sk = makeSimpleSkin();
    mg.registerSkin(777001, sk);

    auto p1Ent = mg.findByGuid(p1.guid);
    auto npcEnt = mg.findByGuid(npc.guid);
    auto rigSrcEnt = mg.findByGuid(rigSrc.guid);
    expect(mg.playerEntity() == p1Ent && mg.playerEntity() != npcEnt, "Initial player entity");
    expect(mg.animationRuntime(rigSrcEnt) != nullptr, "Auto-bound skeleton via SkinResolver");

    // 1. User input moves ONLY player1, NOT npc!
    Actions moveFwd;
    moveFwd.move = {0.f, 1.f};
    for (int i = 0; i < 30; ++i)
      mg.tick(1.f / 60.f, moveFwd);
    auto p1Pos = mg.scene().entities.get<Transform>(p1Ent).position;
    auto npcPos = mg.scene().entities.get<Transform>(npcEnt).position;
    expect(p1Pos.z < -0.5 && std::abs(npcPos.z) < 0.05,
           "User input drives ONLY active player controller");

    // 2. Auto-bind on Lua world.spawn clone without resetting source animation time!
    // Deliver messages directly through Motion mailbox.
    auto spEnt = mg.findByGuid(spawner.guid);
    ensureMotion(const_cast<Scene &>(mg.scene()).entities, spEnt).mail.push_back({spEnt, "spawn_clone", ""});
    mg.tick(1.f / 60.f, {});
    expect(std::get<double>(mg.story().at("clone_bones")) == 1.0,
           "Cloned entity skeleton auto-bound inside world.spawn");
    expect(std::get<double>(mg.story().at("src_time_after_spawn")) >= 0.39,
           "Existing character animation state NOT reset on new spawn");

    // 3. Destroy clone cleanly (releases AnimationRuntime).
    ensureMotion(const_cast<Scene &>(mg.scene()).entities, spEnt).mail.push_back({spEnt, "destroy_clone", ""});
    mg.tick(1.f / 60.f, {});

    // 4. Switch active player from Lua & verify input now controls NPC!
    ensureMotion(const_cast<Scene &>(mg.scene()).entities, spEnt).mail.push_back({spEnt, "switch_player", ""});
    mg.tick(1.f / 60.f, {});
    expect(std::get<bool>(mg.story().at("switched_ok")) && mg.playerEntity() == npcEnt,
           "Lua world.set_player switches active controller");
    double p1ZBefore = mg.scene().entities.get<Transform>(p1Ent).position.z;
    double npcZBefore = mg.scene().entities.get<Transform>(npcEnt).position.z;
    for (int i = 0; i < 30; ++i)
      mg.tick(1.f / 60.f, moveFwd);
    expect(mg.scene().entities.get<Transform>(npcEnt).position.z < npcZBefore - 0.5 &&
               std::abs(mg.scene().entities.get<Transform>(p1Ent).position.z - p1ZBefore) < 0.05,
           "Switched player receives input; old player is now NPC");

    // 5. Character-vs-character collision in Jolt (reset npc beside player1 and walk into it).
    {
      auto &reg = const_cast<Scene &>(mg.scene()).entities;
      reg.get<Transform>(p1Ent).position = {0, 0.05, 0};
      ensureMotion(reg, p1Ent).teleport = true;
      reg.get<Transform>(npcEnt).position = {1.2, 0.05, 0};
      ensureMotion(reg, npcEnt).teleport = true;
      mg.tick(1.f / 60.f, {});
      Actions moveLeft;
      moveLeft.move = {-1.f, 0.f};
      for (int i = 0; i < 60; ++i)
        mg.tick(1.f / 60.f, moveLeft);
      double gap = mg.scene().entities.get<Transform>(npcEnt).position.x -
                   mg.scene().entities.get<Transform>(p1Ent).position.x;
      printf("CharVsChar gap=%.3f (min diameter ~0.70)\n", gap);
      expect(gap > 0.6, "Jolt CharacterVsCharacter prevents tunneling between controllers");
    }
  }
  // ---- Test perf.*, system.*, env.*, light.* Lua APIs ----
  {
    auto extDir = temp / "luaext";
    fs::create_directories(extDir);
    auto extScript = extDir / "ext.lua";
    std::ofstream(extScript) << R"LUA(
function start()
    -- Sandbox safety checks
    assert(io == nil, "io must remain disabled")
    assert(os == nil, "os must remain disabled")
    assert(package == nil, "package must remain disabled")
    assert(debug == nil, "debug must remain disabled")

    -- perf.* (headless safe defaults)
    local pf = perf.frame()
    assert(type(pf.fps) == "number" and type(pf.cpu_ms) == "number" and type(pf.gpu_ms) == "number")
    assert(type(pf.visible) == "number" and type(pf.occluded) == "number" and type(pf.batches) == "number")
    assert(type(pf.indirect_calls) == "number" and type(pf.lod_switches) == "number" and type(pf.geometry_mb) == "number")

    local pp = perf.passes()
    for _, k in ipairs({"shadow_ms","opaque_ms","sky_ms","ao_ms","water_ms","fluid_ms","particles_ms","shafts_ms","bloom_ms","post_ms"}) do
        assert(type(pp[k]) == "number", "missing pass field " .. k)
    end

    local pm = perf.memory()
    assert(pm.vram_used_mb == 0 and pm.vram_budget_mb == 0 and pm.vram_alloc_mb == 0)

    local ph = perf.physics()
    assert(type(ph.static_bodies) == "number" and type(ph.dynamic_bodies) == "number" and
           type(ph.characters) == "number" and type(ph.contacts) == "number" and
           type(ph.steps) == "number" and type(ph.step_ms) == "number")

    local pt = perf.particles()
    assert(type(pt.count) == "number" and type(pt.emitters) == "number" and type(pt.step_ms) == "number")

    local fl = perf.fluid()
    assert(type(fl.count) == "number" and type(fl.emitters) == "number" and type(fl.step_ms) == "number")

    local en = perf.entities()
    assert(en.total >= 2 and en.enabled >= 2 and en.scripted >= 1 and type(en.lua_ms) == "number")

    local pg = perf.gpu()
    assert(type(pg.name) == "string" and pg.width == 0 and pg.height == 0 and type(pg.vsync) == "boolean" and type(pg.present_mode) == "string")

    -- system.*
    local t1 = system.time()
    assert(type(t1) == "number" and t1 > 1000000000)
    local d = system.date()
    assert(type(d) == "table" and d.year >= 2024 and d.month >= 1 and d.month <= 12 and d.day >= 1 and d.day <= 31)
    assert(d.hour >= 0 and d.hour <= 23 and d.min >= 0 and d.min <= 59 and d.sec >= 0 and d.sec <= 60)
    assert(d.wday >= 1 and d.wday <= 7 and d.yday >= 1 and d.yday <= 366 and type(d.isdst) == "boolean")
    local hms = system.date("%H:%M:%S")
    assert(type(hms) == "string" and #hms == 8 and hms:sub(3,3) == ":" and hms:sub(6,6) == ":")
    local up = system.uptime()
    assert(type(up) == "number" and up >= 0)
    local plat = system.platform()
    assert(plat == "windows" or plat == "linux" or plat == "macos")
    assert(system.cpu_count() >= 1)
    local ss = system.screen_size()
    assert(ss.width == 0 and ss.height == 0)
    assert(system.clipboard_get() == "")
    system.clipboard_set("headless_noop")
    assert(type(system.random_seed()) == "number")

    -- env.* (including color tables proving lua_absindex safety!)
    local e0 = env.get()
    assert(type(e0.azimuth) == "number" and type(e0.sky_color) == "table" and #e0.sky_color == 3)
    env.set({
        azimuth = 123.5,
        elevation = 22.5,
        strength = 7.25,
        exposure = 1.4,
        shadows = true,
        sky_color = {0.1, 0.2, 0.3},
        zenithColor = {0.05, 0.1, 0.2},
        horizon_color = {0.8, 0.6, 0.4},
        sun_color = {1.0, 0.9, 0.7},
        fog_color = {0.4, 0.5, 0.6},
        fog_density = 0.08,
        cloud_coverage = 0.75,
        cloudSpeed = 0.05,
        bloom = true,
        bloom_threshold = 1.5,
        bloomIntensity = 0.35,
        ao_enabled = true,
        aoIntensity = 0.9,
        stars_density = 0.6,
        starsBrightness = 1.8,
        ground_wetness = 0.7,
        groundRoughness = 0.2,
        ibl_intensity = 1.3,
        auto_exposure = true,
    })
    local e1 = env.get()
    assert(math.abs(e1.azimuth - 123.5) < 1e-4)
    assert(math.abs(e1.elevation - 22.5) < 1e-4)
    assert(math.abs(e1.strength - 7.25) < 1e-4)
    assert(math.abs(e1.exposure - 1.4) < 1e-4)
    assert(e1.shadows == true and e1.bloom == true and e1.ao_enabled == true and e1.auto_exposure == true)
    assert(math.abs(e1.sky_color[1] - 0.1) < 1e-4 and math.abs(e1.sky_color[2] - 0.2) < 1e-4 and math.abs(e1.sky_color[3] - 0.3) < 1e-4)
    assert(math.abs(e1.zenith_color[1] - 0.05) < 1e-4 and math.abs(e1.horizon_color[3] - 0.4) < 1e-4)
    assert(math.abs(e1.fog_color[2] - 0.5) < 1e-4 and math.abs(e1.sun_color[3] - 0.7) < 1e-4)
    assert(math.abs(e1.fog_density - 0.08) < 1e-4 and math.abs(e1.cloud_coverage - 0.75) < 1e-4)
    assert(math.abs(e1.bloom_intensity - 0.35) < 1e-4 and math.abs(e1.ao_intensity - 0.9) < 1e-4)
    assert(math.abs(e1.ground_wetness - 0.7) < 1e-4 and math.abs(e1.ibl_intensity - 1.3) < 1e-4)
    assert(env.preset(99999) == false)
    assert(env.preset("nonexistent_preset_xyz") == false)
    assert(env.preset(1) == true)

    -- light.* (get nil on non-light, get/set with color table on lamp)
    assert(light.get(world.self) == nil)
    local lamp = world.find("test_lamp")
    assert(lamp ~= nil, "lamp not found")
    local l0 = light.get(lamp)
    assert(l0 ~= nil and l0.type == "point" and l0.enabled == true)
    light.set(lamp, {
        type = "spot",
        color = {0.9, 0.4, 0.1},
        power = 42.5,
        radius = 18.0,
        inner_cone = 15.0,
        outer_cone = 35.0,
        shadows = true,
        enabled = false,
    })
    local l1 = light.get(lamp)
    assert(l1.type == "spot" and l1.enabled == false and l1.shadows == true)
    assert(math.abs(l1.color[1] - 0.9) < 1e-4 and math.abs(l1.color[2] - 0.4) < 1e-4 and math.abs(l1.color[3] - 0.1) < 1e-4)
    assert(math.abs(l1.power - 42.5) < 1e-4 and math.abs(l1.radius - 18.0) < 1e-4)
    assert(math.abs(l1.inner_cone - 15.0) < 1e-4 and math.abs(l1.outer_cone - 35.0) < 1e-4)
    story.set("lua_ext_ok", true)
end
function update(dt)
    local ph = perf.physics()
    if ph.steps >= 1 then
        story.set("phys_step_ms", ph.step_ms)
        story.set("lua_ms", perf.entities().lua_ms)
    end
end
)LUA";
    Object lamp;
    lamp.name = "test_lamp";
    lamp.light = true;
    lamp.color = {1, 1, 1};
    lamp.power = 10.f;
    lamp.radius = 12.f;
    Object extLogic;
    extLogic.name = "ext_logic";
    extLogic.script = extScript;
    Game extGame({slab, lamp, extLogic}, {}, logger, extDir / "Saves", false, extDir);
    extGame.tick(1.f / 60.f, {});
    extGame.tick(1.f / 60.f, {});
    auto errs = extGame.runtimeErrors();
    for (const auto &er : errs)
      printf("EXT LUA ERROR: %s\n", er.message.c_str());
    expect(errs.empty(), "perf/system/env/light Lua errors");
    expect(std::get<bool>(extGame.story().at("lua_ext_ok")),
           "perf/system/env/light Lua assertions failed");
    expect(extGame.consumeEnvDirty(), "env.set/env.preset must mark envState dirty");
  }
  // ---- Lua sandbox defaults vs allowUnsafeLua opt-in ----
  {
    auto sbDir = temp / "sandbox";
    fs::create_directories(sbDir);
    std::ofstream(sbDir / "mod.lua") << "return { ok = 42 }";
    auto safeScript = sbDir / "safe.lua";
    std::ofstream(safeScript) << R"LUA(
function start()
    -- Safe language features must always work
    local mt = { __index = { x = 7 } }
    local obj = setmetatable({}, mt)
    assert(getmetatable(obj) == mt and obj.x == 7, "metatable failed")
    local ok, err = pcall(function() error("boom") end)
    assert(ok == false and tostring(err):find("boom"), "pcall failed")
    local ok2, res2 = xpcall(function() error("kaboom") end, function(e) return "caught:" .. e end)
    assert(ok2 == false and res2:find("caught:") and res2:find("kaboom"), "xpcall failed")
    assert(type(collectgarbage) == "function", "collectgarbage missing")
    assert(type(utf8) == "table" and utf8.len("привет") == 6, "utf8 failed")
    assert(require("mod").ok == 42, "project require failed")
    -- Dangerous globals stay blocked by default
    assert(os == nil and io == nil and package == nil and debug == nil, "sandbox leaked libs")
    assert(load == nil and dofile == nil and loadfile == nil, "sandbox leaked loaders")
    story.set("safe_ok", true)
end
)LUA";
    Object sbObj;
    sbObj.name = "sb_safe";
    sbObj.script = safeScript;
    Game safeGame({slab, sbObj}, {}, logger, sbDir / "SavesSafe", false, sbDir);
    expect(!safeGame.allowUnsafeLua(), "allowUnsafeLua must default to false");
    auto safeErrs = safeGame.runtimeErrors();
    for (const auto &er : safeErrs)
      printf("SAFE SANDBOX ERROR: %s\n", er.message.c_str());
    expect(safeErrs.empty() && std::get<bool>(safeGame.story().at("safe_ok")),
           "safe Lua sandbox assertions failed");

    auto unsafeScript = sbDir / "unsafe.lua";
    std::ofstream(unsafeScript) << R"LUA(
function start()
    assert(type(os) == "table" and os.time() > 1000000000, "os missing")
    assert(type(io) == "table" and type(io.open) == "function", "io missing")
    assert(type(package) == "table" and type(package.path) == "string", "package missing")
    assert(type(debug) == "table" and type(debug.traceback) == "function", "debug missing")
    assert(type(dofile) == "function" and type(loadfile) == "function", "loaders missing")
    local fn = assert(load("return 2 + 3"))
    assert(fn() == 5, "load failed")
    assert(require("mod").ok == 42, "project require failed in unsafe mode")
    story.set("unsafe_ok", true)
end
)LUA";
    Object ubObj;
    ubObj.name = "sb_unsafe";
    ubObj.script = unsafeScript;
    Game unsafeGame({slab, ubObj}, {}, logger, sbDir / "SavesUnsafe", false,
                    sbDir, {}, true);
    expect(unsafeGame.allowUnsafeLua(), "allowUnsafeLua must be true");
    auto unsafeErrs = unsafeGame.runtimeErrors();
    for (const auto &er : unsafeErrs)
      printf("UNSAFE LUA ERROR: %s\n", er.message.c_str());
    expect(unsafeErrs.empty() && std::get<bool>(unsafeGame.story().at("unsafe_ok")),
           "unsafe Lua mode assertions failed");
  }
  // ---- Project layout, autosave fallback, categorized localAsset, require() ----
  {
    auto projDir = temp / "NewLayoutProj";
    auto extDir = temp / "ExternalImports";
    fs::create_directories(extDir);

    ensureProjectLayout(projDir);
    for (const char *rel : {"Assets/Models", "Assets/Textures", "Assets/Audio",
                            "Assets/Scripts", "Assets/Configs", "Assets/Presets",
                            "Scenes", "Builds", ".farreach"}) {
      expect(fs::is_directory(projDir / fs::u8path(rel)),
             "ensureProjectLayout missing required directory");
    }

    // Autosave path helpers + legacy fallback
    fs::path projFile = projDir / "NewLayoutProj.frproj";
    fs::path newAuto = projectAutosavePath(projFile);
    fs::path oldAuto = legacyProjectAutosavePath(projFile);
    expect(newAuto == projDir / ".farreach" / "NewLayoutProj.frproj.autosave",
           "projectAutosavePath mismatch");
    expect(oldAuto == projDir / "NewLayoutProj.frproj.autosave",
           "legacyProjectAutosavePath mismatch");
    expect(findProjectAutosave(projFile).empty(),
           "findProjectAutosave should be empty initially");
    std::ofstream(oldAuto) << "legacy";
    expect(findProjectAutosave(projFile) == oldAuto,
           "findProjectAutosave should fall back to legacy");
    std::ofstream(newAuto) << "new";
    expect(findProjectAutosave(projFile) == newAuto,
           "findProjectAutosave should prefer .farreach autosave");

    // Minimal valid GLB helper
    auto writeTinyGlb = [](const fs::path &p) {
      std::string json = "{}  ";
      uint32_t header[] = {0x46546c67u, 2u, uint32_t(20 + json.size()),
                           uint32_t(json.size()), 0x4e4f534au};
      std::ofstream out(p, std::ios::binary);
      out.write(reinterpret_cast<const char *>(header), 20);
      out.write(json.data(), std::streamsize(json.size()));
    };
    writeTinyGlb(extDir / "mesh.glb");
    std::ofstream(extDir / "mesh.bin", std::ios::binary) << "1234";
    std::ofstream(extDir / "scene.gltf")
        << R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh.bin","byteLength":4}]})";
    std::ofstream(extDir / "albedo.png", std::ios::binary) << "png";
    std::ofstream(extDir / "env.hdr", std::ios::binary) << "hdr";
    std::ofstream(extDir / "pic.webp", std::ios::binary) << "webp";
    std::ofstream(extDir / "sfx.wav", std::ios::binary) << "wav";
    std::ofstream(extDir / "bgm.ogg", std::ios::binary) << "ogg";
    std::ofstream(extDir / "voice.mp3", std::ios::binary) << "mp3";
    std::ofstream(extDir / "hero.lua") << "return 1\n";
    std::ofstream(extDir / "tuning.json") << "{}";
    std::ofstream(extDir / "notes.txt") << "hi";

    auto importedGlb = localAsset(projDir, extDir / "mesh.glb");
    expect(importedGlb == projDir / "Assets" / "Models" / "mesh.glb" &&
               fs::exists(importedGlb),
           "external .glb must route to Assets/Models");
    auto importedGltf = localAsset(projDir, extDir / "scene.gltf");
    expect(importedGltf == projDir / "Assets" / "Models" / "scene" / "scene.gltf" &&
               fs::exists(importedGltf) &&
               fs::exists(importedGltf.parent_path() / "resource0.bin"),
           "external .gltf with deps must bundle into Assets/Models/<stem>/");
    expect(localAsset(projDir, extDir / "albedo.png") ==
               projDir / "Assets" / "Textures" / "albedo.png",
           "external .png must route to Assets/Textures");
    expect(localAsset(projDir, extDir / "env.hdr") ==
               projDir / "Assets" / "Textures" / "env.hdr",
           "external .hdr must route to Assets/Textures");
    expect(localAsset(projDir, extDir / "pic.webp") ==
               projDir / "Assets" / "Textures" / "pic.webp",
           "external .webp must route to Assets/Textures");
    expect(localAsset(projDir, extDir / "sfx.wav") ==
               projDir / "Assets" / "Audio" / "sfx.wav",
           "external .wav must route to Assets/Audio");
    expect(localAsset(projDir, extDir / "bgm.ogg") ==
               projDir / "Assets" / "Audio" / "bgm.ogg",
           "external .ogg must route to Assets/Audio");
    expect(localAsset(projDir, extDir / "voice.mp3") ==
               projDir / "Assets" / "Audio" / "voice.mp3",
           "external .mp3 must route to Assets/Audio");
    auto importedLua = localAsset(projDir, extDir / "hero.lua");
    expect(importedLua == projDir / "Assets" / "Scripts" / "hero.lua",
           "external .lua must route to Assets/Scripts");
    expect(localAsset(projDir, extDir / "tuning.json") ==
               projDir / "Assets" / "Configs" / "tuning.json",
           "external .json must route to Assets/Configs");
    expect(localAsset(projDir, extDir / "notes.txt") ==
               projDir / "Assets" / "notes.txt",
           "other external files must route to Assets/");

    // Existing files inside project must NOT be moved
    fs::path legacyRootLua = projDir / "legacy.lua";
    std::ofstream(legacyRootLua) << "return { legacy = true }\n";
    expect(localAsset(projDir, legacyRootLua) == fs::absolute(legacyRootLua) &&
               fs::exists(legacyRootLua),
           "in-project root script must not be moved");
    fs::path legacyAssetsGlb = projDir / "Assets" / "old.glb";
    writeTinyGlb(legacyAssetsGlb);
    expect(localAsset(projDir, legacyAssetsGlb) == fs::absolute(legacyAssetsGlb) &&
               fs::exists(legacyAssetsGlb),
           "in-project Assets/ model must not be moved");

    // Verify .frmeta sidecar is a normal visible file (not HIDDEN)
    Project layoutProj;
    Object lo;
    lo.name = "Hero";
    lo.source = importedGlb;
    lo.script = importedLua;
    layoutProj.objects.push_back(lo);
    writeProject(projFile, layoutProj);
    fs::path metaPath = importedGlb;
    metaPath += ".frmeta";
    expect(fs::exists(metaPath), ".frmeta sidecar must be created");
    DWORD attrs = GetFileAttributesW(metaPath.c_str());
    expect(attrs != INVALID_FILE_ATTRIBUTES &&
               (attrs & FILE_ATTRIBUTE_HIDDEN) == 0,
           ".frmeta must not be hidden");

    // Lua require() search order:
    // 1) next to script, 2) Assets/Scripts/<mod>.lua & init.lua, 3) project root
    std::ofstream(temp / "outside_secret.lua") << "return { leaked = true }\n";
    std::ofstream(projDir / "Assets" / "Scripts" / "mod.lua")
        << "return { src = 'scripts' }\n";
    std::ofstream(projDir / "mod.lua") << "return { src = 'root' }\n";
    fs::create_directories(projDir / "Assets" / "Scripts" / "pkg");
    std::ofstream(projDir / "Assets" / "Scripts" / "pkg" / "init.lua")
        << "return { src = 'scripts_pkg' }\n";
    std::ofstream(projDir / "pkg.lua") << "return { src = 'root_pkg' }\n";
    std::ofstream(projDir / "rootonly.lua") << "return { src = 'root_only' }\n";
    std::ofstream(projDir / "Scenes" / "localonly.lua")
        << "return { src = 'script_dir' }\n";
    std::ofstream(projDir / "Scenes" / "entry.lua") << R"LUA(
function start()
    assert(require("localonly").src == "script_dir", "script dir require failed")
    assert(require("mod").src == "scripts", "Assets/Scripts must override root")
    assert(require("pkg").src == "scripts_pkg", "Assets/Scripts/pkg/init.lua must override root")
    assert(require("rootonly").src == "root_only", "root fallback require failed")
    local ok = pcall(function() return require("../outside_secret") end)
    assert(not ok, "require must block escaping projectRoot")
    story.set("layout_req_ok", true)
end
)LUA";
    Object reqObj;
    reqObj.name = "req_test";
    reqObj.script = projDir / "Scenes" / "entry.lua";
    Game reqGame({slab, reqObj}, {}, logger, projDir / "SavesReq", false, projDir);
    auto reqErrs = reqGame.runtimeErrors();
    for (const auto &er : reqErrs)
      printf("LAYOUT REQUIRE ERROR: %s\n", er.message.c_str());
    expect(reqErrs.empty() && std::get<bool>(reqGame.story().at("layout_req_ok")),
           "project layout require() assertions failed");
  }
  fs::remove_all(temp);
  puts("PASS Jolt controller Lua reload Play isolation export and player");
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
