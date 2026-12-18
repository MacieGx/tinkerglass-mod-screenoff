// Builds the mod's logic and the mod itself for this machine. Run from a platform checkout with this
// repository in mods-external/screenoff (README, "Build and test").
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { validateManifest } from "../../../host/core/src/mod/manifest.ts";
import { tmpDir } from "../../../host/leftovers.ts";
import { ccSanitized, linuxC } from "../../../host/testing.ts";

const { test, after } = linuxC;
const MOD = resolve(dirname(fileURLToPath(import.meta.url)), ".."), SDK = resolve(MOD, "../../device/sdk");
const TMP = tmpDir("screenoff-");
after(() => rmSync(TMP, { recursive: true, force: true }));
const FLAGS = ["-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Werror"];

test("when the display goes dark and when it comes back", () => {
  const bin = join(TMP, "logic");
  ccSanitized(bin, join(MOD, "test/logic_test.c"), [...FLAGS, "-I", join(MOD, "gen")]);
  assert.equal(execFileSync(bin, { encoding: "utf8" }), "ok\n");
});

for (const [kind, what] of [
  ["full", "the mod with a UI that has everything"],
  ["nohook", "the mod without DJI's state change to hook: polling alone lights the display"],
  ["nolight", "the mod without DJI's switch for the light: it does nothing"],
] as const) test(what, () => {
  const dir = join(TMP, kind), run = join(dir, "run");
  mkdirSync(run, { recursive: true });
  // the real names and values, faster
  const contract = readFileSync(join(MOD, "gen/tg_screenoff_contract.h"), "utf8")
    .replace(/(TG_TIMING_POLL_MS) \d+/, "$1 10").replace(/(TG_TIMING_SETTLE_MS) \d+/, "$1 50");
  assert.match(contract, /POLL_MS 10\n/);
  writeFileSync(join(dir, "tg_screenoff_contract.h"), contract);
  const lib = join(dir, "libfake.so"), bin = join(dir, "mod");
  execFileSync("cc", [...FLAGS, "-fPIC", "-shared", ...(kind === "nohook" ? ["-DNO_HOOK"] : kind === "nolight" ? ["-DNO_LIGHT"] : []),
    "-o", lib, join(MOD, "test/fake_ui.c")]);
  execFileSync("cc", [...FLAGS, "-DTG_HOST", "-rdynamic", "-I", dir, "-I", SDK, "-o", bin, join(MOD, "test/screenoff_test.c"), "-lpthread", "-ldl"]);
  assert.equal(execFileSync(bin, [lib, run, kind], { encoding: "utf8" }), "ok\n");
});

test("nobody gets a dark display unasked", () => {
  const m = validateManifest(JSON.parse(readFileSync(join(MOD, "mod.json"), "utf8")));
  assert.ok(m.schema === 3);
  assert.equal(m.maturity, "alpha");
  assert.equal(m.default, false);
  assert.equal(m.config!.enabled.default, false);
  assert.ok(m.config!.enabled.live && m.config!.limit.live);
});
