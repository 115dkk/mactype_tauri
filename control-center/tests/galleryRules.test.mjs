import assert from "node:assert/strict";
import { after, test } from "node:test";
import cases from "../../shared/gallery-rule-cases.json" with { type: "json" };
import { createBrowserGalleryProfileState } from "../src/app/runtimeAdapters/browserGalleryProfiles.ts";

globalThis.window = { location: { search: "" } };
after(() => { delete globalThis.window; });
const { browserGalleryAdapter: gallery } = await import("../src/app/runtimeAdapters/browserGalleryAdapter.ts");

function select(search) {
  window.location = { search, href: search };
}

test("shared tray states and designation effects", async () => {
  for (const [process, startup, conflict, exit, disable] of cases.tray) {
    select(`?legacy-tray=${process}&legacy-startup=${startup}`);
    const { legacyTray } = await gallery.loadExecutionStatus();
    assert.deepEqual([legacyTray.conflict, legacyTray.canRequestExit, legacyTray.canDisableStartup], [conflict, exit, disable]);
  }
  for (const [runtime, effect] of cases.designation) {
    select(`?service-runtime=${runtime}`);
    assert.equal((await gallery.designateOpenProfile()).effect, effect);
    assert.equal((await gallery.republishRunProfile()).effect, effect);
  }
});

test("shared run profile protection", () => {
  for (const [run, allowed] of cases.delete) {
    const profiles = createBrowserGalleryProfileState();
    const path = profiles.list().find(entry => entry.name === "Recent").path;
    if (allowed) profiles.delete(path, run);
    else assert.throws(() => profiles.delete(path, run), { code: "run-profile-protected" });
    assert.equal(profiles.list().some(entry => entry.path === path), !allowed);
  }
});

test("shared saved substitution and profile history", () => {
  for (const [mode, expected] of cases.substitution) {
    select(`?preview-substitutes=Arial=Inter&preview-substitution-mode=${mode}`);
    const profiles = createBrowserGalleryProfileState();
    assert.deepEqual(profiles.previewFontSubstitutes(profiles.current().path), expected);
  }
  const profiles = createBrowserGalleryProfileState();
  profiles.updateSetting("normal_weight", 1);
  profiles.save();
  for (const [action, value, undo, redo] of cases.history) {
    const snapshot = action === "edit" ? profiles.updateSetting("normal_weight", 3) : profiles[action]();
    assert.deepEqual([snapshot.values.normal_weight, snapshot.canUndo, snapshot.canRedo], [value, undo, redo]);
  }
});
