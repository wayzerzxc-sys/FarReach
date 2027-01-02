#include "save_store.hpp"
#include <Game.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
void expect(bool ok, const std::string &msg) {
  if (!ok) {
    std::cerr << "FAIL: " << msg << "\n";
    std::exit(1);
  }
}

std::string readRaw(const fs::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), {});
}

void writeRaw(const fs::path &p, const std::string &data) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
  out.close();
}

int countTempFiles(const fs::path &dir) {
  int count = 0;
  for (const auto &entry : fs::directory_iterator(dir)) {
    auto name = entry.path().filename().string();
    if (name.find(".tmp-") != std::string::npos ||
        name.find(".bak-tmp-") != std::string::npos)
      ++count;
  }
  return count;
}
} // namespace

void testWorld(const fs::path &temp);

int main() {
  const fs::path temp =
      fs::temp_directory_path() / ("farreach-save-store-" + fr::newGuid());
  struct Cleanup {
    fs::path dir;
    ~Cleanup() {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  } cleanup{temp};

  std::vector<std::string> logs;
  auto logger = [&](std::string msg) { logs.push_back(std::move(msg)); };

  // 1. Key validation.
  {
    expect(fr::isValidSlotKey("a"), "single char valid");
    expect(fr::isValidSlotKey("slot_01-AZ"), "alnum underscore hyphen valid");
    expect(fr::isValidSlotKey(std::string(64, 'k')), "64 chars valid");
    expect(!fr::isValidSlotKey(""), "empty rejected");
    expect(!fr::isValidSlotKey(std::string(65, 'k')), "65 chars rejected");
    expect(!fr::isValidSlotKey("../foo"), "parent traversal rejected");
    expect(!fr::isValidSlotKey("a/b"), "slash rejected");
    expect(!fr::isValidSlotKey("a\\b"), "backslash rejected");
    expect(!fr::isValidSlotKey("hello world"), "space rejected");
    expect(!fr::isValidSlotKey("save.sav"), "dot rejected");
  }

  // 2. Atomic write creates target, leaves zero .tmp-* files, overwrites safely.
  {
    const fs::path dir = temp / "atomic";
    const fs::path target = dir / "sub" / "data.bin";
    std::string err;
    expect(fr::writeFileAtomic(target, "first-payload", 3, &err),
           "atomic create: " + err);
    expect(readRaw(target) == "first-payload", "atomic create content");
    expect(countTempFiles(target.parent_path()) == 0, "no temp files left");

    expect(fr::writeFileAtomic(target, "second-payload", 3, &err),
           "atomic overwrite: " + err);
    expect(readRaw(target) == "second-payload", "atomic overwrite content");
    expect(countTempFiles(target.parent_path()) == 0,
           "no temp files left after overwrite");
  }

  // 3. Backup rotation keeps at most maxBackups in order (.bak1 newest).
  {
    const fs::path dir = temp / "rotation";
    std::string err;
    for (int i = 1; i <= 5; ++i) {
      expect(fr::writeSlot(dir, "hero", "v" + std::to_string(i), 3, &err),
             "writeSlot v" + std::to_string(i));
    }
    const fs::path primary = fr::slotFilePath(dir, "hero");
    fr::SlotReadResult res;
    expect(fr::readSlot(dir, "hero", 3, &res) && res.found && !res.recovered &&
               res.data == "v5",
           "primary is v5");
    auto decodeBak = [&](int idx) {
      std::string payload;
      auto st =
          fr::decodeSlotEnvelope(readRaw(fr::backupFilePath(primary, idx)), &payload);
      expect(st == fr::EnvelopeStatus::Valid,
             "backup " + std::to_string(idx) + " valid");
      return payload;
    };
    expect(decodeBak(1) == "v4", "bak1 is v4");
    expect(decodeBak(2) == "v3", "bak2 is v3");
    expect(decodeBak(3) == "v2", "bak3 is v2");
    expect(!fs::exists(fr::backupFilePath(primary, 4)), "no bak4");
    expect(countTempFiles(dir) == 0, "no temp files after rotation");
    auto info = fr::slotInfo(dir, "hero", 3);
    expect(info.validKey && info.exists && info.backups == 3 &&
               !info.corrupted && !info.recovered && info.size == 2,
           "slotInfo matches healthy rotated slot");
  }

  // 4. Corrupt primary FRSV recovers from .bak1; corrupt primary + .bak1 recovers from .bak2.
  {
    const fs::path dir = temp / "corrupt";
    expect(fr::writeSlot(dir, "progress", "state-1", 3), "write state-1");
    expect(fr::writeSlot(dir, "progress", "state-2", 3), "write state-2");
    expect(fr::writeSlot(dir, "progress", "state-3", 3), "write state-3");
    const fs::path primary = fr::slotFilePath(dir, "progress");

    // Flip a byte in payload.
    std::string raw = readRaw(primary);
    raw.back() ^= 0x55;
    writeRaw(primary, raw);

    auto info1 = fr::slotInfo(dir, "progress", 3);
    expect(info1.exists && info1.corrupted && info1.recovered && info1.backups == 2,
           "slotInfo detects corrupt primary with valid backup");

    fr::SlotReadResult res1;
    expect(fr::readSlot(dir, "progress", 3, &res1) && res1.found &&
               res1.recovered && res1.corrupted && res1.data == "state-2",
           "flipped byte recovers from bak1");

    // Truncate primary and corrupt bak1 -> recover from bak2.
    writeRaw(primary, "FRSV\x01\x00");
    std::string bak1Raw = readRaw(fr::backupFilePath(primary, 1));
    bak1Raw.back() ^= 0x77;
    writeRaw(fr::backupFilePath(primary, 1), bak1Raw);

    fr::SlotReadResult res2;
    expect(fr::readSlot(dir, "progress", 3, &res2) && res2.found &&
               res2.recovered && res2.corrupted && res2.data == "state-1",
           "corrupt primary + corrupt bak1 recovers from bak2");

    // Corrupt bak2 as well -> no valid backup left.
    writeRaw(fr::backupFilePath(primary, 2), "FRSV-BROKEN");
    fr::SlotReadResult res3;
    expect(!fr::readSlot(dir, "progress", 3, &res3) && !res3.found &&
               res3.corrupted && !res3.recovered,
           "all corrupt fails cleanly with corrupted=true");

    // Overwriting a non-empty corrupted FRSV primary must NOT evict a valid bak1.
    const fs::path guardDir = temp / "corrupt_guard";
    expect(fr::writeSlot(guardDir, "slotg", "good-1", 3), "guard write good-1");
    expect(fr::writeSlot(guardDir, "slotg", "good-2", 3), "guard write good-2");
    const fs::path guardPrimary = fr::slotFilePath(guardDir, "slotg");
    std::string guardRaw = readRaw(guardPrimary);
    guardRaw.back() ^= 0x33;
    writeRaw(guardPrimary, guardRaw);
    expect(fr::writeSlot(guardDir, "slotg", "good-3", 3), "guard overwrite good-3");
    std::string bak1Payload;
    expect(fr::decodeSlotEnvelope(readRaw(fr::backupFilePath(guardPrimary, 1)),
                                  &bak1Payload) == fr::EnvelopeStatus::Valid &&
               bak1Payload == "good-1",
           "corrupted FRSV primary was not rotated into bak1");
  }

  // 5. Legacy raw (non-FRSV) slot file remains readable.
  {
    const fs::path dir = temp / "legacy";
    fs::create_directories(dir);
    writeRaw(fr::slotFilePath(dir, "old"), "raw legacy save data");
    fr::SlotReadResult res;
    expect(fr::readSlot(dir, "old", 3, &res) && res.found && !res.recovered &&
               !res.corrupted && res.data == "raw legacy save data",
           "legacy raw slot readable");
    auto info = fr::slotInfo(dir, "old", 3);
    expect(info.exists && !info.corrupted &&
               info.size == std::string("raw legacy save data").size(),
           "legacy slotInfo valid");

    // A file starting with FRSV that fails envelope validation must be treated as corrupt.
    writeRaw(fr::slotFilePath(dir, "fake_frsv"), "FRSVnotanenvelope");
    fr::SlotReadResult bad;
    expect(!fr::readSlot(dir, "fake_frsv", 3, &bad) && !bad.found &&
               bad.corrupted,
           "invalid FRSV-prefixed file treated as corrupt");
  }

  // 6. listSlots returns sorted unique keys without duplicates; deleteSlot removes all.
  {
    const fs::path dir = temp / "listdel";
    expect(fr::writeSlot(dir, "zeta", "z1"), "write zeta 1");
    expect(fr::writeSlot(dir, "zeta", "z2"), "write zeta 2");
    expect(fr::writeSlot(dir, "alpha", "a1"), "write alpha 1");
    expect(fr::writeSlot(dir, "alpha", "a2"), "write alpha 2");
    expect(fr::writeSlot(dir, "middle", "m1"), "write middle 1");
    writeRaw(dir / "slot-alpha.sav.tmp-1234", "junk");
    auto keys = fr::listSlots(dir);
    expect(keys == std::vector<std::string>({"alpha", "middle", "zeta"}),
           "listSlots sorted and unique");

    writeRaw(fr::backupFilePath(fr::slotFilePath(dir, "alpha"), 5), "orphan");
    expect(fr::deleteSlot(dir, "alpha", 3), "deleteSlot alpha true");
    expect(!fr::deleteSlot(dir, "alpha", 3), "deleteSlot alpha again false");
    expect(!fs::exists(fr::slotFilePath(dir, "alpha")), "alpha primary removed");
    expect(!fs::exists(fr::backupFilePath(fr::slotFilePath(dir, "alpha"), 1)),
           "alpha bak1 removed");
    expect(!fs::exists(fr::backupFilePath(fr::slotFilePath(dir, "alpha"), 5)),
           "alpha orphan bak5 removed");
    auto keysAfter = fr::listSlots(dir);
    expect(keysAfter == std::vector<std::string>({"middle", "zeta"}),
           "listSlots updated after deleteSlot");
  }

  // 7. story.json atomic save + backup fallback on invalid JSON.
  {
    const fs::path storage = temp / "story";
    fr::Game g({}, {}, logger, storage, false, temp);
    g.setStoryValue("chapter", 1.0);
    g.setStoryValue("hero", std::string("Aria"));
    expect(g.saveStory(), "saveStory v1");

    g.setStoryValue("chapter", 2.0);
    expect(g.saveStory(), "saveStory v2");

    const fs::path storyPath = storage / "story.json";
    expect(fs::is_regular_file(fr::backupFilePath(storyPath, 1)),
           "story.json.bak1 exists");
    writeRaw(storyPath, "{ not valid json !!!");

    g.clearStory();
    logs.clear();
    expect(g.loadStory(), "loadStory recovers from backup");
    expect(std::get<double>(g.story().at("chapter")) == 1.0,
           "recovered chapter == 1");
    expect(std::get<std::string>(g.story().at("hero")) == "Aria",
           "recovered hero == Aria");
    expect(std::any_of(logs.begin(), logs.end(),
                       [](const std::string &s) {
                         return s.find("backup") != std::string::npos;
                       }),
           "story recovery logged warning");

    // Overwriting a corrupted story.json must NOT push invalid JSON into bak1.
    g.setStoryValue("chapter", 3.0);
    expect(g.saveStory(), "saveStory v3 over corrupt primary");
    const std::string storyBak1 = readRaw(fr::backupFilePath(storyPath, 1));
    expect(storyBak1.find("not valid json") == std::string::npos &&
               storyBak1.find("\"chapter\": 1") != std::string::npos,
           "corrupted story.json was not rotated into bak1");
  }

  // 8. Lua integration: world.slot*, world.autosave*, on_autosave callback & timer.
  {
    const fs::path projDir = temp / "luaproj";
    const fs::path storage = projDir / "Saves" / "test-guid";
    fs::create_directories(projDir);
    const fs::path scriptPath = projDir / "save_test.lua";
    std::ofstream(scriptPath) << R"LUA(
function start()
  assert(world.slot("manual", "v1") == true)
  assert(world.slot("manual", "v2") == true)
  assert(world.slot("manual") == "v2")

  local info = world.slot_info("manual")
  assert(info ~= nil and info.exists == true and info.size == 2 and info.backups == 1)
  assert(info.corrupted == false and info.recovered == false)
  assert(world.slot_info("../bad") == nil)

  local list = world.slot_list()
  assert(#list == 1 and list[1] == "manual")

  story.set("autosave_seen", 0)
  story.set("flag", "ok")
  local iv, maxS = world.autosave()
  assert(iv == 0 and maxS == 3, "autosave disabled by default")

  iv, maxS = world.autosave(0.05, 2)
  assert(math.abs(iv - 0.05) < 1e-6 and maxS == 2)
  state.triggered = false
end

function on_autosave(slotKey)
  local n = math.floor(story.get("autosave_seen", 0)) + 1
  story.set("autosave_seen", n)
  story.set("last_slot", slotKey)
  assert(world.slot(slotKey, string.format("snap-%d", n)) == true)
end

function update(dt)
  if not state.triggered then
    state.triggered = true
    local k = world.autosave_now()
    assert(k == "autosave-1", "expected autosave-1, got " .. tostring(k))
    assert(world.slot("autosave-1") == "snap-1")
  end
end
)LUA";
    fr::Object obj;
    obj.name = "saver";
    obj.script = scriptPath;
    logs.clear();
    fr::Game g({obj}, {}, logger, storage, false, projDir);
    expect(g.runtimeErrors().empty(), "no Lua errors on start");

    fr::Actions a;
    // Tick 1 triggers world.autosave_now() inside update() -> autosave-1.
    g.tickFixed(0.01f, a);
    if (!g.runtimeErrors().empty()) {
      for (const auto &e : g.runtimeErrors())
        std::cerr << "LuaError: " << e.source << ":" << e.line << ": " << e.message << "\n";
    }
    expect(g.runtimeErrors().empty(), "no Lua errors after autosave_now");
    expect(std::get<double>(g.story().at("autosave_seen")) == 1.0,
           "autosave_now fired callback once");
    expect(std::get<std::string>(g.story().at("last_slot")) == "autosave-1",
           "autosave_now used autosave-1");
    expect(fs::is_regular_file(storage / "story.json"),
           "autosave persisted story.json");

    // While paused, autosave timer must NOT advance.
    g.setPaused(true);
    for (int i = 0; i < 10; ++i)
      g.tickFixed(0.02f, a);
    expect(std::get<double>(g.story().at("autosave_seen")) == 1.0,
           "autosave paused does not fire");
    g.setPaused(false);

    // Timer expires -> autosave-2.
    g.tickFixed(0.06f, a);
    expect(std::get<double>(g.story().at("autosave_seen")) == 2.0,
           "timer fired autosave-2");
    expect(std::get<std::string>(g.story().at("last_slot")) == "autosave-2",
           "second autosave rotated to autosave-2");

    // Timer expires again with maxSlots=2 -> wraps back to autosave-1.
    g.tickFixed(0.06f, a);
    expect(std::get<double>(g.story().at("autosave_seen")) == 3.0,
           "timer fired autosave-1 wrap");
    expect(std::get<std::string>(g.story().at("last_slot")) == "autosave-1",
           "third autosave wrapped to autosave-1");

    fr::SlotReadResult autoRes;
    expect(fr::readSlot(storage, "autosave-1", 3, &autoRes) && autoRes.found &&
               autoRes.data == "snap-3",
           "autosave-1 contains snap-3");

    // Delete via Lua helper in a second script.
    const fs::path delScript = projDir / "del_test.lua";
    std::ofstream(delScript) << R"LUA(
function start()
  assert(world.slot_delete("manual") == true)
  assert(world.slot_delete("manual") == false)
  assert(world.slot("manual") == nil)
end
)LUA";
    fr::Object delObj;
    delObj.name = "deleter";
    delObj.script = delScript;
    fr::Game g2({delObj}, {}, logger, storage, false, projDir);
    expect(g2.runtimeErrors().empty(), "no Lua errors in slot_delete test");
    expect(fr::listSlots(storage) ==
               std::vector<std::string>({"autosave-1", "autosave-2"}),
           "manual deleted, autosaves remain");
  }

  testWorld(temp);
  std::cout << "SaveStoreTest passed!\n";
  return 0;
}
